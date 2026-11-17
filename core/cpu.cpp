/* core/cpu.cpp - see cpu.h. */

#include "cpu.h"

namespace zxpoly
{

Cpu::Cpu(eMemory* memory, eDevices* devices, int module_index)
	// frame_tacts is 0 on purpose. The vendored core's HALT opcode burns the
	// rest of a frame in one go, because upstream steps a whole frame at a
	// time; the board here steps one instruction at a time and has to see the
	// halt edge and the interrupt that follows it. A zero frame length makes
	// HALT spend its own 4 T-states and nothing more.
	: xZ80::eZ80(memory, devices, 0)
	, module_index_(module_index)
{
}

int Cpu::StepOnce(const Signals& signals)
{
	// nWAIT held low: the board parks the CPU, which spends one T-state per
	// step held there, exactly as the reference's signal-level step does. No
	// instruction progresses, and the module's interrupt and NMI hold counters
	// run down while it waits.
	if(signals.wait)
	{
		t = 1;
		const int spent = t;
		t = 0;
		return spent;
	}
	// nRESET held low: the CPU is held reset. It costs no T-states and the
	// board's frame clock does not move (the reference's signal model does
	// the same for its three reset intervals).
	if(signals.reset)
	{
		ResetCpu();
		return 0;
	}

	if(signals.nmi_line)
	{
		Nmi();
	}
	else if(signals.int_line && iff1 && !int_deferred_)
	{
		Int();
	}
	else if(halted)
	{
		// The halt cycle: the CPU refetches and executes NOP at PC, spending
		// 4 T-states and advancing R, until an interrupt arrives.
		t += 4;
		r_low = ((r_low + 1)&0x7f)|(r_low&0x80);
	}
	else
	{
		// EI defers an interrupt for one instruction. Looking at the opcode
		// before the step is what the reference's own harness does.
		const bool is_ei = memory->Read(pc) == 0xFB;
		Step();
		int_deferred_ = is_ei;
	}

	const int spent = t;
	t = 0;
	return spent;
}

void Cpu::ResetCpu()
{
	// eZ80::Reset clears the CPU and also clears the board's port handler, so
	// it is put back afterwards. Memory, bus and step handlers are untouched.
	HandlerIo(nullptr);
	xZ80::eZ80::Reset();
	HandlerIo(io_);
	t = 0;
	eipos = -1;
	int_deferred_ = false;
}

} // namespace zxpoly
