/* core/debug.cpp - see debug.h. */

#include "debug.h"

#include <cstdio>
#include <cstring>

#include "board.h"
#include "cpu.h"

#ifdef WBX_GUEST
#include <emulibc.h>
#else
// The guest's debugger state lives in miniBox's .ldata.invis section, which a
// savestate does not carry. A native build has no such section, and needs none.
#define ECL_INVISIBLE
#endif

namespace zxpoly
{
namespace debug
{

namespace
{

constexpr int kKinds = 3;             // 0 execute, 1 read, 2 write
constexpr int kWatchMax = 64;         // addresses of one kind in one scope
constexpr int kOpcodeMax = 8;         // prefixes included; no Z80 instruction is longer
constexpr int kTraceBytes = 8 << 20;  // several frames of four CPUs, undrained
constexpr int kRegisterPerCpu = 22;

struct Pending
{
	bool active = false;
	std::uint16_t pc = 0;
	std::uint16_t af = 0, bc = 0, de = 0, hl = 0, ix = 0, iy = 0, sp = 0;
	std::uint8_t bytes[kOpcodeMax] = {};
	int count = 0;
};

struct State
{
	// The trace, as NUL-terminated lines the engine drains once a frame.
	bool enabled = false;
	char trace[kTraceBytes] = {};
	int used = 0;
	int lines = 0;
	int overflow = 0;

	// What is watched: kind, then the module whose address space it is.
	std::uint64_t callback = 0;
	std::uint64_t pc[kModuleCount] = {};
	std::uint64_t hitPc = 0;
	bool any[kModuleCount][kKinds] = {};
	std::uint16_t watch[kModuleCount][kKinds][kWatchMax] = {};
	std::uint8_t count[kModuleCount][kKinds] = {};
	int watches = 0;

	Pending pending[kModuleCount];
};

ECL_INVISIBLE State g;

const char* const kBaseNames[kRegisterPerCpu] = {
	"A", "F", "B", "C", "D", "E", "H", "L",
	"A'", "F'", "B'", "C'", "D'", "E'", "H'", "L'",
	"IX", "IY", "SP", "PC", "I", "R",
};
const std::uint8_t kBaseBits[kRegisterPerCpu] = {
	8, 8, 8, 8, 8, 8, 8, 8,
	8, 8, 8, 8, 8, 8, 8, 8,
	16, 16, 16, 16, 8, 8,
};

bool Watched(int module, int kind, std::uint64_t address)
{
	if(g.any[module][kind]) return true;
	for(int i = 0; i < g.count[module][kind]; ++i)
	{
		if(g.watch[module][kind][i] == address) return true;
	}
	return false;
}

void Call(std::uintptr_t kind, std::uintptr_t scope, std::uintptr_t address,
	std::uintptr_t value, std::uintptr_t size, std::uintptr_t replacement)
{
	if(g.callback == 0) return;
	reinterpret_cast<MemoryCall>(static_cast<std::uintptr_t>(g.callback))(
		kind, scope, address, value, size, replacement);
}

void Append(const char* text, int length)
{
	if(g.used + length + 1 > kTraceBytes)
	{
		g.overflow = 1;
		return;
	}
	std::memcpy(g.trace + g.used, text, static_cast<std::size_t>(length));
	g.used += length;
	g.trace[g.used++] = 0;
	++g.lines;
}

void AppendLine(int module, const Pending& pending)
{
	char ops[kOpcodeMax * 3 + 1];
	int at = 0;
	if(pending.count <= 0)
	{
		std::snprintf(ops, sizeof ops, "??");
	}
	else
	{
		for(int i = 0; i < pending.count && at < static_cast<int>(sizeof ops); ++i)
		{
			at += std::snprintf(ops + at, sizeof ops - static_cast<std::size_t>(at),
				i == 0 ? "%02X" : " %02X", pending.bytes[i]);
		}
	}
	char line[192];
	const int n = std::snprintf(line, sizeof line,
		"P%d PC:%04X OP:%s\tAF:%04X BC:%04X DE:%04X HL:%04X IX:%04X IY:%04X SP:%04X",
		module + 1, pending.pc, ops, pending.af, pending.bc, pending.de, pending.hl,
		pending.ix, pending.iy, pending.sp);
	if(n <= 0 || n >= static_cast<int>(sizeof line))
	{
		g.overflow = 1;
		return;
	}
	Append(line, n);
}

} // namespace

// ---------------------------------------------------------------------------
// The trace
// ---------------------------------------------------------------------------

void SetTraceEnabled(bool on)
{
	g.enabled = on;
	if(!on)
	{
		ClearTrace();
		for(int i = 0; i < kModuleCount; ++i) g.pending[i].active = false;
	}
}

bool TraceEnabled() { return g.enabled; }

void ClearTrace()
{
	g.used = 0;
	g.lines = 0;
	g.overflow = 0;
	g.trace[0] = 0;
}

int TraceLineCount() { return g.lines; }
int TraceUsedBytes() { return g.used; }
const char* TraceBuffer() { return g.trace; }
int TraceOverflow() { return g.overflow; }

const char* TraceHeader()
{
	return "ZX-Poly: P1-P4, PC and opcode bytes | AF, BC, DE, HL, IX, IY, SP";
}

// ---------------------------------------------------------------------------
// Memory watches
// ---------------------------------------------------------------------------

void SetMemoryCallback(std::uint64_t fn) { g.callback = fn; }

const char* MemoryScopes()
{
	// One scope per CPU: each module has its own 64K view of the shared 512K,
	// so the same address means different memory in different modules.
	return "P1 System Bus\nP2 System Bus\nP3 System Bus\nP4 System Bus";
}

int AddMemoryWatch(int kind, int scope, std::uint64_t address)
{
	if(kind < 0 || kind >= kKinds || scope < 0 || scope >= kModuleCount) return 0;
	if(address == UINT64_MAX)
	{
		if(g.any[scope][kind]) return 1;
		g.any[scope][kind] = true;
		++g.watches;
		return 1;
	}
	if(address > 0xFFFF) return 0;
	if(g.any[scope][kind]) return 1;  // every address already covers it
	for(int i = 0; i < g.count[scope][kind]; ++i)
	{
		if(g.watch[scope][kind][i] == address) return 1;
	}
	if(g.count[scope][kind] >= kWatchMax) return 0;
	g.watch[scope][kind][g.count[scope][kind]++] = static_cast<std::uint16_t>(address);
	++g.watches;
	return 1;
}

void RemoveMemoryWatch(int kind, int scope, std::uint64_t address)
{
	if(kind < 0 || kind >= kKinds || scope < 0 || scope >= kModuleCount) return;
	if(address == UINT64_MAX)
	{
		if(g.any[scope][kind])
		{
			g.any[scope][kind] = false;
			--g.watches;
		}
		return;
	}
	for(int i = 0; i < g.count[scope][kind]; ++i)
	{
		if(g.watch[scope][kind][i] == address)
		{
			g.watch[scope][kind][i] = g.watch[scope][kind][--g.count[scope][kind]];
			--g.watches;
			return;
		}
	}
}

int MemoryReplaceable()
{
	// A read's byte and a write's byte may be replaced; an instruction's
	// address is information, not a value.
	return (1 << 1) | (1 << 2);
}

const std::uint64_t* MemoryPc() { return &g.hitPc; }

// ---------------------------------------------------------------------------
// Registers
// ---------------------------------------------------------------------------

int RegisterCount() { return kModuleCount * kRegisterPerCpu; }

const char* RegisterName(int index)
{
	if(index < 0 || index >= RegisterCount()) return "";
	static char name[16];
	std::snprintf(name, sizeof name, "P%d %s", index / kRegisterPerCpu + 1,
		kBaseNames[index % kRegisterPerCpu]);
	return name;
}

int RegisterBits(int index)
{
	if(index < 0 || index >= RegisterCount()) return 0;
	return kBaseBits[index % kRegisterPerCpu];
}

std::int64_t RegisterValue(const Board& board, int index)
{
	if(index < 0 || index >= RegisterCount()) return 0;
	const Cpu& cpu = board.ModuleAt(index / kRegisterPerCpu).cpu();
	switch(index % kRegisterPerCpu)
	{
	case 0: return cpu.AF() >> 8;
	case 1: return cpu.AF() & 0xFF;
	case 2: return cpu.BC() >> 8;
	case 3: return cpu.BC() & 0xFF;
	case 4: return cpu.DE() >> 8;
	case 5: return cpu.DE() & 0xFF;
	case 6: return cpu.HL() >> 8;
	case 7: return cpu.HL() & 0xFF;
	case 8: return cpu.AFShadow() >> 8;
	case 9: return cpu.AFShadow() & 0xFF;
	case 10: return cpu.BCShadow() >> 8;
	case 11: return cpu.BCShadow() & 0xFF;
	case 12: return cpu.DEShadow() >> 8;
	case 13: return cpu.DEShadow() & 0xFF;
	case 14: return cpu.HLShadow() >> 8;
	case 15: return cpu.HLShadow() & 0xFF;
	case 16: return cpu.IX();
	case 17: return cpu.IY();
	case 18: return cpu.SP();
	case 19: return cpu.PC();
	case 20: return cpu.I();
	case 21: return cpu.R();
	default: return 0;
	}
}

void SetRegisterValue(Board& board, int index, std::int64_t value)
{
	if(index < 0 || index >= RegisterCount()) return;
	Cpu& cpu = board.MutableModuleAt(index / kRegisterPerCpu).cpu();
	const std::uint8_t byte = static_cast<std::uint8_t>(value);
	const std::uint16_t word = static_cast<std::uint16_t>(value);
	switch(index % kRegisterPerCpu)
	{
	case 0: cpu.SetAF(static_cast<std::uint16_t>((cpu.AF() & 0x00FF) | (byte << 8))); break;
	case 1: cpu.SetAF(static_cast<std::uint16_t>((cpu.AF() & 0xFF00) | byte)); break;
	case 2: cpu.SetBC(static_cast<std::uint16_t>((cpu.BC() & 0x00FF) | (byte << 8))); break;
	case 3: cpu.SetBC(static_cast<std::uint16_t>((cpu.BC() & 0xFF00) | byte)); break;
	case 4: cpu.SetDE(static_cast<std::uint16_t>((cpu.DE() & 0x00FF) | (byte << 8))); break;
	case 5: cpu.SetDE(static_cast<std::uint16_t>((cpu.DE() & 0xFF00) | byte)); break;
	case 6: cpu.SetHL(static_cast<std::uint16_t>((cpu.HL() & 0x00FF) | (byte << 8))); break;
	case 7: cpu.SetHL(static_cast<std::uint16_t>((cpu.HL() & 0xFF00) | byte)); break;
	case 8: cpu.SetAFShadow(static_cast<std::uint16_t>((cpu.AFShadow() & 0x00FF) | (byte << 8))); break;
	case 9: cpu.SetAFShadow(static_cast<std::uint16_t>((cpu.AFShadow() & 0xFF00) | byte)); break;
	case 10: cpu.SetBCShadow(static_cast<std::uint16_t>((cpu.BCShadow() & 0x00FF) | (byte << 8))); break;
	case 11: cpu.SetBCShadow(static_cast<std::uint16_t>((cpu.BCShadow() & 0xFF00) | byte)); break;
	case 12: cpu.SetDEShadow(static_cast<std::uint16_t>((cpu.DEShadow() & 0x00FF) | (byte << 8))); break;
	case 13: cpu.SetDEShadow(static_cast<std::uint16_t>((cpu.DEShadow() & 0xFF00) | byte)); break;
	case 14: cpu.SetHLShadow(static_cast<std::uint16_t>((cpu.HLShadow() & 0x00FF) | (byte << 8))); break;
	case 15: cpu.SetHLShadow(static_cast<std::uint16_t>((cpu.HLShadow() & 0xFF00) | byte)); break;
	case 16: cpu.SetIX(word); break;
	case 17: cpu.SetIY(word); break;
	case 18: cpu.SetSP(word); break;
	case 19: cpu.SetPC(word); break;
	case 20: cpu.SetI(byte); break;
	case 21: cpu.SetR(byte); break;
	default: break;
	}
}

const char* RegisterRoles()
{
	const int module = 0;
	static char roles[64];
	std::snprintf(roles, sizeof roles, "pc P%d %s\nsp P%d %s\nflags P%d %s",
		module + 1, kBaseNames[19], module + 1, kBaseNames[18], module + 1, kBaseNames[1]);
	return roles;
}

// ---------------------------------------------------------------------------
// The instruction hooks
// ---------------------------------------------------------------------------

bool Active()
{
	return g.enabled || g.watches > 0;
}

void BeginInstruction(int module, std::uint16_t pc, const Cpu& cpu)
{
	if(module < 0 || module >= kModuleCount) return;
	g.pc[module] = pc;

	Pending& pending = g.pending[module];
	pending.active = g.enabled;
	if(pending.active)
	{
		pending.pc = pc;
		pending.af = cpu.AF();
		pending.bc = cpu.BC();
		pending.de = cpu.DE();
		pending.hl = cpu.HL();
		pending.ix = cpu.IX();
		pending.iy = cpu.IY();
		pending.sp = cpu.SP();
		pending.count = 0;
	}

	if(g.callback != 0 && Watched(module, 0, pc))
	{
		g.hitPc = pc;
		Call(0, static_cast<std::uintptr_t>(module), pc, 0, 1, 0);
	}
}

void FetchByte(int module, std::uint8_t value)
{
	if(module < 0 || module >= kModuleCount) return;
	Pending& pending = g.pending[module];
	if(!pending.active) return;
	if(pending.count < kOpcodeMax)
	{
		pending.bytes[pending.count++] = value;
	}
}

std::uint16_t InstructionStart(int module)
{
	if(module < 0 || module >= kModuleCount) return 0;
	return static_cast<std::uint16_t>(g.pc[module]);
}

bool InstructionByte(int module, std::uint16_t address, std::uint16_t current_pc)
{
	if(module < 0 || module >= kModuleCount) return false;
	if(!Active()) return false;
	// A read with Read(pc++) has already incremented PC, so an operand lies
	// between the instruction's first byte and the PC as it stands now. A data
	// read at the next instruction's address is at the PC itself, not before it.
	const std::uint16_t offset = static_cast<std::uint16_t>(address - InstructionStart(module));
	const std::uint16_t length = static_cast<std::uint16_t>(current_pc - InstructionStart(module));
	return offset > 0 && offset < length;
}

void EndInstruction(int module)
{
	if(module < 0 || module >= kModuleCount) return;
	Pending& pending = g.pending[module];
	if(!pending.active) return;
	AppendLine(module, pending);
	pending.active = false;
}

void ReadByte(int module, std::uint16_t address, std::uint8_t& value)
{
	if(module < 0 || module >= kModuleCount) return;
	if(g.callback == 0 || !Watched(module, 1, address)) return;
	g.hitPc = g.pc[module];
	std::uint64_t replacement = value;
	Call(1, static_cast<std::uintptr_t>(module), address, value, 1,
		reinterpret_cast<std::uintptr_t>(&replacement));
	value = static_cast<std::uint8_t>(replacement);
}

void WriteByte(int module, std::uint16_t address, std::uint8_t& value)
{
	if(module < 0 || module >= kModuleCount) return;
	if(g.callback == 0 || !Watched(module, 2, address)) return;
	g.hitPc = g.pc[module];
	std::uint64_t replacement = value;
	Call(2, static_cast<std::uintptr_t>(module), address, value, 1,
		reinterpret_cast<std::uintptr_t>(&replacement));
	value = static_cast<std::uint8_t>(replacement);
}

void Reset()
{
	std::memset(static_cast<void*>(&g), 0, sizeof g);
}

} // namespace debug
} // namespace zxpoly
