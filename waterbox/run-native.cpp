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
#include <vector>

#include "machine.h"
#include "../core/debug.h"

namespace
{

struct NativeWatchHit
{
	int kind = 0;
	int scope = 0;
	std::uint64_t address = 0;
	std::uint64_t value = 0;
	int size = 0;
	std::uint64_t pc = 0;
};

struct NativeWatchSpec
{
	int kind = 0;
	int scope = 0;
	std::uint64_t address = 0;
};

std::vector<NativeWatchHit> g_watchHits;
std::vector<NativeWatchSpec> g_watchSpecs;
int g_watchMax = 100;
bool g_watchReplace = false;
std::uint64_t g_watchReplacement = 0;

std::uintptr_t NativeWatch(std::uintptr_t kind, std::uintptr_t scope, std::uintptr_t address,
	std::uintptr_t value, std::uintptr_t size, std::uintptr_t replacement)
{
	if(static_cast<int>(g_watchHits.size()) < g_watchMax)
	{
		g_watchHits.push_back({static_cast<int>(kind), static_cast<int>(scope), address, value,
			static_cast<int>(size), *zxpoly::debug::MemoryPc()});
	}
	if(g_watchReplace && kind == 2 && replacement != 0)
	{
		*reinterpret_cast<std::uint64_t*>(replacement) = g_watchReplacement;
	}
	return 0;
}

bool ParseWatch(const char* spec, NativeWatchSpec& out)
{
	const char* p = spec;
	if(std::strncmp(p, "exec", 4) == 0) { out.kind = 0; p += 4; }
	else if(std::strncmp(p, "read", 4) == 0) { out.kind = 1; p += 4; }
	else if(std::strncmp(p, "write", 5) == 0) { out.kind = 2; p += 5; }
	else
	{
		char* end = nullptr;
		const long kind = std::strtol(p, &end, 0);
		if(end == p) return false;
		out.kind = static_cast<int>(kind);
		p = end;
	}
	if(*p++ != ':') return false;
	char* end = nullptr;
	const long scope = std::strtol(p, &end, 10);
	if(end == p) return false;
	out.scope = static_cast<int>(scope);
	p = end;
	if(*p++ != ':') return false;
	if(std::strncmp(p, "any", 3) == 0 && p[3] == 0)
	{
		out.address = UINT64_MAX;
		return true;
	}
	const unsigned long long address = std::strtoull(p, &end, 0);
	if(end == p || *end != 0) return false;
	out.address = address;
	return true;
}

void DumpTrace(FILE* file)
{
	if(file == nullptr) return;
	const char* line = zxpoly::debug::TraceBuffer();
	for(int i = 0; i < zxpoly::debug::TraceLineCount(); ++i)
	{
		std::fprintf(file, "%s\n", line);
		line += std::strlen(line) + 1;
	}
}

void DrainTrace(FILE* file, bool& overflowed)
{
	if(zxpoly::debug::TraceOverflow() != 0) overflowed = true;
	DumpTrace(file);
	zxpoly::debug::ClearTrace();
}

void PrintTraceInfo()
{
	std::printf("trace header=%s\n", zxpoly::debug::TraceHeader());
	std::printf("trace replaceable=%d\n", zxpoly::debug::MemoryReplaceable());
	std::printf("registers count=%d\n", zxpoly::debug::RegisterCount());
	const char* scopes = zxpoly::debug::MemoryScopes();
	const char* at = scopes;
	while(*at != 0)
	{
		const char* end = std::strchr(at, '\n');
		const int n = end != nullptr ? static_cast<int>(end - at) : static_cast<int>(std::strlen(at));
		std::printf("trace scope=%.*s\n", n, at);
		if(end == nullptr) break;
		at = end + 1;
	}
	const char* roles = zxpoly::debug::RegisterRoles();
	at = roles;
	while(*at != 0)
	{
		const char* end = std::strchr(at, '\n');
		const int n = end != nullptr ? static_cast<int>(end - at) : static_cast<int>(std::strlen(at));
		std::printf("register role=%.*s\n", n, at);
		if(end == nullptr) break;
		at = end + 1;
	}
}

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
	bool trace_frames = false;
	bool no_int = false;
	bool ram_pages = false;
	const char* dump_ram = nullptr;
	const char* dump_paper = nullptr;
	const char* dump_border = nullptr;
	const char* dump_audio = nullptr;
	const char* sound_script = nullptr;
	const char* snapshot = nullptr;
	const char* rom = nullptr;
	int render_mode = -1;
	int watch_addr = -1;
	int iterations = -1;
	long long until_tstates = -1;
	int until_pc = -1;
	int iter_from = -1;
	int iter_count = 0;
	int read_trace_lo = -1;
	int read_trace_hi = -1;
	int read_trace_max = 0;
	int read_trace_from = 0;
	long long trace_t_from = -1;
	long long trace_t_to = -1;
	int trace_from = -1;
	const char* trdos_rom = nullptr;
	const char* rom128 = nullptr;
	const char* rom_set = nullptr;
	const char* key_script_path = nullptr;
	const char* disk = nullptr;
	bool zx128 = false;
	bool trdos_boot = false;
	const char* trace_out = nullptr;
	bool trace_hold = false;
	bool trace_info = false;
	FILE* trace_file = nullptr;
	bool trace_overflowed = false;
	struct KeyPress
	{
		int from;
		int to;
		std::uint64_t mask;
	};
	std::vector<KeyPress> key_script;
	bool covox = false;        // the board's fit and the picture's border, as
	bool turbo_sound = false;  // the settings the guest reads (reference defaults)
	zxpoly::BorderWidth border = zxpoly::BorderWidth::kFull;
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
		else if(std::strcmp(argv[i], "--trace-frames") == 0) trace_frames = true;
		else if(std::strcmp(argv[i], "--no-int") == 0) no_int = true;
		else if(std::strcmp(argv[i], "--ram-pages") == 0) ram_pages = true;
		else if(std::strcmp(argv[i], "--dump-ram") == 0 && i + 1 < argc) dump_ram = argv[++i];
		else if(std::strcmp(argv[i], "--dump-paper") == 0 && i + 1 < argc) dump_paper = argv[++i];
		else if(std::strcmp(argv[i], "--dump-border") == 0 && i + 1 < argc) dump_border = argv[++i];
		else if(std::strcmp(argv[i], "--dump-audio") == 0 && i + 1 < argc) dump_audio = argv[++i];
		else if(std::strcmp(argv[i], "--sound-script") == 0 && i + 1 < argc) sound_script = argv[++i];
		else if(std::strcmp(argv[i], "--snapshot") == 0 && i + 1 < argc) snapshot = argv[++i];
		else if(std::strcmp(argv[i], "--rom") == 0 && i + 1 < argc) rom = argv[++i];
		else if(std::strcmp(argv[i], "--render-mode") == 0 && i + 1 < argc)
			render_mode = std::atoi(argv[++i]);
		else if(std::strcmp(argv[i], "--watch-addr") == 0 && i + 1 < argc)
			watch_addr = static_cast<int>(std::strtol(argv[++i], nullptr, 16));
		else if(std::strcmp(argv[i], "--iterations") == 0 && i + 1 < argc) iterations = std::atoi(argv[++i]);
		else if(std::strcmp(argv[i], "--until-tstates") == 0 && i + 1 < argc)
			until_tstates = std::strtoll(argv[++i], nullptr, 10);
		else if(std::strcmp(argv[i], "--until-pc") == 0 && i + 1 < argc)
			until_pc = std::strtol(argv[++i], nullptr, 16);
		else if(std::strcmp(argv[i], "--trace-t") == 0 && i + 1 < argc)
		{
			const char* spec = argv[++i];
			const char* colon = std::strchr(spec, ':');
			if(colon != nullptr)
			{
				const size_t n = static_cast<size_t>(colon - spec);
				char from[32] = {};
				if(n < sizeof from)
				{
					std::memcpy(from, spec, n);
					trace_t_from = std::strtoll(from, nullptr, 10);
					trace_t_to = std::strtoll(colon + 1, nullptr, 10);
				}
			}
		}
		else if(std::strcmp(argv[i], "--iter-trace") == 0 && i + 1 < argc)
		{
			const char* spec = argv[++i];
			const char* colon = std::strchr(spec, ':');
			if(colon != nullptr)
			{
				const size_t n = static_cast<size_t>(colon - spec);
				char from[32] = {};
				if(n < sizeof from)
				{
					std::memcpy(from, spec, n);
					iter_from = std::atoi(from);
					iter_count = std::atoi(colon + 1);
				}
			}
		}
		else if(std::strcmp(argv[i], "--read-trace") == 0 && i + 1 < argc)
		{
			// LO:HI:MAX - hex fetch-PC range, decimal max lines
			const char* spec = argv[++i];
			const char* c1 = std::strchr(spec, ':');
			const char* c2 = c1 != nullptr ? std::strchr(c1 + 1, ':') : nullptr;
			if(c1 != nullptr && c2 != nullptr)
			{
				char lo[16] = {};
				char hi[16] = {};
				const size_t n1 = static_cast<size_t>(c1 - spec);
				const size_t n2 = static_cast<size_t>(c2 - c1 - 1);
				if(n1 < sizeof lo && n2 < sizeof hi)
				{
					std::memcpy(lo, spec, n1);
					std::memcpy(hi, c1 + 1, n2);
					read_trace_lo = static_cast<int>(std::strtol(lo, nullptr, 16));
					read_trace_hi = static_cast<int>(std::strtol(hi, nullptr, 16));
					read_trace_max = std::atoi(c2 + 1);
					const char* c3 = std::strchr(c2 + 1, ':');
					if(c3 != nullptr) read_trace_from = std::atoi(c3 + 1);
				}
			}
		}
		else if(std::strcmp(argv[i], "--trace-from") == 0 && i + 1 < argc) trace_from = std::atoi(argv[++i]);
		else if(std::strcmp(argv[i], "--covox") == 0) covox = true;
		else if(std::strcmp(argv[i], "--trdos-rom") == 0 && i + 1 < argc) trdos_rom = argv[++i];
		else if(std::strcmp(argv[i], "--rom-128") == 0 && i + 1 < argc) rom128 = argv[++i];
		else if(std::strcmp(argv[i], "--rom-set") == 0 && i + 1 < argc) rom_set = argv[++i];
		else if(std::strcmp(argv[i], "--key-script") == 0 && i + 1 < argc) key_script_path = argv[++i];
		else if(std::strcmp(argv[i], "--zx128") == 0) zx128 = true;
		else if(std::strcmp(argv[i], "--trdos-boot") == 0) trdos_boot = true;
		else if(std::strcmp(argv[i], "--trace-out") == 0 && i + 1 < argc) trace_out = argv[++i];
		else if(std::strcmp(argv[i], "--trace-hold") == 0) trace_hold = true;
		else if(std::strcmp(argv[i], "--trace-info") == 0) trace_info = true;
		else if(std::strcmp(argv[i], "--watch") == 0 && i + 1 < argc)
		{
			NativeWatchSpec spec;
			if(!ParseWatch(argv[++i], spec))
			{
				std::fprintf(stderr, "run-native: --watch wants KIND:SCOPE:ADDRESS (exec/read/write or 0/1/2, address or any), not %s\n", argv[i]);
				return 2;
			}
			g_watchSpecs.push_back(spec);
		}
		else if(std::strcmp(argv[i], "--watch-max") == 0 && i + 1 < argc) g_watchMax = std::atoi(argv[++i]);
		else if(std::strcmp(argv[i], "--watch-replace") == 0 && i + 1 < argc)
		{
			g_watchReplace = true;
			g_watchReplacement = std::strtoull(argv[++i], nullptr, 0);
		}
		else if(std::strcmp(argv[i], "--disk") == 0 && i + 1 < argc) disk = argv[++i];
		else if(std::strcmp(argv[i], "--turbo-sound") == 0) turbo_sound = true;
		else if(std::strcmp(argv[i], "--border") == 0 && i + 1 < argc)
		{
			const char* name = argv[++i];
			if(std::strcmp(name, "short") == 0) border = zxpoly::BorderWidth::kShort;
			else if(std::strcmp(name, "none") == 0) border = zxpoly::BorderWidth::kNone;
			else border = zxpoly::BorderWidth::kFull;
		}
		else if(std::strcmp(argv[i], "--help") == 0)
		{
			std::puts("usage: run-native [--frames N] [--input-mask K] [--input-from A] [--input-to B]"
				" [--dump-last] [--dump-state] [--port-trace] [--trace-from F] [--trace-frames]"
				" [--no-int] [--iterations N] [--until-tstates T] [--until-pc HEX]"
				" [--trace-t FROM:TO] [--iter-trace FROM:COUNT] [--read-trace LO:HI:MAX] [--ram-pages] [--dump-ram FILE]"
				" [--dump-paper FILE] [--dump-border FILE] [--dump-audio FILE]"
				" [--sound-script FILE] [--snapshot FILE] [--rom FILE] [--render-mode N] [--watch-addr HEX]"
				" [--covox] [--turbo-sound] [--border full|short|none]"
				" [--trdos-rom FILE] [--disk FILE] [--rom-128 FILE] [--rom-set FILE] [--zx128]"
				" [--trdos-boot] [--key-script FILE]"
				" [--trace-out FILE] [--trace-hold] [--trace-info] [--watch KIND:SCOPE:ADDR]"
				" [--watch-max N] [--watch-replace HEX]");
			return 0;
		}
	}

	// The key schedule: "from to mask" lines (frames, and the package's button
	// mask in hex), for a boot that wants several presses (the 128 menu's
	// Up + Enter, then TR-DOS's R + Enter).
	if(key_script_path != nullptr)
	{
		FILE* file = std::fopen(key_script_path, "r");
		if(file == nullptr)
		{
			std::fprintf(stderr, "run-native: cannot open %s\n", key_script_path);
			return 2;
		}
		char line[256];
		while(std::fgets(line, sizeof line, file) != nullptr)
		{
			if(line[0] == '#' || line[0] == '\n') continue;
			KeyPress press{0, 0, 0};
			if(std::sscanf(line, "%d %d %llx", &press.from, &press.to,
					reinterpret_cast<unsigned long long*>(&press.mask)) == 3)
			{
				key_script.push_back(press);
			}
		}
		std::fclose(file);
	}

	wbxcore::Machine machine(covox, turbo_sound, border,
		zx128 ? zxpoly::BoardMode::kZx128 : zxpoly::BoardMode::kZxPoly, trdos_boot);
	if(rom != nullptr && !machine.LoadRomFile(rom))
	{
		std::fprintf(stderr, "run-native: cannot load ROM %s (a 16K image is needed)\n", rom);
		return 2;
	}
	if(rom128 != nullptr && !machine.LoadRom128File(rom128))
	{
		std::fprintf(stderr, "run-native: cannot load the 128 ROM %s (a 16K image is needed)\n", rom128);
		return 2;
	}
	if(rom_set != nullptr && !machine.LoadRomSetFile(rom_set))
	{
		std::fprintf(stderr, "run-native: cannot load the ROM set %s (48K is needed)\n", rom_set);
		return 2;
	}
	if(trdos_rom != nullptr && !machine.LoadTrdosRomFile(trdos_rom))
	{
		std::fprintf(stderr, "run-native: cannot load the TR-DOS ROM %s (a 16K image is needed)\n", trdos_rom);
		return 2;
	}
	if(disk != nullptr && !machine.OpenDiskFile(disk))
	{
		std::fprintf(stderr, "run-native: cannot load the disk %s (a TRD image is needed)\n", disk);
		return 2;
	}
	if(snapshot != nullptr)
	{
		if(!machine.OpenGameFile(snapshot))
		{
			std::fprintf(stderr, "run-native: cannot load snapshot %s\n", snapshot);
			return 2;
		}
	}
	else
	{
		machine.Reset();
	}
	zxpoly::debug::Reset();
	if(!g_watchSpecs.empty())
	{
		zxpoly::debug::SetMemoryCallback(reinterpret_cast<std::uint64_t>(&NativeWatch));
		for(const NativeWatchSpec& spec : g_watchSpecs)
		{
			if(zxpoly::debug::AddMemoryWatch(spec.kind, spec.scope, spec.address) == 0)
			{
				std::fprintf(stderr, "run-native: the watch %d:%d:%llX was refused\n",
					spec.kind, spec.scope, static_cast<unsigned long long>(spec.address));
			}
		}
	}
	if(trace_info)
	{
		PrintTraceInfo();
		return 0;
	}
	if(trace_out != nullptr)
	{
		trace_file = std::fopen(trace_out, "wb");
		if(trace_file == nullptr)
		{
			std::fprintf(stderr, "run-native: cannot write %s\n", trace_out);
			return 2;
		}
		zxpoly::debug::SetTraceEnabled(true);
	}
	if(port_trace) machine.Board().StartPortTrace();
	if(iter_from >= 0) machine.Board().StartIterationTrace(iter_from, iter_count);
	if(trace_t_from >= 0) machine.Board().StartIterationTraceRange(trace_t_from, trace_t_to);
	if(watch_addr >= 0) machine.Board().WatchRam(watch_addr);
	if(read_trace_lo >= 0) machine.Board().StartReadTrace(read_trace_lo, read_trace_hi, read_trace_max, read_trace_from);

	// A sound test script: "frame port value" lines (decimal frame, hex port and
	// value), each applied after that frame. The boot oracle reads the same file
	// and writes the same ports at the same frame boundaries, so the two
	// machines' sound can be compared without loading a program.
	struct SoundWrite
	{
		int frame;
		std::uint16_t port;
		std::uint8_t value;
	};
	std::vector<SoundWrite> sound_writes;
	if(sound_script != nullptr)
	{
		FILE* f = std::fopen(sound_script, "r");
		if(f != nullptr)
		{
			char line[128];
			while(std::fgets(line, sizeof line, f) != nullptr)
			{
				if(line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
				int script_frame = 0;
				unsigned port = 0;
				unsigned value = 0;
				if(std::sscanf(line, "%d %x %x", &script_frame, &port, &value) == 3)
				{
					sound_writes.push_back({script_frame, static_cast<std::uint16_t>(port),
						static_cast<std::uint8_t>(value)});
				}
			}
			std::fclose(f);
		}
	}
	FILE* audio_file = dump_audio != nullptr ? std::fopen(dump_audio, "wb") : nullptr;

	std::int16_t audio[wbxcore::Machine::kAudioPairsPerFrame * 2];
	const std::uint64_t seed = 14695981039346656037ull;
	std::uint64_t bhash = seed;
	std::uint64_t mhash = seed;
	int lag_frames = 0;   // frames nobody polled the player in

	if(iterations >= 0)
	{
		// Instruction-boundary mode: no frame loop and no interrupt, so the two
		// machines run the same step sequence.
		for(int i = 0; i < iterations; ++i) machine.Board().Iterate(false);
		frames = 0;
		no_int = true;
	}
	else if(until_tstates >= 0)
	{
		while(machine.Board().FrameCounter() < until_tstates) machine.Board().Iterate(false);
		frames = 0;
		no_int = true;
	}
	else if(until_pc >= 0)
	{
		// Stop at the first instruction boundary where module 0's PC reaches the
		// address: a protocol sync point, where both machines must agree even
		// though the prefixes make their iteration counts differ.
		while(machine.Board().ModuleAt(0).cpu().PC() != until_pc
			&& machine.Board().FrameCounter() < 200000000)
		{
			machine.Board().Iterate(false);
		}
		frames = 0;
		no_int = true;
	}
	else
	for(int frame = 0; frame < frames; ++frame)
	{
		if(frame == trace_from) machine.Board().StartPortTrace(true);
		const bool held = input_from >= 0 && frame >= input_from && (input_to < 0 || frame < input_to);
		std::uint64_t mask = held ? input_mask : 0;
		// A key schedule (run-native --key-script): one line per press, "from to
		// mask", the mask in the package's button order - the way a movie presses
		// keys, for a menu that wants several.
		for(std::size_t i = 0; i < key_script.size(); ++i)
		{
			if(frame >= key_script[i].from && frame <= key_script[i].to) mask |= key_script[i].mask;
		}
		machine.ApplyMask(mask);
		if(no_int)
		{
			machine.Board().RunTStates(zxpoly::kFrameTStates);
		}
		else
		{
			machine.FrameAdvance();
		}
		// The frontend's lag frame: a frame nobody polled the player in.
		if(!machine.InputWasRead()) ++lag_frames;
		if(dump_state && trace_frames)
		{
			zxpoly::Board& board = machine.Board();
			std::printf("frame %d counter=%d 3D00=%02X\n", frame, board.FrameCounter(), board.Port3D00());
			for(int i = 0; i < zxpoly::kModuleCount; ++i)
			{
				const zxpoly::Module& m = board.ModuleAt(i);
				const zxpoly::Cpu& cpu = m.cpu();
				std::printf("  m%d pc=%04X af=%04X bc=%04X de=%04X hl=%04X sp=%04X halt=%d"
					" regs=%02X,%02X,%02X,%02X 7ffd=%02X m1=%04X\n",
					i, cpu.PC(), cpu.AF(), cpu.BC(), cpu.DE(), cpu.HL(), cpu.SP(),
					cpu.Halted() ? 1 : 0, m.Reg(0), m.Reg(1), m.Reg(2), m.Reg(3), m.P7ffd(),
					m.LastM1Address());
			}
		}
		const int pairs = machine.MixAudio(audio, wbxcore::Machine::kAudioPairsPerFrame);
		bhash = Fnv1a(machine.Video(), sizeof(std::uint32_t) * static_cast<std::size_t>(machine.VideoWidth())
			* static_cast<std::size_t>(machine.VideoHeight()), bhash);
		mhash = Fnv1a(audio, sizeof(std::int16_t) * 2 * static_cast<std::size_t>(pairs), mhash);
		if(audio_file != nullptr)
		{
			std::fwrite(audio, sizeof(std::int16_t), static_cast<std::size_t>(pairs) * 2, audio_file);
		}
		for(const SoundWrite& w : sound_writes)
		{
			if(w.frame == frame) machine.Board().WritePort(0, w.port, w.value, 0);
		}
		if(trace_file != nullptr && !trace_hold) DrainTrace(trace_file, trace_overflowed);
	}
	if(audio_file != nullptr) std::fclose(audio_file);
	if(trace_file != nullptr && !trace_hold) DrainTrace(trace_file, trace_overflowed);

	const std::uint64_t tstates = no_int
		? static_cast<std::uint64_t>(machine.Board().FrameCounter())
		: machine.TStates();
	std::uint64_t state = bhash;
	state = MixHash(state, mhash);
	state = MixHash(state, tstates);
	state = MixHash(state, static_cast<std::uint64_t>(frames));

	std::printf("run-native frames=%d tstates=%llu bhash=%016llx mhash=%016llx state=%016llx"
		" input=%d lag=%d video=%dx%d covox=%d ts=%d disk=%d\n",
		frames, static_cast<unsigned long long>(tstates),
		static_cast<unsigned long long>(bhash), static_cast<unsigned long long>(mhash),
		static_cast<unsigned long long>(state), machine.InputWasRead() ? 1 : 0, lag_frames,
		machine.VideoWidth(), machine.VideoHeight(),
		machine.CovoxPresent() ? 1 : 0, machine.TurboSoundPresent() ? 1 : 0,
		machine.DiskPresent() ? 1 : 0);

	if(!g_watchSpecs.empty())
	{
		std::printf("watch hits=%d\n", static_cast<int>(g_watchHits.size()));
		for(const NativeWatchHit& hit : g_watchHits)
		{
			std::printf("watch hit kind=%d scope=%d addr=%04llX value=%02llX size=%d pc=%04llX\n",
				hit.kind, hit.scope,
				static_cast<unsigned long long>(hit.address),
				static_cast<unsigned long long>(hit.value), hit.size,
				static_cast<unsigned long long>(hit.pc));
		}
	}
	if(trace_file != nullptr)
	{
		if(trace_hold) DumpTrace(trace_file);
		std::fclose(trace_file);
		const bool overflow = trace_overflowed || zxpoly::debug::TraceOverflow() != 0;
		std::printf("trace overflow=%d\n", overflow ? 1 : 0);
	}

	if(dump_state)
	{
		zxpoly::Board& board = machine.Board();
		std::uint64_t ram = 14695981039346656037ull;
		ram = Fnv1a(board.Ram(), static_cast<std::size_t>(zxpoly::kRamSize), ram);
		std::printf("state frames=%d tstates=%llu ram=%016llx frameCounter=%d board3D00=%02X mapped=%d"
			" flash=%d mode=%d\n", frames,
			static_cast<unsigned long long>(tstates), static_cast<unsigned long long>(ram),
			board.FrameCounter(), board.Port3D00(), board.MappedCpu(),
			board.FlashActive() ? 1 : 0, board.video().Mode());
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

	if(render_mode >= 0)
	{
		// The comparison harness renders the paper the frame ended with in one
		// chosen video mode, whatever the ROM set (the reference's
		// setVideoMode does the same before its own render).
		machine.Board().video().SetMode(render_mode);
		machine.Board().RenderPaper();
		machine.Board().video().Compose(machine.Video());
	}

	if(ram_pages)
	{
		// Per-64K heap hash: two runs can agree in every register and differ in
		// memory nothing has read yet, which this pinpoints.
		for(int p = 0; p < zxpoly::kRamSize / 0x10000; ++p)
		{
			std::uint64_t h = 14695981039346656037ull;
			const std::uint8_t* bytes = machine.Board().Ram() + p * 0x10000;
			for(int i = 0; i < 0x10000; ++i) h = (h ^ bytes[i]) * 1099511628211ull;
			std::printf("ramheap %d %016llx\n", p, static_cast<unsigned long long>(h));
		}
	}

	if(dump_ram != nullptr)
	{
		FILE* f = std::fopen(dump_ram, "wb");
		if(f != nullptr)
		{
			std::fwrite(machine.Board().Ram(), 1, zxpoly::kRamSize, f);
			std::fclose(f);
		}
	}

	if(dump_paper != nullptr)
	{
		FILE* f = std::fopen(dump_paper, "wb");
		if(f != nullptr)
		{
			std::fwrite(machine.Board().video().Paper(), sizeof(std::uint32_t),
				static_cast<size_t>(zxpoly::Video::kPaperWidth) * zxpoly::Video::kPaperHeight, f);
			std::fclose(f);
		}
	}

	if(dump_border != nullptr)
	{
		FILE* f = std::fopen(dump_border, "wb");
		if(f != nullptr)
		{
			std::fwrite(machine.Board().video().Border(), sizeof(std::uint32_t),
				static_cast<size_t>(zxpoly::Video::kRasterTacts) * zxpoly::Video::kRasterLines, f);
			std::fclose(f);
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
				static_cast<std::size_t>(machine.VideoWidth()) * static_cast<std::size_t>(machine.VideoHeight()), f);
			std::fclose(f);
			std::printf("run-native: last frame in %s (%dx%d BGRA)\n", path,
				machine.VideoWidth(), machine.VideoHeight());
		}
	}
	return 0;
}
