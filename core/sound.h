/* core/sound.h - the sound: the beeper, two AY-3-8910s, the mixer and the
 * sample buffer.
 *
 * The structure follows the reference's Beeper, TurboSoundNedoPc, Ay8910Chip,
 * MixerUtils and SndBufferContainer:
 *
 *   - the beeper is one channel whose level comes from the video's port 0xFE
 *     latch, and each AY chip contributes three: chip 0 to AY A/B/C, chip 1 to
 *     TS A/B/C. Every level goes through the volume profile's table before it
 *     is mixed;
 *   - the mixer is the ABC TurboSound one: left = TS A + AY A, right = TS C +
 *     AY C, middle = beeper + AY B + TS B, with the middle at 0.7 of its value
 *     and the whole scaled for five 0..255 channels;
 *   - a frame is 960 stereo pairs (the reference's SAMPLES_PER_INT = 48000/50),
 *     and the sample a level starts at is round(tstates * 960 / 71680), so the
 *     samples are the reference's, not a resampling of them. Over this machine's
 *     71,680-T frame that is 46,875 Hz, which is the rate the package declares;
 *     the reference mixes at 48 kHz for a wall-clock 50 Hz frame, and the engine
 *     resamples the declared rate for playback.
 *
 * The reference seeds the AY counter phase from System.nanoTime() when a chip
 * resets, so its own runs differ from each other; here the counters start at 0,
 * as the RAM fill and 3D00 do, and the boot oracle normalises the reference's
 * counters to the same value.
 */
#pragma once

#include "zxpoly.h"

namespace zxpoly
{

constexpr int kSamplesPerFrame = 960;   // the reference's 48,000 / 50, over 71,680 T
constexpr int kSoundChannels = 8;

// VolumeProfile.EXPONENTIAL: the platform's default profile, which is what the
// reference's Motherboard is given.
extern const u8 kSoundLevels[16];

// Beeper.CHANNEL_*.
enum : int
{
	kChannelBeeper = 0,
	kChannelCovox = 1,   // Covox FB, when the board is fitted with one
	kChannelAyA = 2,
	kChannelAyB = 3,
	kChannelAyC = 4,
	kChannelTsA = 5,
	kChannelTsB = 6,
	kChannelTsC = 7,
};

// Which of the mixer's four shapes the machine is using: the reference builds
// Beeper with covoxPresented/turboSoundPresented and picks the MixerUtilsABC
// function pair from the two flags, which also changes the scaling (three, four,
// five or six 0..255 channels).
enum class Mixer
{
	kBeeperAy,          // scaleLeft3: beeper + one AY
	kBeeperAyCovox,     // scaleLeft4: and the Covox in the middle
	kBeeperAyTurboSound,        // scaleLeft5: and the second AY
	kBeeperAyTurboSoundCovox,   // scaleLeft6: both
};


// One AY-3-8910 (Ay8910Chip): the tone, noise and envelope generators and the
// register file. The outputs are the three channel levels in 0..15, which the
// caller maps through kSoundLevels.
class Ay8910
{
public:
	void Reset();
	void WriteAddress(u8 value) { address_ = value & 0x0F; }
	u8 ReadAddress() const { return address_; }
	void WriteData(u8 value) { WriteData(address_, value); }
	void WriteData(int address, u8 value);
	u8 ReadData() const { return ReadData(address_); }
	u8 ReadData(int address) const;

	/** One scheduler iteration: the master's T-states since the last step. */
	void Step(int machine_cycles);

	int LevelA() const { return level_a_; }
	int LevelB() const { return level_b_; }
	int LevelC() const { return level_c_; }

private:
	static constexpr int kMachineCyclesPerAudioTick = 16;

	void ProcessNoiseGen(int audio_ticks);
	void ProcessPeriods(int audio_ticks);
	void UpdateEnvelopeVolume(int audio_ticks);
	void MixOutputSignals();

	int address_ = 0;
	int tone_a_ = 0;
	int tone_b_ = 0;
	int tone_c_ = 0;
	int amplitude_a_ = 0;
	int amplitude_b_ = 0;
	int amplitude_c_ = 0;
	int noise_period_ = 0;
	int mixer_control_ = 0;
	int envelope_period_ = 0;
	int envelope_mode_ = 0;
	int io_a_ = 0;
	int io_b_ = 0;
	int counter_a_ = 0;
	int counter_b_ = 0;
	int counter_c_ = 0;
	int counter_n_ = 0;
	int signal_ncba_ = 0;
	int machine_cycle_counter_ = 0;
	int counter_e_ = 0;
	int env_index_counter_ = 0;
	int envelope_volume_ = 0;
	int rng_ = 1;
	bool env_attack_ = false;
	bool env_alter_ = false;
	bool env_cont_ = false;
	bool env_hold_ = false;
	int level_a_ = 0;
	int level_b_ = 0;
	int level_c_ = 0;
};

// The AY the machine is fitted with: the TurboSound pair (TurboSoundNedoPc) or
// the single ZX-128 AY (Zx128Ay8910). Both answer the same ports; the pair adds
// chip selection by the value written to an address port (0xFF selects chip 0,
// 0xFE chip 1), while a single AY latches that value as a register number.
class TurboSound
{
public:
	/** Motherboard's useTurboSound: true fits the pair, false the one chip. */
	void Configure(bool turbo_sound) { turbo_sound_ = turbo_sound; }
	bool TurboSoundPresent() const { return turbo_sound_; }

	void Reset();
	int ReadIo(u16 port) const;
	void WriteIo(u16 port, u8 value);

	/** The reference's postStep: both chips advance by the master's T-states,
	 * then their levels go into the beeper's channels through the profile. */
	void PostStep(int spent, u8* channels);

	const Ay8910& Chip0() const { return chip0_; }
	const Ay8910& Chip1() const { return chip1_; }

private:
	Ay8910& Selected() { return turbo_sound_ && selected_ == 1 ? chip1_ : chip0_; }
	const Ay8910& Selected() const { return turbo_sound_ && selected_ == 1 ? chip1_ : chip0_; }

	Ay8910 chip0_;
	Ay8910 chip1_;
	int selected_ = 0;
	bool turbo_sound_ = false;
};

// Beeper: the channel levels, the mixer and the frame's samples.
class Sound
{
public:
	/** Beeper's covoxPresented/turboSoundPresented: which channels exist and
	 * which of MixerUtilsABC's function pairs mixes them. Set once, before
	 * Reset; neither is part of the machine's state. */
	void Configure(bool covox, bool turbo_sound);
	bool CovoxPresent() const { return covox_present_; }
	Mixer MixerVariant() const { return mixer_; }

	void Reset();

	/** Motherboard.step: the beeper's level from the video's port 0xFE latch. */
	void SetBeeperFromPortFe(u8 port_fe);

	/** CovoxFb.writeIo: a value written to port 0xFB when the board is fitted
	 * with one; the channel is the raw 0..255 level, not a profile entry. */
	void WriteCovox(u8 value)
	{
		if(covox_present_) channels_[kChannelCovox] = value;
	}

	/** The reference's postStep: the AY chips step and set their channels. */
	void PostStep(int spent);

	/** The mixer and the sample fill for the span just stepped. */
	void EndStep(int spent);

	/** The end of a frame (the reference's nextBuffer + resetPosition): fill the
	 * rest of the samples with the last level, then start the next frame at
	 * sample 0. */
	void EndFrame();
	const std::int16_t* Samples() const { return samples_; }

	u8 Channel(int index) const { return channels_[index]; }
	TurboSound& turbo_sound() { return turbo_sound_; }
	const TurboSound& turbo_sound() const { return turbo_sound_; }

private:
	void Mix(int& left, int& right) const;

	TurboSound turbo_sound_;
	Mixer mixer_ = Mixer::kBeeperAy;
	bool covox_present_ = false;
	u8 channels_[kSoundChannels] = {};
	std::int16_t samples_[kSamplesPerFrame * 2] = {};
	int frame_tstates_ = 0;   // the audio clock within the frame
	int last_sample_ = 0;     // the next sample the fill starts at
	int last_left_ = 0;       // the last mixed levels, for the frame's tail
	int last_right_ = 0;
};

} // namespace zxpoly
