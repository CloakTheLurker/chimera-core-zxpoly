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
	// nRESET held low: one reset cycle, three T-states. The reference's signal
	// step spends three T-states per reset cycle and applies one third of the
	// reset state each time (see ResetCpu, which applies all of it at once).
	if(signals.reset)
	{
		ResetCpu();
		t = 3;
		const int spent = t;
		t = 0;
		return spent;
	}

	const bool take_nmi = signals.nmi_line;
	const bool take_int = signals.int_line && iff1 && !int_deferred_;
	if(take_nmi || take_int)
	{
		// The reference's signal step executes the instruction that is in
		// flight and accepts the interrupt at its end, so the interrupt lands
		// after an instruction rather than in place of one. A halted CPU spends
		// its halt cycle first.
		if(halted)
		{
			t += 4;
			r_low = ((r_low + 1)&0x7f)|(r_low&0x80);
		}
		else
		{
			const bool is_ei = memory->Read(pc) == 0xFB;
			Step();
			int_deferred_ = is_ei;
		}
		if(take_nmi) Nmi();
		else Int();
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
	// What the reference's reset does beyond the base state: PC and SP are
	// zeroed, and A, F and the shadow A/F are set to 0xFF. The other registers
	// keep whatever they held, as they do there.
	sp = 0;
	a = 0xFF;
	f = 0xFF;
	alt.af = 0xFFFF;
	t = 0;
	eipos = -1;
	int_deferred_ = false;
}

} // namespace zxpoly
