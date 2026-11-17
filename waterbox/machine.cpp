/* waterbox/machine.cpp - see machine.h. */

#include "machine.h"

#include <cstring>

#include "../core/rom/zxpolytest_rom.h"

namespace wbxcore
{

namespace
{

// The platform's sixteen colours as BGRA words (VideoController.PALETTE_ZXPOLY,
// which is ARGB; on a little-endian machine the word's bytes come out B,G,R,A).
const std::uint32_t kPalette[16] = {
	0xFF000000, 0xFF0000BE, 0xFFBE0000, 0xFFBE00BE,
	0xFF00BE00, 0xFF00BEBE, 0xFFBEBE00, 0xFFBEBEBE,
	0xFF000000, 0xFF0000FF, 0xFFFF0000, 0xFFFF00FF,
	0xFF00FF00, 0xFF00FFFF, 0xFFFFFF00, 0xFFFFFFFF,
};

constexpr int kPaperWidth = 512;
constexpr int kPaperHeight = 384;
constexpr int kPaperX = (640 - kPaperWidth) / 2;
constexpr int kPaperY = (512 - kPaperHeight) / 2;

} // namespace

Machine::Machine() : board_(), frames_(0), buttons_(0)
{
	std::memset(video_, 0, sizeof video_);  // the border: black
	board_.LoadRom(zxpoly::kZxPolyTestRom, static_cast<int>(zxpoly::kZxPolyTestRomSize));
	board_.PowerOn();
	Paint();
}

void Machine::Reset()
{
	board_.PowerOn();
	frames_ = 0;
	buttons_ = 0;
	Paint();
}

void Machine::FrameAdvance()
{
	board_.RunFrame();
	++frames_;
	Paint();
}

void Machine::ApplyMask(std::uint64_t mask)
{
	// The engine's packed mask, whole level every frame. Nothing reads it yet
	// (the keyboard and the Kempston port arrive with the input work), but the
	// level is kept so a savestate carries the last frame's input.
	buttons_ = mask;
}

void Machine::SetButton(int index, bool held)
{
	if(index < 0 || index >= 64) return;
	const std::uint64_t bit = 1ull << index;
	buttons_ = held ? (buttons_ | bit) : (buttons_ & ~bit);
}

std::uint64_t Machine::TStates() const
{
	return frames_ * static_cast<std::uint64_t>(zxpoly::kFrameTStates)
		+ static_cast<std::uint64_t>(board_.FrameCounter());
}

int Machine::MixAudio(std::int16_t* out, int max_pairs) const
{
	const int pairs = max_pairs < kAudioPairsPerFrame ? max_pairs : kAudioPairsPerFrame;
	if(pairs > 0) std::memset(out, 0, static_cast<size_t>(pairs) * 2 * sizeof(std::int16_t));
	return pairs;
}

void Machine::Paint()
{
	// No picture yet: the paper field cycles through the platform's colours so a
	// frame is visibly a frame, and the gate can tell one frame from the next.
	// It is replaced by the machine's own framebuffer in milestone 3.
	const std::uint32_t colour = kPalette[frames_ & 15];
	for(int y = 0; y < kPaperHeight; ++y)
	{
		std::uint32_t* row = video_ + (kPaperY + y) * kVideoWidth + kPaperX;
		for(int x = 0; x < kPaperWidth; ++x) row[x] = colour;
	}
}

} // namespace wbxcore
