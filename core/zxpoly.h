/* core/zxpoly.h - the ZX-Poly machine: the constants its parts share.
 *
 * Every name and value here comes from the Java reference, so this file can be
 * read beside ZxPolyConstants.java and TimingProfile.java. Where the reference
 * computes a value (the frame length, the register ports), the derivation is
 * written down.
 */
#pragma once

#include <cstdint>

namespace zxpoly
{

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

// ---- the machine

constexpr int kModuleCount = 4;         // four Z80s, called CPU0..CPU3 by the platform
constexpr int kRamSize = 512 * 1024;    // 32 pages of 16K, shared by all four
constexpr int kPageSize = 0x4000;
constexpr int kRomSize = 0x4000;        // the platform ROM image is one 16K page

// The Pentagon 128 timing profile, which is what the platform's editions were
// made and tested on, and what the reference uses unless told otherwise:
//   lines = 16 vsync + 64 top border + 192 paper + 48 bottom = 320
//   line  = 128 video + 36 left border + 16 hsync + 16 hblank + 28 right = 224
//   frame = 320 * 224 = 71,680 T-states at 3.5 MHz
// The interrupt line is held for 36 T-states and the NMI line for 16.
constexpr int kFrameTStates = 320 * 224;
constexpr int kIntTStates = 36;
constexpr int kNmiTStates = 16;

// ---- the board's mode

// Motherboard's BoardMode, the two this core has: the platform's own board (four
// modules, the 3D00 port, 512K) and a plain 128K Spectrum, which is what a
// TR-DOS disk needs (one CPU, its own 128K, the 7FFD banks, the 48/128/TR-DOS
// ROM pages).
enum class BoardMode
{
	kZxPoly,
	kZx128,
};

// ---- ports

enum : u16
{
	kPort7FFD = 0x7FFD,         // paging, screen, ROM, lock
	kPort3D00 = 0x3D00,         // the platform's board port: video mode, mapped CPU, wait, reset
	kPortFe = 0x00FE,           // border, beeper, tape
	kPortCovox = 0x00FB,        // Covox FB's level, when one is fitted
	kPortKempston = 0x001F,     // joystick
	kPortKempstonMouse25 = 0xFADF,
	kPortKempstonMouseX = 0xFBDF,
	kPortKempstonMouseY = 0xFFDF,
};

// The registers a module writes over the port: module i's register n is
// (i << 12) | (n << 8) | 0xFF (ZxPolyModule.calcPortForRegister).
constexpr u16 RegisterPort(int module, int reg)
{
	return static_cast<u16>((module << 12) | (reg << 8) | 0xFF);
}

// ---- 7FFD bits (PORTw_ZX128_*)

enum : u8
{
	k7FFDIntCpu0 = 0x80,   // set: CPU0 does not take the frame interrupt
	k7FFDRamRom = 0x40,    // set: RAM instead of ROM at 0x0000 (ZX-Poly mode)
	k7FFDLock = 0x20,      // set: 7FFD and the 3D00 board port are locked
	k7FFD48Rom = 0x10,
	k7FFDScreen = 0x08,    // set: the screen comes from RAM page 7, else page 5
	k7FFDPageMask = 0x07,  // page at 0xC000
};

// ---- 3D00 bits (PORTw_ZXPOLY_*, PORTr_ZXPOLY_*)

enum : u8
{
	k3D00Block = 0x80,       // write 1: lock 7FFD and 3D00 (PORTw_ZXPOLY_BLOCK)
	k3D00Reset = 0x02,       // write 1: reset every module (PORTw_ZXPOLY_RESET)
	k3D00WaitRelease = 0x01, // write 1: release the slave CPUs (PORTw_ZXPOLY_nWAIT)

	k3D00ReadIoForCpu0 = 0x10,  // PORTr_ZXPOLY_IOFORCPU0, the 3D00 status word
	k3D00ReadMemDisabled = 0x08,
	k3D00ReadIoDisabled = 0x04,
	k3D00MappedShift = 5,       // bits 5-6 of 3D00: which CPU's memory the master maps
	k3D00VideoShift = 2,        // bits 2-4: video mode
};

// ---- module register 0 bits (REG0w_*, ZXPOLY_wREG0_*, ZXPOLY_rREG0_*)

enum : u8
{
	kReg0MemWriteDisabled = 0x08,
	kReg0IoWriteDisabled = 0x10,
	kReg0LocalReset = 0x20,
	kReg0LocalNmi = 0x40,
	kReg0LocalInt = 0x80,
	kReg0HeapMask = 0x07,       // bits 0-2: which 64K heap of the 512K this module uses

	kReg0ReadHalt = 0x01,       // the status word read back from a register port
	kReg0ReadWait = 0x02,
};

// ---- module register 1 bits (ZXPOLY_wREG1_*)

enum : u8
{
	kReg1HaltNotifyNmi = 0x80,
	kReg1HaltNotifyInt = 0x40,
	kReg1WriteMappedIo7FFD = 0x20,
	kReg1DisableNmi = 0x10,
	kReg1Cpu3 = 0x08,
	kReg1Cpu2 = 0x04,
	kReg1Cpu1 = 0x02,
	kReg1Cpu0 = 0x01,
};

// ---- video modes (VIDEOMODE_*): 0-3 one CPU's ordinary ULA screen, 4-7 the
// composite modes. SPEC256 (8, 9) is not part of this core.

enum : int
{
	kVideoZx48Cpu0 = 0,
	kVideoZxPoly256 = 4,
	kVideoZxPoly512 = 5,
	kVideoZxPolyInkPaperMask = 6,
	kVideoZxPolyFlashMask = 7,
};

} // namespace zxpoly
