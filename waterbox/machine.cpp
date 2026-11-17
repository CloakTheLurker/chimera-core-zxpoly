/* waterbox/machine.cpp - see machine.h. */

#include "machine.h"

#include <cstring>

#include "../core/rom/zxpolytest_rom.h"

namespace wbxcore
{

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
	// The engine's packed mask: bit i is the i-th declared button, in the
	// package's order (the Kempston joystick's five, then the 40 keys of the
	// platform's half-row layout). The board turns it into the keyboard matrix
	// and the Kempston port.
	buttons_ = mask;
	board_.SetButtons(mask);
}

void Machine::SetButton(int index, bool held)
{
	if(index < 0 || index >= 64) return;
	const std::uint64_t bit = 1ull << index;
	buttons_ = held ? (buttons_ | bit) : (buttons_ & ~bit);
	board_.SetButtons(buttons_);
}

std::uint64_t Machine::TStates() const
{
	return frames_ * static_cast<std::uint64_t>(zxpoly::kFrameTStates)
		+ static_cast<std::uint64_t>(board_.FrameCounter());
}

int Machine::MixAudio(std::int16_t* out, int max_pairs) const
{
	const int pairs = max_pairs < kAudioPairsPerFrame ? max_pairs : kAudioPairsPerFrame;
	if(pairs > 0)
	{
		std::memcpy(out, board_.sound().Samples(),
			static_cast<size_t>(pairs) * 2 * sizeof(std::int16_t));
	}
	return pairs;
}

void Machine::Paint()
{
	// The board's picture: the 512x384 paper centred in the border raster, as
	// the engine's 640x512 BGRA frame.
	board_.video().Compose(video_);
}

} // namespace wbxcore
