/* core/video.cpp - see video.h. The paper and border renderers are ports of
 * VideoController.fillDataBufferForZxPolyVideoMode and paintBorderTstates; the
 * comments name the Java method each block comes from. */

#include "video.h"

namespace zxpoly
{

namespace
{

// VideoController.PALETTE_ZXPOLY: sixteen ARGB words, the normal eight first.
constexpr u32 kPalette[16] = {
	0xFF000000, 0xFF0000BE, 0xFFBE0000, 0xFFBE00BE,
	0xFF00BE00, 0xFF00BEBE, 0xFFBEBE00, 0xFFBEBEBE,
	0xFF000000, 0xFF0000FF, 0xFFFF0000, 0xFFFF00FF,
	0xFF00FF00, 0xFF00FFFF, 0xFFFFFF00, 0xFFFFFFFF,
};

// VideoController.ZX_SCREEN_ROW_OFFSETS: the screen address of each line.
u16 ScreenRowOffset(int y)
{
	return static_cast<u16>(((y & 0xC0) << 5) | ((y & 0x07) << 8) | ((y & 0x38) << 2));
}

// VideoController.extractYFromAddress: the ZX screen line an address is in.
int ExtractYFromAddress(u16 address)
{
	return ((address & 0x1800) >> 5) | ((address & 0x700) >> 8) | ((address & 0xE0) >> 2);
}

// VideoController.calcAttributeAddressZxMode.
u16 CalcAttributeAddress(u16 screen_offset)
{
	const int line = ((screen_offset >> 5) & 0x07) | ((screen_offset >> 8) & 0x18);
	const int column = screen_offset & 0x1F;
	const int off = ((line >> 3) << 8) | (((line & 0x07) << 5) | column);
	return static_cast<u16>(0x1800 + off);
}

// VideoController.extractInkColor / extractPaperColor (the flashing variants).
u32 InkColour(u8 attribute, bool flash)
{
	const int bright = (attribute & 0x40) == 0 ? 0 : 0x08;
	const u32 ink = kPalette[(attribute & 0x07) | bright];
	const u32 paper = kPalette[((attribute >> 3) & 0x07) | bright];
	if((attribute & 0x80) != 0) return flash ? paper : ink;
	return ink;
}

u32 PaperColour(u8 attribute, bool flash)
{
	const int bright = (attribute & 0x40) == 0 ? 0 : 0x08;
	const u32 ink = kPalette[(attribute & 0x07) | bright];
	const u32 paper = kPalette[((attribute >> 3) & 0x07) | bright];
	if((attribute & 0x80) != 0) return flash ? ink : paper;
	return paper;
}

// VideoController.extractInkPaletteColor / extractPaperPaletteColor.
u32 InkPaletteColour(u8 attribute)
{
	return kPalette[(attribute & 0x07) | ((attribute & 0x40) == 0 ? 0 : 0x08)];
}

u32 PaperPaletteColour(u8 attribute)
{
	return kPalette[((attribute >> 3) & 0x07) | ((attribute & 0x40) == 0 ? 0 : 0x08)];
}

// One ZX pixel as the reference's LineRenderMode.ALL draws it: a 2x2 block.
void PutPixel(u32* buffer, int offset, u32 colour)
{
	buffer[offset] = colour;
	buffer[offset + 1] = colour;
	buffer[offset + Video::kPaperWidth] = colour;
	buffer[offset + Video::kPaperWidth + 1] = colour;
}

// The four modules' top bits as the sixteen-colour index: module 3 is the
// bright bit, module 0 red, module 1 green, module 2 blue.
u32 PolyColour(const u8* values)
{
	const int index = ((values[3] & 0x80) != 0 ? 8 : 0) | ((values[0] & 0x80) != 0 ? 4 : 0)
		| ((values[1] & 0x80) != 0 ? 2 : 0) | ((values[2] & 0x80) != 0 ? 1 : 0);
	return kPalette[index];
}

} // namespace

Video::Video()
{
	Reset();
}

void Video::Reset()
{
	step_start_ = -1;
	border_change_t_ = -1;
	port_fe_ = 0;
	mode_ = kVideoZx48Cpu0;
	pre_border_rgb_ = BorderRgb();
	io_border_rgb_ = pre_border_rgb_;
	// Opaque black: the engine's picture has an alpha byte, and nothing has
	// painted these pixels yet.
	for(int i = 0; i < kPaperWidth * kPaperHeight; ++i) paper_[i] = 0xFF000000;
	for(int i = 0; i < kRasterTacts * kRasterLines; ++i) border_[i] = 0xFF000000;
}

u32 Video::BorderRgb() const
{
	return kPalette[port_fe_ & 7];
}

void Video::BeginStep(int frame_counter, bool signal_reset)
{
	// ZxPolyModule.preStep -> VideoController.preStep: the step's start and the
	// colour the beam has until a port write changes it. A reset silences the
	// latch, so the first painted span is black.
	step_start_ = frame_counter < kFrameTStates ? frame_counter : -1;
	border_change_t_ = -1;
	if(signal_reset) port_fe_ = 0;
	pre_border_rgb_ = BorderRgb();
}

void Video::EndStep(int spent)
{
	// VideoController.postStep -> paintBorderTstates: the whole span of the
	// master's T-states belongs to this iteration, split at the port write.
	if(step_start_ < 0 || spent <= 0) return;
	const int end = step_start_ + spent < kFrameTStates ? step_start_ + spent : kFrameTStates;
	for(int t = step_start_; t < end; ++t)
	{
		border_[t] = border_change_t_ >= 0 && t >= border_change_t_ ? io_border_rgb_ : pre_border_rgb_;
	}
}

void Video::LatchBorder(u8 value, int tact)
{
	// VideoController.latchBorderIo: the colour takes effect from the T-state of
	// the write's strobe. The vendored core adds the I/O cycle's four T-states
	// before it reports the write, and the strobe is inside that cycle.
	port_fe_ = value;
	const int offset = tact > 4 ? tact - 4 : 0;
	border_change_t_ = step_start_ >= 0 ? step_start_ + offset : -1;
	io_border_rgb_ = BorderRgb();
}

void Video::RenderPaper(const u8* ram, const int* vram_offset, bool flash)
{
	// ZxPolyModule.readVideo reads the module's screen page directly from the
	// 512K, not through its address mapping or the register window.
	auto read = [&](int module, int offset) -> u8 {
		return ram[(vram_offset[module] + offset) & (kRamSize - 1)];
	};

	if(mode_ >= kVideoZx48Cpu0 && mode_ <= 3)
	{
		// VideoController.fillDataBufferForZxPolyVideoMode, cases 0-3: one
		// module's ordinary ULA screen, with its own attributes.
		const int module = mode_ & 3;
		for(int yy = 0; yy < 192; ++yy)
		{
			u16 address = ScreenRowOffset(yy);
			int offset = 0;
			int attribute_offset = 0;
			for(int n = 0; n < 32; ++n, ++address)
			{
				if((address & 0x1F) == 0)
				{
					offset = ExtractYFromAddress(address) << 10;
					attribute_offset = CalcAttributeAddress(address);
				}
				u8 attribute = read(module, attribute_offset++);
				if(flash && (attribute & 0x80) != 0)
				{
					attribute = static_cast<u8>((attribute & 0x40) | ((attribute >> 3) & 7)
						| ((attribute & 7) << 3));
				}
				const u32 ink = InkPaletteColour(attribute);
				const u32 paper = PaperPaletteColour(attribute);
				u8 pixels = read(module, address);
				for(int bit = 0; bit < 8; ++bit)
				{
					PutPixel(paper_, offset, (pixels & 0x80) != 0 ? ink : paper);
					pixels = static_cast<u8>(pixels << 1);
					offset += 2;
				}
			}
		}
		return;
	}

	// The composite modes, cases 4-7. A pixel's colour is built from the four
	// modules' memory at the same screen offset.
	u8 values[kModuleCount];
	for(int yy = 0; yy < 192; ++yy)
	{
		u16 address = ScreenRowOffset(yy);
		int offset = 0;
		int attribute_offset = 0;
		for(int n = 0; n < 32; ++n, ++address)
		{
			if((address & 0x1F) == 0)
			{
				offset = ExtractYFromAddress(address) << 10;
				attribute_offset = CalcAttributeAddress(address);
			}
			for(int m = 0; m < kModuleCount; ++m) values[m] = read(m, address);

			if(mode_ == kVideoZxPolyInkPaperMask)
			{
				// VideoController.VIDEOMODE_ZXPOLY_256x192_INKPAPER_MASK:
				// module 0's attribute decides ink and paper; a cell whose ink
				// and paper are the same colour is flat, the rest combine.
				const u8 attribute = read(0, attribute_offset);
				const u32 ink = InkColour(attribute, flash);
				const u32 paper = PaperColour(attribute, flash);
				for(int bit = 0; bit < 8; ++bit)
				{
					PutPixel(paper_, offset, ink == paper ? ink : PolyColour(values));
					for(int m = 0; m < kModuleCount; ++m)
						values[m] = static_cast<u8>(values[m] << 1);
					offset += 2;
				}
			}
			else if(mode_ == kVideoZxPolyFlashMask)
			{
				// VideoController.VIDEOMODE_ZXPOLY_256x192_FLASH_MASK: with the
				// flash bit clear the four modules go in the four quadrants of
				// every doubled pixel; with it set the cell combines like the
				// plain mode, or is flat when ink and paper are the same.
				const u8 attribute = read(0, attribute_offset);
				const u32 ink = InkColour(attribute, false);
				const u32 paper = PaperColour(attribute, false);
				for(int bit = 0; bit < 8; ++bit)
				{
					if((attribute & 0x80) == 0)
					{
						paper_[offset] = (values[0] & 0x80) != 0 ? ink : paper;
						paper_[offset + 1] = (values[1] & 0x80) != 0 ? ink : paper;
						paper_[offset + kPaperWidth] = (values[2] & 0x80) != 0 ? ink : paper;
						paper_[offset + kPaperWidth + 1] = (values[3] & 0x80) != 0 ? ink : paper;
					}
					else
					{
						const u32 colour = ink == paper ? ink : PolyColour(values);
						PutPixel(paper_, offset, colour);
					}
					for(int m = 0; m < kModuleCount; ++m)
						values[m] = static_cast<u8>(values[m] << 1);
					offset += 2;
				}
			}
			else if(mode_ == kVideoZxPoly512)
			{
				// VideoController.VIDEOMODE_ZXPOLY_512x384: the four modules in
				// the four quadrants of every doubled pixel, each with its own
				// attribute (module 0 top left, 1 top right, 2 bottom left,
				// 3 bottom right).
				const u8 attribute0 = read(0, attribute_offset);
				const u8 attribute1 = read(1, attribute_offset);
				const u8 attribute2 = read(2, attribute_offset);
				const u8 attribute3 = read(3, attribute_offset);
				for(int bit = 0; bit < 8; ++bit)
				{
					paper_[offset] = (values[0] & 0x80) != 0
						? InkColour(attribute0, flash) : PaperColour(attribute0, flash);
					paper_[offset + 1] = (values[1] & 0x80) != 0
						? InkColour(attribute1, flash) : PaperColour(attribute1, flash);
					paper_[offset + kPaperWidth] = (values[2] & 0x80) != 0
						? InkColour(attribute2, flash) : PaperColour(attribute2, flash);
					paper_[offset + kPaperWidth + 1] = (values[3] & 0x80) != 0
						? InkColour(attribute3, flash) : PaperColour(attribute3, flash);
					for(int m = 0; m < kModuleCount; ++m)
						values[m] = static_cast<u8>(values[m] << 1);
					offset += 2;
				}
			}
			else
			{
				// The plain ZX-Poly mode (4 and 5), and anything else: the four
				// top bits are the palette index.
				for(int bit = 0; bit < 8; ++bit)
				{
					PutPixel(paper_, offset, PolyColour(values));
					for(int m = 0; m < kModuleCount; ++m)
						values[m] = static_cast<u8>(values[m] << 1);
					offset += 2;
				}
			}
			++attribute_offset;
		}
	}
}

Video::Crop Video::CropOf(BorderWidth width)
{
	// The raster is 4 picture pixels per T-state across and 2 rows per line.
	// full: 16 T-states and 32 lines of border on each side (the owner's
	// 640x512); short: 4 T-states and 8 lines (16 pixels, the reference's
	// BORDER_SHORT); none: the paper, 128 x 192 T-states and 192 lines.
	switch(width)
	{
	case BorderWidth::kShort:
		return Crop{544, 416, 16, 16, kPaperFirstTact - 4, kPaperFirstLine - 8};
	case BorderWidth::kNone:
		return Crop{512, 384, 0, 0, kPaperFirstTact, kPaperFirstLine};
	case BorderWidth::kFull:
		break;
	}
	return Crop{640, 512, 64, 64, kPaperFirstTact - 16, kPaperFirstLine - 32};
}

void Video::Compose(u32* out) const
{
	const Crop crop = CropOf(border_width_);
	for(int y = 0; y < crop.height; ++y)
	{
		const int line = crop.first_line + y / 2;
		const u32* border_row = border_ + line * kRasterTacts;
		u32* row = out + y * crop.width;
		if(y >= crop.paper_y && y < crop.paper_y + kPaperHeight)
		{
			const u32* paper_row = paper_ + (y - crop.paper_y) * kPaperWidth;
			for(int x = 0; x < crop.width; ++x)
			{
				row[x] = x >= crop.paper_x && x < crop.paper_x + kPaperWidth
					? paper_row[x - crop.paper_x]
					: border_row[crop.first_tact + x / 4];
			}
		}
		else
		{
			for(int x = 0; x < crop.width; ++x) row[x] = border_row[crop.first_tact + x / 4];
		}
	}
}

} // namespace zxpoly
