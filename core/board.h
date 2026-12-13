/* core/board.h - the ZX-Poly board: the 512K RAM, the four modules, and the
 * scheduler that steps them.
 *
 * The structure follows the Java reference (Motherboard.java, ZxPolyModule.java)
 * closely enough to be read beside it:
 *
 *   - the 512K RAM is 8 heaps of 64K; a module's register 0 selects the heap it
 *     works in, and its four 16K banks map that heap at 0x0000 (RAM or ROM),
 *     0x4000 (heap page 5), 0x8000 (heap page 2) and 0xC000 (the page 7FFD
 *     selects);
 *   - one iteration steps all four CPUs once, in the reference's own order for
 *     the frame counter's low two bits (not a rotation: see kStepOrder in
 *     board.cpp), and the frame counter advances by the master's instruction
 *     length (the slaves do not gate the clock);
 *   - the slaves' wait line is taken before the iteration's steps, so a 3D00
 *     write by the master inside an iteration reaches them in the next one;
 *   - a frame is kFrameTStates of the master's time, after which the interrupt
 *     is delivered for one iteration, exactly as the reference's 20 ms tick
 *     delivers it once per tick.
 *
 * The reference drives that tick from a wall clock. Here the frame is counted
 * in T-states: same machine, one fewer source of nondeterminism. What the
 * reference's host timer used to decide (where inside an instruction the tick
 * lands) no longer exists, so the interrupt arrives at an instruction boundary.
 */
#pragma once

#include <cstdio>
#include <memory>

#include "cpu.h"
#include "sound.h"
#include "trdos.h"
#include "video.h"
#include "zxp.h"

namespace zxpoly
{

class Board;
class Module;

// One module's memory: the four banks described above, pointing straight into
// the board's 512K. eMemory::Read reads through the bank table, so the mapping
// is a table of four pointers that Remap() keeps current.
//
// The memory handler is where the platform's per-access rules live:
//   - the register window: after a local reset, the first three memory reads
//     after an M1 at address 0 return the module's registers 1, 2 and 3 (the
//     reference's readMemory does this), which is how a module is told its
//     role;
//   - writes: a module can have its memory writing disabled, and the ROM
//     window is writable only with 7FFD's RAM/ROM bit while 3D00 is unlocked.
class ModuleMemory final : public eMemory, public xZ80::eZ80::eHandlerMemory
{
public:
	ModuleMemory(Board& board, int index);

	// Rebuild the four bank pointers from the module's heap and 7FFD.
	void Update(int heap_offset, u8 p7ffd, bool trdos_active = false);

	byte Z80_MemRead(word addr, byte value, int t) override;
	bool Z80_MemWrite(word addr, byte* value, int t) override;
	void Z80_M1(word pc) override;
	// Fetch calls this before every opcode or operand read, so a data read at
	// the byte the CPU is about to fetch is not mistaken for one.
	void Z80_Fetch(word addr) override;

private:
	Board& board_;
	int index_;
	bool fetching_ = false;
};

// The device that answers the module's port writes. eZ80 sends every write to
// eDevices, so one device per module forwards them to the board with the
// module that wrote them (the reference passes exactly that to writeIo).
class ModulePortDevice final : public eDevice
{
public:
	explicit ModulePortDevice(Module& module) : module_(module) {}

	static eDeviceId Id() { return D_KEYBOARD; }
	dword IoNeed() const override { return ION_WRITE; }
	bool IoWrite(word port) const override { return true; }
	void IoWrite(word port, byte v, int tact) override;

private:
	Module& module_;
};

// Port reads come back through eHandlerIo, where the module index is known
// without a side channel.
class ModuleIoAdapter final : public xZ80::eZ80::eHandlerIo
{
public:
	explicit ModuleIoAdapter(Module& module) : module_(module) {}

	byte Z80_IoRead(word port, int tact) override;

private:
	Module& module_;
};

// One of the four CPUs, with its memory, its registers and its lines.
class Module final
{
public:
	Module(Board& board, int index);
	~Module();

	Module(const Module&) = delete;
	Module& operator=(const Module&) = delete;

	Board& board() { return board_; }
	const Board& board() const { return board_; }
	int index() const { return index_; }

	Cpu& cpu() { return *cpu_; }
	const Cpu& cpu() const { return *cpu_; }
	ModuleMemory& memory() { return memory_; }

	// ZxPolyModule.setStateForSystemReset: a system reset gives the module its
	// heap (register 0 = index * 2), clears 7FFD, and holds the CPU in reset for
	// three iterations. Called by the board when its reset line is asserted.
	void SystemReset();

	// Asserted by the board or by another module's port write.
	void PrepareLocalReset();
	void PrepareLocalInt() { local_int_ = true; }
	void PrepareLocalNmi() { local_nmi_ = true; }
	/** ZxPolyModule.preStep's prepareWaitSignal: the board computes the slave
	 * wait line once per iteration, before any module steps, so a 3D00 write by
	 * the master during the iteration is seen by the slaves only in the next
	 * one. */
	void PrepareWaitSignal(bool board_slave_wait)
	{
		wait_signal_ = stop_address_wait_ || (index_ != 0 && board_slave_wait);
	}
	bool StopAddressWait() const { return stop_address_wait_; }
	u16 LastM1Address() const { return last_m1_address_; }

	/** ZxPolyModule.trdosRomActive: set by the M1 fetch trap - the TR-DOS ROM
	 * is paged in while the program runs inside it. */
	bool TrdosActive() const { return trdos_active_; }

	// The internal lines and counters, for the boot trace.
	int NmiCounter() const { return nmi_counter_; }
	int IntCounter() const { return int_counter_; }
	bool LocalNmi() const { return local_nmi_; }
	bool WaitSignal() const { return wait_signal_; }
	int RegisterReadingCounter() const { return register_reading_counter_; }
	bool ActiveRegisterReading() const { return active_register_reading_; }
	int LocalResetCounter() const { return local_reset_counter_; }

	// One instruction, with the board's common lines. Returns true when this
	// step entered HALT (the reference's halt-detection edge).
	bool Step(bool signal_reset, bool common_int, bool common_nmi);

	int LastSpent() const { return last_spent_; }

	// The reference's Z80 fetches each prefix as a step of its own, and the
	// sound chips are driven by the master's *steps*, so a prefixed instruction
	// reaches them in pieces (4 T-states a prefix, then the rest). The board
	// uses these for module 0; other modules always report one piece.
	int StepSplitCount() const { return split_count_; }
	int StepSplit(int index) const { return split_[index]; }

	/** A snapshot's module ports (7FFD and registers 0..3), set the way the
	 * reference's fillPortByValues does: raw values, the memory mapping
	 * refreshed, and no reset or interrupt pending. */
	void LoadSnapshotPorts(const u8* ports);

	// ---- the module's written registers and paging
	u8 Reg(int n) const { return regs_[n]; }
	u8 P7ffd() const { return p7ffd_; }
	void Set7FFD(u8 value, bool force = false);
	int HeapOffset() const { return (regs_[0] & kReg0HeapMask) * 0x10000; }
	u16 StopAddress() const { return static_cast<u16>(regs_[2] | (regs_[3] << 8)); }

	// The heap address a ZX address maps to (ZxPolyModule.ramOffset2HeapAddress).
	// The reference's array is 512K and its last two heaps would run past it;
	// the address is masked into the array, which is only reachable from a
	// register 0 the platform's own code never writes.
	int HeapAddress(u16 addr) const;

	// ---- memory, through the CPU's hooks
	byte ReadMemoryByte(byte value);
	bool WriteMemoryByte(u16 addr, u8 value);
	void OnM1(u16 pc);

	// ---- ports, as the board dispatches them
	u8 ReadStatus3D00() const;
	u8 ReadStatusRegister() const;
	int ReadIoFrom(int reader, u16 port);
	void WriteIoFrom(int reader, u16 port, u8 value);

private:
	void Remap();
	u8 PeekByte(u16 addr) const;
	void BuildStepSplit(int prefixes);

	Board& board_;
	int index_;

	ModuleMemory memory_;
	eDevices devices_;
	std::unique_ptr<Cpu> cpu_;
	std::unique_ptr<ModuleIoAdapter> io_;

	u8 p7ffd_ = 0;
	u8 regs_[4] = {0, 0, 0, 0};
	bool trdos_active_ = false;

	bool local_int_ = false;
	bool local_nmi_ = false;
	int local_reset_counter_ = 0;
	int int_counter_ = -1;
	int nmi_counter_ = -1;
	int last_spent_ = 0;

	bool active_register_reading_ = false;
	int register_reading_counter_ = 0;
	bool stop_address_wait_ = false;
	bool wait_signal_ = false;
	u16 last_m1_address_ = 0;
	int split_[3] = {};
	int split_count_ = 0;
};

// The board.
class Board final
{
public:
	Board();
	~Board();

	Board(const Board&) = delete;
	Board& operator=(const Board&) = delete;

	// Fill RAM with the platform's power-on noise (a fixed sequence: the
	// reference draws it from an unseeded Random, which makes two runs of the
	// same game start differently) and reset.
	void PowerOn();

	void Reset();

	// The platform ROM: one 16K page, mirrored over the whole 0x0000 window.
	void LoadRom(const u8* data, int size);

	// One video frame: kFrameTStates of the master's time, then one iteration
	// with the interrupt line asserted.
	void RunFrame();
	// Whether anything polled the player during the frame that just ran: a read
	// of the keyboard port 0xFE or of the Kempston port 0x1F. A frame nobody
	// polled is what the frontend calls a lag frame. Cleared at the start of
	// RunFrame, so the answer covers one frame and its interrupt.
	bool InputRead() const { return input_read_; }
	// Run until the frame counter has advanced by at least tstates. No
	// interrupt: for tests and for bringing the machine to a known point.
	void RunTStates(int tstates);

	// One scheduler iteration: all four CPUs step once.
	void Iterate(bool int_triggered);

	int FrameCounter() const { return frame_counter_; }
	bool FlashActive() const { return flash_; }
	int IntCounter() const { return int_counter_; }

	u8* Ram() { return ram_; }
	const u8* Ram() const { return ram_; }
	const u8* Rom() const { return rom_; }

	Module& ModuleAt(int i) { return *modules_[i]; }
	const Module& ModuleAt(int i) const { return *modules_[i]; }
	Module& MutableModuleAt(int i) { return *modules_[i]; }

	int MappedCpu() const { return (port3d00_ >> k3D00MappedShift) & 3; }
	u8 Port3D00() const { return port3d00_; }
	bool Port3D00Locked() const { return (port3d00_ & k3D00Block) != 0; }
	bool SlaveWait() const { return (port3d00_ & k3D00WaitRelease) == 0; }
	void Set3D00(u8 value, bool force);

	Video& video() { return video_; }
	const Video& video() const { return video_; }

	Sound& sound() { return sound_; }
	const Sound& sound() const { return sound_; }

	/** The board's fit and display, from the project's settings: a Covox at
	 * port 0xFB, the TurboSound pair (else the single ZX-128 AY), the width of
	 * the picture's border, and the beta-disc (the TR-DOS ROM's chip). None of
	 * it is part of the machine's state, so it is set before PowerOn and
	 * survives a Reset. */
	void Configure(bool covox, bool turbo_sound, BorderWidth border, bool trdos = false);

	/** Motherboard's boardMode: the platform's own board (default), or a plain
	 * 128K Spectrum - one CPU, 128K of its own, the 7FFD banks and the 48/128/
	 * TR-DOS ROM pages - which is what a TR-DOS disk runs on. Set before
	 * PowerOn; it is not part of the machine's state. */
	void SetMode(BoardMode mode) { mode_ = mode; }
	BoardMode Mode() const { return mode_; }

	/** The TR-DOS ROM page (16K) and the disk in drive A. A machine given both
	 * powers on into TR-DOS: the 48K ROM selected and the entry point 0x3D00,
	 * where the M1 trap pages the TR-DOS ROM in. */
	bool LoadTrdosRom(const u8* data, int size);
	bool TrdosRomLoaded() const { return trdos_rom_loaded_; }
	const u8* TrdosRom() const { return rom_trdos_; }
	/** The 128 BASIC ROM page (16K). With the 48 page and the TR-DOS page this
	 * is the reference's three-page ROM set, which a ZX128 machine needs: page 0
	 * the 128 editor, page 1 the 48 BASIC, page 2 the TR-DOS ROM. */
	bool LoadRom128(const u8* data, int size);
	bool Rom128Loaded() const { return rom128_loaded_; }
	const u8* Rom128() const { return rom128_; }
	/** The whole set in one file, the way ZX-Poly loads its ROM
	 * (MainForm.loadRom's predefined image): three 16K pages in that order. */
	bool LoadRomSet(const u8* data, int size);
	bool InsertDisk(const u8* data, int size);
	BetaDisc& disk() { return disk_; }
	const BetaDisc& disk() const { return disk_; }

	/** The paper from the modules' current screen pages. RunFrame does this at
	 * the frame's end; a caller that changes the video mode afterwards (the
	 * differential harness) renders it again here. */
	void RenderPaper();

	// ---- snapshots (core/zxp.h): a .zxp applied to a powered-on machine.
	// Returns false when the bytes are not a .zxp.
	bool LoadSnapshot(const u8* data, int size);

	u8 ReadPort(int module, u16 port, int tact);
	void WritePort(int module, u16 port, u8 value, int tact);

	// ---- keyboard: the matrix port 0xFE reads (one byte per row, a 0 bit a
	// key held down). The input layer will fill it; a fresh machine has no key
	// pressed, so every row reads 0x1F.
	void SetKeyRow(int row, u8 bits) { key_rows_[row & 7] = bits; }
	u8 KeyboardValue(u16 port) const;

	// ---- input: the package's 50 buttons as one mask. Bits 0-4 are the Kempston
	// joystick (up, down, left, right, fire), bits 5-44 the 40 keys of the
	// keyboard matrix in the platform's half-row order, and bits 45-49 the
	// cursor keys controller, which is its own player in the package and reaches
	// the same matrix as Caps Shift held with 7/6/5/8 and 0.
	void SetButtons(u64 mask);
	u8 Kempston() const { return kempston_; }

	u8 ReadRam(int address) const { return ram_[address & (kRamSize - 1)]; }
	void WriteRam(int address, u8 value)
	{
		const int a = address & (kRamSize - 1);
		if(watch_addr_ >= 0 && a == watch_addr_)
		{
			const Module& m = *modules_[current_module_];
			std::printf("watch t=%d frame=%d module=%d addr=%05X value=%02X pc=%04X m1=%04X sp=%04X\n",
				frame_counter_, iteration_, current_module_, a, value, m.cpu().PC(),
				m.LastM1Address(), m.cpu().SP());
		}
		ram_[a] = value;
	}
	void WatchRam(int address) { watch_addr_ = address; }

	// ---- read trace: operand reads by instructions fetched in
	// [read_trace_lo_, read_trace_hi_], for capturing which addresses
	// a memory-walking loop (e.g. the driver unpacker at #DF13) reads.
	// Fetches are noted via NoteFetch; TraceRead is called from
	// ModuleMemory::Z80_MemRead for non-fetch reads.
	void StartReadTrace(int lo, int hi, int max_count, int from_iter = 0)
	{
		read_trace_lo_ = lo;
		read_trace_hi_ = hi;
		read_trace_left_ = max_count;
		read_trace_from_ = from_iter;
		read_last_fetch_ = -1;
	}
	void StopReadTrace() { read_trace_left_ = 0; }
	bool ReadTraceOn() const { return read_trace_left_ > 0; }
	void NoteFetch(int pc) { read_last_fetch_ = pc; }
	void TraceRead(int module_index, int addr, u8 value)
	{
		if(read_trace_left_ <= 0) return;
		if(iteration_ < read_trace_from_) return;
		const int f = read_last_fetch_;
		if(f < read_trace_lo_ || f > read_trace_hi_) return;
		const Module& m = *modules_[module_index];
		std::printf("rd frame=%d it=%d pc=%04X addr=%04X val=%02X heap=%05X pag=%02X\n",
			frame_counter_, iteration_, f, addr & 0xFFFF, value,
			m.HeapAddress(static_cast<u16>(addr)), m.P7ffd());
		--read_trace_left_;
	}

	// ---- test trace: the step order of the last iterations, oldest first, each
	// packed as four 2-bit module indices, first stepper in the lowest bits
	void StartTrace() { trace_len_ = 0; trace_on_ = true; }
	void StopTrace() { trace_on_ = false; }
	const int* Trace() const { return trace_; }
	int TraceLength() const { return trace_len_; }

	// ---- port trace: the last accesses, oldest first, for a boot that does not
	// do what the reference's does. Off unless a test turns it on.
	struct PortRecord
	{
		u16 port;
		u8 value;
		u8 module;
		bool write;
	};
	void StartPortTrace(bool interesting_only = false)
	{
		port_log_len_ = 0;
		port_log_dropped_ = 0;
		port_trace_on_ = true;
		port_trace_filter_ = interesting_only;
		for(int i = 0; i < 0x10000; ++i) port_seen_[i] = 0;
	}
	void StopPortTrace() { port_trace_on_ = false; }
	const PortRecord* PortTrace() const { return port_log_; }
	int PortTraceLength() const { return port_log_len_; }
	int PortTraceDropped() const { return port_log_dropped_; }

	// ---- iteration trace: one line per scheduler iteration, in the same form
	// the boot oracle prints, so two runs can be diffed iteration by iteration.
	// A boot that agrees at frame boundaries but not here has a real difference,
	// not a frame-cut one.
	void StartIterationTrace(int from, int count)
	{
		iteration_ = 0;
		iter_trace_from_ = from;
		iter_trace_count_ = count;
	}
	/** Print every iteration whose frame counter falls in [from_t, to_t). */
	void StartIterationTraceRange(long long from_t, long long to_t)
	{
		iter_trace_t_from_ = from_t;
		iter_trace_t_to_ = to_t;
	}
	void StopIterationTrace()
	{
		iter_trace_from_ = -1;
		iter_trace_count_ = 0;
		iter_trace_t_from_ = -1;
		iter_trace_t_to_ = -1;
	}

private:
	void OnHaltDetected(int module);
	u8 ReadBusIo(int module, u16 port);
	void WriteBusIo(int module, u16 port, u8 value, int tact);
	void DeviceWrite(int reader, u16 port, u8 value);

	u8 ram_[kRamSize] = {};
	u8 rom_[kRomSize] = {};
	u8 rom128_[kRomSize] = {};
	u8 rom_trdos_[kRomSize] = {};
	bool rom128_loaded_ = false;
	bool trdos_rom_loaded_ = false;
	BoardMode mode_ = BoardMode::kZxPoly;
	BetaDisc disk_;
	std::unique_ptr<Module> modules_[kModuleCount];

	u8 port3d00_ = 0;
	u8 key_rows_[8] = {0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F};
	u8 kempston_ = 0;
	bool total_reset_ = false;
	int reset_counter_ = 0;
	bool local_reset_for_all_ = false;
	bool common_nmi_ = false;

	int frame_counter_ = 0;
	int int_counter_ = 0;
	bool flash_ = false;
	bool input_read_ = false;
	int watch_addr_ = -1;
	int read_trace_lo_ = -1;
	int read_trace_hi_ = -1;
	int read_trace_left_ = 0;
	int read_trace_from_ = 0;
	int read_last_fetch_ = -1;
	int current_module_ = 0;

	int trace_[256] = {};
	int trace_len_ = 0;
	bool trace_on_ = false;

	PortRecord port_log_[512] = {};
	int port_log_len_ = 0;
	int port_log_dropped_ = 0;
	bool port_trace_on_ = false;
	bool port_trace_filter_ = false;
	u8 port_seen_[0x10000] = {};

	int iteration_ = 0;
	int iter_trace_from_ = -1;
	int iter_trace_count_ = 0;
	long long iter_trace_t_from_ = -1;
	long long iter_trace_t_to_ = -1;

	void RecordPort(int module, u16 port, u8 value, bool write);
	void TraceIteration();

	Video video_;
	Sound sound_;
};

} // namespace zxpoly
