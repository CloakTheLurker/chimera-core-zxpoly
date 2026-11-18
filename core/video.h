/* core/video.h - the picture: the paper and the border raster.
 *
 * The structure follows the reference's VideoController and TimingProfile
 * (Pentagon 128 profile):
 *
 *   - the paper is a 512x384 image: the ZX screen's 256x192 pixels, each drawn
 *     as a 2x2 block. In ZX-Poly modes 4-7 one pixel's colour is built from the
 *     four modules' pixels (module 3 is bit 3, module 0 bit 2, module 1 bit 1,
 *     module 2 bit 0 of the sixteen-colour palette); modes 0-3 show one
 *     module's ordinary ULA screen;
 *   - the border is a raster of one pixel per T-state: 224 T-states per line,
 *     320 lines per frame (71,680 pixels). It is painted as the frame runs, so
 *     a border written at a given T-state shows at that position. The Pentagon
 *     profile has no ULA phase and no border raster shift, so the raster index
 *     is the frame counter itself;
 *   - the picture the core reports is 640x512: the paper centred in a 64-pixel
 *     border. That window is 16 T-states of border on each side (4 picture
 *     pixels per T-state) and 32 raster lines above and below (2 picture rows
 *     per line) - the owner's fixed picture size, a crop of the reference's
 *     full border.
 *
 * The colour words are ARGB as in the reference (PALETTE_ZXPOLY); written into
 * a little-endian u32 buffer their bytes come out B,G,R,A, which is what the
 * engine's picture wants.
 */
#pragma once

#include "zxpoly.h"

namespace zxpoly
{

// The reference's BorderWidth (VideoController's display setting): FULL shows
// the border, SHORT 16 pixels of it on each side, NONE the paper alone. The full
// picture here is the owner's 640x512 window - 64 pixels of border each side, a
// crop of the reference's own 768x608 - which is what this core has always
// reported; short (544x416) and none (512x384) are the reference's sizes.
enum class BorderWidth
{
	kFull,
	kShort,
	kNone,
};

class Video
{
public:
	static constexpr int kPaperWidth = 512;    // 256 ZX pixels, doubled
	static constexpr int kPaperHeight = 384;   // 192 ZX lines, doubled

	// The largest picture (full) is the size of the buffer the machine keeps;
	// short and none compose a smaller picture into its start.
	static constexpr int kMaxPictureWidth = 640;
	static constexpr int kMaxPictureHeight = 512;

	static constexpr int kRasterTacts = 224;   // T-states per raster line
	static constexpr int kRasterLines = 320;   // raster lines per frame
	// The paper starts at T-state 68 of a line and raster line 80 (the Pentagon
	// profile's 16 hblank + 16 hsync + 36 left border, and 16 vsync + 64 top).
	static constexpr int kPaperFirstTact = 68;
	static constexpr int kPaperFirstLine = 80;

	Video();

	/** The window the picture is composed through: a display setting, not part
	 * of the machine's state (the raster and the paper are always whole). */
	void SetBorderWidth(BorderWidth width) { border_width_ = width; }
	BorderWidth GetBorderWidth() const { return border_width_; }

	int PictureWidth() const { return CropOf(border_width_).width; }
	int PictureHeight() const { return CropOf(border_width_).height; }

	/** Power on / reset: black border, no latch, mode 0. */
	void Reset();

	int Mode() const { return mode_; }
	void SetMode(int mode) { mode_ = mode; }

	// ---- the beam, once per scheduler iteration. The reference's preStep
	// takes the colour and the step start; its postStep paints the span of the
	// master's T-states, with a port 0xFE write taking effect from the T-state
	// the strobe happened at.
	void BeginStep(int frame_counter, bool signal_reset);
	void EndStep(int spent);

	/** A write to port 0xFE (any module, when it reaches the devices). tact is
	 * the CPU's T-state count at the I/O cycle, which the vendored core reports
	 * after the cycle's four T-states; the strobe is in the cycle. */
	void LatchBorder(u8 value, int tact);

	/** The border's colour latch, set without a beam change: the reference's
	 * VideoController.setBorderColor, which a snapshot load uses. Both fills
	 * take the new colour, so the frame that follows is drawn in it. */
	void SetBorderColour(u8 colour)
	{
		port_fe_ = static_cast<u8>((port_fe_ & 0xF8) | (colour & 0x07));
		pre_border_rgb_ = BorderRgb();
		io_border_rgb_ = pre_border_rgb_;
	}

	/** The paper, from the modules' screen pages. vram_offset[m] is the flat
	 * RAM offset of module m's current screen page (heap + 0x14000 or 0x1C000,
	 * ZxPolyModule.readVideo). */
	void RenderPaper(const u8* ram, const int* vram_offset, bool flash);

	/** The 640x512 picture, as the palette's ARGB words written little-endian
	 * (the bytes come out B,G,R,A, which is what the engine wants). Composes
	 * the current BorderWidth's window into the start of the buffer. */
	void Compose(u32* out) const;

	const u32* Paper() const { return paper_; }
	const u32* Border() const { return border_; }
	u8 PortFe() const { return port_fe_; }

private:
	// A window into the raster: the picture's size, where the paper's top-left
	// corner lands in it, and the raster tact/line of the window's top-left.
	struct Crop
	{
		int width;
		int height;
		int paper_x;
		int paper_y;
		int first_tact;
		int first_line;
	};

	static Crop CropOf(BorderWidth width);

	u32 BorderRgb() const;

	int step_start_ = -1;        // the frame counter at preStep
	int border_change_t_ = -1;   // the T-state the port 0xFE write strobed at
	u32 pre_border_rgb_ = 0;     // the colour before the write
	u32 io_border_rgb_ = 0;      // the colour the write latched
	u8 port_fe_ = 0;
	int mode_ = kVideoZx48Cpu0;
	BorderWidth border_width_ = BorderWidth::kFull;

	u32 paper_[kPaperWidth * kPaperHeight] = {};
	u32 border_[kRasterTacts * kRasterLines] = {};
};

} // namespace zxpoly
