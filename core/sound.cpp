/* core/sound.cpp - see sound.h. The AY, the mixer and the sample fill are ports
 * of Ay8910Chip, MixerUtilsABC and SndBufferContainer; the comments name the
 * Java method each block comes from. */

#include "sound.h"

#include <cmath>
#include <cstring>

namespace zxpoly
{

const u8 kSoundLevels[16] = {
	0x00, 0x03, 0x05, 0x07, 0x0A, 0x0F, 0x15, 0x23,
	0x29, 0x41, 0x5B, 0x72, 0x90, 0xB5, 0xD8, 0xFF,
};

namespace
{

constexpr int kToneA = 0;
constexpr int kToneB = 2;
constexpr int kToneC = 4;
constexpr int kNoisePeriod = 6;
constexpr int kMixerControl = 7;
constexpr int kAmplA = 8;
constexpr int kAmplB = 9;
constexpr int kAmplC = 10;
constexpr int kEnvPeriodFine = 11;
constexpr int kEnvPeriodRough = 12;
constexpr int kEnvShape = 13;
constexpr int kIoA = 14;
constexpr int kIoB = 15;

constexpr int kSignalN = 0x8;
constexpr int kSignalC = 0x4;
constexpr int kSignalB = 0x2;
constexpr int kSignalA = 0x1;

constexpr int kEnvMin = 0;
constexpr int kEnvMax = 15;

constexpr u8 kRegDataMask[16] = {
	0xFF, 0x0F, 0xFF, 0x0F, 0xFF, 0x0F, 0x1F, 0xFF,
	0x1F, 0x1F, 0x1F, 0xFF, 0xFF, 0x0F, 0xFF, 0xFF,
};

// MixerUtils's constants and Math.min(Short.MAX_VALUE, Math.round(...)).
constexpr float kMixCoeffMiddle = 0.7f;

// MixerUtils.scaleLeftN: Short.MAX_VALUE / (255 * N), where N is how many
// 0..255 channels the mix carries (3 beeper + one AY, 4 with a Covox, 5 with
// the TurboSound pair, 6 with both).
int ScaleLevel(int source, int middle, int channels)
{
	const float scale = 32767.0f / (255.0f * static_cast<float>(channels));
	const float mixed = static_cast<float>(source) + static_cast<float>(middle) * kMixCoeffMiddle;
	// Math.round(float) is floor(x + 0.5), then the short clamp.
	const int value = static_cast<int>(std::floor(mixed * scale + 0.5f));
	return value > 32767 ? 32767 : value;
}

} // namespace

// ---------------------------------------------------------------------------
// Ay8910
// ---------------------------------------------------------------------------

void Ay8910::Reset()
{
	// Ay8910Chip.reset, except the counter phase: the reference seeds it from
	// System.nanoTime(), so its own runs differ; here it is 0.
	*this = Ay8910();
}

void Ay8910::WriteData(int address, u8 value)
{
	const int v = value & kRegDataMask[address & 0x0F];
	switch(address & 0x0F)
	{
	case kToneA: tone_a_ = (tone_a_ & 0xF00) | v; break;
	case kToneA + 1: tone_a_ = (tone_a_ & 0xFF) | (v << 8); break;
	case kToneB: tone_b_ = (tone_b_ & 0xF00) | v; break;
	case kToneB + 1: tone_b_ = (tone_b_ & 0xFF) | (v << 8); break;
	case kToneC: tone_c_ = (tone_c_ & 0xF00) | v; break;
	case kToneC + 1: tone_c_ = (tone_c_ & 0xFF) | (v << 8); break;
	case kNoisePeriod: noise_period_ = v; break;
	case kMixerControl: mixer_control_ = v; break;
	case kAmplA: amplitude_a_ = v; break;
	case kAmplB: amplitude_b_ = v; break;
	case kAmplC: amplitude_c_ = v; break;
	case kEnvPeriodFine: envelope_period_ = (envelope_period_ & 0xFF00) | v; break;
	case kEnvPeriodRough: envelope_period_ = (envelope_period_ & 0x00FF) | (v << 8); break;
	case kEnvShape:
		envelope_mode_ = v & 0x0F;
		env_alter_ = (v & 0x2) != 0;
		env_attack_ = (v & 0x4) != 0;
		env_hold_ = (v & 0x1) != 0;
		env_cont_ = (v & 0x8) != 0;
		env_index_counter_ = 0;
		envelope_volume_ = env_attack_ ? kEnvMin : kEnvMax;
		break;
	case kIoA: io_a_ = v; break;
	case kIoB: io_b_ = v; break;
	default: break;  // IGNORE
	}
}

u8 Ay8910::ReadData(int address) const
{
	switch(address & 0x0F)
	{
	case kToneA: return static_cast<u8>(tone_a_ & 0xFF);
	case kToneA + 1: return static_cast<u8>((tone_a_ >> 8) & 0xF);
	case kToneB: return static_cast<u8>(tone_b_ & 0xFF);
	case kToneB + 1: return static_cast<u8>((tone_b_ >> 8) & 0xF);
	case kToneC: return static_cast<u8>(tone_c_ & 0xFF);
	case kToneC + 1: return static_cast<u8>((tone_c_ >> 8) & 0xF);
	case kNoisePeriod: return static_cast<u8>(noise_period_);
	case kMixerControl: return static_cast<u8>(mixer_control_);
	case kAmplA: return static_cast<u8>(amplitude_a_);
	case kAmplB: return static_cast<u8>(amplitude_b_);
	case kAmplC: return static_cast<u8>(amplitude_c_);
	case kEnvPeriodFine: return static_cast<u8>(envelope_period_ & 0xFF);
	case kEnvPeriodRough: return static_cast<u8>((envelope_period_ >> 8) & 0xFF);
	case kEnvShape:
		return static_cast<u8>((envelope_mode_ & 0xF) | (env_alter_ ? 0x2 : 0)
			| (env_attack_ ? 0x4 : 0) | (env_hold_ ? 0x1 : 0) | (env_cont_ ? 0x8 : 0));
	case kIoA: return static_cast<u8>(io_a_);
	case kIoB: return static_cast<u8>(io_b_);
	default: return 0xFF;
	}
}

void Ay8910::ProcessNoiseGen(int audio_ticks)
{
	counter_n_ += audio_ticks;
	if(counter_n_ >= (noise_period_ == 0 ? 1 : noise_period_))
	{
		counter_n_ = 0;
		// Ay8910Chip.doRndNoise: a 17-bit LFSR.
		rng_ ^= ((rng_ & 1) ^ ((rng_ >> 3) & 1)) << 17;
		rng_ >>= 1;
		signal_ncba_ = (rng_ & 1) == 0 ? signal_ncba_ & ~kSignalN : signal_ncba_ | kSignalN;
	}
}

void Ay8910::ProcessPeriods(int audio_ticks)
{
	ProcessNoiseGen(audio_ticks);

	counter_a_ += audio_ticks;
	if(counter_a_ >= (tone_a_ == 0 ? 1 : tone_a_))
	{
		counter_a_ = 0;
		signal_ncba_ ^= kSignalA;
	}
	counter_b_ += audio_ticks;
	if(counter_b_ >= (tone_b_ == 0 ? 1 : tone_b_))
	{
		counter_b_ = 0;
		signal_ncba_ ^= kSignalB;
	}
	counter_c_ += audio_ticks;
	if(counter_c_ >= (tone_c_ == 0 ? 1 : tone_c_))
	{
		counter_c_ = 0;
		signal_ncba_ ^= kSignalC;
	}
}

void Ay8910::UpdateEnvelopeVolume(int audio_ticks)
{
	counter_e_ += audio_ticks;
	if(counter_e_ >= (envelope_period_ == 0 ? 2 : envelope_period_ << 1))
	{
		counter_e_ = 0;
		if(env_index_counter_ >= 0)
		{
			int count = env_index_counter_;
			count = (count + 1) & 31;
			int env_index;
			if(count < 16)
			{
				env_index = env_attack_ ? count : (kEnvMax - count);
			}
			else if(count == 16 && (!env_cont_ || env_hold_))
			{
				env_index = env_cont_ && (env_attack_ ^ env_alter_) ? kEnvMax : kEnvMin;
				count = -1;
			}
			else if(count == 16 && !env_alter_)
			{
				count = 0;
				env_index = env_attack_ ? kEnvMin : kEnvMax;
			}
			else
			{
				env_index = env_attack_ ? kEnvMax - count : count;
			}
			env_index_counter_ = count;
			envelope_volume_ = env_index & 15;
		}
	}
}

void Ay8910::MixOutputSignals()
{
	const int mixer = mixer_control_;
	const int ncba = signal_ncba_;
	const int n = ncba >> 3;
	const int nmask = mixer >> 3;
	const int mixed = ncba | mixer;

	const int a = mixed & (n | nmask) & 1;
	const int b = (mixed >> 1) & (n | (nmask >> 1)) & 1;
	const int c = (mixed >> 2) & (n | (nmask >> 2)) & 1;

	level_a_ = a == 0 ? 0 : ((amplitude_a_ & 0x10) == 0 ? amplitude_a_ : envelope_volume_);
	level_b_ = b == 0 ? 0 : ((amplitude_b_ & 0x10) == 0 ? amplitude_b_ : envelope_volume_);
	level_c_ = c == 0 ? 0 : ((amplitude_c_ & 0x10) == 0 ? amplitude_c_ : envelope_volume_);
}

void Ay8910::Step(int machine_cycles)
{
	machine_cycle_counter_ += machine_cycles;
	if(machine_cycle_counter_ >= kMachineCyclesPerAudioTick)
	{
		const int audio_ticks = machine_cycle_counter_ / kMachineCyclesPerAudioTick;
		machine_cycle_counter_ %= kMachineCyclesPerAudioTick;
		ProcessPeriods(audio_ticks);
		UpdateEnvelopeVolume(audio_ticks);
	}
	MixOutputSignals();
}

// ---------------------------------------------------------------------------
// TurboSound
// ---------------------------------------------------------------------------

void TurboSound::Reset()
{
	chip0_.Reset();
	chip1_.Reset();
	selected_ = 0;
}

int TurboSound::ReadIo(u16 port) const
{
	// TurboSoundNedoPc.readIo / Zx128Ay8910.readIo: an even port with bit 15
	// set reads the selected chip's register.
	if((port & 2) == 0 && (port & 0x8000) == 0x8000)
	{
		return Selected().ReadData();
	}
	return -1;
}

void TurboSound::WriteIo(u16 port, u8 value)
{
	// TurboSoundNedoPc.writeIo: 0xC000-range even ports select the chip (0xFF
	// chip 0, 0xFE chip 1) and latch the register address; 0x8000-range even
	// ports write the selected chip's data register. Without the pair there is
	// one AY (Zx128Ay8910): the same ports, and the value is just the register
	// number, so a program that writes 0xFF latches register 15.
	if((port & 2) != 0) return;
	if((port & 0xC000) == 0xC000)
	{
		if(turbo_sound_)
		{
			if(value == 0xFF) selected_ = 0;
			else if(value == 0xFE) selected_ = 1;
		}
		Selected().WriteAddress(value);
	}
	else if((port & 0xC000) == 0x8000)
	{
		Selected().WriteData(value);
	}
}

void TurboSound::PostStep(int spent, u8* channels)
{
	chip0_.Step(spent);
	channels[kChannelAyA] = kSoundLevels[chip0_.LevelA()];
	channels[kChannelAyB] = kSoundLevels[chip0_.LevelB()];
	channels[kChannelAyC] = kSoundLevels[chip0_.LevelC()];
	if(!turbo_sound_) return;

	chip1_.Step(spent);
	channels[kChannelTsA] = kSoundLevels[chip1_.LevelA()];
	channels[kChannelTsB] = kSoundLevels[chip1_.LevelB()];
	channels[kChannelTsC] = kSoundLevels[chip1_.LevelC()];
}

// ---------------------------------------------------------------------------
// Sound
// ---------------------------------------------------------------------------

void Sound::Configure(bool covox, bool turbo_sound)
{
	// Beeper's constructor: the two presence flags pick the mixer pair, and
	// the pair of AY chips (or the single AY) is fitted accordingly.
	covox_present_ = covox;
	turbo_sound_.Configure(turbo_sound);
	mixer_ = covox ? (turbo_sound ? Mixer::kBeeperAyTurboSoundCovox : Mixer::kBeeperAyCovox)
		: (turbo_sound ? Mixer::kBeeperAyTurboSound : Mixer::kBeeperAy);
}

void Sound::Reset()
{
	turbo_sound_.Reset();
	std::memset(channels_, 0, sizeof channels_);
	std::memset(samples_, 0, sizeof samples_);
	frame_tstates_ = 0;
	last_sample_ = 0;
	last_left_ = 0;
	last_right_ = 0;
}

void Sound::SetBeeperFromPortFe(u8 port_fe)
{
	// Motherboard.step: tape out (bit 3) is level 14, the speaker (bit 4) level
	// 15, the tape input level 6 - and there is no tape, so 0. The sum is
	// capped at the loudest level.
	const int tape_out = kSoundLevels[((port_fe >> 3) & 1) == 0 ? 0 : 14];
	const int speaker = kSoundLevels[((port_fe >> 4) & 1) == 0 ? 0 : 15];
	const int mixed = speaker + tape_out;
	channels_[kChannelBeeper] = static_cast<u8>(mixed < kSoundLevels[15] ? mixed : kSoundLevels[15]);
}

void Sound::PostStep(int spent)
{
	turbo_sound_.PostStep(spent, channels_);
}

void Sound::Mix(int& left, int& right) const
{
	// MixerUtilsABC: four function pairs, one per combination of the Covox and
	// the TurboSound pair. The Covox joins the middle; the pair adds one chip
	// to each side; the divisor is the number of 0..255 channels in the mix.
	switch(mixer_)
	{
	case Mixer::kBeeperAy:
	{
		// mixLeft/mixRight (scaleLeft3): beeper + one AY.
		const int middle = channels_[kChannelBeeper] + channels_[kChannelAyB];
		left = ScaleLevel(channels_[kChannelAyA], middle, 3);
		right = ScaleLevel(channels_[kChannelAyC], middle, 3);
		break;
	}
	case Mixer::kBeeperAyCovox:
	{
		// mixLeft_CVX (scaleLeft4).
		const int middle = channels_[kChannelCovox] + channels_[kChannelBeeper]
			+ channels_[kChannelAyB];
		left = ScaleLevel(channels_[kChannelAyA], middle, 4);
		right = ScaleLevel(channels_[kChannelAyC], middle, 4);
		break;
	}
	case Mixer::kBeeperAyTurboSound:
	{
		// mixLeft_TS (scaleLeft5): one AY chip (AY) and the pair's second (TS).
		const int middle =
			channels_[kChannelBeeper] + channels_[kChannelAyB] + channels_[kChannelTsB];
		left = ScaleLevel(channels_[kChannelTsA] + channels_[kChannelAyA], middle, 5);
		right = ScaleLevel(channels_[kChannelAyC] + channels_[kChannelTsC], middle, 5);
		break;
	}
	case Mixer::kBeeperAyTurboSoundCovox:
	{
		// mixLeft_TS_CVX (scaleLeft6).
		const int middle = channels_[kChannelCovox] + channels_[kChannelBeeper]
			+ channels_[kChannelAyB] + channels_[kChannelTsB];
		left = ScaleLevel(channels_[kChannelTsA] + channels_[kChannelAyA], middle, 6);
		right = ScaleLevel(channels_[kChannelAyC] + channels_[kChannelTsC], middle, 6);
		break;
	}
	}
}

void Sound::EndStep(int spent)
{
	// SndBufferContainer.setValue: the level holds from the sample the last
	// step reached to the one this step reaches.
	if(spent <= 0) return;
	Mix(last_left_, last_right_);

	frame_tstates_ += spent;
	const int index = (frame_tstates_ * kSamplesPerFrame + kFrameTStates / 2) / kFrameTStates;
	if(index < 0 || index > kSamplesPerFrame) return;

	for(int i = last_sample_; i < index; ++i)
	{
		samples_[i * 2] = static_cast<std::int16_t>(last_left_);
		samples_[i * 2 + 1] = static_cast<std::int16_t>(last_right_);
	}
	if(index > last_sample_) last_sample_ = index;
}

void Sound::EndFrame()
{
	// SndBufferContainer.nextBuffer + resetPosition: whatever is left of the
	// frame is the last level, then the samples start again.
	for(int i = last_sample_; i < kSamplesPerFrame; ++i)
	{
		samples_[i * 2] = static_cast<std::int16_t>(last_left_);
		samples_[i * 2 + 1] = static_cast<std::int16_t>(last_right_);
	}
	frame_tstates_ = 0;
	last_sample_ = 0;
}

} // namespace zxpoly
