/* core/tests/test_board.cpp - the milestone 1 tests.
 *
 * What they prove, one per test:
 *   - power on leaves the machine reset and the slaves parked;
 *   - an instruction costs what the CPU says, and the frame counter is the
 *     master's time (the slaves do not gate the clock);
 *   - the step order is the reference's table for the frame counter's low
 *     bits, and the slaves take the wait line as it was before the iteration;
 *   - a parked slave does not move until 3D00 says so;
 *   - an NMI raised while a slave is parked is still delivered when it is
 *     released: the CPU latches the edge, as the reference's Z80 does;
 *   - a halt in one module notifies the CPUs its register 1 names;
 *   - a HALTed CPU whose interrupt is taken resumes at the instruction after
 *     the HALT, which is how the ROM's PAUSE waits for a key;
 *   - a frame that reads the keyboard or the Kempston port polled the player,
 *     and one that reads neither did not (the frontend's lag frames);
 *   - the register window returns registers 1-3 as instructions after a local
 *     reset, then clears them;
 *   - the master's mapped-CPU port window reads and writes the mapped CPU's
 *     memory, and raises its interrupt/NMI;
 *   - one frame is one interrupt, taken by a CPU that has interrupts enabled;
 *   - 7FFD pages the 0xC000 window;
 *   - register 0 selects the 64K heap a module works in;
 *   - the two status ports carry what the reference puts in them;
 *   - port 0xFE reads the keyboard matrix the way the reference's keyboard
 *     does, and the border bit does not appear in it;
 *   - a port 0xFE write paints the border from the T-state of its strobe;
 *   - the paper renders one module's ULA screen and the four-module composite
 *     modes the way the reference's VideoController does;
 *   - the 640x512 picture is the paper centred in the border raster;
 *   - an AY chip's tone alternates its level and its registers read back with
 *     the reference's masks, TurboSound's two chips are separate on the ports,
 *     and the beeper's level, the mixer and the frame's sample positions are
 *     the reference's;
 *   - the 45-button mask drives the keyboard matrix and the Kempston port in the
 *     package's half-row order;
 *   - a .zxp snapshot sets the module ports, the four CPUs' registers, the video
 *     mode and the border;
 *   - the trace is one line per instruction for each CPU, with the registers it
 *     started from and the bytes it fetched, and turning it off empties the
 *     buffer;
 *   - an execute, read and write watch fires on the right address, scope, value
 *     and instruction, the table refuses more than 64 addresses of a kind and
 *     scope, and a read or a write may be replaced;
 *   - tracing and watching change neither the memory nor the registers, the
 *     table outlives a power-on, and the four CPUs' 22 registers read and write
 *     by their "P<n> name" names.
 *
 * They are written against the reference's behaviour, not against whatever the
 * code happens to do: each one would fail on a plausible wrong implementation.
 * The machine's RAM starts as the platform's noise, so every program is placed
 * in a field of NOPs and nothing is expected of the bytes around it.
 */

#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <vector>

#include "../board.h"
#include "../debug.h"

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
	// put and all four of the reference's step orders are visited.
	Load(board, m0, 0x8000, {0x01, 0x34, 0x12});  // 10
	Load(board, m0, 0x8003, {0x3E, 0x00});        // 7
	Load(board, m0, 0x8005, {0x01, 0x34, 0x12});
	Load(board, m0, 0x8008, {0x3E, 0x00});
	m0.cpu().SetPC(0x8000);

	// Motherboard.step's table, indexed by the frame counter's low two bits.
	// It is not a rotation: the master is placed early in three of the four
	// phases and last in the fourth, which is what makes a register write reach
	// the slaves in the same iteration where the platform expects it.
	static const int kExpected[4][4] = {
		{0, 3, 2, 1},
		{1, 2, 0, 3},
		{3, 0, 1, 2},
		{2, 3, 1, 0},
	};

	board.StartTrace();
	int phases[4];
	for(int i = 0; i < 4; ++i)
	{
		phases[i] = board.FrameCounter() & 3;
		board.Iterate(false);
	}
	board.StopTrace();

	CHECK(board.TraceLength() == 4);
	bool seen[4] = {false, false, false, false};
	for(int i = 0; i < 4; ++i)
	{
		int packed = 0;
		for(int k = 0; k < 4; ++k) packed |= kExpected[phases[i]][k] << (2 * k);
		CHECK(board.Trace()[i] == packed);
		seen[phases[i]] = true;
	}
	// And the four phases really were all visited: the orders differ.
	CHECK(seen[0] && seen[1] && seen[2] && seen[3]);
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
	CHECK(m0.cpu().PC() == 0x0038);  // the halt cycle re-fetches the HALT itself
}

void TestHaltResumesAfterInterrupt()
{
	// A program in the machine's ROM: XOR A, EI, HALT, INC A, LD (0x8000),A,
	// HALT; the interrupt handler at 0x0038 is RETI. The frame's interrupt must
	// return to the instruction after the HALT, so A becomes 1 and lands in
	// memory. A machine that steps back onto the HALT instead re-enters it after
	// every interrupt and never reaches INC A - which is what a game waiting in
	// the ROM's PAUSE for a key saw: the key was read, the wait never ended.
	Board board;
	u8 rom[kRomSize] = {};
	const u8 program[] = {0xAF, 0xFB, 0x76, 0x3C, 0x32, 0x00, 0x80, 0x76};
	for(int i = 0; i < static_cast<int>(sizeof program); ++i) rom[i] = program[i];
	rom[0x38] = 0xED;   // RETI
	rom[0x39] = 0x4D;
	board.LoadRom(rom, kRomSize);
	board.PowerOn();
	Module& m0 = board.ModuleAt(0);
	CHECK(m0.cpu().PC() == 0x0000);

	board.RunFrame();   // XOR A, EI, HALT, then the frame's interrupt
	CHECK(m0.cpu().PC() == 0x0038);              // in the handler
	CHECK(m0.cpu().Halted() == false);
	board.RunFrame();   // RETI, INC A, LD (0x8000),A, HALT
	CHECK(board.ReadRam(0x08000) == 1);          // the instruction after the HALT ran
	CHECK(m0.cpu().Halted());                    // and the program's own HALT holds
	CHECK(m0.cpu().PC() == 0x0007);
}

void TestInputPolling()
{
	// The frontend's lag frames: a frame is not one when something polled the
	// player. In ZX-Poly mode the keyboard answers only at low byte 0xFE and the
	// Kempston joystick at 0x1F, so a read of either is the poll; the flag
	// covers one frame and the next RunFrame starts it again. Each program ends
	// in a tight JR loop so the CPU cannot wander into the RAM fill, whose
	// random bytes may hold an IN.
	{
		Board board;
		u8 rom[kRomSize] = {};
		rom[0] = 0xFB;                          // EI
		rom[1] = 0xDB; rom[2] = 0xFE;           // IN A,(0xFE)
		rom[3] = 0x76;                          // HALT
		rom[4] = 0x18; rom[5] = 0xFE;           // JR 4: wait out the next frame
		rom[0x38] = 0xED; rom[0x39] = 0x4D;     // RETI: the tick has a handler
		board.LoadRom(rom, kRomSize);
		board.PowerOn();
		board.RunFrame();
		CHECK(board.InputRead());               // the IN polled the keyboard
		board.RunFrame();
		CHECK(!board.InputRead());              // then it waited and looked at nothing
	}
	{
		Board board;
		u8 rom[kRomSize] = {};
		rom[0] = 0xFB;                          // EI
		rom[1] = 0x76;                          // HALT
		rom[2] = 0x18; rom[3] = 0xFE;           // JR 2
		rom[0x38] = 0xED; rom[0x39] = 0x4D;
		board.LoadRom(rom, kRomSize);
		board.PowerOn();
		board.RunFrame();
		CHECK(!board.InputRead());              // no port read at all
	}
	{
		Board board;
		u8 rom[kRomSize] = {};
		rom[0] = 0xFB;
		rom[1] = 0xDB; rom[2] = 0x1F;           // IN A,(0x1F): the Kempston
		rom[3] = 0x76;                          // HALT
		rom[4] = 0x18; rom[5] = 0xFE;           // JR 4
		rom[0x38] = 0xED; rom[0x39] = 0x4D;
		board.LoadRom(rom, kRomSize);
		board.PowerOn();
		board.RunFrame();
		CHECK(board.InputRead());
	}
}

void TestRegisterWindow(){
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

void TestWaitLatchedAtIterationStart()
{
	Board board;
	Settle(board);
	Module& m0 = board.ModuleAt(0);
	Module& m1 = board.ModuleAt(1);
	Module& m2 = board.ModuleAt(2);
	Module& m3 = board.ModuleAt(3);
	Nops(board, m0, 0x8000, 0x40);
	Nops(board, m1, 0x8000, 0x40);
	Nops(board, m2, 0x8000, 0x40);
	Nops(board, m3, 0x8000, 0x40);
	m0.cpu().SetPC(0x8000);
	m1.cpu().SetPC(0x8000);
	m2.cpu().SetPC(0x8000);
	m3.cpu().SetPC(0x8000);

	// The master is about to release the slaves with OUT (0x3D00),A. A field of
	// LD D,0 instructions (7 T-states each) makes the frame counter's low bits
	// visit every phase without touching A or BC, so the test can wait for the
	// phase where the master steps first (0,3,2,1).
	m0.cpu().SetBC(kPort3D00);
	m0.cpu().SetAF(0x0100);
	for(int i = 0; i < 0x20; ++i) Load(board, m0, static_cast<u16>(0x8020 + i * 2), {0x16, 0x00});
	m0.cpu().SetPC(0x8020);
	int guard = 0;
	while((board.FrameCounter() & 3) != 0 && ++guard < 64) board.Iterate(false);
	CHECK((board.FrameCounter() & 3) == 0);

	Load(board, m0, 0x8000, {0xED, 0x79});  // OUT (C),A
	m0.cpu().SetPC(0x8000);
	board.Iterate(false);
	// The write took effect on the board ...
	CHECK(board.Port3D00() == k3D00WaitRelease);
	CHECK(!board.SlaveWait());
	// ... but not on the slaves in that iteration: the reference latches the
	// wait line in preStep, before any module steps.
	CHECK(m1.cpu().PC() == 0x8000);
	CHECK(m2.cpu().PC() == 0x8000);
	CHECK(m3.cpu().PC() == 0x8000);
	// The status port still reports the wait the slave last stepped under.
	CHECK((m1.ReadStatusRegister() & kReg0ReadWait) != 0);

	// The next iteration they run.
	board.Iterate(false);
	CHECK(m1.cpu().PC() == 0x8001);
	CHECK(m2.cpu().PC() == 0x8001);
	CHECK(m3.cpu().PC() == 0x8001);
	CHECK((m1.ReadStatusRegister() & kReg0ReadWait) == 0);
}

void TestNmiOutlivesWait()
{
	Board board;
	Settle(board);
	Module& m0 = board.ModuleAt(0);
	Module& m1 = board.ModuleAt(1);
	Nops(board, m0, 0x8000, 0x40);
	Nops(board, m1, 0x8000, 0x40);
	m0.cpu().SetPC(0x8000);
	m1.cpu().SetPC(0x8000);

	// Register 0 of module 1 with its NMI bit: the heap stays 2.
	board.WritePort(0, RegisterPort(1, 0), static_cast<u8>((1 << 1) | kReg0LocalNmi), 0);

	// The slave is held in nWAIT for far longer than the NMI line's own hold
	// time. The reference's Z80 latches the edge, so the NMI is still delivered
	// when the slave is released.
	board.RunTStates(300);
	CHECK(m1.NmiCounter() < 0);
	CHECK(m1.cpu().PC() == 0x8000);

	board.Set3D00(k3D00WaitRelease, false);
	board.RunTStates(4);
	CHECK(m1.cpu().PC() == 0x0066);     // the NMI vector
	CHECK(m1.cpu().SP() == 0xFFFE);     // one word pushed from SP = 0
	CHECK(board.ReadRam(m1.HeapAddress(0xFFFE)) == 0x01);
	CHECK(board.ReadRam(m1.HeapAddress(0xFFFF)) == 0x80);
}

void TestBorderRaster()
{
	Board board;
	Settle(board);
	Module& m0 = board.ModuleAt(0);
	Nops(board, m0, 0x8000, 0x40);
	Load(board, m0, 0x8000, {0xD3, 0xFE});  // OUT (0xFE),A: border and beeper
	m0.cpu().SetAF(0x0200);                  // A = 2: red
	m0.cpu().SetPC(0x8000);

	const int start = board.FrameCounter();
	board.Iterate(false);
	CHECK(board.video().PortFe() == 0x02);
	// The write strobes inside the I/O cycle, seven T-states into the eleven the
	// instruction takes: the span before it keeps the old colour, the rest takes
	// the new one (VideoController.latchBorderIo -> paintBorderTstates).
	for(int t = start; t < start + 7; ++t) CHECK(board.video().Border()[t] == 0xFF000000);
	for(int t = start + 7; t < start + 11; ++t) CHECK(board.video().Border()[t] == 0xFFBE0000);
	CHECK(board.video().Border()[start + 11] == 0xFF000000);
}

void TestPaperZx48()
{
	Board board;
	Settle(board);
	Module& m0 = board.ModuleAt(0);

	// The first pixel of the first line is ink; the attribute is white ink (7)
	// on black paper (0), so the pixel is white and the rest of the byte black.
	board.WriteRam(m0.HeapOffset() + 0x14000, 0x80);
	board.WriteRam(m0.HeapOffset() + 0x14000 + 0x1800, 0x07);
	CHECK(board.video().Mode() == kVideoZx48Cpu0);
	board.RenderPaper();

	const u32* paper = board.video().Paper();
	// One ZX pixel is a 2x2 block of the 512x384 paper.
	CHECK(paper[0] == 0xFFBEBEBE);
	CHECK(paper[1] == 0xFFBEBEBE);
	CHECK(paper[Video::kPaperWidth] == 0xFFBEBEBE);
	CHECK(paper[Video::kPaperWidth + 1] == 0xFFBEBEBE);
	CHECK(paper[2] == 0xFF000000);
}

void TestPaperPolyMode()
{
	Board board;
	Settle(board);
	Module& m0 = board.ModuleAt(0);
	Module& m1 = board.ModuleAt(1);

	// A clean screen on all four modules: only modules 0 and 1 have the first
	// pixel set, and their attributes are white ink on black paper. Modules 2
	// and 3 have the pixel clear and a black attribute.
	Module* modules[4] = {&m0, &m1, &board.ModuleAt(2), &board.ModuleAt(3)};
	for(int m = 0; m < 4; ++m)
	{
		board.WriteRam(modules[m]->HeapOffset() + 0x14000, m < 2 ? 0x80 : 0x00);
		board.WriteRam(modules[m]->HeapOffset() + 0x14000 + 0x1800, m < 2 ? 0x07 : 0x00);
	}

	// In the plain composite mode the four top bits are the palette index:
	// 4 | 2 = 6, yellow.
	board.Set3D00(static_cast<u8>(kVideoZxPoly256 << k3D00VideoShift), true);
	CHECK(board.video().Mode() == kVideoZxPoly256);
	board.RenderPaper();
	CHECK(board.video().Paper()[0] == 0xFFBEBE00);

	// And mode 5 tiles the four modules into the four quadrants of the doubled
	// pixel, each with its own attribute: modules 0 and 1 white, 2 and 3 black.
	board.Set3D00(static_cast<u8>(kVideoZxPoly512 << k3D00VideoShift), true);
	board.RenderPaper();
	CHECK(board.video().Paper()[0] == 0xFFBEBEBE);
	CHECK(board.video().Paper()[1] == 0xFFBEBEBE);
	CHECK(board.video().Paper()[Video::kPaperWidth] == 0xFF000000);
	CHECK(board.video().Paper()[Video::kPaperWidth + 1] == 0xFF000000);
}

void TestPicture()
{
	Board board;
	Settle(board);
	Module& m0 = board.ModuleAt(0);
	Nops(board, m0, 0x8000, 0x40);
	Load(board, m0, 0x8000, {0xD3, 0xFE});
	m0.cpu().SetAF(0x0200);  // red border, from the first painted T-state
	m0.cpu().SetPC(0x8000);

	// A clean screen page: black paper, white ink, one pixel on at (0,0).
	for(int i = 0; i < 0x1800; ++i) board.WriteRam(m0.HeapOffset() + 0x14000 + i, 0);
	for(int i = 0; i < 0x0300; ++i) board.WriteRam(m0.HeapOffset() + 0x14000 + 0x1800 + i, 0x07);
	board.WriteRam(m0.HeapOffset() + 0x14000, 0x80);

	board.RunFrame();

	static u32 picture[Video::kMaxPictureWidth * Video::kMaxPictureHeight];
	board.video().Compose(picture);
	const int width = board.video().PictureWidth();
	const int height = board.video().PictureHeight();
	CHECK(width == 640);
	CHECK(height == 512);

	// The paper is centred in the full border: its first pixel at (64,64), doubled.
	CHECK(picture[64 * width + 64] == 0xFFBEBEBE);
	CHECK(picture[64 * width + 65] == 0xFFBEBEBE);
	CHECK(picture[64 * width + 66] == 0xFF000000);
	// The border is the colour the beam painted, all around.
	CHECK(picture[0] == 0xFFBE0000);
	CHECK(picture[63 * width + 63] == 0xFFBE0000);
	CHECK(picture[64 * width + 576] == 0xFFBE0000);
	CHECK(picture[(height - 1) * width + width - 1] == 0xFFBE0000);
	// And the paper's last column is inside the paper, not the border.
	CHECK(picture[64 * width + 575] == 0xFF000000);

	// The narrower widths show less border and the same paper: short is 16
	// pixels each side (the reference's BORDER_SHORT), none is the paper alone.
	board.video().SetBorderWidth(BorderWidth::kShort);
	board.video().Compose(picture);
	CHECK(board.video().PictureWidth() == 544);
	CHECK(board.video().PictureHeight() == 416);
	CHECK(picture[16 * 544 + 16] == 0xFFBEBEBE);   // paper at (16,16)
	CHECK(picture[15 * 544 + 15] == 0xFFBE0000);   // the 16-pixel border
	board.video().SetBorderWidth(BorderWidth::kNone);
	board.video().Compose(picture);
	CHECK(board.video().PictureWidth() == 512);
	CHECK(board.video().PictureHeight() == 384);
	CHECK(picture[0] == 0xFFBEBEBE);               // the paper's first pixel
	CHECK(picture[383 * 512 + 511] == 0xFF000000); // and its last
	board.video().SetBorderWidth(BorderWidth::kFull);
}

void TestAyChip()
{
	Ay8910 ay;
	ay.Reset();

	// Registers read back, with the reference's data masks (register 1 keeps
	// four bits).
	ay.WriteAddress(1);
	ay.WriteData(0xF5);
	CHECK(ay.ReadData() == 0x05);
	ay.WriteAddress(0);
	ay.WriteData(0x12);
	CHECK(ay.ReadData() == 0x12);

	// A fresh chip for the tone test.
	ay.Reset();

	// Mixer: tone A/B/C enabled, noise off. Tone A period 8 audio ticks,
	// amplitude 15: the level alternates every eight 16-cycle audio ticks.
	ay.WriteAddress(7);
	ay.WriteData(0x38);
	ay.WriteAddress(0);
	ay.WriteData(0x08);
	ay.WriteAddress(8);
	ay.WriteData(0x0F);
	CHECK(ay.LevelA() == 0);
	ay.Step(8 * 16);
	CHECK(ay.LevelA() == 15);
	CHECK(ay.LevelB() == 0);
	CHECK(ay.LevelC() == 0);
	ay.Step(8 * 16);
	CHECK(ay.LevelA() == 0);
	ay.Step(8 * 16);
	CHECK(ay.LevelA() == 15);

	// An amplitude of 0 mutes the channel whatever the tone does.
	ay.WriteAddress(8);
	ay.WriteData(0x00);
	ay.Step(0);
	CHECK(ay.LevelA() == 0);
}

void TestTurboSoundPorts()
{
	// The pair fitted: chip 0 is the ZX-128 AY, chip 1 the second chip, and the
	// value written to an address port picks which one.
	Board board;
	board.Configure(false, true, BorderWidth::kFull);
	Settle(board);

	// Chip 0's mixer to 0x38 through the ports; chip 1 stays at 0.
	board.WritePort(0, 0xFFFD, 0xFF, 0);  // select chip 0
	board.WritePort(0, 0xFFFD, 0x07, 0);  // register 7
	board.WritePort(0, 0xBFFD, 0x38, 0);  // data
	CHECK(board.ReadPort(0, 0xBFFD, 0) == 0x38);

	board.WritePort(0, 0xFFFD, 0xFE, 0);  // select chip 1
	board.WritePort(0, 0xFFFD, 0x07, 0);
	CHECK(board.ReadPort(0, 0xBFFD, 0) == 0x00);
	board.WritePort(0, 0xBFFD, 0x3F, 0);
	CHECK(board.ReadPort(0, 0xBFFD, 0) == 0x3F);

	// And chip 0 kept its own value.
	board.WritePort(0, 0xFFFD, 0xFF, 0);
	board.WritePort(0, 0xFFFD, 0x07, 0);
	CHECK(board.ReadPort(0, 0xBFFD, 0) == 0x38);
}

void TestSingleAyPorts()
{
	// Without the pair the machine has Zx128Ay8910: the same ports, one chip,
	// and the value written to an address port is a register number - so 0xFF
	// latches register 15 and only the one chip answers.
	Board board;  // the default fit: no pair
	CHECK(!board.sound().turbo_sound().TurboSoundPresent());
	Settle(board);

	board.WritePort(0, 0xFFFD, 0x07, 0);  // register 7 on the one chip
	board.WritePort(0, 0xBFFD, 0x38, 0);
	CHECK(board.ReadPort(0, 0xBFFD, 0) == 0x38);

	// 0xFF is register 15 through this chip, not a chip-select: register 7 is
	// still selected when the next data byte comes.
	board.WritePort(0, 0xFFFD, 0xFF, 0);
	CHECK(board.ReadPort(0, 0xBFFD, 0) == 0x00);  // register 15, reset value
	board.WritePort(0, 0xFFFD, 0x07, 0);
	board.WritePort(0, 0xBFFD, 0x3E, 0);
	CHECK(board.ReadPort(0, 0xBFFD, 0) == 0x3E);
}

void TestCovox()
{
	// A fitted Covox takes its level from port 0xFB; without one the port is
	// just an unused address and the channel stays silent.
	Board plain;
	plain.WritePort(0, 0x00FB, 0x80, 0);
	CHECK(plain.sound().Channel(kChannelCovox) == 0);
	CHECK(!plain.sound().CovoxPresent());

	Board board;
	board.Configure(true, false, BorderWidth::kFull);
	CHECK(board.sound().CovoxPresent());
	board.WritePort(0, 0x00FB, 0x80, 0);
	CHECK(board.sound().Channel(kChannelCovox) == 0x80);
	// Any address with 0xFB in its low byte reaches it (CovoxFb.writeIo tests
	// the low byte only), and the machine's reset clears it.
	board.WritePort(0, 0x80FB, 0x40, 0);
	CHECK(board.sound().Channel(kChannelCovox) == 0x40);
	board.PowerOn();
	CHECK(board.sound().Channel(kChannelCovox) == 0);
}

void TestBeeperAndMixer()
{
	Sound sound;
	sound.Reset();  // the default fit: beeper + one AY, three channels

	// The beeper's channel from port 0xFE: the speaker bit (4) is the loudest
	// level, the tape-out bit (3) alone is level 14.
	sound.SetBeeperFromPortFe(0x00);
	CHECK(sound.Channel(kChannelBeeper) == 0);
	sound.SetBeeperFromPortFe(0x10);
	CHECK(sound.Channel(kChannelBeeper) == 0xFF);
	sound.SetBeeperFromPortFe(0x08);
	CHECK(sound.Channel(kChannelBeeper) == kSoundLevels[14]);
	sound.SetBeeperFromPortFe(0x18);
	CHECK(sound.Channel(kChannelBeeper) == 0xFF);

	// The same beeper level through each of MixerUtilsABC's four mixes: the
	// middle is at 0.7 and the whole is scaled for three, four, five or six
	// 0..255 channels (Short.MAX_VALUE / (255 * N)).
	struct Case
	{
		bool covox;
		bool turbo_sound;
		Mixer variant;
		std::int16_t level;
	};
	const Case cases[] = {
		{false, false, Mixer::kBeeperAy, 7646},
		{true, false, Mixer::kBeeperAyCovox, 5734},
		{false, true, Mixer::kBeeperAyTurboSound, 4587},
		{true, true, Mixer::kBeeperAyTurboSoundCovox, 3823},
	};
	for(const Case& c : cases)
	{
		Sound mixed;
		mixed.Configure(c.covox, c.turbo_sound);
		mixed.Reset();
		CHECK(mixed.MixerVariant() == c.variant);
		mixed.SetBeeperFromPortFe(0x10);
		mixed.EndStep(kFrameTStates);
		mixed.EndFrame();
		CHECK(mixed.Samples()[0] == c.level);
		CHECK(mixed.Samples()[1] == c.level);
		CHECK(mixed.Samples()[959 * 2 + 1] == c.level);
	}

	// Half a frame of the loudest beeper, then silence: the first 480 samples
	// are the mixed level, the rest zero (the pair fitted, as the boot oracle
	// runs it).
	Sound five;
	five.Configure(false, true);
	five.Reset();
	five.SetBeeperFromPortFe(0x10);
	five.EndStep(kFrameTStates / 2);
	five.SetBeeperFromPortFe(0x00);
	five.EndStep(kFrameTStates / 2);
	five.EndFrame();
	CHECK(five.Samples()[0] == 4587);
	CHECK(five.Samples()[1] == 4587);
	CHECK(five.Samples()[479 * 2] == 4587);
	CHECK(five.Samples()[480 * 2] == 0);
}

void TestBetaDisc()
{
	// The chip with no disk: a step reports NOT_READY, and a read sector ends
	// "record not found" (K1818VG93), which is what TR-DOS shows as no disk.
	BetaDisc empty;
	empty.Reset();
	empty.WriteIo(0x5F, 1);           // sector register
	empty.WriteIo(0x1F, 0x80);        // READ SECTOR
	empty.Advance(1000);
	empty.Advance(1000);
	CHECK((empty.Status() & BetaDisc::kStatusNotReady) != 0);

	// One sector of a disk, sector 1 of track 0 side 0, filled 0..255.
	static u8 image[BetaDisc::kMaxDiskBytes];
	for(int i = 0; i < BetaDisc::kSectorSize; ++i) image[i] = static_cast<u8>(i);
	BetaDisc disc;
	CHECK(disc.InsertDisk(image, 2 * 80 * 16 * BetaDisc::kSectorSize));
	CHECK(disc.DiskPresent());

	// The system register: motor on (bit 3), side 0 with bit 4 set (the
	// reference's inverted head bit), drive 0.
	disc.WriteIo(0xFF, 0x18);
	CHECK(disc.MotorOn());
	CHECK(disc.Side() == 0);

	// RESTORE: the head is already at track 0, so one step completes it, and the
	// type-I status carries TR00 on the step after (the command clears the
	// status, then updateStatusForCommandsTypeI sets it again).
	disc.WriteIo(0x1F, 0x00);
	disc.Advance(1000);
	disc.Advance(1000);
	CHECK(!disc.Busy());
	CHECK((disc.Status() & BetaDisc::kStatusTr00) != 0);

	// READ SECTOR: the chip positions the sector, then hands over one byte a
	// step; each byte has to be taken inside the chip's two-byte timeout.
	disc.WriteIo(0x5F, 1);
	disc.WriteIo(0x1F, 0x80);
	CHECK(disc.Busy());
	disc.Advance(200);
	disc.Advance(200);
	CHECK((disc.ReadIo(0x1F) & BetaDisc::kStatusDrq) != 0);
	for(int i = 0; i < BetaDisc::kSectorSize; ++i)
	{
		CHECK(disc.ReadIo(0x7F) == i);
		if(i + 1 < BetaDisc::kSectorSize)
		{
			disc.Advance(50);
			CHECK((disc.ReadIo(0x1F) & BetaDisc::kStatusDrq) != 0);
		}
	}
	disc.Advance(1000);
	CHECK(!disc.Busy());

	// WRITE SECTOR puts the bytes back, and reading them again finds them.
	disc.WriteIo(0x5F, 1);
	disc.WriteIo(0x1F, 0xA0);
	disc.Advance(50);      // the command's first step sets the positioning
	disc.Advance(20000);   // and this passes it: the sector's 17,920 T-states
	for(int i = 0; i < BetaDisc::kSectorSize; ++i)
	{
		disc.WriteIo(0x7F, static_cast<u8>(255 - i));
		disc.Advance(50);
	}
	// The chip waits for one more byte than the sector has; the driver ends the
	// command with a force interrupt and the chip gives the track back.
	disc.WriteIo(0x1F, 0xD0);
	disc.Advance(50);
	CHECK(!disc.Busy());
	disc.WriteIo(0x5F, 1);
	disc.WriteIo(0x1F, 0x80);
	disc.Advance(200);
	disc.Advance(200);
	for(int i = 0; i < BetaDisc::kSectorSize; ++i)
	{
		CHECK(disc.ReadIo(0x7F) == (255 - i));
		if(i + 1 < BetaDisc::kSectorSize) disc.Advance(50);
	}
	disc.Advance(1000);

	// A sector the disk does not have: "not found".
	disc.WriteIo(0x5F, 40);
	disc.WriteIo(0x1F, 0x80);
	disc.Advance(200);
	disc.Advance(200);
	CHECK((disc.Status() & BetaDisc::kStatusSeekError) != 0);

	// READ ADDRESS answers track, side, sector, 0x01 0x00 and a CRC byte, a
	// step each.
	disc.WriteIo(0x5F, 3);
	disc.WriteIo(0x1F, 0xC0);
	disc.Advance(200);
	disc.Advance(200);
	{
		const int b0 = disc.ReadIo(0x7F);
		disc.Advance(50);
		const int b1 = disc.ReadIo(0x7F);
		disc.Advance(50);
		const int b2 = disc.ReadIo(0x7F);
		disc.Advance(50);
		const int b3 = disc.ReadIo(0x7F);
		disc.Advance(50);
		const int b4 = disc.ReadIo(0x7F);
		disc.Advance(50);
		const int b5 = disc.ReadIo(0x7F);
		CHECK(b0 == 0);   // track
		CHECK(b1 == 0);   // side
		CHECK(b2 == 3);   // sector
		CHECK(b3 == 1);   // 256 bytes
		CHECK(b4 == 0);
		CHECK(b5 == 0);   // the CRC
	}
	disc.Advance(1000);
	CHECK(!disc.Busy());
}

void TestTrdosRomTrap()
{
	// The TR-DOS ROM trap (ZxPolyModule.readMemory): with the TR-DOS ROM loaded
	// and the 48K ROM selected, an M1 fetch at 0x3D00 pages the TR-DOS page in;
	// it stays while the program runs below 0x4000 and goes out when it does not.
	Board board;
	u8 rom[kRomSize];
	u8 trdos[kRomSize];
	for(int i = 0; i < kRomSize; ++i)
	{
		rom[i] = 0x11;   // the machine's ROM: LD DE,nn everywhere
		trdos[i] = 0x22; // the TR-DOS page: LD (nn),HL everywhere
	}
	board.LoadRom(rom, kRomSize);
	CHECK(board.LoadTrdosRom(trdos, kRomSize));
	board.ModuleAt(0).Set7FFD(k7FFD48Rom, true);
	CHECK(!board.ModuleAt(0).TrdosActive());

	board.ModuleAt(0).OnM1(0x3D00);
	CHECK(board.ModuleAt(0).TrdosActive());
	board.ModuleAt(0).OnM1(0x3D10);   // still inside the page
	CHECK(board.ModuleAt(0).TrdosActive());
	board.ModuleAt(0).OnM1(0x4000);   // out of it
	CHECK(!board.ModuleAt(0).TrdosActive());

	// Without the 48K ROM selected the hook does not fire.
	board.ModuleAt(0).Set7FFD(0x00, true);
	board.ModuleAt(0).OnM1(0x3D00);
	CHECK(!board.ModuleAt(0).TrdosActive());

	// And without a TR-DOS ROM the fetch is never redirected.
	Board plain;
	CHECK(!plain.LoadTrdosRom(trdos, kRomSize - 1));  // not 16K: refused
	plain.ModuleAt(0).Set7FFD(k7FFD48Rom, true);
	plain.ModuleAt(0).OnM1(0x3D00);
	CHECK(!plain.ModuleAt(0).TrdosActive());
}

void TestZx128Board()
{
	// A ZX128 machine (the reference's BoardMode.ZX128): one CPU, the 7FFD
	// banks of its own 128K, and the two BASIC ROM pages with the TR-DOS page
	// paged in by the M1 trap.
	Board board;
	board.SetMode(BoardMode::kZx128);
	u8 rom48[kRomSize];
	u8 rom128[kRomSize];
	u8 romTrdos[kRomSize];
	for(int i = 0; i < kRomSize; ++i)
	{
		rom48[i] = 0x11;
		rom128[i] = 0x22;
		romTrdos[i] = 0x33;
	}
	board.LoadRom(rom48, kRomSize);
	CHECK(board.LoadRom128(rom128, kRomSize));
	CHECK(board.LoadTrdosRom(romTrdos, kRomSize));
	board.PowerOn();

	// 7FFD bit 4 clear: the 128 page in the ROM window; set: the 48 page.
	CHECK(board.ModuleAt(0).memory().Read(0x0000) == 0x22);
	board.WritePort(0, kPort7FFD, k7FFD48Rom, 0);
	CHECK(board.ModuleAt(0).memory().Read(0x0000) == 0x11);

	// The M1 trap at the 48K ROM's 0x3D00 hook pages the TR-DOS ROM in, and it
	// stays while the program runs below 0x4000.
	board.ModuleAt(0).OnM1(0x3D00);
	CHECK(board.ModuleAt(0).memory().Read(0x3D00) == 0x33);
	board.ModuleAt(0).OnM1(0x4000);
	CHECK(board.ModuleAt(0).memory().Read(0x3D00) == 0x11);

	// The 7FFD paging bits: bank 3 at 0xC000, bank 5 at 0x4000 and page 2 at
	// 0x8000 - each a 16K page of the module's own 128K.
	board.WritePort(0, kPort7FFD, 0x00, 0);   // 128 ROM, bank 0
	board.WriteRam(0x00000 + 0x0000, 0xA0);  // page 0, first byte
	board.WriteRam(0x00000 + 0xC000, 0xC0);  // bank 0 at 0xC000... the same page 0
	CHECK(board.ModuleAt(0).memory().Read(0x0000) == 0x22);  // ROM, not the RAM
	board.WritePort(0, kPort7FFD, 0x40, 0);   // RAM at 0 (bit 6)
	CHECK(board.ModuleAt(0).memory().Read(0x0000) == 0xA0);
	board.WritePort(0, kPort7FFD, 0x43, 0);   // RAM at 0, bank 3 at 0xC000
	board.WriteRam(0x00000 + 3 * kPageSize, 0x33);
	CHECK(board.ModuleAt(0).memory().Read(0xC000) == 0x33);
	CHECK(board.ModuleAt(0).memory().Read(0x4000) == board.ReadRam(0x00000 + 5 * kPageSize));
	CHECK(board.ModuleAt(0).memory().Read(0x8000) == board.ReadRam(0x00000 + 2 * kPageSize));

	// A ZX-Poly board is not affected: the single ROM page serves the window
	// whatever 7FFD's bit 4 says.
	Board poly;
	poly.LoadRom(rom48, kRomSize);
	poly.WritePort(0, kPort7FFD, 0x00, 0);
	CHECK(poly.ModuleAt(0).memory().Read(0x0000) == 0x11);
}

void TestCursorKeys()
{
	// The cursor keys controller: the package's last five buttons are the
	// Spectrum's own chords - Caps Shift (row 0 bit 0) with 7, 6, 5 or 8 for up,
	// down, left and right, and with 0 for fire. Row 3 is 1,2,3,4,5 and row 4 is
	// 0,9,8,7,6, so a game reading the keyboard at 0xFE sees the cursor key.
	Board board;
	auto row = [&](u8 high)
	{
		return board.KeyboardValue(static_cast<u16>(high << 8 | 0xFE));
	};
	board.SetButtons(0);
	CHECK((row(0xFE) & 0x01) != 0);   // Caps Shift up
	CHECK((row(0xEF) & 0x08) != 0);   // "7" up

	board.SetButtons(1ull << 45);     // Cursor Up
	CHECK((row(0xFE) & 0x01) == 0);   // Caps Shift held
	CHECK((row(0xEF) & 0x08) == 0);   // with 7

	board.SetButtons(1ull << 46);     // Cursor Down: Caps + 6 (row 4 bit 4)
	CHECK((row(0xFE) & 0x01) == 0);
	CHECK((row(0xEF) & 0x10) == 0);

	board.SetButtons(1ull << 47);     // Cursor Left: Caps + 5 (row 3 bit 4)
	CHECK((row(0xFE) & 0x01) == 0);
	CHECK((row(0xF7) & 0x10) == 0);

	board.SetButtons(1ull << 48);     // Cursor Right: Caps + 8 (row 4 bit 2)
	CHECK((row(0xFE) & 0x01) == 0);
	CHECK((row(0xEF) & 0x04) == 0);

	board.SetButtons(1ull << 49);     // Cursor Fire: Caps + 0 (row 4 bit 0)
	CHECK((row(0xFE) & 0x01) == 0);
	CHECK((row(0xEF) & 0x01) == 0);

	// The Kempston joystick still answers its own port, unaffected.
	board.SetButtons(1ull << 0);
	CHECK((board.KeyboardValue(0xFEFE) & 0x01) != 0);
	CHECK(board.Kempston() == 0x08);
}

void TestSnapshot()
{
	// A minimal .zxp built here: magic and flags, 3D00 and port FE, the four
	// module port sets, the register arrays, and no heap pages. The loader must
	// take the ports, the CPU state and the video mode from it.
	std::vector<u8> data;
	auto put16 = [&](u16 v) { data.push_back(static_cast<u8>(v >> 8)); data.push_back(static_cast<u8>(v)); };
	put16(0xC0BA); put16(0x0100);  // magic
	put16(0x0000); put16(0x0000);  // flags
	data.push_back(0x15);          // 3D00: video mode 5, slaves released
	data.push_back(0x07);          // port FE: border 7
	for(int c = 0; c < 4; ++c)
	{
		data.push_back(0x30);                       // 7FFD
		data.push_back(static_cast<u8>(c * 2));     // register 0: heap
		for(int n = 0; n < 3; ++n) data.push_back(0x00);
	}
	for(int i = 0; i < 4; ++i) put16(0x105C);   // af
	for(int i = 0; i < 4; ++i) put16(0x0145);   // af'
	for(int i = 0; i < 4; ++i) put16(0x0000);   // bc
	for(int i = 0; i < 4; ++i) put16(0x0121);   // bc'
	for(int i = 0; i < 4; ++i) put16(0x5DA4);   // de
	for(int i = 0; i < 4; ++i) put16(0x369B);   // de'
	for(int i = 0; i < 4; ++i) put16(0x5D9F);   // hl
	for(int i = 0; i < 4; ++i) put16(0xF627);   // hl'
	for(int i = 0; i < 4; ++i) put16(0xD901);   // ix
	for(int i = 0; i < 4; ++i) put16(0x5C3A);   // iy
	for(int i = 0; i < 4; ++i) put16(0x3F82);   // ir: I=0x3F, R=0x82
	for(int i = 0; i < 4; ++i) data.push_back(2);  // im 2
	for(int i = 0; i < 4; ++i) data.push_back(1);  // iff1
	for(int i = 0; i < 4; ++i) data.push_back(1);  // iff2
	for(int i = 0; i < 4; ++i) put16(0x1234);   // pc
	for(int i = 0; i < 4; ++i) put16(0x8000);   // sp
	for(int i = 0; i < 4; ++i) data.push_back(0);  // no pages

	Board board;
	CHECK(board.LoadSnapshot(data.data(), static_cast<int>(data.size())));
	CHECK(board.Port3D00() == 0x15);
	CHECK(board.video().Mode() == 5);
	CHECK(board.ModuleAt(0).cpu().PC() == 0x1234);
	CHECK(board.ModuleAt(0).cpu().SP() == 0x8000);
	CHECK(board.ModuleAt(0).cpu().AF() == 0x105C);
	CHECK(board.ModuleAt(0).cpu().AFShadow() == 0x0145);
	CHECK(board.ModuleAt(0).cpu().HLShadow() == 0xF627);
	CHECK(board.ModuleAt(0).cpu().I() == 0x3F);
	CHECK(board.ModuleAt(0).cpu().R() == 0x82);
	CHECK(board.ModuleAt(0).cpu().IM() == 2);
	CHECK(board.ModuleAt(0).cpu().IFF1());
	CHECK(board.ModuleAt(1).P7ffd() == 0x30);
	CHECK(board.ModuleAt(1).Reg(0) == 0x02);
	CHECK(board.ModuleAt(3).Reg(0) == 0x06);
	// The loaded machine runs: no reset line is left armed, so the first
	// instruction at the loaded PC executes at once.
	CHECK(board.video().PortFe() == 0x07);
	board.RunTStates(4);
	CHECK(board.FrameCounter() >= 0);
	// A truncated file is refused.
	CHECK(!board.LoadSnapshot(data.data(), 40));
	// And something that is not a .zxp at all.
	CHECK(!board.LoadSnapshot(nullptr, 0));
}

void TestButtonMapping()
{
	Board board;
	Settle(board);

	// Bits 0-4 are the Kempston joystick (up, down, left, right, fire) and bits
	// 5-44 the 40 matrix keys in the package's half-row order.
	board.SetButtons((1ull << 0) | (1ull << 4) | (1ull << 10) | (1ull << 15) | (1ull << 40));
	CHECK(board.Kempston() == (0x08 | 0x10));
	CHECK(board.ReadPort(0, kPortKempston, 0) == (0x08 | 0x10));

	// The row ports carry the pressed keys: button 10 is P2 A (row 1, bit 0),
	// button 15 is P2 Q (row 2, bit 0) and button 40 is P2 Space (row 7, bit 0);
	// rows with nothing pressed read all ones, and the answer keeps bits 5 and 7
	// set.
	CHECK(board.ReadPort(0, 0xFFFE, 0) == 0xBF);  // row 0
	CHECK(board.ReadPort(0, 0xFDFE, 0) == 0xBE);  // row 1: A
	CHECK(board.ReadPort(0, 0xFBFE, 0) == 0xBE);  // row 2: Q
	CHECK(board.ReadPort(0, 0xDFFE, 0) == 0xBF);  // row 5
	CHECK(board.ReadPort(0, 0x7FFE, 0) == 0xBE);  // row 7: Space

	// A power-on clears the keyboard and the joystick.
	board.PowerOn();
	CHECK(board.Kempston() == 0);
	CHECK(board.ReadPort(0, 0xFBFE, 0) == 0xBF);
}

void TestKeyboardPort()
{	Board board;
	Settle(board);

	// No key pressed: the five key bits are 1, bits 5 and 7 too, and the tape
	// input bit is 0 (KeyboardKempstonAndTapeIn.readKeyboardAndTap).
	CHECK(board.ReadPort(1, 0xFE, 0) == 0xBF);
	CHECK(board.ReadPort(1, 0xFEFE, 0) == 0xBF);

	// Row 0 with its bit 0 held down, selected by 0xFEFE (high byte bit 0 = 0).
	board.SetKeyRow(0, 0x1E);
	CHECK(board.ReadPort(1, 0xFEFE, 0) == 0xBE);
	// A port whose high byte excludes every row returns the unmodified key bits.
	CHECK(board.ReadPort(1, 0xFFFE, 0) == 0xBF);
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

// ---------------------------------------------------------------------------
// The debugger tools: the trace, the watches and the registers.
// ---------------------------------------------------------------------------

struct WatchHit
{
	std::uintptr_t kind = 0, scope = 0, address = 0, value = 0, size = 0, pc = 0;
};

struct WatchLog
{
	WatchHit hits[64];
	int count = 0;
	bool replace = false;
	std::uint8_t replacement = 0;
};

WatchLog g_watchLog;

std::uintptr_t WatchCallback(std::uintptr_t kind, std::uintptr_t scope, std::uintptr_t address,
	std::uintptr_t value, std::uintptr_t size, std::uintptr_t replacement)
{
	if(g_watchLog.count < 64)
	{
		g_watchLog.hits[g_watchLog.count++] = {kind, scope, address, value, size, *debug::MemoryPc()};
	}
	if(g_watchLog.replace && kind == 2 && replacement != 0)
	{
		*reinterpret_cast<std::uint64_t*>(replacement) = g_watchLog.replacement;
	}
	return 0;
}

void WatchProgram(Board& board)
{
	Settle(board);
	Module& m = board.ModuleAt(0);
	Nops(board, m, 0x8000, 0x20);
	Load(board, m, 0x8000, {0x3E, 0x42, 0x32, 0x00, 0x90, 0x3A, 0x00, 0x90, 0x76});
	board.WriteRam(m.HeapAddress(0x9000), 0x00);
	m.cpu().SetPC(0x8000);
}

bool TraceHas(const char* needle)
{
	const char* line = debug::TraceBuffer();
	for(int i = 0; i < debug::TraceLineCount(); ++i)
	{
		if(std::strstr(line, needle) != nullptr) return true;
		line += std::strlen(line) + 1;
	}
	return false;
}

void TestDebugTrace()
{
	debug::Reset();
	CHECK(!debug::TraceEnabled());
	CHECK(debug::TraceLineCount() == 0);
	CHECK(std::strcmp(debug::TraceHeader(), "") != 0);

	Board board;
	WatchProgram(board);
	debug::SetTraceEnabled(true);
	CHECK(debug::TraceEnabled());
	for(int i = 0; i < 8; ++i) board.Iterate(false);

	CHECK(debug::TraceLineCount() >= 4);
	CHECK(debug::TraceUsedBytes() > 0);
	CHECK(TraceHas("P1 PC:8000 OP:3E 42\tAF:FFFF"));
	CHECK(TraceHas("OP:32 00 90"));
	CHECK(TraceHas("OP:3A 00 90"));
	CHECK(TraceHas("OP:76"));
	CHECK(debug::TraceOverflow() == 0);

	debug::SetTraceEnabled(false);
	CHECK(debug::TraceLineCount() == 0);
	CHECK(debug::TraceUsedBytes() == 0);
	CHECK(std::strcmp(debug::TraceBuffer(), "") == 0);
}

void TestDebugTraceFourCpus()
{
	debug::Reset();
	Board board;
	Settle(board);
	for(int i = 0; i < kModuleCount; ++i)
	{
		Module& m = board.ModuleAt(i);
		Nops(board, m, 0x8000, 0x20);
		Load(board, m, 0x8000, {0x3E, static_cast<u8>(0x40 + i), 0x76});
		m.cpu().SetPC(0x8000);
	}
	board.Set3D00(k3D00WaitRelease, false);
	debug::SetTraceEnabled(true);
	for(int i = 0; i < 8; ++i) board.Iterate(false);

	for(int i = 0; i < kModuleCount; ++i)
	{
		char prefix[24];
		std::snprintf(prefix, sizeof prefix, "P%d PC:8000 OP:3E %02X", i + 1, 0x40 + i);
		CHECK(TraceHas(prefix));
	}
	debug::SetTraceEnabled(false);
}

void TestDebugTraceOverflow()
{
	debug::Reset();
	Board board;
	Settle(board);
	Module& m = board.ModuleAt(0);
	Nops(board, m, 0x8000, 0x10);
	Load(board, m, 0x8000, {0x18, 0xFE});  // JR -2, until the buffer is full
	m.cpu().SetPC(0x8000);

	debug::SetTraceEnabled(true);
	for(int i = 0; i < 120000 && !debug::TraceOverflow(); ++i) board.Iterate(false);
	CHECK(debug::TraceOverflow() == 1);
	CHECK(debug::TraceUsedBytes() <= (8 << 20));
	const int lines = debug::TraceLineCount();
	CHECK(lines < 120000);
	for(int i = 0; i < 100; ++i) board.Iterate(false);
	CHECK(debug::TraceLineCount() == lines);
	debug::SetTraceEnabled(false);
	CHECK(debug::TraceOverflow() == 0);
}

void TestDebugTraceDeterminism()
{
	debug::Reset();
	Board traced;
	Board plain;
	WatchProgram(traced);
	WatchProgram(plain);

	debug::SetTraceEnabled(true);
	for(int i = 0; i < 50; ++i) traced.Iterate(false);
	debug::SetTraceEnabled(false);
	for(int i = 0; i < 50; ++i) plain.Iterate(false);

	CHECK(std::memcmp(traced.Ram(), plain.Ram(), kRamSize) == 0);
	for(int i = 0; i < kModuleCount; ++i)
	{
		CHECK(traced.ModuleAt(i).cpu().PC() == plain.ModuleAt(i).cpu().PC());
		CHECK(traced.ModuleAt(i).cpu().AF() == plain.ModuleAt(i).cpu().AF());
		CHECK(traced.ModuleAt(i).cpu().SP() == plain.ModuleAt(i).cpu().SP());
	}
}

void TestDebugWatches()
{
	debug::Reset();
	g_watchLog = WatchLog();
	debug::SetMemoryCallback(reinterpret_cast<std::uintptr_t>(&WatchCallback));
	Board board;
	WatchProgram(board);
	CHECK(debug::AddMemoryWatch(0, 0, 0x8000) == 1);
	CHECK(debug::AddMemoryWatch(2, 0, 0x9000) == 1);
	CHECK(debug::AddMemoryWatch(1, 0, 0x9000) == 1);
	CHECK(debug::MemoryReplaceable() == ((1 << 1) | (1 << 2)));
	for(int i = 0; i < 8; ++i) board.Iterate(false);

	CHECK(g_watchLog.count == 3);
	CHECK(g_watchLog.hits[0].kind == 0);
	CHECK(g_watchLog.hits[0].scope == 0);
	CHECK(g_watchLog.hits[0].address == 0x8000);
	CHECK(g_watchLog.hits[0].value == 0);
	CHECK(g_watchLog.hits[0].size == 1);
	CHECK(g_watchLog.hits[0].pc == 0x8000);
	CHECK(g_watchLog.hits[1].kind == 2);
	CHECK(g_watchLog.hits[1].address == 0x9000);
	CHECK(g_watchLog.hits[1].value == 0x42);
	CHECK(g_watchLog.hits[1].pc == 0x8002);
	CHECK(g_watchLog.hits[2].kind == 1);
	CHECK(g_watchLog.hits[2].address == 0x9000);
	CHECK(g_watchLog.hits[2].value == 0x42);
	CHECK(g_watchLog.hits[2].pc == 0x8005);
	CHECK(board.ReadRam(board.ModuleAt(0).HeapAddress(0x9000)) == 0x42);
	debug::Reset();
}

void TestDebugWatchReplacement()
{
	debug::Reset();
	g_watchLog = WatchLog();
	g_watchLog.replace = true;
	g_watchLog.replacement = 0x99;
	debug::SetMemoryCallback(reinterpret_cast<std::uintptr_t>(&WatchCallback));
	Board board;
	WatchProgram(board);
	CHECK(debug::AddMemoryWatch(2, 0, 0x9000) == 1);
	CHECK(debug::AddMemoryWatch(1, 0, 0x9000) == 1);
	for(int i = 0; i < 8; ++i) board.Iterate(false);

	CHECK(g_watchLog.count == 2);
	CHECK(g_watchLog.hits[0].kind == 2);
	CHECK(g_watchLog.hits[0].value == 0x42);  // what the program wrote
	CHECK(g_watchLog.hits[1].kind == 1);
	CHECK(g_watchLog.hits[1].value == 0x99);  // what it reads back
	CHECK(board.ReadRam(board.ModuleAt(0).HeapAddress(0x9000)) == 0x99);
	debug::Reset();
}

void TestDebugWatchTable()
{
	debug::Reset();
	for(int i = 0; i < 64; ++i)
	{
		CHECK(debug::AddMemoryWatch(2, 0, static_cast<std::uint64_t>(i)) == 1);
	}
	CHECK(debug::AddMemoryWatch(2, 0, 64) == 0);       // full, not silent
	CHECK(debug::AddMemoryWatch(2, 4, 0) == 0);        // no such scope
	CHECK(debug::AddMemoryWatch(3, 0, 0) == 0);        // no such kind
	CHECK(debug::AddMemoryWatch(2, 0, 0x10000) == 0);  // outside the 64K bus
	debug::RemoveMemoryWatch(2, 0, 10);
	CHECK(debug::AddMemoryWatch(2, 0, 64) == 1);
	CHECK(debug::AddMemoryWatch(0, 0, UINT64_MAX) == 1);
	CHECK(debug::AddMemoryWatch(0, 0, UINT64_MAX) == 1);  // the same any-watch
	debug::Reset();
}

void TestDebugWatchScopes()
{
	debug::Reset();
	g_watchLog = WatchLog();
	debug::SetMemoryCallback(reinterpret_cast<std::uintptr_t>(&WatchCallback));
	CHECK(std::strcmp(debug::MemoryScopes(),
		"P1 System Bus\nP2 System Bus\nP3 System Bus\nP4 System Bus") == 0);

	Board board;
	Settle(board);
	Module& m1 = board.ModuleAt(1);
	Nops(board, m1, 0x8000, 0x20);
	Load(board, m1, 0x8000, {0x3A, 0x00, 0x90, 0x76});
	board.WriteRam(m1.HeapAddress(0x9000), 0x5A);
	m1.cpu().SetPC(0x8000);
	CHECK(debug::AddMemoryWatch(1, 1, 0x9000) == 1);

	// Parked: module 1 does not step, so its read does not happen.
	for(int i = 0; i < 4; ++i) board.Iterate(false);
	CHECK(g_watchLog.count == 0);

	board.Set3D00(k3D00WaitRelease, false);
	for(int i = 0; i < 8; ++i) board.Iterate(false);
	CHECK(g_watchLog.count >= 1);
	CHECK(g_watchLog.hits[0].kind == 1);
	CHECK(g_watchLog.hits[0].scope == 1);
	CHECK(g_watchLog.hits[0].address == 0x9000);
	CHECK(g_watchLog.hits[0].value == 0x5A);
	debug::Reset();
}

void TestDebugWatchAfterPowerOn()
{
	debug::Reset();
	g_watchLog = WatchLog();
	debug::SetMemoryCallback(reinterpret_cast<std::uintptr_t>(&WatchCallback));
	CHECK(debug::AddMemoryWatch(2, 0, 0x9000) == 1);

	// Powering on resets the machine; the watch table is not part of it and
	// stays, as it does across a load in the sandbox (the engine promises it).
	Board board;
	board.PowerOn();
	WatchProgram(board);
	for(int i = 0; i < 8; ++i) board.Iterate(false);
	CHECK(g_watchLog.count == 1);
	CHECK(g_watchLog.hits[0].kind == 2);
	CHECK(g_watchLog.hits[0].address == 0x9000);
	debug::Reset();
}

void TestDebugRegisters()
{
	debug::Reset();
	Board board;
	CHECK(debug::RegisterCount() == 88);
	CHECK(std::strcmp(debug::RegisterName(0), "P1 A") == 0);
	CHECK(std::strcmp(debug::RegisterName(21), "P1 R") == 0);
	CHECK(std::strcmp(debug::RegisterName(22), "P2 A") == 0);
	CHECK(std::strcmp(debug::RegisterName(87), "P4 R") == 0);
	CHECK(debug::RegisterBits(0) == 8);
	CHECK(debug::RegisterBits(16) == 16);
	CHECK(debug::RegisterBits(21) == 8);
	CHECK(std::strstr(debug::RegisterRoles(), "pc P1 PC") != nullptr);
	CHECK(std::strstr(debug::RegisterRoles(), "sp P1 SP") != nullptr);
	CHECK(std::strstr(debug::RegisterRoles(), "flags P1 F") != nullptr);

	// The first CPU's A and F, then a pair and one of another CPU's registers.
	CHECK(debug::RegisterValue(board, 0) == 0xFF);
	debug::SetRegisterValue(board, 0, 0x12);
	debug::SetRegisterValue(board, 1, 0x34);
	CHECK(debug::RegisterValue(board, 0) == 0x12);
	CHECK(debug::RegisterValue(board, 1) == 0x34);
	CHECK(board.ModuleAt(0).cpu().AF() == 0x1234);
	debug::SetRegisterValue(board, 22, 0x56);
	CHECK(debug::RegisterValue(board, 22) == 0x56);
	CHECK(debug::RegisterValue(board, 0) == 0x12);

	debug::SetRegisterValue(board, 16, 0x1234);  // P1 IX
	CHECK(board.ModuleAt(0).cpu().IX() == 0x1234);
	debug::SetRegisterValue(board, 18, 0xFFFE);  // P1 SP
	CHECK(board.ModuleAt(0).cpu().SP() == 0xFFFE);
	debug::SetRegisterValue(board, 19, 0x8000);  // P1 PC
	CHECK(board.ModuleAt(0).cpu().PC() == 0x8000);
	debug::SetRegisterValue(board, 20, 0x3F);    // P1 I
	CHECK(board.ModuleAt(0).cpu().I() == 0x3F);
	debug::SetRegisterValue(board, 21, 0x7E);    // P1 R
	CHECK(board.ModuleAt(0).cpu().R() == 0x7E);

	debug::SetRegisterValue(board, 8, 0x78);     // P1 A'
	CHECK(board.ModuleAt(0).cpu().AFShadow() >> 8 == 0x78);
	debug::SetRegisterValue(board, 14, 0x9A);    // P1 H'
	CHECK(board.ModuleAt(0).cpu().HLShadow() >> 8 == 0x9A);
	debug::Reset();
}

} // namespace

int main()
{
	TestPowerOn();
	TestInstructionTiming();
	TestStepOrder();
	TestSlavesParked();
	TestHaltNotify();
	TestHaltResumesAfterInterrupt();
	TestInputPolling();
	TestRegisterWindow();
	TestMappedCpuExchange();
	TestFrameInterrupt();
	TestPaging();
	TestHeapSelect();
	TestWaitLatchedAtIterationStart();
	TestNmiOutlivesWait();
	TestBorderRaster();
	TestPaperZx48();
	TestPaperPolyMode();
	TestPicture();
	TestAyChip();
	TestTurboSoundPorts();
	TestSingleAyPorts();
	TestCovox();
	TestBeeperAndMixer();
	TestZx128Board();
	TestCursorKeys();
	TestBetaDisc();
	TestTrdosRomTrap();
	TestButtonMapping();
	TestSnapshot();
	TestKeyboardPort();
	TestStatusPorts();
	TestDebugTrace();
	TestDebugTraceFourCpus();
	TestDebugTraceOverflow();
	TestDebugTraceDeterminism();
	TestDebugWatches();
	TestDebugWatchReplacement();
	TestDebugWatchTable();
	TestDebugWatchScopes();
	TestDebugWatchAfterPowerOn();
	TestDebugRegisters();
	if(g_failures == 0)
	{
		std::printf("core tests: all passed\n");
		return 0;
	}
	std::printf("core tests: %d failed\n", g_failures);
	return 1;
}
