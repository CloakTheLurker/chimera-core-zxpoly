/* core/tests/test_board.cpp - the milestone 1 tests.
 *
 * What they prove, one per test:
 *   - power on leaves the machine reset and the slaves parked;
 *   - an instruction costs what the CPU says, and the frame counter is the
 *     master's time (the slaves do not gate the clock);
 *   - the step order is the low bits of the frame counter, so it rotates;
 *   - a parked slave does not move until 3D00 says so;
 *   - a halt in one module notifies the CPUs its register 1 names;
 *   - the register window returns registers 1-3 as instructions after a local
 *     reset, then clears them;
 *   - the master's mapped-CPU port window reads and writes the mapped CPU's
 *     memory, and raises its interrupt/NMI;
 *   - one frame is one interrupt, taken by a CPU that has interrupts enabled;
 *   - 7FFD pages the 0xC000 window;
 *   - register 0 selects the 64K heap a module works in;
 *   - the two status ports carry what the reference puts in them.
 *
 * They are written against the reference's behaviour, not against whatever the
 * code happens to do: each one would fail on a plausible wrong implementation.
 * The machine's RAM starts as the platform's noise, so every program is placed
 * in a field of NOPs and nothing is expected of the bytes around it.
 */

#include <cstdio>
#include <initializer_list>

#include "../board.h"

using namespace zxpoly;

namespace
{

int g_failures = 0;

#define CHECK(cond) \
	do { \
		if(!(cond)) { \
			std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
			++g_failures; \
		} \
	} while(0)

// A field of NOPs, so a program that runs past its last byte stays predictable.
void Nops(Board& board, Module& module, u16 address, int count)
{
	for(int i = 0; i < count; ++i)
	{
		board.WriteRam(module.HeapAddress(static_cast<u16>(address + i)), 0x00);
	}
}

void Load(Board& board, Module& module, u16 address, std::initializer_list<u8> bytes)
{
	for(u8 v : bytes)
	{
		board.WriteRam(module.HeapAddress(address++), v);
	}
}

// Runs the power-on reset iterations and a few instructions, so a test starts
// from a settled machine.
void Settle(Board& board)
{
	board.RunTStates(20);
}

void TestPowerOn()
{
	Board board;
	CHECK(board.FrameCounter() == 0);
	CHECK(board.Port3D00() == 0);
	CHECK(board.SlaveWait());
	CHECK(board.MappedCpu() == 0);
	for(int i = 0; i < kModuleCount; ++i)
	{
		const Module& m = board.ModuleAt(i);
		CHECK(m.cpu().PC() == 0);
		CHECK(!m.cpu().IFF1());
		CHECK(m.cpu().IM() == 0);
		CHECK(m.P7ffd() == 0);
		CHECK(m.Reg(0) == (i << 1));  // the platform's heap for this CPU
	}
}

void TestInstructionTiming()
{
	Board board;
	Settle(board);
	Module& m0 = board.ModuleAt(0);
	Nops(board, m0, 0x8000, 0x40);

	// LD BC,0x1234 is 10 T-states.
	Load(board, m0, 0x8000, {0x01, 0x34, 0x12});
	m0.cpu().SetPC(0x8000);
	const int before = board.FrameCounter();
	board.RunTStates(10);
	CHECK(m0.cpu().BC() == 0x1234);
	CHECK(board.FrameCounter() - before == 10);

	// LD A,0x5A is 7.
	Load(board, m0, 0x8003, {0x3E, 0x5A});
	const int before2 = board.FrameCounter();
	board.RunTStates(7);
	CHECK((m0.cpu().AF() >> 8) == 0x5A);
	CHECK(board.FrameCounter() - before2 == 7);
}

void TestStepOrder()
{
	Board board;
	Settle(board);
	Module& m0 = board.ModuleAt(0);
	Nops(board, m0, 0x8000, 0x40);

	// Ten and seven T-states alternate, so the counter's low bits do not stay
	// put and the order the reference derives from them rotates.
	Load(board, m0, 0x8000, {0x01, 0x34, 0x12});  // 10
	Load(board, m0, 0x8003, {0x3E, 0x00});        // 7
	Load(board, m0, 0x8005, {0x01, 0x34, 0x12});
	Load(board, m0, 0x8008, {0x3E, 0x00});
	m0.cpu().SetPC(0x8000);

	board.StartTrace();
	int expected[4];
	for(int i = 0; i < 4; ++i)
	{
		expected[i] = board.FrameCounter() & 3;
		board.Iterate(false);
	}
	board.StopTrace();

	CHECK(board.TraceLength() == 4);
	for(int i = 0; i < 4; ++i)
	{
		CHECK(board.Trace()[i] == expected[i]);
	}
	// And it really moved: two consecutive iterations had different orders.
	CHECK(board.Trace()[0] != board.Trace()[1] || board.Trace()[1] != board.Trace()[2]);
}

void TestSlavesParked()
{
	Board board;
	Settle(board);
	Module& m0 = board.ModuleAt(0);
	Module& m1 = board.ModuleAt(1);
	Nops(board, m0, 0x8000, 0x40);
	Nops(board, m1, 0x8000, 0x40);
	m0.cpu().SetPC(0x8000);
	m1.cpu().SetPC(0x8000);

	// 3D00 bit 0 clear: the slaves are held while the master runs.
	board.RunTStates(100);
	CHECK(m1.cpu().PC() == 0x8000);
	CHECK(m0.cpu().PC() > 0x8000);

	// Release them.
	board.Set3D00(k3D00WaitRelease, false);
	board.RunTStates(100);
	CHECK(m1.cpu().PC() > 0x8000);
}

void TestHaltNotify()
{
	Board board;
	Settle(board);
	Module& m0 = board.ModuleAt(0);
	Module& m1 = board.ModuleAt(1);
	Nops(board, m0, 0x8000, 0x40);
	Nops(board, m1, 0x8000, 0x40);

	// Module 1's register 1: notify CPU0 through its interrupt line when it halts.
	board.WritePort(0, RegisterPort(1, 1), kReg1HaltNotifyInt | kReg1Cpu0, 0);
	CHECK(m1.Reg(1) == (kReg1HaltNotifyInt | kReg1Cpu0));

	// CPU1 halts. CPU0 waits in IM 1, and its vector halts again where it lands,
	// so its PC says whether the interrupt was taken. The vector lives in the
	// platform ROM, which is read-only in the 0x0000 window.
	Load(board, m1, 0x8000, {0x76});
	m1.cpu().SetPC(0x8000);
	u8 rom[kRomSize] = {};
	rom[0x38] = 0x76;
	board.LoadRom(rom, kRomSize);
	m0.cpu().SetIM(1);
	m0.cpu().SetIFF1(true);
	m0.cpu().SetIFF2(true);
	m0.cpu().SetPC(0x8000);

	board.Set3D00(k3D00WaitRelease, false);
	board.RunTStates(200);

	CHECK(m1.cpu().Halted());
	CHECK(m0.cpu().Halted());
	CHECK(m0.cpu().PC() == 0x0039);  // 0x38 plus the HALT's own byte
}

void TestRegisterWindow()
{
	Board board;
	Settle(board);
	Module& m0 = board.ModuleAt(0);

	// BC is not touched by a reset, so it carries the proof: three INC BC in a
	// row must come back as three.
	m0.cpu().SetBC(0);
	m0.cpu().SetPC(0x8000);
	Nops(board, m0, 0x8000, 0x40);

	// After a local reset the CPU starts at 0 and reads registers 1-3 as three
	// instructions: INC BC, INC BC, INC BC.
	board.WritePort(0, RegisterPort(0, 1), 0x03, 0);
	board.WritePort(0, RegisterPort(0, 2), 0x03, 0);
	board.WritePort(0, RegisterPort(0, 3), 0x03, 0);
	m0.PrepareLocalReset();

	board.RunTStates(60);

	CHECK(m0.cpu().BC() == 3);
	CHECK(m0.Reg(1) == 0);
	CHECK(m0.Reg(2) == 0);
	CHECK(m0.Reg(3) == 0);
	// The window is over: execution reached the ROM at address 3 and stayed there.
	CHECK(m0.cpu().PC() >= 3);
	CHECK(m0.cpu().PC() < 0x40);
}

void TestMappedCpuExchange()
{
	Board board;
	Settle(board);
	Module& m0 = board.ModuleAt(0);
	Module& m1 = board.ModuleAt(1);
	Nops(board, m0, 0x9000, 0x40);
	Nops(board, m1, 0x8000, 0x40);

	// What CPU1's heap holds at 0x1234.
	board.WriteRam(m1.HeapOffset() + 0x1234, 0x5A);

	// 3D00: CPU1 mapped for the master's port window, slaves still parked, so
	// CPU1 cannot move while the window is used.
	board.Set3D00(1 << k3D00MappedShift, false);
	CHECK(board.MappedCpu() == 1);
	CHECK(board.SlaveWait());

	// LD BC,0x1234; IN A,(C) reads the mapped CPU's memory at that address.
	Load(board, m0, 0x9000, {0x01, 0x34, 0x12, 0xED, 0x78});
	m0.cpu().SetPC(0x9000);
	board.RunTStates(40);
	CHECK((m0.cpu().AF() >> 8) == 0x5A);

	// LD BC,0x1234; LD A,0x77; OUT (C),A writes the mapped CPU's memory.
	board.WriteRam(m1.HeapOffset() + 0x1234, 0x00);
	Load(board, m0, 0x9100, {0x01, 0x34, 0x12, 0x3E, 0x77, 0xED, 0x79});
	m0.cpu().SetPC(0x9100);
	m1.cpu().SetPC(0x8000);
	m1.cpu().SetSP(0xF000);

	board.RunTStates(60);
	CHECK(board.ReadRam(m1.HeapOffset() + 0x1234) == 0x77);

	// Release CPU1: the pending NMI is taken at the end of the instruction in
	// flight, so it pushes the address after it (0x8001) and vectors to 0x0066.
	board.Set3D00(k3D00WaitRelease | (1 << k3D00MappedShift), false);
	board.RunTStates(40);
	CHECK(m1.cpu().SP() == 0xEFFE);
	CHECK(board.ReadRam(m1.HeapAddress(0xEFFF)) == 0x80);
	CHECK(board.ReadRam(m1.HeapAddress(0xEFFE)) == 0x01);
	CHECK(m1.cpu().PC() >= 0x0066 && m1.cpu().PC() < 0x0080);
}

void TestFrameInterrupt()
{
	Board board;
	Settle(board);
	Module& m0 = board.ModuleAt(0);
	Nops(board, m0, 0x8000, 0x40);

	// The IM 1 vector enables interrupts again and halts, so each frame finds
	// it ready and parks it again. A vector in the ROM window: that window is
	// read-only, so the ROM carries it.
	u8 rom[kRomSize] = {};
	rom[0x38] = 0xFB;  // EI
	rom[0x39] = 0x76;  // HALT
	board.LoadRom(rom, kRomSize);
	m0.cpu().SetIM(1);
	m0.cpu().SetIFF1(true);
	m0.cpu().SetIFF2(true);
	m0.cpu().SetPC(0x8000);

	board.RunFrame();
	// The interrupt was accepted: PC is at the vector, and accepting it clears
	// the interrupt enable flags.
	CHECK(m0.cpu().PC() == 0x0038);
	CHECK(!m0.cpu().IFF1());
	CHECK(!m0.cpu().Halted());
	CHECK(board.FrameCounter() < kFrameTStates);

	// The next frame interrupts again, from the same vector.
	board.RunFrame();
	CHECK(m0.cpu().PC() == 0x0038);
	CHECK(!m0.cpu().IFF1());
}

void TestPaging()
{
	Board board;
	Settle(board);
	Module& m0 = board.ModuleAt(0);
	Nops(board, m0, 0x8000, 0x40);

	board.WritePort(0, kPort7FFD, 0x04, 0);
	CHECK(m0.P7ffd() == 0x04);
	CHECK(m0.HeapAddress(0xC000) == 4 * kPageSize);

	// LD A,0x66; LD (0xC000),A
	Load(board, m0, 0x8000, {0x3E, 0x66, 0x32, 0x00, 0xC0});
	m0.cpu().SetPC(0x8000);
	board.RunTStates(20);

	CHECK(board.ReadRam(4 * kPageSize) == 0x66);
}

void TestHeapSelect()
{
	Board board;
	Settle(board);
	Module& m0 = board.ModuleAt(0);

	// Register 0: heap 2, no other bits.
	board.WritePort(0, RegisterPort(0, 0), 0x02, 0);
	CHECK(m0.HeapOffset() == 0x20000);
	CHECK(m0.HeapAddress(0x4000) == 0x20000 + 0x14000);
	CHECK(m0.HeapAddress(0x8000) == 0x20000 + 0x8000);
	CHECK(m0.HeapAddress(0xC000) == 0x20000 + 0x00);
}

void TestStatusPorts()
{
	Board board;
	Settle(board);
	Module& m0 = board.ModuleAt(0);

	// The 3D00 status word of module 1: its index, its heap, and whether it is
	// the mapped CPU.
	const u8 status = board.ReadPort(1, kPort3D00, 0);
	CHECK((status & 3) == 1);
	CHECK(((status >> 5) & 7) == 2);  // module 1's heap is 2
	CHECK((status & k3D00ReadIoForCpu0) == 0);

	// A register port carries the halt and wait state and the last M1 address,
	// packed. 0x0002 contributes bit 1 of the address, which packs to 1.
	m0.cpu().SetPC(0x0002);
	board.RunTStates(4);
	const u8 reg = board.ReadPort(0, RegisterPort(0, 0), 0);
	CHECK((reg & kReg0ReadHalt) == 0);
	CHECK((reg & kReg0ReadWait) == 0);
	CHECK(((reg >> 2) & 0x3F) == 1);
}

} // namespace

int main()
{
	TestPowerOn();
	TestInstructionTiming();
	TestStepOrder();
	TestSlavesParked();
	TestHaltNotify();
	TestRegisterWindow();
	TestMappedCpuExchange();
	TestFrameInterrupt();
	TestPaging();
	TestHeapSelect();
	TestStatusPorts();

	if(g_failures == 0)
	{
		std::printf("core tests: all passed\n");
		return 0;
	}
	std::printf("core tests: %d failed\n", g_failures);
	return 1;
}
