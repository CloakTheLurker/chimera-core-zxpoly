// wbx-entry.cpp - the guest ABI.
//
// The entries the engine probes after Init. Built ONLY for the guest
// (-DWBX_GUEST, the musl guest toolchain): the native harness drives Machine
// directly. Signatures follow the engine: FrameAdvance takes the packed 64-bit
// button mask (button i -> bit i of waterbox.config input.buttons) and
// SetButton the per-button deltas; both write levels through the same Machine
// path, so the machine sees the same levels whichever the engine uses.
//
// Milestone 6: the game file is the project's slot file, a .zxp snapshot the
// core loads. Without one the machine boots the platform's built-in ROM, and a
// 48K ROM the project supplies as firmware sits over it. The exports are the
// whole of what this core says to the frontend.
#include "machine.h"
#include "../core/debug.h"
#include <cstdio>
#include <cstring>
#include <emulibc.h>
#include <waterbox_settings.h>

static wbxcore::Machine* g_machine = 0;
static int16_t g_audio[wbxcore::Machine::kAudioPairsPerFrame * 2];
static uint32_t g_audioPairs = 0;
// Why Init refused the mounted file, if it did: the engine shows this after the
// core's name in place of "could not load this file".
static char g_loadError[256];

// The game file the engine mounted: its real name is in "rom.name", each file
// is mounted under its own name (and "rom" plus a "/name" alias for a direct
// open). A .zxp is loaded and run; without one the machine boots the ROM.
static bool LoadMountedGame(const char* name)
{
  if(!name || !name[0]) return false;
  if(g_machine->OpenGameFile(name)) return true;
  if(name[0] != '/')
  {
    char slashed[520];
    slashed[0] = '/';
    std::strncpy(slashed + 1, name, sizeof slashed - 2);
    slashed[sizeof slashed - 1] = 0;
    if(g_machine->OpenGameFile(slashed)) return true;
  }
  return g_machine->OpenGameFile("rom");
}

// The project's slot map, mounted by the engine as "slots":
// {"<slot>": ["<file>", ...], ...} (session.cpp, ce_project_slots_text). Fills
// out with the first file of the slot asked for, or leaves it empty.
static void SlotFile(const char* slot, char* out, size_t out_size)
{
  out[0] = 0;
  FILE* file = std::fopen("slots", "rb");
  if(!file) return;
  char text[4096] = {0};
  const size_t n = std::fread(text, 1, sizeof text - 1, file);
  std::fclose(file);
  text[n] = 0;
  char key[64];
  std::snprintf(key, sizeof key, "\"%s\"", slot);
  const char* at = std::strstr(text, key);
  if(at == nullptr) return;
  at = std::strchr(at + std::strlen(key), '[');
  if(at == nullptr) return;
  at = std::strchr(at, '"');
  if(at == nullptr) return;
  ++at;
  const char* end = std::strchr(at, '"');
  if(end == nullptr) return;
  size_t len = static_cast<size_t>(end - at);
  if(len >= out_size) len = out_size - 1;
  std::memcpy(out, at, len);
  out[len] = 0;
}

// The engine's Init contract (source/engine/source/session.cpp): it calls Init
// as an int32_t and requires EXACTLY 1 to start; anything else is a refusal, and
// the frontend then reports "<core> could not load this file". This returned a
// C++ bool before, which the ABI hands back in AL alone with the rest of RAX
// left over from the last call - the engine read 0xFF000001 and refused a
// machine that was already running. A project with no snapshot got "ZX-Poly
// could not load this file" for that reason. The return type is int32_t so the
// whole register says 1.
ECL_EXPORT int32_t Init(void) {
  g_loadError[0] = 0;
  // The project's settings, read before the machine exists: a Covox at port
  // 0xFB, the TurboSound pair (else the single ZX-128 AY), and how much of the
  // border the picture shows. The defaults are the reference's: both devices
  // off, the full border.
  const bool covox = wbx_setting_bool("covox", 0) != 0;
  const bool turbo_sound = wbx_setting_bool("turboSound", 0) != 0;
  zxpoly::BorderWidth border = zxpoly::BorderWidth::kFull;
  char border_name[16] = {0};
  if(wbx_setting_str("border", border_name, sizeof border_name))
  {
    if(std::strcmp(border_name, "short") == 0) border = zxpoly::BorderWidth::kShort;
    else if(std::strcmp(border_name, "none") == 0) border = zxpoly::BorderWidth::kNone;
  }
  // A disk in the project's disk slot makes this a 128K Spectrum: TR-DOS is a
  // 128K program (its init switches the 7FFD banks), so the machine is the
  // reference's ZX128 board with the 48/128/TR-DOS ROM set, not the platform's
  // four-CPU board. The slot is read before the machine exists because the mode
  // is fixed at construction.
  char diskname[512] = {0};
  SlotFile("disk", diskname, sizeof diskname);
  const bool disk_project = diskname[0] != 0;
  // The auto TR-DOS boot: a disk project presses the keys that enter TR-DOS and
  // start the disk's boot file by itself, unless the project turns it off.
  const bool trdos_boot = disk_project && wbx_setting_bool("trdosBoot", 1) != 0;
  g_machine = new wbxcore::Machine(covox, turbo_sound, border,
    disk_project ? zxpoly::BoardMode::kZx128 : zxpoly::BoardMode::kZxPoly, trdos_boot);
  // A Spectrum ROM the project supplied as firmware, over the built-in test
  // ROM: the platform's games call the ROM's own routines (ATW2 uses its
  // LDIR;RET at 0x33C3 and its interrupt handler at 0x0038). For a ZX128
  // machine this is the 48 BASIC page; the 128 editor page and the TR-DOS page
  // are loaded below with it.
  g_machine->LoadRomFile("zx48.rom");
  if(disk_project)
  {
    // The 128K's whole ROM set in one 48K image (128 BASIC, 48 BASIC, TR-DOS),
    // exactly what ZX-Poly loads (MainForm.loadRom / RomData). The machine then
    // powers on at the 128 menu, and - as the reference's own notes say - TR-DOS
    // is entered from that menu (Up then Enter) and the disk booted with R.
    if(!g_machine->LoadRomSetFile("zx128.rom"))
    {
      std::snprintf(g_loadError, sizeof g_loadError,
        "the project mounts a disk, and this core needs the 128K ROM set (zx128.rom: 128, 48 and TR-DOS pages) as firmware");
      delete g_machine;
      g_machine = 0;
      return 0;
    }
    if(!g_machine->OpenDiskFile(diskname))
    {
      std::snprintf(g_loadError, sizeof g_loadError,
        "the disk in the project's disk slot could not be read (a TRD image is needed)");
      delete g_machine;
      g_machine = 0;
      return 0;
    }
  }
  // "rom.name" is written by the engine when it mounts a file in the project's
  // program slot. Nothing mounted means nothing to load: the machine boots the
  // ROM, which is the ordinary state of a new project.
  bool mounted = false;
  char romname[512] = {0};
  FILE* romFile = std::fopen("rom.name", "rb");
  if(romFile)
  {
    const size_t n = std::fread(romname, 1, sizeof romname - 1, romFile);
    std::fclose(romFile);
    romname[n] = 0;
    mounted = romname[0] != 0;
  }
  if(mounted && disk_project && std::strcmp(romname, diskname) == 0)
  {
    // The engine mounts the first file of the project as "rom" whatever slot it
    // is in; a disk is not a program, and it is opened through the chip above.
    mounted = false;
  }
  if(mounted && !LoadMountedGame(romname))
  {
    // A file was mounted and is not a .zxp this core can read. Refusing says so
    // better than booting an empty machine, which looks like the game loading
    // and then doing nothing.
    std::snprintf(g_loadError, sizeof g_loadError,
      "the file is not a ZX-Poly snapshot (this core reads .zxp files)");
    // Nothing of this machine survives the refusal: the answer and the state
    // agree, so a frontend that starts again gets a fresh one.
    delete g_machine;
    g_machine = 0;
    return 0;
  }
  if(!mounted) g_machine->Reset();
  return 1;
}

// Optional to the engine: read only after Init refused, and shown after the
// core's name, so this is the sentence and not the whole message.
ECL_EXPORT const char* GetLoadError(void) {
  return g_loadError;
}

ECL_EXPORT void FrameAdvance(uint64_t buttons) {
  if(!g_machine) return;
  g_machine->ApplyMask(buttons);
  g_machine->FrameAdvance();
  g_audioPairs = (uint32_t)g_machine->MixAudio(g_audio, wbxcore::Machine::kAudioPairsPerFrame);
}

// Per-button deltas the engine also sends (required past 64 buttons; idempotent
// with FrameAdvance - both write levels through the same path).
ECL_EXPORT void SetButton(int32_t index, int32_t value) {
  if(g_machine) g_machine->SetButton(index, value != 0);
}

ECL_EXPORT const uint32_t* GetVideoBgra(void) {
  return g_machine ? g_machine->Video() : 0;
}

ECL_EXPORT int32_t GetVideoWidth(void) {
  return g_machine ? g_machine->VideoWidth() : wbxcore::Machine::kMaxVideoWidth;
}
ECL_EXPORT int32_t GetVideoHeight(void) {
  return g_machine ? g_machine->VideoHeight() : wbxcore::Machine::kMaxVideoHeight;
}

// The engine's two memory domains, queried after Init: the machine's 512K
// (writable: tools and RAM search use it) and the picture (read-only: the
// machine redraws it every frame).
ECL_EXPORT int32_t GetMemoryDomainCount(void) { return 2; }
ECL_EXPORT const char* GetMemoryDomainName(int32_t i) {
  if(i == 0) return "RAM";
  if(i == 1) return "VRAM";
  return 0;
}
ECL_EXPORT uint8_t* GetMemoryDomainPtr(int32_t i) {
  if(!g_machine) return 0;
  if(i == 0) return g_machine->Ram();
  if(i == 1) return (uint8_t*)g_machine->Video();
  return 0;
}
ECL_EXPORT int64_t GetMemoryDomainSize(int32_t i) {
  if(i == 0) return wbxcore::Machine::kRamBytes;
  // The picture's own size: the border setting chooses 640x512, 544x416 or
  // 512x384, and the buffer holds the largest.
  if(i == 1)
    return g_machine ? (int64_t)g_machine->VideoWidth() * g_machine->VideoHeight() * 4 : 0;
  return 0;
}
ECL_EXPORT int32_t GetMemoryDomainWritable(int32_t i) { return i == 0 ? 1 : 0; }

ECL_EXPORT const int16_t* GetAudio(void) { return g_audio; }

ECL_EXPORT int32_t GetAudioSampleCount(void) { return (int32_t)g_audioPairs; }

// Whether the emulated program read its input during the frame just stepped.
// The board has no keyboard yet, so nothing reads it: a frame is never a lag
// frame until the input work lands.
ECL_EXPORT int32_t InputWasRead(void) { return g_machine != 0 && g_machine->InputWasRead() ? 1 : 0; }

// Whether the board was fitted with the Covox or the TurboSound pair: the gate
// reads these to see the project's settings reach the machine (the engine has
// no use for them, and neither is part of the machine's state).
ECL_EXPORT int32_t CovoxPresent(void) { return g_machine != 0 && g_machine->CovoxPresent() ? 1 : 0; }
ECL_EXPORT int32_t TurboSoundPresent(void) {
  return g_machine != 0 && g_machine->TurboSoundPresent() ? 1 : 0;
}

ECL_EXPORT uint64_t GetTStates(void) { return g_machine ? g_machine->TStates() : 0; }

ECL_EXPORT int32_t GetVsyncNumerator(void) { return wbxcore::Machine::kVsyncNumerator; }
ECL_EXPORT int32_t GetVsyncDenominator(void) { return wbxcore::Machine::kVsyncDenominator; }

// ---- the debugging tools: the trace group, the memory watches and the
// registers. The engine probes these after Init (the memory callback's scope
// names before it), and the machine side lives in core/debug.cpp. A trace line
// is one instruction of one CPU; a watch names the CPU whose 64K view it is.
ECL_EXPORT void TraceSetEnabled(int32_t on) {
  zxpoly::debug::SetTraceEnabled(on != 0);
}
ECL_EXPORT int32_t TraceGetLineCount(void) { return zxpoly::debug::TraceLineCount(); }
ECL_EXPORT int32_t TraceGetUsedBytes(void) { return zxpoly::debug::TraceUsedBytes(); }
ECL_EXPORT const char* TraceGetBuffer(void) { return zxpoly::debug::TraceBuffer(); }
ECL_EXPORT void TraceClear(void) { zxpoly::debug::ClearTrace(); }
ECL_EXPORT int32_t TraceGetOverflow(void) { return zxpoly::debug::TraceOverflow(); }
ECL_EXPORT const char* TraceGetHeader(void) { return zxpoly::debug::TraceHeader(); }

ECL_EXPORT const char* GetMemoryCallbackScopes(void) {
  return zxpoly::debug::MemoryScopes();
}
ECL_EXPORT void SetMemoryCallback(uint64_t fn) {
  zxpoly::debug::SetMemoryCallback(fn);
}
ECL_EXPORT int32_t AddMemoryWatch(int32_t kind, int32_t scope, uint64_t address) {
  return zxpoly::debug::AddMemoryWatch(kind, scope, address);
}
ECL_EXPORT void RemoveMemoryWatch(int32_t kind, int32_t scope, uint64_t address) {
  zxpoly::debug::RemoveMemoryWatch(kind, scope, address);
}
ECL_EXPORT int32_t GetMemoryCallbackReplaceable(void) {
  return zxpoly::debug::MemoryReplaceable();
}
ECL_EXPORT const uint64_t* GetMemoryCallbackPc(void) {
  return zxpoly::debug::MemoryPc();
}

ECL_EXPORT int32_t GetRegisterCount(void) {
  return g_machine ? zxpoly::debug::RegisterCount() : 0;
}
ECL_EXPORT const char* GetRegisterName(int32_t i) {
  return zxpoly::debug::RegisterName(i);
}
ECL_EXPORT int32_t GetRegisterBits(int32_t i) {
  return zxpoly::debug::RegisterBits(i);
}
ECL_EXPORT int64_t GetRegisterValue(int32_t i) {
  return g_machine ? zxpoly::debug::RegisterValue(g_machine->Board(), i) : 0;
}
ECL_EXPORT void SetRegisterValue(int32_t i, int64_t value) {
  if(g_machine) zxpoly::debug::SetRegisterValue(g_machine->Board(), i, value);
}
ECL_EXPORT const char* GetRegisterRoles(void) {
  return zxpoly::debug::RegisterRoles();
}
ECL_EXPORT int64_t GetExecutedCycles(void) {
  return g_machine ? static_cast<int64_t>(g_machine->TStates()) : 0;
}
