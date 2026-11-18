/* waterbox/machine.h - the machine both the guest ABI and the native harness drive.
 *
 * Milestone 6: the board, the CPU, the picture, the sound, the input and the
 * `.zxp` snapshots are real. What the adapter promises is the shape of the
 * machine (one frame per call, a fixed 640x512 picture, 960 stereo pairs per
 * frame at 46,875 Hz, the 512K as memory) and that a loaded snapshot runs.
 */
#pragma once

#include <cstdint>

#include "../core/board.h"

namespace wbxcore
{

class Machine
{
public:
	// The package declares these three, and GetVideoWidth/Height and
	// GetAudioSampleCount report them: the paper (512x384) sits in the full
	// border; a frame is 71,680 T-states at 3.5 MHz, 20.48 ms. The sound is 960
	// stereo pairs over that frame, so the rate the pairs are sampled at is
	// 46,875 Hz - see kAudioRate; the engine resamples that for playback.
	static constexpr int kVideoWidth = 640;
	static constexpr int kVideoHeight = 512;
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

	Machine();

	void Reset();
	void FrameAdvance();
	void ApplyMask(std::uint64_t mask);
	void SetButton(int index, bool held);

	/** Loads a game file: a .zxp snapshot. Returns false when the file cannot
	 * be read or is not one, in which case the machine keeps running. A loaded
	 * snapshot is applied by Reset, so a frontend reset starts the game again. */
	bool OpenGameFile(const char* path);

	/** Loads a 16K Spectrum ROM image over the built-in test ROM: the platform's
	 * games call the ROM's own routines, and a project supplies it as firmware.
	 * Returns false when the file is not there or not 16K, leaving the ROM. */
	bool LoadRomFile(const char* path);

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

	zxpoly::Board board_;
	std::uint32_t video_[kVideoWidth * kVideoHeight];  // BGRA, the engine's format
	std::uint8_t snapshot_[kMaxSnapshotBytes];         // the loaded .zxp, if any
	int snapshot_size_ = 0;
	std::uint64_t frames_;
	std::uint64_t buttons_;
};

} // namespace wbxcore
