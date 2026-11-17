/* waterbox/machine.h - the machine both the guest ABI and the native harness drive.
 *
 * Milestone 0: the board and the CPU are real, the picture is a placeholder and
 * the sound is silence. What the adapter promises is the shape of the machine
 * (one frame per call, a fixed 640x512 picture, 903 stereo pairs per frame, the
 * 512K as memory), so the package, the declarations and the guest ABI can be
 * built and checked before the video and the sound exist.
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
	// border; a frame is 71,680 T-states at 3.5 MHz, and 44,100 * 71,680 /
	// 3,500,000 = 903.168 stereo pairs, rounded to 903.
	static constexpr int kVideoWidth = 640;
	static constexpr int kVideoHeight = 512;
	static constexpr int kAudioPairsPerFrame = 903;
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

	// Fills up to max_pairs stereo pairs, and returns how many. Silence until
	// the beeper and the AY are ported (milestone 4).
	int MixAudio(std::int16_t* out, int max_pairs) const;

private:
	void Paint();

	zxpoly::Board board_;
	std::uint32_t video_[kVideoWidth * kVideoHeight];  // BGRA, the engine's format
	std::uint64_t frames_;
	std::uint64_t buttons_;
};

} // namespace wbxcore
