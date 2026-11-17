// run-native.cpp - the reference harness: the same machine, no sandbox.
//
// It runs frames, pulls the audio at the end of each frame (pulling is not
// passive: it runs the machine's own mix in both flavors), hashes the picture
// and the sound, and prints one line the gate can parse:
//
//   run-native frames=N tstates=T bhash=H mhash=H state=H
//
// state mixes the two hashes with t-states and the frame count; the gate
// compares it with run-wbx's, and that is the whole parity claim.
//
// --input-mask K --input-from A --input-to B hold a button mask for a window
// of frames, so the input path is exercised in both flavors too.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "machine.h"

namespace
{

std::uint64_t Fnv1a(const void* data, std::size_t len, std::uint64_t h)
{
	const unsigned char* p = static_cast<const unsigned char*>(data);
	while(len--)
	{
		h ^= *p++;
		h *= 1099511628211ull;
	}
	return h;
}

std::uint64_t MixHash(std::uint64_t h, std::uint64_t v)
{
	h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
	return h;
}

} // namespace

int main(int argc, char** argv)
{
	int frames = 300;
	std::uint64_t input_mask = 0;
	int input_from = -1;
	int input_to = -1;
	bool dump_last = false;

	for(int i = 1; i < argc; ++i)
	{
		if(std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) frames = std::atoi(argv[++i]);
		else if(std::strcmp(argv[i], "--input-mask") == 0 && i + 1 < argc)
			input_mask = std::strtoull(argv[++i], nullptr, 0);
		else if(std::strcmp(argv[i], "--input-from") == 0 && i + 1 < argc) input_from = std::atoi(argv[++i]);
		else if(std::strcmp(argv[i], "--input-to") == 0 && i + 1 < argc) input_to = std::atoi(argv[++i]);
		else if(std::strcmp(argv[i], "--dump-last") == 0) dump_last = true;
		else if(std::strcmp(argv[i], "--help") == 0)
		{
			std::puts("usage: run-native [--frames N] [--input-mask K] [--input-from A] [--input-to B] [--dump-last]");
			return 0;
		}
	}

	wbxcore::Machine machine;
	machine.Reset();

	std::int16_t audio[wbxcore::Machine::kAudioPairsPerFrame * 2];
	const std::uint64_t seed = 1469598103934665603ull;
	std::uint64_t bhash = seed;
	std::uint64_t mhash = seed;

	for(int frame = 0; frame < frames; ++frame)
	{
		const bool held = input_from >= 0 && frame >= input_from && (input_to < 0 || frame < input_to);
		machine.ApplyMask(held ? input_mask : 0);
		machine.FrameAdvance();
		const int pairs = machine.MixAudio(audio, wbxcore::Machine::kAudioPairsPerFrame);
		bhash = Fnv1a(machine.Video(), sizeof(std::uint32_t) * wbxcore::Machine::kVideoWidth
			* wbxcore::Machine::kVideoHeight, bhash);
		mhash = Fnv1a(audio, sizeof(std::int16_t) * 2 * static_cast<std::size_t>(pairs), mhash);
	}

	const std::uint64_t tstates = machine.TStates();
	std::uint64_t state = bhash;
	state = MixHash(state, mhash);
	state = MixHash(state, tstates);
	state = MixHash(state, static_cast<std::uint64_t>(frames));

	std::printf("run-native frames=%d tstates=%llu bhash=%016llx mhash=%016llx state=%016llx\n",
		frames, static_cast<unsigned long long>(tstates),
		static_cast<unsigned long long>(bhash), static_cast<unsigned long long>(mhash),
		static_cast<unsigned long long>(state));

	if(dump_last)
	{
		const char* path = "run-native-last.rgba";
		FILE* f = std::fopen(path, "wb");
		if(f)
		{
			std::fwrite(machine.Video(), sizeof(std::uint32_t),
				static_cast<std::size_t>(wbxcore::Machine::kVideoWidth) * wbxcore::Machine::kVideoHeight, f);
			std::fclose(f);
			std::printf("run-native: last frame in %s (%dx%d BGRA)\n", path,
				wbxcore::Machine::kVideoWidth, wbxcore::Machine::kVideoHeight);
		}
	}
	return 0;
}
