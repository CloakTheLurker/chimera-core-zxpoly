/* waterbox/machine.cpp - see machine.h. */

#include "machine.h"

#include <cstring>

#include "../core/rom/zxpolytest_rom.h"

namespace wbxcore
{

Machine::Machine(bool covox, bool turbo_sound, zxpoly::BorderWidth border, zxpoly::BoardMode mode,
	bool trdos_boot)
	: board_(), frames_(0), buttons_(0)
{
	// The project's settings, before the first power-on: the board's mode and
	// fit, and the picture's border are not part of the machine's state.
	board_.SetMode(mode);
	board_.Configure(covox, turbo_sound, border);
	trdos_boot_ = trdos_boot;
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

bool Machine::LoadTrdosRomFile(const char* path)
{
	// The TR-DOS ROM is one 16K page: the page the M1 trap maps in when a
	// program calls the 48K ROM's 0x3D00 hook (see Board::OnM1's trap).
	if(path == nullptr) return false;
	FILE* file = std::fopen(path, "rb");
	if(file == nullptr) return false;
	std::uint8_t rom[0x4000];
	const size_t read = std::fread(rom, 1, sizeof rom, file);
	std::fclose(file);
	if(read != sizeof rom) return false;
	return board_.LoadTrdosRom(rom, static_cast<int>(read));
}

bool Machine::LoadRom128File(const char* path)
{
	// The 128K's editor ROM page (the ZX-128 menu): page 0 of the reference's
	// three-page ROM set, the page 7FFD's bit 4 does not select.
	if(path == nullptr) return false;
	FILE* file = std::fopen(path, "rb");
	if(file == nullptr) return false;
	std::uint8_t rom[0x4000];
	const size_t read = std::fread(rom, 1, sizeof rom, file);
	std::fclose(file);
	if(read != sizeof rom) return false;
	return board_.LoadRom128(rom, static_cast<int>(read));
}

bool Machine::LoadRomSetFile(const char* path)
{
	// The ZX-128's three 16K pages in one 48K file, in the order ZX-Poly's
	// RomData takes them: 128 BASIC, 48 BASIC, TR-DOS. This is the image a disk
	// project supplies - the same file the reference is given as bootstrap.rom.
	if(path == nullptr) return false;
	FILE* file = std::fopen(path, "rb");
	if(file == nullptr) return false;
	std::uint8_t rom[3 * 0x4000];
	const size_t read = std::fread(rom, 1, sizeof rom, file);
	std::fclose(file);
	if(read != sizeof rom) return false;
	return board_.LoadRomSet(rom, static_cast<int>(read));
}

bool Machine::OpenDiskFile(const char* path)
{
	// A TRD: the bytes as the file holds them. The board keeps the image in the
	// machine, so a savestate carries the disk with it.
	if(path == nullptr) return false;
	FILE* file = std::fopen(path, "rb");
	if(file == nullptr) return false;
	static std::uint8_t disk[zxpoly::BetaDisc::kMaxDiskBytes];
	const size_t read = std::fread(disk, 1, sizeof disk, file);
	const bool tooBig = read == sizeof disk && std::fgetc(file) != EOF;
	std::fclose(file);
	if(read == 0 || tooBig) return false;
	return board_.InsertDisk(disk, static_cast<int>(read));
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
	// platform's half-row layout, then the cursor keys). The auto TR-DOS boot
	// adds its own presses on top, so a disk project boots its disk on its own
	// while the person's keys still reach the machine.
	if(trdos_boot_) mask |= AutoTrdosMask(frames_);
	buttons_ = mask;
	board_.SetButtons(mask);
}

std::uint64_t Machine::AutoTrdosMask(std::uint64_t frame)
{
	// Up (Caps Shift + 7) and Enter at the 128 menu, then R and Enter at the
	// TR-DOS prompt: the frames the reference's own notes use, with the keys
	// held a few frames each so the ROM's scan sees them.
	if(frame >= 100 && frame <= 103) return (1ull << 5) | (1ull << 28);
	if(frame >= 115 && frame <= 118) return 1ull << 35;
	if(frame >= 150 && frame <= 153) return 1ull << 18;
	if(frame >= 165 && frame <= 168) return 1ull << 35;
	return 0;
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
