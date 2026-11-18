/* waterbox/machine.cpp - see machine.h. */

#include "machine.h"

#include <cstring>

#include "../core/rom/zxpolytest_rom.h"

namespace wbxcore
{

Machine::Machine(bool covox, bool turbo_sound, zxpoly::BorderWidth border)
	: board_(), frames_(0), buttons_(0)
{
	// The project's settings, before the first power-on: the board's fit and
	// the picture's border are not part of the machine's state.
	board_.Configure(covox, turbo_sound, border);
	std::memset(video_, 0, sizeof video_);  // the border: black
	board_.LoadRom(zxpoly::kZxPolyTestRom, static_cast<int>(zxpoly::kZxPolyTestRomSize));
	board_.PowerOn();
	Paint();
}

void Machine::Reset()
{
	if(snapshot_size_ > 0)
	{
		board_.LoadSnapshot(snapshot_, snapshot_size_);
	}
	else
	{
		board_.PowerOn();
	}
	frames_ = 0;
	buttons_ = 0;
	Paint();
}

bool Machine::LoadRomFile(const char* path)
{
	// The platform's own games were made against a Spectrum ROM: they call its
	// LDIR;RET at 0x33C3 and run its interrupt handler at 0x0038. A project can
	// supply that ROM as firmware; without one the built-in test ROM boots, as
	// it always has. Our board keeps one 16K page in both ROM halves.
	if(path == nullptr) return false;
	FILE* file = std::fopen(path, "rb");
	if(file == nullptr) return false;
	std::uint8_t rom[0x4000];
	const size_t read = std::fread(rom, 1, sizeof rom, file);
	std::fclose(file);
	if(read != sizeof rom) return false;
	board_.LoadRom(rom, static_cast<int>(read));
	return true;
}

bool Machine::OpenGameFile(const char* path)
{
	if(path == nullptr) return false;
	FILE* file = std::fopen(path, "rb");
	if(file == nullptr) return false;
	const size_t read = std::fread(snapshot_, 1, sizeof snapshot_, file);
	// A .zxp is a few pages at most; a file that does not fit is not one.
	const bool tooBig = read == sizeof snapshot_ && std::fgetc(file) != EOF;
	std::fclose(file);
	if(read == 0 || tooBig) return false;
	snapshot_size_ = static_cast<int>(read);

	zxpoly::ZxpSnapshot parsed;
	if(!zxpoly::ParseZxp(snapshot_, snapshot_size_, parsed))
	{
		snapshot_size_ = 0;
		return false;
	}
	Reset();
	return true;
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
	// The board's picture: the paper in the border raster, as the engine's
	// BGRA frame. The border setting decides how much of the border is in it.
	board_.video().Compose(video_);
}

} // namespace wbxcore
