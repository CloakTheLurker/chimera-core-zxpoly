/* core/debug.h - the machine's debugging tools.
 *
 * Chimera probes a core for optional tooling after Init: a group of registers
 * for the CPU Registers panel, a trace group for the Trace Logger, the MCP
 * server's trace_cpu, and a group of memory watches for breakpoints,
 * watchpoints and trace_memory. The names and signatures are the engine's
 * (source/engine/source/session.cpp); this header is the machine's side of
 * them, so the guest ABI in waterbox/wbx-entry.cpp, the native harness and the
 * tests all drive the same code.
 *
 * What the machine gives the tools:
 *   - one trace line per instruction, for each of the four CPUs, with the
 *     registers the instruction started from and the bytes it fetched;
 *   - a watch on an address of any of the four CPUs' 64K address spaces
 *     (scopes P1 System Bus to P4 System Bus), for an instruction about to
 *     run, a read or a write;
 *   - the 22 registers of each CPU.
 *
 * The trace buffer, the watch table, the callback address and the per-instance
 * scratch live in invisible memory (core/debug.cpp): a savestate does not
 * carry them, so the engine's own promise - a load keeps the watches and the
 * tracing wish - holds without adding anything to a state.
 */
#pragma once

#include <cstdint>

#include "zxpoly.h"

namespace zxpoly
{

class Board;
class Cpu;

namespace debug
{

// ---- the trace group (the Trace Logger and the MCP server's trace_cpu)

/** Turns the trace on or off. Off clears what was traced, so the next drain
 * does not hand lines traced before the ask. */
void SetTraceEnabled(bool on);
bool TraceEnabled();
/** Empties the buffer and the counters without changing the enabled flag; the
 * engine calls this after a drain and after a load. */
void ClearTrace();
int TraceLineCount();
int TraceUsedBytes();
const char* TraceBuffer();
int TraceOverflow();
const char* TraceHeader();

// ---- memory watches (breakpoints, watchpoints and the MCP trace_memory)

/** The engine's memory callback: six uintptr_t arguments, kind, scope, address,
 * value, size and the address of a replaceable value. The engine gives the
 * guest the address of its dispatch function; this is the same shape. */
typedef std::uintptr_t (*MemoryCall)(std::uintptr_t kind, std::uintptr_t scope,
	std::uintptr_t address, std::uintptr_t value, std::uintptr_t size,
	std::uintptr_t replacement);

/** Stores the guest address of the engine's callback. It arrives before Init,
 * so this may be called before the machine exists. */
void SetMemoryCallback(std::uint64_t fn);
const char* MemoryScopes();
/** 1 when the watch was taken; 0 for a kind or scope the machine does not
 * have, an address outside the 64K bus, or a full table. UINT64_MAX watches
 * every address of the scope. */
int AddMemoryWatch(int kind, int scope, std::uint64_t address);
void RemoveMemoryWatch(int kind, int scope, std::uint64_t address);
/** Bit (1 << kind) for the kinds whose value may be replaced: reads and
 * writes, not instructions. */
int MemoryReplaceable();
/** The address of the instruction making the access being reported; it is set
 * before each call to the callback. */
const std::uint64_t* MemoryPc();

// ---- registers (the CPU Registers panel, trace_memory's registers, set_register)

int RegisterCount();
const char* RegisterName(int index);
int RegisterBits(int index);
std::int64_t RegisterValue(const Board& board, int index);
void SetRegisterValue(Board& board, int index, std::int64_t value);
/** The roles the engine reads by name: the first CPU's PC, SP and flags. */
const char* RegisterRoles();

// ---- the board's per-instruction hooks

/** True when tracing or a watch means an instruction boundary is worth
 * looking at; the board skips its calls when this is false. */
bool Active();

/** Called before an instruction runs, with its first byte's address and the
 * registers it starts from. It fires an execute watch and prepares the trace
 * line. */
void BeginInstruction(int module, std::uint16_t pc, const Cpu& cpu);
/** Called by the CPU for every opcode and operand byte it fetches. */
void FetchByte(int module, std::uint8_t value);
/** The instruction's first byte's address, as BeginInstruction was given it. */
std::uint16_t InstructionStart(int module);
/** Whether a read at address, while the CPU's PC is current_pc, is one of the
 * instruction's own bytes: an operand the CPU reads with Read(pc++) rather
 * than an opcode Fetch. The range is computed with 16-bit differences, so an
 * instruction at the top of the address space wraps as the CPU does. */
bool InstructionByte(int module, std::uint16_t address, std::uint16_t current_pc);
/** Called after the instruction ran: the trace line, with the registers taken
 * before it, is appended. */
void EndInstruction(int module);
/** A data read: an address watch fires, and may replace the byte. */
void ReadByte(int module, std::uint16_t address, std::uint8_t& value);
/** A data write: an address watch fires, and may replace the byte. */
void WriteByte(int module, std::uint16_t address, std::uint8_t& value);

/** Forgets the trace and the watches, including the callback address. The
 * engine never calls this - it sets the callback before Init and expects the
 * table to last the session - so only the harnesses and the tests do. */
void Reset();

} // namespace debug
} // namespace zxpoly
