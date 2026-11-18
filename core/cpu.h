/* core/cpu.h - one Z80, driven the way the board drives it.
 *
 * The CPU is the vendored Z80 from the QuickerSpeccyP fork of UnrealSpeccyP
 * (cpu/), which steps a whole instruction per call and times every memory and
 * port cycle. ZX-Poly needs more than that around it:
 *
 *   - the board holds the reset, wait, interrupt and NMI lines, and its own
 *     scheduler advances a module by one instruction at a time;
 *   - a step reports the T-states it spent, because the board's frame counter
 *     and the video raster are counted from the master CPU's instruction;
 *   - a halted CPU still spends 4 T-states per halt cycle (the reference and
 *     its test harness both do this), so the frame cannot stall on a halt.
 *
 * The EI delay is kept here too: after an EI the next instruction always
 * executes before an interrupt is accepted, and a second EI re-arms the delay.
 */
#pragma once

#include "../cpu/std.h"
#include "../cpu/devices/device.h"
#include "../cpu/devices/memory.h"
#include "../cpu/devices/ula.h"
#include "../cpu/z80/z80.h"

#include "zxpoly.h"

namespace zxpoly
{

class Cpu final : public xZ80::eZ80
{
public:
	// The lines the board asserts for this step. All are levels: the board
	// computes them from its ports and its frame clock, and never from an
	// event, so a step is a pure function of the machine's state.
	struct Signals
	{
		bool reset = false;
		bool wait = false;
		bool int_line = false;
		bool nmi_line = false;
	};

	Cpu(eMemory* memory, eDevices* devices, int module_index);

	// The board's port handler. It is kept here as well, because a reset
	// clears the CPU's own copy.
	void AttachIo(xZ80::eZ80::eHandlerIo* io)
	{
		io_ = io;
		HandlerIo(io);
	}

	// Executes one instruction, or accepts an interrupt, or spends the 4
	// T-states of a halted CPU. Returns the number of T-states spent, and
	// leaves the CPU's own counter at 0 for the next call.
	int StepOnce(const Signals& signals);

	// Reset, without dropping the board's port handler (eZ80::Reset does).
	void ResetCpu();

	// Z80._resetHalt, which every interrupt and NMI does first: a CPU that is
	// halted is left with its PC on the HALT opcode (see StepOnce), so the
	// interrupt steps it past, and the handler returns to the instruction
	// after the HALT. Without it a HALT-based wait (the ROM's PAUSE, a game
	// waiting for a key) re-enters the HALT after every interrupt for ever.
	void ResetHalt();

	// ---- state, for the module's status ports and for savestates

	u16 AF() const { return static_cast<u16>(af); }
	u16 BC() const { return static_cast<u16>(bc); }
	u16 DE() const { return static_cast<u16>(de); }
	u16 HL() const { return static_cast<u16>(hl); }
	u16 IX() const { return ix; }
	u16 IY() const { return iy; }
	u16 SP() const { return sp; }
	u16 PC() const { return pc; }
	u16 WZ() const { return memptr; }
	u8 I() const { return static_cast<u8>(i); }
	u8 R() const { return static_cast<u8>((r_low & 0x7F) | (r_low & 0x80)); }
	u8 Q() const { return q_prev; }
	u8 IM() const { return static_cast<u8>(im); }
	bool IFF1() const { return iff1 != 0; }
	bool IFF2() const { return iff2 != 0; }
	bool Halted() const { return halted != 0; }

	u16 AFShadow() const { return static_cast<u16>(alt.af); }
	u16 BCShadow() const { return static_cast<u16>(alt.bc); }
	u16 DEShadow() const { return static_cast<u16>(alt.de); }
	u16 HLShadow() const { return static_cast<u16>(alt.hl); }

	void SetAF(u16 v) { af = v; }
	void SetBC(u16 v) { bc = v; }
	void SetDE(u16 v) { de = v; }
	void SetHL(u16 v) { hl = v; }
	void SetIX(u16 v) { ix = v; }
	void SetIY(u16 v) { iy = v; }
	void SetSP(u16 v) { sp = v; }
	void SetPC(u16 v) { pc = v; }
	void SetWZ(u16 v) { memptr = v; }
	void SetI(u8 v) { i = v; }
	void SetQ(u8 v) { q_prev = v; }
	void SetR(u8 v) { r_low = v; }
	void SetIM(u8 v) { im = v; }
	void SetIFF1(bool v) { iff1 = v ? 1 : 0; }
	void SetIFF2(bool v) { iff2 = v ? 1 : 0; }
	void SetHalted(bool v) { halted = v ? 1 : 0; }
	void SetAFShadow(u16 v) { alt.af = v; }
	void SetBCShadow(u16 v) { alt.bc = v; }
	void SetDEShadow(u16 v) { alt.de = v; }
	void SetHLShadow(u16 v) { alt.hl = v; }

	int ModuleIndex() const { return module_index_; }

private:
	int module_index_;
	bool int_deferred_ = false;  // EI delay: the next instruction runs before an interrupt
	// The reference's Z80 latches an NMI on the edge of the line
	// (Z80.step: nmiTrigger |= isHiLoFront(...)), so an NMI raised while the
	// CPU is held in nWAIT is still delivered at the next instruction
	// boundary, long after the line has gone inactive again.
	bool nmi_trigger_ = false;
	bool prev_nmi_line_ = false;
	xZ80::eZ80::eHandlerIo* io_ = nullptr;
};

} // namespace zxpoly
