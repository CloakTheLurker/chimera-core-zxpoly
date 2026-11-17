/* waterbox/machine.h - the machine both the guest ABI and the native harness drive.
 *
 * Milestone 4: the board, the CPU, the picture and the sound are real. What the
 * adapter promises is the shape of the machine (one frame per call, a fixed
 * 640x512 picture, 960 stereo pairs per frame at 48 kHz, the 512K as memory).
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
	// border; a frame is 71,680 T-states at 3.5 MHz. The sound is 960 stereo
	// pairs at a nominal 48 kHz, which is the reference's model
	// (SndBufferContainer's 48000/50 samples per frame); the engine resamples
	// the 48 kHz for playback.
	static constexpr int kVideoWidth = 640;
	static constexpr int kVideoHeight = 512;
	static constexpr int kAudioPairsPerFrame = zxpoly::kSamplesPerFrame;
	static constexpr int kAudioRate = 48000;
	static constexpr int kRamBytes = zxpoly::kRamSize;
	static constexpr int kVsyncNumerator = 3125;  // 3,500,000 / 71,680, reduced
	static constexpr int kVsyncDenominator = 64;

	Machine();

	void Reset();
	void FrameAdvance();
	void ApplyMask(std::uint64_t mask);
	void SetButton(int index, bool held);

	std::uint64_t TStates() const;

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
	std::uint64_t frames_;
	std::uint64_t buttons_;
};

} // namespace wbxcore
