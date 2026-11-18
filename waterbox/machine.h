/* waterbox/machine.h - the machine both the guest ABI and the native harness drive.
 *
 * Milestone 6: the board, the CPU, the picture, the sound, the input and the
 * `.zxp` snapshots are real. What the adapter promises is the shape of the
 * machine (one frame per call, a picture of up to 640x512 whose size the border
 * setting chooses, 960 stereo pairs per frame at 46,875 Hz, the 512K as memory)
 * and that a loaded snapshot runs.
 */
#pragma once

#include <cstdint>

#include "../core/board.h"

namespace wbxcore
{

class Machine
{
public:
	// The largest picture: the paper (512x384) with the full border, 64 pixels
	// on each side. The declared size is the room the engine and the window
	// keep; GetVideoWidth/GetVideoHeight answer the picture the border setting
	// asks for (640x512 full, 544x416 short, 512x384 none). A frame is 71,680
	// T-states at 3.5 MHz, 20.48 ms. The sound is 960 stereo pairs over that
	// frame, so the rate the pairs are sampled at is 46,875 Hz - see
	// kAudioRate; the engine resamples that for playback.
	static constexpr int kMaxVideoWidth = 640;
	static constexpr int kMaxVideoHeight = 512;
	static constexpr int kAudioPairsPerFrame = zxpoly::kSamplesPerFrame;
	/** The rate the pairs are sampled at: 960 pairs over a frame of 71,680
	 * T-states at 3.5 MHz is 46,875 Hz exactly. Declaring 48,000 made the
	 * engine resample as if a frame were 20 ms while the machine's frame is
	 * 20.48 ms, so the frontend's queue starved by 2.3% a second and repeated
	 * buffers (a pitch that wobbles). The reference mixes at 48,000 for a
	 * wall-clock 50 Hz frame; this machine's frame is the Pentagon one. */
	static constexpr int kAudioRate = 46875;
	static constexpr int kRamBytes = zxpoly::kRamSize;
	static constexpr int kVsyncNumerator = 3125;  // 3,500,000 / 71,680, reduced
	static constexpr int kVsyncDenominator = 64;

	// A .zxp is at most 4 x 8 x (1 + 16K) + 146 bytes; the buffer is kept whole
	// so a frontend reset can load the game again without touching the file.
	static constexpr int kMaxSnapshotBytes = 640 * 1024;

	Machine(bool covox = false, bool turbo_sound = false,
		zxpoly::BorderWidth border = zxpoly::BorderWidth::kFull,
		zxpoly::BoardMode mode = zxpoly::BoardMode::kZxPoly,
		bool trdos_boot = false);

	void Reset();
	void FrameAdvance();
	void ApplyMask(std::uint64_t mask);
	void SetButton(int index, bool held);

	/** The picture the border setting asks for, which the engine's
	 * GetVideoWidth/GetVideoHeight exports report. */
	int VideoWidth() const { return board_.video().PictureWidth(); }
	int VideoHeight() const { return board_.video().PictureHeight(); }
	bool CovoxPresent() const { return board_.sound().CovoxPresent(); }
	bool TurboSoundPresent() const { return board_.sound().turbo_sound().TurboSoundPresent(); }

	/** Loads a game file: a .zxp snapshot. Returns false when the file cannot
	 * be read or is not one, in which case the machine keeps running. A loaded
	 * snapshot is applied by Reset, so a frontend reset starts the game again. */
	bool OpenGameFile(const char* path);

	/** Loads a 16K Spectrum ROM image over the built-in test ROM: the platform's
	 * games call the ROM's own routines, and a project supplies it as firmware.
	 * Returns false when the file is not there or not 16K, leaving the ROM. */
	bool LoadRomFile(const char* path);

	/** The TR-DOS ROM page (16K) and the disk in drive A. A machine given both
	 * powers on into TR-DOS (Board::PowerOn). Each returns false when the file
	 * is not there or is not the size a TRD/ROM has. */
	bool LoadTrdosRomFile(const char* path);
	bool LoadRom128File(const char* path);
	/** The whole three-page set in one file (48K: 128 BASIC, 48 BASIC, TR-DOS),
	 * the way ZX-Poly loads its ROM (MainForm.loadRom's predefined image). */
	bool LoadRomSetFile(const char* path);
	bool OpenDiskFile(const char* path);
	bool DiskPresent() const { return board_.disk().DiskPresent(); }
	bool TrdosRomLoaded() const { return board_.TrdosRomLoaded(); }
	zxpoly::BoardMode Mode() const { return board_.Mode(); }

	std::uint64_t TStates() const;
	/** Whether the frame that just ran polled the player (see Board::InputRead).
	 * The engine asks this after a frame and marks the frame a lag frame when
	 * the answer is 0, so a game that never looks at its keys shows them. */
	bool InputWasRead() const { return board_.InputRead(); }
	std::uint8_t* Ram() { return board_.Ram(); }
	std::uint32_t* Video() { return video_; }
	zxpoly::Board& Board() { return board_; }

	// Fills up to max_pairs stereo pairs, and returns how many. The board's
	// sound (the beeper and two AY chips) generates 960 pairs per frame.
	int MixAudio(std::int16_t* out, int max_pairs) const;

private:
	void Paint();

	/** The auto TR-DOS boot, as input: the keys a person presses at the 128 menu
	 * (Up, Enter) and at the TR-DOS prompt (R, Enter), at the frames the menu
	 * and the prompt are up. The bits are the package's button order: Caps
	 * Shift 5, "7" 28, Enter 35, "R" 18. */
	static std::uint64_t AutoTrdosMask(std::uint64_t frame);

	zxpoly::Board board_;
	std::uint32_t video_[kMaxVideoWidth * kMaxVideoHeight];  // BGRA, the engine's format
	std::uint8_t snapshot_[kMaxSnapshotBytes];         // the loaded .zxp, if any
	int snapshot_size_ = 0;
	bool trdos_boot_ = false;
	std::uint64_t frames_;
	std::uint64_t buttons_;
};

} // namespace wbxcore
