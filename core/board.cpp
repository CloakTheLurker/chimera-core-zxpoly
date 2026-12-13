/* core/board.cpp - see board.h. */

#include "board.h"

#include <cstdio>
#include <cstring>

#include "debug.h"

namespace zxpoly
{

namespace
{

// ZxPolyModule.packAddress: the six address bits the status port is formed from.
u8 PackAddress(u16 address)
{
	return static_cast<u8>(((address >> 1) & 0x1) | ((address >> 1) & 0x2)
		| ((address >> 5) & 0x4) | ((address >> 8) & 0x8)
		| ((address >> 10) & 0x10) | ((address >> 9) & 0x20));
}

} // namespace

// ---------------------------------------------------------------------------
// ModuleMemory
// ---------------------------------------------------------------------------

ModuleMemory::ModuleMemory(Board& board, int index) : board_(board), index_(index)
{
	memory = board_.Ram();  // eMemory's base; the reads go through the bank table
	Update(0, 0);
}

void ModuleMemory::Update(int heap_offset, u8 p7ffd, bool trdos_active)
{
	u8* ram = board_.Ram();
	// The reference maps a module's four banks to these offsets in its 512K
	// array (ZxPolyModule.ramOffset2HeapAddress). Several of them are outside
	// the module's own 64K heap on purpose: bank 1 is "heap page 5", which is
	// two heaps up.
	auto page = [&](int offset) -> byte*
	{
		const int address = (heap_offset + offset) & (kRamSize - 1);
		return ram + (address & ~(kPageSize - 1));
	};

	const bool ram_at_zero = (p7ffd & k7FFDRamRom) != 0;
	// The ROM window: the module's page, unless the TR-DOS ROM is paged in by
	// the M1 trap (ZxPolyModule.readMemoryAddress). A ZX128 machine has the two
	// BASIC pages the 7FFD's bit 4 selects between.
	const u8* rom_page = board_.Rom();
	if(trdos_active && board_.TrdosRomLoaded())
	{
		rom_page = board_.TrdosRom();
	}
	else if(board_.Mode() == BoardMode::kZx128 && board_.Rom128Loaded()
		&& (p7ffd & k7FFD48Rom) == 0)
	{
		rom_page = board_.Rom128();
	}
	bank_read[0] = ram_at_zero ? page(0x0000) : const_cast<byte*>(rom_page);
	bank_write[0] = ram_at_zero ? page(0x0000) : nullptr;
	bank_read[1] = page(0x14000);
	bank_write[1] = page(0x14000);
	bank_read[2] = page(0x8000);
	bank_write[2] = page(0x8000);
	const int bank3 = (p7ffd & k7FFDPageMask) * kPageSize;
	bank_read[3] = page(bank3);
	bank_write[3] = page(bank3);
}

byte ModuleMemory::Z80_MemRead(word addr, byte value, int)
{
	// Fetch calls Z80_Fetch immediately before this, so the instruction's own
	// opcode bytes are told apart from data reads. An operand is read with
	// Read(pc++), so it lies between the first byte and the PC as it stands
	// now; debug::InstructionByte draws that line. The register window is
	// applied first: the trace and a read watch see the byte the CPU will use.
	const bool fetch = fetching_;
	fetching_ = false;
	Module& m = board_.MutableModuleAt(index_);
	const bool instruction = fetch
		|| debug::InstructionByte(index_, static_cast<u16>(addr), m.cpu().PC());
	byte read = m.ReadMemoryByte(value);
	if(board_.ReadTraceOn())
	{
		if(fetch) board_.NoteFetch(addr);
		else board_.TraceRead(index_, addr, value);
	}
	if(instruction)
	{
		debug::FetchByte(index_, read);
	}
	else
	{
		debug::ReadByte(index_, static_cast<u16>(addr), read);
	}
	return read;
}

bool ModuleMemory::Z80_MemWrite(word addr, byte* value, int)
{
	debug::WriteByte(index_, static_cast<u16>(addr), *value);
	board_.MutableModuleAt(index_).WriteMemoryByte(static_cast<u16>(addr), *value);
	return false;  // the module applied the platform's rules, not eMemory
}

void ModuleMemory::Z80_M1(word pc)
{
	board_.MutableModuleAt(index_).OnM1(static_cast<u16>(pc));
}

void ModuleMemory::Z80_Fetch(word)
{
	fetching_ = true;
}

// ---------------------------------------------------------------------------
// ModulePortDevice / ModuleIoAdapter
// ---------------------------------------------------------------------------

void ModulePortDevice::IoWrite(word port, byte v, int tact)
{
	module_.board().WritePort(module_.index(), static_cast<u16>(port), static_cast<u8>(v), tact);
}

byte ModuleIoAdapter::Z80_IoRead(word port, int tact)
{
	return module_.board().ReadPort(module_.index(), static_cast<u16>(port), tact);
}

// ---------------------------------------------------------------------------
// Module
// ---------------------------------------------------------------------------

Module::Module(Board& board, int index)
	: board_(board), index_(index), memory_(board, index), io_(new ModuleIoAdapter(*this))
{
	// eDevices looks up the ROM and the ULA when a CPU is constructed, so they
	// exist first. The reference has the same three per module: its ROM data,
	// its ULA, and the module itself as an IO device.
	devices_.Add(new eRom(&memory_));
	devices_.Add(new eUla(&memory_));
	devices_.Add(new ModulePortDevice(*this));
	devices_.Init();

	cpu_.reset(new Cpu(&memory_, &devices_, index));
	cpu_->AttachIo(io_.get());
	cpu_->HandlerMemory(&memory_);
	SystemReset();
}

Module::~Module() = default;

void Module::Remap()
{
	memory_.Update(HeapOffset(), p7ffd_, trdos_active_);
}

void Module::SystemReset()
{
	p7ffd_ = 0;
	for(int i = 0; i < 4; ++i) regs_[i] = (i == 0) ? static_cast<u8>(index_ << 1) : 0;
	trdos_active_ = false;
	int_counter_ = -1;
	nmi_counter_ = -1;
	register_reading_counter_ = 0;
	active_register_reading_ = false;
	local_reset_counter_ = 3;
	last_m1_address_ = 0;
	local_int_ = false;
	local_nmi_ = false;
	stop_address_wait_ = false;
	last_spent_ = 0;
	cpu_->ResetCpu();
	memory_.Update(HeapOffset(), p7ffd_, trdos_active_);
}

void Module::PrepareLocalReset()
{
	local_reset_counter_ = 3;
	register_reading_counter_ = 3;
	active_register_reading_ = false;
}

void Module::Set7FFD(u8 value, bool force)
{
	if(force || (p7ffd_ & k7FFDLock) == 0)
	{
		p7ffd_ = value;
		Remap();
	}
}

bool Module::Step(bool signal_reset, bool common_int, bool common_nmi)
{
	// The reset line: the board's, or this module's own for three iterations.
	bool reset_line = signal_reset;
	if(local_reset_counter_ > 0)
	{
		reset_line = true;
		--local_reset_counter_;
	}

	// ZxPolyModule.step: CPU0 has its own interrupt gate in 7FFD, the slaves
	// take the common interrupt only when 3D00 is locked, and never while the
	// register window is open.
	bool do_int;
	if(index_ == 0)
	{
		if(!board_.Port3D00Locked() && (p7ffd_ & k7FFDLock) == 0)
		{
			do_int = (p7ffd_ & k7FFDIntCpu0) == 0 && (common_int || local_int_);
		}
		else
		{
			do_int = common_int || local_int_;
		}
	}
	else
	{
		do_int = !active_register_reading_ && register_reading_counter_ <= 0
			&& ((board_.Port3D00Locked() && common_int) || local_int_);
	}
	local_int_ = false;

	const bool do_nmi = common_nmi || ((regs_[1] & kReg1DisableNmi) == 0 && local_nmi_);
	local_nmi_ = false;

	// The lines are held for a number of T-states, not for a step: this is the
	// reference's intTiStatesCounter/nmiTiStatesCounter.
	if(do_int && int_counter_ < 0) int_counter_ = kIntTStates;
	if(do_nmi && nmi_counter_ < 0) nmi_counter_ = kNmiTStates;

	Cpu::Signals signals;
	signals.reset = reset_line;
	signals.wait = wait_signal_;
	signals.int_line = int_counter_ >= 0;
	signals.nmi_line = nmi_counter_ >= 0;

	const bool was_halted = cpu_->Halted();

	// The debugging tools: an instruction boundary is where an execute watch
	// fires and a trace line starts. A wait, a reset or a halt cycle executes
	// nothing, so it is not one.
	const bool executes = !signals.reset && !signals.wait && !was_halted;
	const bool debugging = debug::Active();
	if(debugging && executes) debug::BeginInstruction(index_, cpu_->PC(), *cpu_);

	// The number of prefix bytes the instruction starts with, so the sound can
	// be stepped the way the reference steps the CPU: one step per prefix byte.
	// A peek is skipped while the register window is armed (its bytes are not
	// in memory) and when this step is a wait, a reset or a halt cycle.
	int prefixes = 0;
	if(index_ == 0 && executes && register_reading_counter_ == 0)
	{
		const u8 opcode = PeekByte(cpu_->PC());
		if(opcode == 0xDD || opcode == 0xFD)
		{
			prefixes = PeekByte(static_cast<u16>(cpu_->PC() + 1)) == 0xCB ? 2 : 1;
		}
		else if(opcode == 0xED || opcode == 0xCB)
		{
			prefixes = 1;
		}
	}

	last_spent_ = cpu_->StepOnce(signals);
	if(debugging && executes) debug::EndInstruction(index_);
	BuildStepSplit(prefixes);
	if(nmi_counter_ >= 0) nmi_counter_ -= last_spent_;
	if(int_counter_ >= 0) int_counter_ -= last_spent_;

	return cpu_->Halted() && !was_halted;
}

u8 Module::PeekByte(u16 addr) const
{
	// The byte the CPU would fetch: the ROM window, or the module's mapping.
	// This does not go through ReadMemoryByte, so it never consumes the register
	// window's bytes.
	if(addr < kPageSize && (p7ffd_ & k7FFDRamRom) == 0)
	{
		return board_.Rom()[addr & (kPageSize - 1)];
	}
	return board_.ReadRam(HeapAddress(addr));
}

void Module::BuildStepSplit(int prefixes)
{
	split_count_ = 0;
	int remaining = last_spent_;
	for(int i = 0; i < prefixes && remaining > 4; ++i)
	{
		split_[split_count_++] = 4;
		remaining -= 4;
	}
	if(remaining > 0) split_[split_count_++] = remaining;
}

void Module::LoadSnapshotPorts(const u8* ports)
{
	// ZxPolyModule.fillPortByValues, then the state a running machine has: no
	// reset steps, no register window, no interrupt or wait pending.
	p7ffd_ = ports[0];
	for(int n = 0; n < 4; ++n) regs_[n] = ports[1 + n];
	local_reset_counter_ = 0;
	register_reading_counter_ = 0;
	active_register_reading_ = false;
	stop_address_wait_ = false;
	wait_signal_ = false;
	int_counter_ = -1;
	nmi_counter_ = -1;
	local_int_ = false;
	local_nmi_ = false;
	last_m1_address_ = 0;
	last_spent_ = 0;
	split_count_ = 1;
	split_[0] = 0;
	memory_.Update(HeapOffset(), p7ffd_, trdos_active_);
}

int Module::HeapAddress(u16 addr) const
{
	int offset;
	switch((addr >> 14) & 3)
	{
	case 0: offset = 0x0000; break;
	case 1: offset = 0x14000; break;
	case 2: offset = 0x8000; break;
	default: offset = (p7ffd_ & k7FFDPageMask) * kPageSize; break;
	}
	return (HeapOffset() + offset + (addr & (kPageSize - 1))) & (kRamSize - 1);
}

byte Module::ReadMemoryByte(byte value)
{
	if(active_register_reading_)
	{
		const u8 result = regs_[4 - register_reading_counter_];
		if(--register_reading_counter_ == 0)
		{
			regs_[1] = regs_[2] = regs_[3] = 0;
			active_register_reading_ = false;
		}
		return result;
	}
	return value;
}

bool Module::WriteMemoryByte(u16 addr, u8 value)
{
	if(regs_[0] & kReg0MemWriteDisabled) return true;
	if(addr < kPageSize)
	{
		// The ROM window is RAM only with 7FFD's RAM/ROM bit and while 3D00 is
		// unlocked (ZxPolyModule.writeMemory).
		if(!board_.Port3D00Locked() && (p7ffd_ & k7FFDRamRom))
		{
			board_.WriteRam(HeapAddress(addr), value);
		}
		return true;
	}
	board_.WriteRam(HeapAddress(addr), value);
	return true;
}

void Module::OnM1(u16 pc)
{
	last_m1_address_ = pc;
	// The TR-DOS ROM trap (ZxPolyModule.readMemory): while the TR-DOS page is
	// in, it stays while the program runs below 0x4000; while it is out, it
	// comes in at the 48K ROM's 0x3D00 hook (the caller's RANDOMIZE USR 15616).
	if(board_.TrdosRomLoaded())
	{
		const bool was = trdos_active_;
		if(trdos_active_) trdos_active_ = (pc >> 8) < 0x40;
		else trdos_active_ = (p7ffd_ & k7FFD48Rom) != 0 && (pc >> 8) == 0x3D;
		if(trdos_active_ != was) memory_.Update(HeapOffset(), p7ffd_, trdos_active_);
	}
	if(!board_.Port3D00Locked() && register_reading_counter_ == 0)
	{
		stop_address_wait_ = pc != 0 && pc == StopAddress();
	}
	if(register_reading_counter_ > 0 && !active_register_reading_ && pc == 0)
	{
		active_register_reading_ = true;
	}
}

u8 Module::ReadStatus3D00() const
{
	const u8 reg0 = regs_[0];
	u8 result = static_cast<u8>(index_ & 3);
	result = static_cast<u8>(result | ((reg0 & kReg0HeapMask) << 5));
	if(index_ == board_.MappedCpu()) result = static_cast<u8>(result | k3D00ReadIoForCpu0);
	if(reg0 & kReg0MemWriteDisabled) result = static_cast<u8>(result | k3D00ReadMemDisabled);
	if(reg0 & kReg0IoWriteDisabled) result = static_cast<u8>(result | k3D00ReadIoDisabled);
	return result;
}

u8 Module::ReadStatusRegister() const
{
	u8 result = 0;
	if(cpu_->Halted()) result = static_cast<u8>(result | kReg0ReadHalt);
	if(wait_signal_)
	{
		result = static_cast<u8>(result | kReg0ReadWait);
	}
	return static_cast<u8>(result | (PackAddress(last_m1_address_) << 2));
}

int Module::ReadIoFrom(int reader, u16 port)
{
	// A mapped slave's memory answers the reading CPU, and the slave is told
	// through its interrupt line.
	if(reader != index_ && index_ > 0 && index_ == board_.MappedCpu())
	{
		const u8 value = board_.ReadRam(HeapOffset() + port);
		PrepareLocalInt();
		return value;
	}
	if(port == RegisterPort(index_, 0))
	{
		return ReadStatusRegister();
	}
	return -1;
}

void Module::WriteIoFrom(int reader, u16 port, u8 value)
{
	// ZxPolyModule.writeIo: a write reaches its own module and the modules
	// above it in number, so CPU0's write configures all four.
	if(!board_.Port3D00Locked() && reader <= index_)
	{
		for(int n = 0; n < 4; ++n)
		{
			if(port != RegisterPort(index_, n)) continue;
			regs_[n] = value;
			if(n == 0)
			{
				if(value & kReg0LocalReset) PrepareLocalReset();
				if(value & kReg0LocalNmi) PrepareLocalNmi();
				if(value & kReg0LocalInt) PrepareLocalInt();
				Remap();  // the heap bits may have moved
			}
			break;
		}
	}
	if(port == kPort7FFD)
	{
		Set7FFD(value);
	}
}

// ---------------------------------------------------------------------------
// Board
// ---------------------------------------------------------------------------

Board::Board()
{
	for(int i = 0; i < kModuleCount; ++i)
	{
		modules_[i].reset(new Module(*this, i));
	}
	PowerOn();
}

Board::~Board() = default;

void Board::Configure(bool covox, bool turbo_sound, BorderWidth border, bool trdos)
{
	sound_.Configure(covox, turbo_sound);
	video_.SetBorderWidth(border);
	// `trdos` is only here so a caller can say "this project is a disk one"
	// before any ROM is loaded; the chip itself answers whenever the TR-DOS
	// page is in, and reports "no disk" when none is in the drive.
	(void)trdos;
}

bool Board::LoadTrdosRom(const u8* data, int size)
{
	if(data == nullptr || size != kRomSize) return false;
	memcpy(rom_trdos_, data, static_cast<size_t>(size));
	trdos_rom_loaded_ = true;
	return true;
}

bool Board::LoadRom128(const u8* data, int size)
{
	if(data == nullptr || size != kRomSize) return false;
	memcpy(rom128_, data, static_cast<size_t>(size));
	rom128_loaded_ = true;
	return true;
}

bool Board::LoadRomSet(const u8* data, int size)
{
	// ZX-Poly's predefined ROM image: RomData(rom128, rom48, romTrdos), i.e.
	// three 16K pages in that order (MainForm.loadRom cuts or extends to three).
	if(data == nullptr || size != 3 * kRomSize) return false;
	memcpy(rom128_, data, kRomSize);
	memcpy(rom_, data + kRomSize, kRomSize);
	memcpy(rom_trdos_, data + 2 * kRomSize, kRomSize);
	rom128_loaded_ = true;
	trdos_rom_loaded_ = true;
	return true;
}

bool Board::InsertDisk(const u8* data, int size)
{
	return disk_.InsertDisk(data, size);
}

void Board::PowerOn()
{
	// The reference fills RAM with an unseeded Random's output at construction.
	// The machine cannot depend on the values (they differ every run there), so
	// this is a fixed sequence instead: same distribution, same run twice. The
	// ROM is left as it was loaded: a power-on does not empty a ROM chip.
	u32 s = 0x5A17C0DEu;
	for(int i = 0; i < kRamSize; ++i)
	{
		s ^= s << 13;
		s ^= s >> 17;
		s ^= s << 5;
		ram_[i] = static_cast<u8>(s);
	}

	for(auto& m : modules_) m->SystemReset();

	video_.Reset();
	sound_.Reset();
	disk_.Reset();
	for(auto& row : key_rows_) row = 0x1F;
	kempston_ = 0;
	port3d00_ = 0;
	common_nmi_ = false;
	local_reset_for_all_ = false;
	frame_counter_ = 0;
	int_counter_ = 0;
	flash_ = false;
	Reset();
}

void Board::Reset()
{
	// Motherboard.reset: the CPUs are reset by the signal, 7FFD and the module
	// registers keep their values, and the board port returns to 0 after three
	// iterations.
	total_reset_ = true;
	reset_counter_ = 3;
	port3d00_ = 0;
	local_reset_for_all_ = false;
}

void Board::LoadRom(const u8* data, int size)
{
	memset(rom_, 0, sizeof rom_);
	if(size > kRomSize) size = kRomSize;
	if(size > 0) memcpy(rom_, data, static_cast<size_t>(size));
}

void Board::Iterate(bool int_triggered)
{
	const bool signal_reset = total_reset_;
	total_reset_ = false;

	if(reset_counter_ > 0 && --reset_counter_ == 0)
	{
		Set3D00(0, true);
	}

	local_reset_for_all_ = false;

	// The reset line reaches every module before any of them steps, which is
	// what the reference's preStep does: the module takes its heap, clears
	// 7FFD and starts its own three-iteration reset.
	if(signal_reset)
	{
		for(auto& m : modules_) m->SystemReset();
		// TurboSoundNedoPc.preStep: the AY chips reset with the machine.
		sound_.Reset();
	}

	// The reference's preStep: every module latches the board's slave-wait
	// state before any of them steps. A 3D00 write in this iteration therefore
	// reaches the slaves in the next iteration, whichever position the master
	// has in the step order. A ZX128 machine has one CPU and no slave wait.
	const bool zx128 = mode_ == BoardMode::kZx128;
	int order_packed = 0;
	if(!zx128)
	{
		const bool slave_wait = SlaveWait();
		for(auto& m : modules_) m->PrepareWaitSignal(slave_wait);
	}

	// The beam's position and colour for this iteration (Video.preStep).
	video_.BeginStep(frame_counter_, signal_reset);

	bool halted[kModuleCount] = {false, false, false, false};

	if(zx128)
	{
		// One CPU: the 128's frame interrupt, which 7FFD's bit 7 withholds from
		// CPU0 (PORTw_ZX128_INTCPU0, the same bit the platform's master uses).
		const bool int_line = int_triggered && (modules_[0]->P7ffd() & k7FFDIntCpu0) == 0;
		current_module_ = 0;
		halted[0] = modules_[0]->Step(signal_reset, int_line, common_nmi_);
	}
	else
	{
		// The step order is the table Motherboard.step uses, chosen by the low
		// two bits of the frame counter. It is not a plain rotation: module 0 is
		// placed so that a register or 3D00 write reaches the slave in the same
		// iteration at the phases the platform relies on.
		static const int kStepOrder[4][4] = {
			{0, 3, 2, 1},
			{1, 2, 0, 3},
			{3, 0, 1, 2},
			{2, 3, 1, 0},
		};
		const int phase = frame_counter_ & 3;
		const int* order = kStepOrder[phase];
		order_packed = order[0] | (order[1] << 2) | (order[2] << 4) | (order[3] << 6);
		for(int k = 0; k < kModuleCount; ++k)
		{
			const int i = order[k];
			current_module_ = i;
			halted[i] = modules_[i]->Step(signal_reset, int_triggered, common_nmi_);
			// The reference checks for a 3D00 reset write after module 0's step
			// only, and returns before it counts the iteration.
			if(i == 0 && local_reset_for_all_)
			{
				common_nmi_ = false;
				TraceIteration();
				return;
			}
		}
	}
	common_nmi_ = false;

	const int spent = modules_[0]->LastSpent();
	frame_counter_ += spent;
	video_.EndStep(spent);

	// The reference's audio order (Motherboard.step): the beeper's level from
	// the video's port 0xFE latch, then the AY chips' postStep, then the mixer
	// and the sample fill for this iteration's T-states. The AY is clocked with
	// the master's *steps*: the reference's Z80 fetches each prefix byte as a
	// step of its own, and the chips' counters reset rather than subtract, so
	// the split changes their phase.
	sound_.SetBeeperFromPortFe(video_.PortFe());
	{
		const int chunks = modules_[0]->StepSplitCount();
		for(int k = 0; k < chunks; ++k)
		{
			const int chunk = modules_[0]->StepSplit(k);
			sound_.PostStep(chunk);
			sound_.EndStep(chunk);
		}
	}
	// The beta-disc's spindle turns with the master's time (K1818VG93.step).
	disk_.Advance(spent);

	if(!Port3D00Locked())
	{
		for(int i = 0; i < kModuleCount; ++i)
		{
			if(halted[i]) OnHaltDetected(i);
		}
	}

	if(trace_on_ && trace_len_ < 256)
	{
		// The step order the iteration used, packed two bits a module (a ZX128
		// machine has one CPU and no order to record).
		trace_[trace_len_++] = order_packed;
	}

	TraceIteration();
}

void Board::TraceIteration()
{
	if(iter_trace_t_from_ >= 0 && frame_counter_ >= iter_trace_t_from_
		&& frame_counter_ < iter_trace_t_to_)
	{
		std::printf("T %d 3D00=%02X", frame_counter_, port3d00_);
		for(int i = 0; i < kModuleCount; ++i)
		{
			const Module& m = *modules_[i];
			std::printf(" pc%d=%04X sp%d=%04X r%d=%02X h%d=%d m%d=%04X regs%d=%02X,%02X,%02X,%02X"
				" n%d=%d l%d=%d i%d=%d w%d=%d s%d=%d c%d=%d a%d=%d L%d=%d",
				i, m.cpu().PC(), i, m.cpu().SP(), i, m.cpu().R(), i, m.cpu().Halted() ? 1 : 0,
				i, m.LastM1Address(),
				i, m.Reg(0), m.Reg(1), m.Reg(2), m.Reg(3),
				i, m.NmiCounter(), i, m.LocalNmi() ? 1 : 0, i, m.IntCounter(),
				i, m.WaitSignal() ? 1 : 0, i, m.StopAddressWait() ? 1 : 0,
				i, m.RegisterReadingCounter(), i, m.ActiveRegisterReading() ? 1 : 0,
				i, m.LocalResetCounter());
		}
		std::printf("\n");
	}
	if(iter_trace_from_ >= 0 && iteration_ >= iter_trace_from_
		&& iteration_ < iter_trace_from_ + iter_trace_count_)
	{
		std::printf("it %d t=%d 3D00=%02X pc0=%04X pc1=%04X pc2=%04X pc3=%04X\n", iteration_,
			frame_counter_, port3d00_, modules_[0]->cpu().PC(), modules_[1]->cpu().PC(),
			modules_[2]->cpu().PC(), modules_[3]->cpu().PC());
	}
	++iteration_;
}

void Board::RunFrame()
{
	input_read_ = false;
	while(frame_counter_ < kFrameTStates) Iterate(false);

	// The tick: the frame counter starts again and the interrupt is delivered
	// for one iteration, once. Motherboard.startNewFrame does the same from the
	// host timer, and frameIntTriggered keeps it to one delivery.
	frame_counter_ = 0;
	// The flash state flips at the tick, before the interrupt's instruction
	// (Motherboard.step counts the wall-clock tick before it steps the CPUs).
	if(++int_counter_ >= 25)
	{
		int_counter_ = 0;
		flash_ = !flash_;
	}
	Iterate(true);

	// The frame's audio buffer is complete after the tick iteration's samples,
	// exactly as the reference's nextBuffer closes it in the tick step.
	sound_.EndFrame();

	// The frame's paper, from the memory it ends with. The reference's UI
	// renders the paper from the modules' screen pages as it repaints; a frame's
	// picture is the memory that frame leaves behind.
	RenderPaper();
}

void Board::RenderPaper()
{
	int vram[kModuleCount];
	for(int i = 0; i < kModuleCount; ++i)
	{
		const Module& m = *modules_[i];
		vram[i] = m.HeapOffset() + ((m.P7ffd() & k7FFDScreen) != 0 ? 0x1C000 : 0x14000);
	}
	video_.RenderPaper(ram_, vram, flash_);
}

bool Board::LoadSnapshot(const u8* data, int size)
{
	ZxpSnapshot snapshot;
	if(!ParseZxp(data, size, snapshot)) return false;

	// The reference loads a snapshot onto a machine that is running: the UI
	// resets the CPUs and the devices, then FormatZXP writes the registers, the
	// module ports and the pages over them. So the board starts from its
	// power-on state (our RAM fill is the same deterministic sequence the boot
	// oracle gives the reference) and no reset line is left armed.
	PowerOn();
	total_reset_ = false;
	reset_counter_ = 0;

	for(int c = 0; c < kModuleCount; ++c)
	{
		const ZxpCpu& src = snapshot.cpu[c];
		Module& m = *modules_[c];
		m.LoadSnapshotPorts(src.ports);

		Cpu& cpu = m.cpu();
		cpu.SetPC(src.pc);
		cpu.SetSP(src.sp);
		cpu.SetAF(src.af);
		cpu.SetAFShadow(src.af_alt);
		cpu.SetBC(src.bc);
		cpu.SetBCShadow(src.bc_alt);
		cpu.SetDE(src.de);
		cpu.SetDEShadow(src.de_alt);
		cpu.SetHL(src.hl);
		cpu.SetHLShadow(src.hl_alt);
		cpu.SetIX(src.ix);
		cpu.SetIY(src.iy);
		cpu.SetI(static_cast<u8>(src.ir >> 8));
		cpu.SetR(static_cast<u8>(src.ir & 0xFF));
		cpu.SetIM(src.im);
		cpu.SetIFF1(src.iff1);
		cpu.SetIFF2(src.iff2);

		// The pages are the module's heap pages: page index * 16K from its heap.
		for(int p = 0; p < src.page_count; ++p)
		{
			const int base = m.HeapOffset() + src.page_index[p] * kPageSize;
			for(int i = 0; i < kPageSize; ++i) WriteRam(base + i, src.page_data[p][i]);
		}
	}

	Set3D00(snapshot.port3d00, true);
	video_.SetBorderColour(static_cast<u8>(snapshot.portfe & 0x07));
	return true;
}

void Board::RunTStates(int tstates)
{
	const int target = frame_counter_ + tstates;
	while(frame_counter_ < target) Iterate(false);
}

void Board::OnHaltDetected(int index)
{
	const u8 reg1 = modules_[index]->Reg(1);
	if(reg1 & kReg1HaltNotifyInt)
	{
		for(int i = 0; i < kModuleCount; ++i)
		{
			if(reg1 & (1 << i)) modules_[i]->PrepareLocalInt();
		}
	}
	if(reg1 & kReg1HaltNotifyNmi)
	{
		for(int i = 0; i < kModuleCount; ++i)
		{
			if(reg1 & (1 << i)) modules_[i]->PrepareLocalNmi();
		}
	}
}

void Board::Set3D00(u8 value, bool force)
{
	if(!force && Port3D00Locked()) return;
	port3d00_ = value;
	// The video mode is bits 2-4 (Motherboard.set3D00 -> video.setVideoMode).
	video_.SetMode((value >> k3D00VideoShift) & 7);
	if(value & k3D00Reset)
	{
		for(auto& m : modules_) m->PrepareLocalReset();
		local_reset_for_all_ = true;
	}
}

u8 Board::ReadPort(int module, u16 port, int)
{
	// ZxPolyModule.readPort: 3D00 answers with the module's own status word,
	// except on the master, which reads the mapped CPU's memory there. A ZX128
	// machine has no such port.
	if(port == kPort3D00 && mode_ == BoardMode::kZxPoly)
	{
		const u8 value = (module == 0 && MappedCpu() > 0) ? ReadBusIo(module, port)
			: modules_[module]->ReadStatus3D00();
		if(port_trace_on_) RecordPort(module, port, value, false);
		return value;
	}
	return ReadBusIo(module, port);
}

void Board::RecordPort(int module, u16 port, u8 value, bool write)
{
	// The filtered trace is a survey, not a log: each port is recorded once per
	// direction, so a ROM that scans a window through ports does not drown the
	// few accesses that matter.
	if(port_trace_filter_)
	{
		const u8 bit = write ? 2 : 1;
		if(port_seen_[port] & bit) return;
		port_seen_[port] = static_cast<u8>(port_seen_[port] | bit);
	}
	if(port_log_len_ < 512)
	{
		port_log_[port_log_len_++] = PortRecord{port, value, static_cast<u8>(module), write};
	}
	else
	{
		++port_log_dropped_;
	}
}

u8 Board::ReadBusIo(int module, u16 port)
{
	// In ZX-Poly mode the master reads the mapped CPU's memory through a port;
	// a ZX128 machine has no mapped CPU.
	if(mode_ == BoardMode::kZxPoly && module == 0 && MappedCpu() != 0)
	{
		Module& target = *modules_[MappedCpu()];
		// The mapped read uses the target module's address mapping, not a flat
		// heap offset (Motherboard.readBusIo: ramOffset2HeapAddress).
		const u8 value = ReadRam(target.HeapAddress(port));
		target.PrepareLocalInt();
		return value;
	}

	// The reference asks every device and combines the answers; with only the
	// modules, the keyboard and the TurboSound present, a port nothing answers
	// reads as an idle bus.
	int result = (port & 0xFF) == (kPortFe & 0xFF) ? KeyboardValue(port) : -1;
	{
		const int ay = sound_.turbo_sound().ReadIo(port);
		if(ay >= 0) result = result < 0 ? ay : (result | ay);
	}
	// KeyboardKempstonAndTapeIn.readIo: in ZX-Poly mode the Kempston joystick is
	// fully decoded at port 0x1F (odd, so it cannot be the keyboard).
	if((port & 0xFF) == (kPortKempston & 0xFF))
	{
		result = result < 0 ? kempston_ : (result | kempston_);
	}
	// The beta-disc answers its five ports while the module is in the TR-DOS
	// ROM page (BetaDiscInterface.readIo gates on module.isTrdosActive()).
	if(modules_[module]->TrdosActive())
	{
		const int data = disk_.ReadIo(port);
		if(data >= 0) result = result < 0 ? data : (result | data);
	}
	for(int i = 0; i < kModuleCount; ++i)
	{
		const int data = modules_[i]->ReadIoFrom(module, port);
		if(data < 0) continue;
		result = result < 0 ? data : (result | data);
	}
	result = result < 0 ? 0xFF : (result & 0xFF);
	// The frontend's lag frames: a frame in which nothing polled the player. In
	// ZX-Poly mode the keyboard answers only at low byte 0xFE
	// (KeyboardKempstonAndTapeIn.readIo) and the Kempston joystick at 0x1F, so a
	// read of either is a poll; a read through the mapped-CPU window above is
	// memory and never reaches here.
	if((port & 0xFF) == (kPortFe & 0xFF) || (port & 0xFF) == (kPortKempston & 0xFF))
	{
		input_read_ = true;
	}
	if(port_trace_on_) RecordPort(module, port, static_cast<u8>(result), false);
	return static_cast<u8>(result);
}

u8 Board::KeyboardValue(u16 port) const
{
	// KeyboardKempstonAndTapeIn.readKeyboardAndTap: the high byte of the port
	// selects the rows (a 0 bit selects its row) and the five key bits are the
	// AND of the selected rows. Bits 5 and 7 always read as 1; the tape input,
	// bit 6, is 0 while no tape is playing.
	u8 result = 0x1F;
	const u8 rows = static_cast<u8>(~(port >> 8));
	for(int i = 0; i < 8; ++i)
	{
		if(rows & (1 << i)) result = static_cast<u8>(result & key_rows_[i]);
	}
	return static_cast<u8>(result | 0xA0);
}

void Board::SetButtons(u64 mask)
{
	// The package's 50 buttons: the Kempston joystick (bits 0-4, in the order
	// up, down, left, right, fire), the 40 keys of the matrix (bits 5-44) in the
	// platform's half-row order, which is KeyboardKempstonAndTapeIn's ZXKEY_*
	// layout (row 0 is Caps Shift, Z, X, C, V, and so on to row 7's Space,
	// Symbol Shift, M, N, B), and the cursor keys controller (bits 45-49), the
	// Spectrum's own Caps Shift chords.
	kempston_ = 0;
	if(mask & (1ull << 0)) kempston_ = static_cast<u8>(kempston_ | 0x08);  // up
	if(mask & (1ull << 1)) kempston_ = static_cast<u8>(kempston_ | 0x04);  // down
	if(mask & (1ull << 2)) kempston_ = static_cast<u8>(kempston_ | 0x02);  // left
	if(mask & (1ull << 3)) kempston_ = static_cast<u8>(kempston_ | 0x01);  // right
	if(mask & (1ull << 4)) kempston_ = static_cast<u8>(kempston_ | 0x10);  // fire

	for(int row = 0; row < 8; ++row)
	{
		u8 bits = 0x1F;
		for(int key = 0; key < 5; ++key)
		{
			const int index = 5 + row * 5 + key;
			if(mask & (1ull << index))
			{
				bits = static_cast<u8>(bits & ~(1 << key));
			}
		}
		key_rows_[row] = bits;
	}

	// The cursor keys controller (the package's last five buttons): the
	// Spectrum's own cursor keys, which are Caps Shift held with 7, 6, 5 or 8
	// for up, down, left and right, and with 0 for fire - the same chords a
	// person's fingers make. Row 0 bit 0 is Caps Shift, row 3 is 1,2,3,4,5 and
	// row 4 is 0,9,8,7,6.
	auto chord = [&](int row, int bit)
	{
		key_rows_[row] = static_cast<u8>(key_rows_[row] & ~(1 << bit));
	};
	if(mask & (1ull << 45)) { chord(0, 0); chord(4, 3); }   // Up: Caps Shift + 7
	if(mask & (1ull << 46)) { chord(0, 0); chord(4, 4); }   // Down: Caps Shift + 6
	if(mask & (1ull << 47)) { chord(0, 0); chord(3, 4); }   // Left: Caps Shift + 5
	if(mask & (1ull << 48)) { chord(0, 0); chord(4, 2); }   // Right: Caps Shift + 8
	if(mask & (1ull << 49)) { chord(0, 0); chord(4, 0); }   // Fire: Caps Shift + 0
}

void Board::WritePort(int module, u16 port, u8 value, int tact)
{
	Module& m = *modules_[module];
	if(mode_ == BoardMode::kZxPoly && (m.Reg(0) & kReg0IoWriteDisabled) != 0 && port != kPort7FFD)
	{
		return;
	}

	if(port == kPort7FFD)
	{
		if(port_trace_on_) RecordPort(module, port, value, true);
		// The master can send 7FFD through the mapped-CPU window instead of
		// applying it to itself (ZXPOLY_wREG1_WRITE_MAPPED_IO_7FFD).
		if(mode_ == BoardMode::kZxPoly && module == 0 && MappedCpu() != 0
			&& (m.Reg(1) & kReg1WriteMappedIo7FFD) != 0)
		{
			WriteBusIo(module, port, value, tact);
		}
		else
		{
			m.Set7FFD(value);
		}
		return;
	}

	WriteBusIo(module, port, value, tact);
}

void Board::WriteBusIo(int module, u16 port, u8 value, int tact)
{
	if(mode_ == BoardMode::kZxPoly && module == 0)
	{
		if(port == kPort3D00)
		{
			if(port_trace_on_) RecordPort(module, port, value, true);
			Set3D00(value, false);
			return;
		}
		if(MappedCpu() != 0)
		{
			// A write into the mapped CPU's memory: not a device access, so the
			// port survey does not record it.
			Module& target = *modules_[MappedCpu()];
			WriteRam(target.HeapAddress(port), value);
			target.PrepareLocalNmi();
			return;
		}
	}
	if(port_trace_on_) RecordPort(module, port, value, true);
	// Every device sees the write. The video takes the border and beeper latch
	// from port 0xFE (VideoController.writeIo), the Covox its level from 0xFB
	// (CovoxFb.writeIo, when one is fitted), and the AY (or the TurboSound pair)
	// the AY ports, whichever module wrote them.
	if((port & 0xFF) == (kPortFe & 0xFF)) video_.LatchBorder(value, tact);
	if((port & 0xFF) == (kPortCovox & 0xFF)) sound_.WriteCovox(value);
	sound_.turbo_sound().WriteIo(port, value);
	if(modules_[module]->TrdosActive()) disk_.WriteIo(port, value);
	DeviceWrite(module, port, value);
}

void Board::DeviceWrite(int reader, u16 port, u8 value)
{
	for(int i = 0; i < kModuleCount; ++i)
	{
		modules_[i]->WriteIoFrom(reader, port, value);
	}
}

} // namespace zxpoly
