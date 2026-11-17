# PLAN - the design log

ZX-Poly as a Chimera core. ZX-Poly is a platform of four ZX Spectrum 128s
running in parallel, each with its own 64K heap of a shared 512K, whose four
screens are combined into one 16-colour picture. Its emulator is Java
([raydac/zxpoly](https://github.com/raydac/zxpoly), GPL-3.0, 2.4.1). This
repository is a native port of that emulator's machine, packaged as a Chimera
waterbox core.

This file records what was decided, why, and what was measured. Entries are
dated.

## 2026-11-17 - the scope, as the owner set it

- **Poly only.** The board runs in ZX-Poly mode: four CPUs, the platform's
  built-in ROM, the 512K and its eight heaps. There is no ZX128 board mode and
  no SPEC256 (which needs eight more Z80s and 512K of graphics planes), and no
  firmware for the user to supply.
- **Snapshots only.** A game is a `.zxp` snapshot, the platform's own format and
  the one the six provided editions are stored in. The `.sze` files that come
  beside them are the sprite corrector's project format, not snapshots, and are
  not accepted. Tape and disk (the two `.trd` images) are later work.
- **640x512 with the full border.** The platform draws 512x384 of paper (the
  256x192 screen doubled) and a border whose size is a display setting in the
  reference; a core must report one fixed picture, so the picture is the paper
  centred in the full border.
- **Local packages only.** The package is built here and put in the two
  frontends' Cores folders. Nothing is published.

## 2026-11-17 - the CPU

The Z80 is the one in the **QuickerSpeccyP** fork of UnrealSpeccyP (commit
`29df5a9`), not the baseline core used by `chimera-core-unrealspeccyp`. The
owner's reason: the baseline is not accurate enough, and the fork is the
accuracy work on it - per-cycle memory and IO timing, a bus observer,
contention hooks, the Q register, MEMPTR, SCF/CCF and block-op flags, the
undocumented IM 0 encodings, the IM 2 acknowledge byte, and a harness that
records what passes.

Measured here (WSL Ubuntu, gcc 13.3, release build): the whole suite reproduces
the fork's recorded run - every one of its 22 report files comes out
byte-identical - 8,741 cases pass and 52 fail, the failures named in
`cpu/tests/results/`, and 24 skip. The failures are the fork's known gaps (6
fuse, 4 singlestep, 6 raxoft 1.2A ccf/flags/full, 36 of the 72 contended 48K
timing cases) and are kept as the baseline rather than hidden.

The CPU was then compared with the reference implementation itself
(`tools/run-cpu-differential.sh`): 500 generated cases per seed, five seeds,
random initial registers and random programs of unprefixed instructions,
64 instructions each. **Every comparable case matched on every register, R, IM,
the interrupt flags, the total and per-step T-states, and a hash of the 64K the
CPU left behind** (2,444 compared, 56 not comparable - see below).

## 2026-11-17 - the machine, and where it departs from the reference

The board is a port of `Motherboard.java` and `ZxPolyModule.java`: the 512K as
eight 64K heaps, the four banks a module sees (heap page 0 or the ROM, page 5,
page 2, and the page 7FFD selects), the register ports `(module << 12) | (n << 8)
| 0xFF`, the 3D00 board port with its mapped-CPU memory window, halt
notification through register 1, and the four-CPU scheduler whose order rotates
with the frame counter.

Three departures, each deliberate:

1. **Virtual time.** The reference delivers its frame interrupt from a 20 ms
   wall clock and resets its frame counter there; the machine's frame length in
   T-states is therefore whatever fits in 20 ms, instruction by instruction.
   Here a frame is exactly 71,680 T-states of the master (the Pentagon 128
   profile: 320 lines of 224, which is what the platform's editions were made
   on), the interrupt is delivered for one iteration at that boundary, and the
   counter restarts. The machine is the same; runs are reproducible.
2. **Instruction-boundary signals.** The reference's CPU is signal-level: it
   takes WAIT in the middle of a bus cycle, and its `step()` fetches a prefix as
   a call of its own. This port steps whole instructions, with the reset, WAIT,
   INT and NMI lines sampled at their boundaries, and reads a prefix inside the
   instruction. WAIT therefore parks a slave between instructions rather than
   inside one, and a prefix fetch does not give the other CPUs a turn. What the
   differential harness cannot compare (a program that writes a prefix or a HALT
   into its own instruction stream) is counted and reported, not silently
   passed.
3. **Deterministic noise.** The reference fills the 512K with an unseeded
   `Random` at construction. Nothing can depend on those values, because they
   differ every run there; here a fixed xorshift sequence fills it.

## 2026-11-17 - milestone 1

Built and tested:

- `cpu/` - the vendored Z80, its device shim for this machine and its suites.
  `meson test` runs the interrupt and the bus-cycle suites; `tools/run-cpu-tests.sh`
  runs all of them.
- `core/` - `Cpu` (one instruction per step, T-states reported, EI delay, halt
  cycles), `ModuleMemory` (the bank table, the register window, the write mask),
  `Module` (registers, 7FFD, local reset/INT/NMI, halt detection),
  `Board` (the 512K, the ROM, the scheduler, the port dispatch, the frame).
- `core/tests/test_board.cpp` - eleven tests, each of which fails on a plausible
  wrong implementation: power-on state, instruction timing against the frame
  counter, the rotating step order, parked slaves, halt notification, the
  register window, the mapped-CPU read/write window with its INT and NMI,
  one interrupt per frame, 7FFD paging, heap selection, and both status words.
- `tools/run-cpu-differential.sh` / `.ps1` - the comparison with the reference.

Not yet built: the video, the sound, the input, the `.zxp` loader, savestates,
the guest build and the package. The board currently maps no port to the ULA,
the AY or the keyboard: `Board::ReadBusIo` answers 0xFF for a port nothing
drives, which is what an idle ZX bus reads.

## Open questions for the next milestone

- The built-in ROM (`zxpolytest.prom`, 13,467 bytes, GPL-3.0, inside the
  reference's jar) is the platform's own and is what the six snapshots were made
  against. Loading it is the first thing milestone 2 needs.
- The register window needs a real boot to be checked: the reference's reset
  leaves the CPUs at address 0 with the window armed, and the ROM's first bytes
  decide where they go from there.
- The video modes (4, 5, 6, 7 and 0-3) share one 512x384 buffer; the reference's
  per-T-state border painting and its flash timing have to be read out of
  `VideoController` before the picture can be compared.

## 2026-11-17 - milestone 0: the package (after milestone 1)

The waterbox adapter, the guest build and the package are in, so the core can
be put in a frontend's Cores folder and looked at before it has a picture. What
that build is, honestly:

- **The machine is real.** `FrameAdvance` runs one ZX-Poly frame: 71,680
  T-states of the four-CPU board, the scheduler, the ports, the memory, exactly
  as milestone 1 left them.
- **The picture is a placeholder.** No ULA, no composite video, no border: the
  512x384 paper field cycles through the platform's sixteen colours, one per
  frame, so a frame is visibly a frame. It is replaced in milestone 3.
- **The sound is silence.** 903 stereo pairs per frame, which is the real rate
  (44,100 * 71,680 / 3,500,000 = 903.17). Replaced in milestone 4.
- **Input is declared but not read.** The Kempston joystick and the 40-key
  matrix are in the package (45 buttons, in the order movies will use), and
  `InputWasRead` always says no because nothing reads the ports yet.
- **No snapshot is loaded.** A `.zxp` is what the package accepts and what the
  program slot asks for; the loader is milestone 6. `Init` ignores the mounted
  file and boots the board alone. The platform's built-in ROM arrives in
  milestone 2, so there is no boot picture yet either.

What was measured:

- `waterbox/build-native.sh` and the guest link produce one machine in two
  flavors, and the gate's parity legs compare the picture, the sound and the
  T-states of 60 frames: native = guest, in both the plain run and the run with
  input held. The guest is 374 KB, and `check-wbx.sh` finds no TLS, no `%fs`
  access and nothing below `rsp`.
- `waterbox/build-package.sh -r <chimera>` stamps the commit and its date (not
  the build date) and assembles `dist/zxpoly-<commit>.chimeraCore` with the
  declarations, 26 language tables and five licence texts: 36 entries, 146 KB
  of core plus the declarations.
- **Chimera's own contract test passes on the package**: all 24 checks of
  `source/ui/test-packages` (`CHIMERA_CORES_DIR` pointing at it), from
  readability and the guest ABI through every declared text being a key in all
  26 languages, the keybinds naming only declared controls, and the headers
  heading one column each. That test reads the package; it does not run it.
- **CSX 1.0.0 reads it too**: the fork's own test suite, built from tag 1.0.0
  (its C# tests over its 1.0.0 engine), passes 17 of 17 package tests and 14 of
  14 language and mnemonic tests with this package in `CHIMERA_CORES_DIR`. The
  guest ABI is 1 and none of the newer exports are used, so nothing in the
  package asks for a frontend newer than 1.0.0.

Two decisions the package carries and a later milestone cannot undo:

- **The picture is 640x512**, the 512x384 paper centred in the full border. A
  core reports one size, and this is the size every later video mode renders
  into.
- **The controller is 45 buttons in this order**: the Kempston joystick (P1,
  five) then the keyboard matrix (P2: Caps Shift, Z X C V, A S D F G, Q W E R T,
  1 2 3 4 5, 0 9 8 7 6, P O I U Y, Enter L K J H, Space Symbol Shift M N B).
  The order is the movie contract, so the letter keys stay in the platform's
  half-row order even though a reader might expect alphabetical.

The guest ABI is `abi: 1` (the only version Chimera has published, so 1.0.0-era
frontends understand it), and no export past the first contract is used:
`Init`, `FrameAdvance`, `GetVideoBgra`, `GetAudio`, the memory domains and the
size/vsync getters, with `SetButton` and `GetAudioSampleCount` as the optional
ones.

## 2026-11-17 - milestone 2: the ROM, and the first boot

The platform's own ROM is built in. `zxpolytest.prom` (13,467 bytes, GPL-3.0,
from the reference's jar) is in `core/rom/` with the C array generated from it,
because the adapted games were made against it and nothing should have to be
supplied to boot. `Machine` loads it before its power-on reset; a power-on no
longer clears the ROM.

The boot then runs: CPU0 executes the ROM's reset code, writes the screen's
border, reads the 3D00 status word, pages 7FFD, and loads the other three CPUs'
memory through the 3D00 mapped-CPU window (tens of thousands of port writes,
each a byte into the mapped module's RAM, which is what the platform's loader
does). The slaves sit in WAIT until the ROM releases them.

Two things the reference's reset turned out to do that this port did not, both
now fixed and both measured:

- a system reset gives each module its heap (register 0 = index * 2), clears
  7FFD and holds the CPU for three reset steps, and each reset step costs
  **three T-states**; and
- the reset state is part of the Z80: PC and SP to 0, I and R to 0, IM to 0,
  and **A, F and the shadow A/F to 0xFF**. The vendored core left A/F alone, so
  the machine started with 0x00 there and diverged at the first flag test.

A third difference is in the interrupt path: the reference's signal step
executes the instruction in flight and accepts the interrupt at its end, so the
interrupt lands after an instruction; this port now does the same, and a halted
CPU spends its halt cycle before the interrupt.

`tools/boot-oracle` is the reference machine booted headless (JDK 22 or newer,
its own jar), driven with the wall clock removed: run until the frame's
T-states, then one step with the interrupt tick. It prints the same state as
`waterbox/run-native --dump-state`: every CPU's registers, the module ports and
a hash of the 512K. RAM is filled with this core's fixed sequence and 3D00 is
forced to 0 first, because the reference starts both from an unseeded state.

Measured with `tools/run-boot-differential.ps1`:

- **identical** at 0, 1, 2, 5, 20, 100 and 210 frames: every register of all
  four CPUs, every module port, and the 512K hash;
- at 240 to 340 frames the **512K is still identical** and only the frame's cut
  point differs by one instruction, which is the prefix-splitting difference
  recorded above (the reference fetches a prefix as a step of its own);
- **from about frame 345 the machines part company**: this port's ROM writes
  3D00 = 0x01 where the reference writes 0x00, so one releases the slaves and
  the other does not, and this one ends in the ROM's `JR $` at 0x05DE. The
  cause is not found yet. The mapped-CPU read was already found and fixed on
  the way (it must use the target module's address mapping, not a flat heap
  offset); this one is something else, and it is the first thing the next
  session should chase.

What the boot also exposed, and fixed: the machine's RAM fill is only equal to
the reference's when both use the same sequence, and `run-native`'s FNV seed was
a digit short (1469598103934665603 instead of ...6037), which made every RAM hash
it printed wrong. Both are corrected; the CPU differential's hashes were
already right.
