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
	bool dump_state = false;
	bool port_trace = false;
	int trace_from = -1;

	for(int i = 1; i < argc; ++i)
	{
		if(std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) frames = std::atoi(argv[++i]);
		else if(std::strcmp(argv[i], "--input-mask") == 0 && i + 1 < argc)
			input_mask = std::strtoull(argv[++i], nullptr, 0);
		else if(std::strcmp(argv[i], "--input-from") == 0 && i + 1 < argc) input_from = std::atoi(argv[++i]);
		else if(std::strcmp(argv[i], "--input-to") == 0 && i + 1 < argc) input_to = std::atoi(argv[++i]);
		else if(std::strcmp(argv[i], "--dump-last") == 0) dump_last = true;
		else if(std::strcmp(argv[i], "--dump-state") == 0) dump_state = true;
		else if(std::strcmp(argv[i], "--port-trace") == 0) port_trace = true;
		else if(std::strcmp(argv[i], "--trace-from") == 0 && i + 1 < argc) trace_from = std::atoi(argv[++i]);
		else if(std::strcmp(argv[i], "--help") == 0)
		{
			std::puts("usage: run-native [--frames N] [--input-mask K] [--input-from A] [--input-to B]"
				" [--dump-last] [--dump-state] [--port-trace] [--trace-from F]");
			return 0;
		}
	}

	wbxcore::Machine machine;
	machine.Reset();
	if(port_trace) machine.Board().StartPortTrace();

	std::int16_t audio[wbxcore::Machine::kAudioPairsPerFrame * 2];
	const std::uint64_t seed = 14695981039346656037ull;
	std::uint64_t bhash = seed;
	std::uint64_t mhash = seed;

	for(int frame = 0; frame < frames; ++frame)
	{
		if(frame == trace_from) machine.Board().StartPortTrace(true);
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

	if(dump_state)
	{
		zxpoly::Board& board = machine.Board();
		std::uint64_t ram = 14695981039346656037ull;
		ram = Fnv1a(board.Ram(), static_cast<std::size_t>(zxpoly::kRamSize), ram);
		std::printf("state frames=%d tstates=%llu ram=%016llx frameCounter=%d board3D00=%02X mapped=%d\n", frames,
			static_cast<unsigned long long>(tstates), static_cast<unsigned long long>(ram),
			board.FrameCounter(), board.Port3D00(), board.MappedCpu());
		for(int i = 0; i < zxpoly::kModuleCount; ++i)
		{
			zxpoly::Module& m = board.ModuleAt(i);
			const zxpoly::Cpu& cpu = m.cpu();
			std::printf("cpu%d pc=%04X af=%04X bc=%04X de=%04X hl=%04X ix=%04X iy=%04X sp=%04X"
				" im=%u iff1=%u iff2=%u halted=%u r=%02X\n",
				i, cpu.PC(), cpu.AF(), cpu.BC(), cpu.DE(), cpu.HL(), cpu.IX(), cpu.IY(), cpu.SP(),
				cpu.IM(), cpu.IFF1() ? 1u : 0u, cpu.IFF2() ? 1u : 0u, cpu.Halted() ? 1u : 0u, cpu.R());
			std::printf("module%d p7ffd=%02X regs=%02X,%02X,%02X,%02X heap=%06X\n", i, m.P7ffd(),
				m.Reg(0), m.Reg(1), m.Reg(2), m.Reg(3), static_cast<unsigned>(m.HeapOffset()));
		}
	}

	if(port_trace)
	{
		const zxpoly::Board::PortRecord* log = machine.Board().PortTrace();
		const int length = machine.Board().PortTraceLength();
		std::printf("ports count=%d dropped=%d\n", length, machine.Board().PortTraceDropped());
		for(int i = 0; i < length; ++i)
		{
			std::printf("port %d %c %04X %02X\n", log[i].module, log[i].write ? 'w' : 'r', log[i].port,
				log[i].value);
		}
	}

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
