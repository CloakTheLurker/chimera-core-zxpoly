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
notification through register 1, and the four-CPU scheduler in the reference's
own step order (a fixed table for the frame counter's low two bits, not a plain
rotation; see the milestone 2 entry).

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
- `core/tests/test_board.cpp` - twenty-two tests, each of which fails on a
  plausible wrong implementation: power-on state, instruction timing against the
  frame counter, the step-order table, parked slaves, the wait line latched per
  iteration, halt notification, the register window, the mapped-CPU read/write
  window with its INT and NMI (including an NMI that outlives the wait), one
  interrupt per frame, 7FFD paging, heap selection, both status words, and the
  keyboard port.
- `tools/run-cpu-differential.sh` / `.ps1` - the comparison with the reference.

Not yet built: the video, the sound, the input, the `.zxp` loader, savestates,
the guest build and the package. The board maps no port to the ULA or the AY,
and the keyboard matrix has no key in it yet: `Board::ReadBusIo` answers 0xFF
for a port nothing drives, which is what an idle ZX bus reads.

## Open questions for the next milestone

- The `.zxp` loader: the format is the reference's `FormatZXP` (a 512K memory
  image, the module registers, 7FFD, the CPU state and the video mode), and the
  panel's snapshot slot already asks for it. Loading one should set the machine
  the way the reference's "open snapshot" does, then let a differential run the
  same snapshot on both machines.
- Whether to adopt the reference's per-prefix stepping. The boot, the picture,
  the sound and the input now agree everywhere except the few samples and bytes
  the different step granularity leaves at frame cuts; the platform's protocol
  synchronises on the halt handshake, so nothing functional depends on it. Split
  prefixes only if a later comparison needs the instruction-level cadence itself,
  and then revisit the signal sampling: the reference samples INT and NMI at
  prefix boundaries, which is why this port chose whole instructions in the first
  place.
- The paper is a frame-end snapshot (see milestone 3); render it line by line as
  the beam passes if a snapshot turns out to rewrite the screen mid-frame.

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
its own jar), driven with the wall clock turned into a pulse per frame: run until
the frame's T-states, then one step that carries the interrupt, the T-state
interrupt and the wall-clock pulse, which is what the emulator's own loop passes
and what advances the flash counter. It prints the same state as
`waterbox/run-native --dump-state`: every CPU's registers, the module ports and
a hash of the 512K. RAM is filled with this core's fixed sequence and 3D00 is
forced to 0 first, because the reference starts both from an unseeded state.

Measured with `tools/run-boot-differential.ps1`:

- **identical** at 1, 2, 5, 20, 100 and 210 frames: every register of all
  four CPUs, every module port, and the 512K hash (at 0 frames only the module
  registers differ: the reference assigns `index * 2` on the first reset step,
  which a zero-frame run never takes);
- at 240 to 340 frames the **512K is still identical** and only the frame's cut
  point differs by one instruction, which is the prefix-splitting difference
  recorded above (the reference fetches a prefix as a step of its own).

### The first slave handshake

From about frame 345 the machines parted company: this port released the slaves
and ran the ROM's screen code, the reference kept them parked and ended in the
ROM's `JR $` at 0x05DE. The chase (`--until-tstates`, then `--trace-t` on both
sides, then the same T-states again) found four differences, all in the
reference's scheduler and signal levels rather than in the CPU:

1. **The step order is a table, not a rotation.** `Motherboard.step` steps the
   four CPUs in `(0,3,2,1)`, `(1,2,0,3)`, `(3,0,1,2)`, `(2,3,1,0)` for the frame
   counter's low two bits. This port rotated `(0,1,2,3)` and its rotations,
   which agrees only while the CPUs do not interact. At the handshake the master
   writes the register ports and the slaves step in the same iteration, so the
   difference showed.
2. **The slaves' wait line is latched before the iteration.** The reference
   computes it in `preStep`, before any module steps; this port recomputed it at
   each module's step, so a slave that stepped after the master saw a release
   written in that same iteration. The slaves then started one iteration apart.
   The register-port wait bit reports the latched value, as `waitSignal` does.
3. **The Z80 latches the NMI on the line's edge.** `Z80.step` sets `nmiTrigger`
   on the falling edge of nNMI and keeps it until an instruction boundary, so an
   NMI raised while a slave is parked in WAIT survives the line (which is held
   for only 16 T-states). This port sampled the level and lost it. That is why
   the reference's slave entered the NMI vector at 0x0066 on release and this
   one did not.
4. **An interrupt is not taken at the end of DI or EI.** `Z80.stepAllowsInterruption`
   is cleared by DI, EI and an ED opcode the reference does not implement, so the
   NMI that arrives on the release waits one more instruction. The halt cycle
   also leaves PC on the HALT opcode (as `doHalt` does), which is what the
   slaves' status word reports.

With those fixed, and the keyboard port 0xFE answering 0xBF with no key pressed
(bits 5 and 7 set, tape input 0 — the ROM reads it before the handshake), the
boot agrees: the state is identical at 24,893,955 and 24,894,001 T-states (the
release and the NMI), identical again at the first protocol sync point after it
(the master back at 0x02B7, where the 512K hash matches too), and at frames 355
through 400 every CPU register, every module port and the whole picture are the
same. Of the 512K, **two bytes** differ: the low byte of a pushed return address
left on modules 2 and 3's stack (0xFFFC and 0xFFF8), because one NMI was pushed
one instruction later here than there. The reference, stepping a prefix fetch as
its own step, gives its slaves an extra turn every time the master executes a
prefixed instruction, so the slaves' cadence against the master is not identical.
That is departure 2 above, and it cannot be removed without splitting prefixes;
the platform's protocol does not depend on it (the master waits for the slave's
halt), so the handshake's results, the module state and the screen agree. At
1000 frames (71,680,004 T-states) the machines are still the same apart from
those two bytes; the halted slaves' R registers differ, because the number of
halt cycles between frames depends on the same cadence, and the platform's
protocol does not read R.

The trace tools this needed, kept for the next divergence: `run-native
--until-tstates/--until-pc/--trace-t/--trace-frames/--ram-pages/--dump-ram/
--watch-addr`, and the boot oracle's `--until-tstates/--until-pc`,
`BOOT_TRACE_T`, `BOOT_ITER_TRACE`, `BOOT_RAM_HEAPS`, `BOOT_DUMP_RAM`. The
oracle's trace reads the reference module's private counters through reflection,
which is the only place its `waitSignal`, `registerReadingCounter` and NMI hold
counter are visible; with them the two machines' traces are line-for-line
comparable.

What the boot also exposed, and fixed: the machine's RAM fill is only equal to
the reference's when both use the same sequence, and `run-native`'s FNV seed was
a digit short (1469598103934665603 instead of ...6037), which made every RAM hash
it printed wrong. Both are corrected; the CPU differential's hashes were
already right.

## 2026-11-17 - milestone 3: the picture

The picture is the machine's own, ported from `VideoController` and
`TimingProfile`:

- **The paper** is 512x384: the ZX screen's 256x192 pixels, each drawn as a 2x2
  block. Eight modes, which the ROM or a snapshot selects through 3D00 bits 2-4:
  modes 0-3 show one module's ordinary ULA screen with its own attributes; mode
  4 (and 5, which the reference also renders as 4) combines the four modules'
  pixels into the sixteen-colour palette (module 3 is the bright bit, module 0
  red, 1 green, 2 blue); mode 5 puts the four modules, each with its own
  attribute, in the four quadrants of every doubled pixel; mode 6 is flat where
  module 0's ink and paper are the same and combines otherwise; mode 7 puts the
  four modules in the quadrants while module 0's flash bit is clear, and
  combines or goes flat when it is set.
- **The border** is a raster of one pixel per T-state, 224 T-states by 320
  lines. It is painted per scheduler iteration for the master's T-states of the
  frame, with the colour a port 0xFE write latched: the write takes effect from
  the T-state of its strobe, which the vendored core reports four T-states later
  (`tact`), so the change lands `tact - 4` into the step.
- **The picture** is the paper centred in a 64-pixel border: a 640x512 window
  into the border raster of 16 T-states on each side (4 pixels per T-state) and
  32 raster lines above and below (2 rows per line), from the owner's fixed
  picture size. The reference's own full border would be 768x608; a core cannot
  change its picture size, so this is the centred crop.
- **The flash** flips every 25 frame ticks, at the tick and before the
  interrupt's instruction (`Motherboard.step` counts the wall clock before it
  steps the CPUs).

Measured against the reference, which now also dumps the 512x384 paper and the
224x320 border raster (`BOOT_DUMP_PAPER`, `BOOT_DUMP_BORDER`):

- the **border is byte-identical** at 1, 5, 20, 25, 100, 210, 355, 375, 400,
  500 and 1000 frames: all 71,680 pixels;
- the **paper is byte-identical** at the same frames in the mode the ROM runs
  (ZX48 CPU0), and, when both machines render the same frame's memory in each
  mode (`--render-mode` / `BOOT_RENDER_MODE`), byte-identical in **all eight
  modes** at frames 375 (flash on) and 400 and 1000 (flash off);
- the boot differential script now compares the state, the paper and the border
  and passes at 2 and 210 frames; the gate's three legs pass with the real
  picture in both flavors; `meson test` passes its three suites, and the board
  tests are 18, four of them new for the video.

The picture at frame 400 is the ROM's own test menu ("-= TEST ROM v 1.05 =-",
the six checks with their OK marks, "PRESS ANY KEY TO VIDEO TEST").

Two things this leaves:

- **The paper is a frame-end snapshot.** The reference's UI renders it in pieces
  as it repaints (and in alternating half-lines in its interlace option); a frame
  here is one call, so the paper is rendered once, from the memory the frame
  leaves behind. A game that rewrites the screen mid-frame would tear there and
  not here. The boot does not; rendering each paper line as the beam passes it
  (the reference's `syncUpdateBuffer` with a line range) is the change if a
  snapshot ever shows the difference.
- The keyboard matrix has no key in it yet: the ROM's "PRESS ANY KEY TO VIDEO
  TEST" cannot be answered until the input milestone fills `Video`'s rows.

## 2026-11-17 - milestone 4: the sound

The sound is the machine's own, ported from `Beeper`, `TurboSoundNedoPc`,
`Ay8910Chip`, `MixerUtilsABC`, `VolumeProfile` and `SndBufferContainer`:

- **The channels**: the beeper (port 0xFE's speaker and tape-out bits through the
  exponential volume profile), the first AY's three channels (AY A/B/C) and the
  second AY's (TS A/B/C), eight in all. Every iteration, after the modules step,
  the beeper's level is taken from the video's port 0xFE latch, both AY chips are
  stepped by the master's T-states, and the mixer sums them: left = TS A + AY A,
  right = TS C + AY C, middle = beeper + AY B + TS B at 0.7, scaled for five
  0..255 channels.
- **The samples**: 960 stereo pairs per frame, which is the reference's
  `SND_FREQ / 50`. The sample a level starts at is
  round(tstates * 960 / 71680), so the core produces the reference's samples, not
  a resampling of them; the package declares `samplesPerFrame: 960` and the rate
  those pairs are sampled at, 46,875 Hz (it said 48,000 until 2026-11-18, when
  the frontend's playback showed why that is the wrong number: see the entry at
  the end of this document), and the engine resamples that for playback and
  encoding. This replaces milestone 0's 903 pairs at 44.1 kHz, which was the
  wrong model (71,680 T is 20.48 ms, not 20).
- **The AY clock**: the chips are stepped with the master's *steps*, not its
  instructions. The reference's Z80 fetches each prefix byte as a step of its own
  (4 T-states), and an AY counter resets to 0 when it reaches its period rather
  than subtracting it, so the grouping of the T-states changes the phase. A
  17-T-state prefixed instruction therefore arrives as 4 + 13 there and as one
  17-T-state step here, which moves a tone edge. `Module::Step` now reports the
  split (4 T-states per prefix byte, 4 + 4 + the rest for an indexed CB
  instruction) and the board feeds the AY in those pieces. Without it the same
  test differed in 2,403 of 76,800 pairs; with it, 5.
- **The AY reset phase**: the reference seeds the chips' counter phase from
  `System.nanoTime()`, so its own runs differ from each other. The core starts the
  counters at 0 (as with the RAM fill and 3D00), and the boot oracle sets the
  reference's counters to 0 after its reset step, so the two can be compared.
- **The low-pass filter** is off: it is a user option in the reference
  (`LPF_ACTIVE`, default false) and a core has no such setting. The option's
  filters are not ported.

Measured with the new `tools/run-sound-differential.ps1` (and `.sh`), which
drives both machines with `tools/sound-test.txt` - port writes at frame
boundaries that toggle the beeper's speaker and tape-out bits and program both
AY chips: tone periods, amplitudes, the envelope, the noise and the mixer:

- **76,795 of 76,800 stereo pairs are identical** over 80 frames; the five that
  are not are one sample from a boundary, at a tone edge the reference's
  mid-instruction frame cut places on the other side of a sample. Over 200
  frames, 55 pairs are one or two samples from a boundary and four pairs differ
  by two samples, all at tone edges in the frames that follow a cut - the same
  frame-cut departure the boot differential records. The tool counts a pair
  within two samples of the reference's as the same waveform and fails on
  anything else, so a real change in frequency, level or phase still shows.
- `meson test` passes its three suites, the board tests are 21 (three new: an AY
  chip's tone and register masks, TurboSound's two chips on the ports, and the
  beeper's level, the mixer and the sample positions); the gate's three legs pass
  with the sound in both flavors; the package still assembles (36 files) with the
  new audio declaration and Chimera's contract test passes on it.

What this leaves for the input milestone: the keyboard matrix (the ROM's "PRESS
ANY KEY TO VIDEO TEST" cannot be answered yet), the Kempston joystick, and the
tape input bit that the beeper's level already reserves.

## 2026-11-17 - milestone 5: the input

The input is the machine's own: one 64-bit button mask, in the order the package
declares (and movies record), becomes the keyboard matrix and the Kempston port
every frame.

- **The mask**: bits 0-4 are the Kempston joystick (up, down, left, right, fire)
  and bits 5-44 the 40 keys of the matrix in the platform's half-row order, which
  is `KeyboardKempstonAndTapeIn`'s `ZXKEY_*` layout: row 0 is Caps Shift, Z, X,
  C, V and row 7 is Space, Symbol Shift, M, N, B. `Board::SetButtons` clears a
  bit in a row's byte for each pressed key (0 is down, as the ULA reads it) and
  sets the Kempston bits (right 1, left 2, down 4, up 8, fire 16).
- **The ports**: port 0x00FE reads the matrix (the high byte selects rows, bits 5
  and 7 read 1, the tape bit 6 is 0), and port 0x1F reads the Kempston buffer,
  which is what `KeyboardKempstonAndTapeIn.readIo` does in ZX-Poly mode. Both
  were already in `Board::ReadBusIo` from the keyboard work in milestone 2; the
  Kempston port and the mask are new.
- **The machine**: `ApplyMask` and `SetButton` now call `Board::SetButtons`, and a
  power-on clears the keyboard and the joystick, as `KeyboardKempstonAndTapeIn.doReset`
  does.

Measured:
- `core/tests/test_board.cpp` has a new test: the mask sets the Kempston port and
  the right rows (A is row 1 bit 0, Q row 2 bit 0, Space row 7 bit 0, an untouched
  row reads 0x1F) and a power-on clears it: 22 tests in all.
- **The ROM answers a key on both machines**: the boot differential now takes a
  button mask and a frame window (`-InputMask/-InputFrom/-InputTo`, and
  `BOOT_INPUT_MASK/BOOT_INPUT_FROM/BOOT_INPUT_TO` in the oracle, which drives the
  reference's own input path - a KeyEvent per key through its AWT-to-ZXKEY
  mapping, and its Kempston methods). The ROM's menu waits for a key at about
  frame 345; pressing A from frame 350 to 500 makes both machines leave the wait,
  switch 3D00 to mode 5 and then 4, and run the ROM's video test. At 500 frames
  the paper and the border are byte-identical, the 512K differs in **2 bytes**
  (the stack bytes milestone 2 recorded) and only the refresh register differs in
  the CPU state. The gate's input leg now holds that key: native and guest agree
  on the machine after the video test has started (state `cc15e302e3f356f8`).
- The boot differential's state comparison now masks the RAM hash and the refresh
  register, and compares the RAM byte for byte, accepting at most eight differing
  bytes: after the handshake the two machines leave two stack bytes and R
  different (the frame-cut departure), and a real difference still fails the leg.
  At frames where the cut lands mid-instruction the PC of one CPU can be one
  instruction off, which the comparison reports rather than hides - the input
  leg uses frame 500, where it does not.

What this leaves for the snapshot milestone: the `.zxp` loader (its format is
`FormatZXP` in the reference), the tape (the input's tape bit and the sound's
tape level are already reserved), and the savestate exercises.

## 2026-11-17 - milestone 6: the .zxp snapshots, and the six editions

The platform's own snapshots load and run. `core/zxp.{h,cpp}` parses the format
the reference's `ZxEmlSnapshotFormat` defines (a JBBP script: magic `0xC0BA0100`,
flags, 3D00 and port FE, per-CPU 7FFD and registers 0-3, the four CPUs' register
pairs including the shadow sets, IM, IFF1/IFF2, PC and SP, then per CPU a count
of heap pages and each page's index with 16K of data). The six editions ship
files with three pages a CPU (heap pages 5, 2 and 0), so the rest of the 512K is
whatever the RAM fill left there - the same fixed sequence on both machines.

- `Board::LoadSnapshot` applies the reference's own load order: a power-on state
  (the RAM fill, the devices and the modules reset), then the module ports, the
  four CPUs' registers and the pages into each module's heap, then 3D00 (video
  mode, mapped CPU, wait) and the border colour. No reset line is armed
  afterwards, because the reference loads a snapshot into a running machine
  (`forceResetAllCpu` + `resetIoDevices` + `FormatZXP`, not a board reset). The
  transient module state (reset counter, register window, INT/NMI hold counters,
  wait and stop-address) is cleared the way a running machine has it.
- `Machine::OpenGameFile` reads a file into a fixed buffer and loads it; `Reset`
  re-applies a loaded snapshot, so a frontend reset starts the game again. The
  guest's `Init` reads `rom.name` (the real name the engine mounts) and opens
  that, then the `/name` alias and `rom`, exactly as the unrealspeccyp core does;
  without a mountable file it boots the ROM as before. The native harness takes
  `--snapshot FILE`. The local host driver (`build/guest/run-wbx`) mounts a
  game file the way the engine does (`--game FILE`: the file under its own
  name, under `/name`, under `rom`, and `rom.name` naming it), so the guest's
  own path is exercised here: the gate's `m0-snapshot` leg builds a small .zxp
  and requires the two flavors to agree, and so do the six editions (at 300
  frames the guest prints the same picture hash, sound hash, T-states and
  combined state hash as the native harness).
- The boot oracle takes `--snapshot FILE` and loads it the way the emulator's UI
  does (`forceResetAllCpu`, `resetIoDevices`, `FormatZXP.loadFromArray`), after
  the same RAM fill, with the frame counter and the AY counter phase normalised
  as in the boot case. The boot differential script takes `-Snapshot` and
  compares state, paper, border and the 512K; it also aligns the reference to the
  port's frame counter, because a frame boundary can land on a different
  instruction in the two machines.

Measured with `tools/run-boot-differential.ps1 -Snapshot ROMs/<name>.zxp` at 120
and 300 frames, on all six editions:

- **flyshark** and **OFCZXPOLY**: identical in every register, the module ports,
  the paper, the border and the whole 512K;
- **Alien8** and **ComandoQuatro**: identical except the refresh register and
  3 (Alien8) or 0 (ComandoQuatro) stack bytes - the frame-cut artifacts the boot
  has too;
- **buratino_adventures**: the 512K and the picture are identical; the CPU state
  is one instruction apart at the frame cut;
- **SummerSanta2022** is the one edition whose *state* drifts: the reference's
  frame cut lands in the middle of a prefixed instruction, so its frame
  interrupt fires one instruction earlier in the ROM's status-wait loop
  (0x02B3 against 0x02B5) and the game's ISR entry differs. The picture still
  matches at 120 and 300 frames, but the game's internals do not. This is the
  per-prefix stepping departure showing its cost; closing it means stepping the
  CPU a prefix at a time, which `docs/PLAN.md` has deferred.

`core/tests/test_board.cpp` has a new test that builds a minimal .zxp in memory
and checks the ports, the CPU registers (including the shadow sets, I and R), IM,
the IFF flags, the video mode and the border, and that a truncated file is
refused: 23 tests in all.

The package was checked where it is actually used. Chimera's own
`test-packages` passes 24/24 on it, and a 1.0.0 CSX build's C# suite passes
17/17 package tests and 14/14 language/mnemonic tests. Run headless through the
1.0.0 Windows bundle (`--headless --chromeless --core <package> --dump-type
imagesequence`), flyshark and Alien8 open from their `.zxp` and draw their own
loaders at 640x512 with the platform's palette (117 frames dumped of 120 asked,
the rest dropped by the dump). That is the direct-open mount; the project-style
mount (the bare file name in `rom.name`) is the gate's `m0-snapshot` leg.

What this leaves for the last milestone: savestates (the waterbox arena carries
the machine; they need exercising, not code), and the tape and disk images the
scope put after the snapshots.

## 2026-11-17 - milestone 7: savestates, exercised

Savestates need no code of their own. The host copies the arena the guest runs
in, and everything the machine is lives there: `Machine` is allocated with
`new` on the guest's heap, so the board (the 512K, the four modules and their
CPUs, the video buffer, the sound chip), the loaded `.zxp`'s bytes, the frame
and button counters, and the guest's own `g_machine` pointer all travel with
the arena. The engine's savestates therefore carry this core as they carry any
other; what was missing was proof that a state taken mid-run resumes to the
same machine.

The local host driver (`build/guest/run-wbx`) can now take one and apply one:
`--save-state FILE`, `--load-state FILE`, and `--seed-bhash HEX` /
`--seed-mhash HEX` so a resumed run can carry on the hash an earlier run began
(frames 151-300 fold onto frames 1-150 and must equal one 300-frame run).

Measured:

- the gate's `m0-state` leg: 300 frames straight against 150 frames + a state +
  150 frames in a new process - the same picture hash, sound hash and
  T-states;
- the gate's `m0-state-game` leg, where a game file is present: flyshark with
  the fire button held from frame 350, a state at frame 400, and 100 frames
  resumed in a new process with the same button held - again the same
  `bhash`, `mhash` and `tstates` as the straight 500-frame run (63e6d68e93553805,
  e0ef02cd43c27795, 35840004). The leg says why it was skipped where the games
  are absent.

The state file the driver writes is 3.0 MB for this machine, and the engine's
container then compresses it; that size is the host's business, not the core's.

What is left is out of the agreed scope: the tape and the disk images.

## 2026-11-17 - the disk editions: a .trd becomes a .zxp

Two of the platform's editions (ATW2, ZXWord) are distributed as TR-DOS disks,
not snapshots. Such a disk carries a small ZX-Poly loader (`ploader.C`) and four
per-CPU files (`a1 0C` .. `a1 3C`, one per module, each the module's memory from
0x5FB4 up). The loader loads each file with TR-DOS into 0x5FB4, copies it into
that module's heap, copies its own region (0x4000-0x5FB3) into every module,
saves its registers in its own code area, writes a `JP RUNCODE` reset command
for the four CPUs, and sets 3D00 = 0x93 (ZX-Poly 16 colours, all CPUs reset).
The whole game is on the disk: nothing is fetched later.

`tools/trd-to-zxp` (`TrdToZxp.java`, with a `.sh` and a `.ps1` runner) builds
that machine state directly, because running the loader itself would need a
TR-DOS ROM and a person typing `RUN`:

- it reads the disk's catalogue (128 entries of 16 bytes; the last two are the
  sector index and then the track index - the other way round from what one
  expects, which is why a first parser puts `boot.B` at the wrong sector),
- places the four plane files at 0x5FB4 in their module's heap and the loader at
  its load address, copies the common area, and fills the loader's register
  block (zeroed registers; the stack at 0x5FB0, just below the game, as
  `CLEAR 24499` in the disk's `boot.B` leaves it),
- sets the module ports (7FFD 0x30, and `0x10` extra in reg0 for the slaves' IO
  writes), PC = RUNCODE, and 3D00 = 0x91 (the same, without the reset bit),
- saves with the reference's own `FormatZXP`, so the file is the reference's
  format and the machine is the one the loader leaves.

Two facts about the platform came out of this that the six snapshot editions
never exposed:

- **The games call the machine's ROM.** ATW2's relocator does `JP 0x33C3`, which
  in the 48K ROM is `LDIR;RET`, and its IM 1 interrupt handler at 0x0038 is the
  ROM's. With the core's built-in test ROM the game halts in the relocator; with
  a real 48K ROM it runs. The package therefore declares the ROM as firmware
  (`zx48.rom`, 16K, required when the program slot holds a file), and the guest
  loads it over the built-in test ROM when a project supplies one. A project
  with no game still boots the test ROM and needs nothing (the reference asks
  for a 128 ROM for the same reason: "ZX-Spectrum 128 ROM is required to load
  snapshots").
- The four plane files are *not* copies of one program: ATW2's differ in 1,260
  bytes, the per-module colouring of a ZX-Poly game.

Measured:

- the .zxp's paper at frame 400 (title screen, "AFTER THE WAR") is byte for
  byte the reference's: 0 of 786,432 bytes differ, with the same 48K ROM;
- it is playable: pressing 1 at frame 450 starts the level, and at frame 700 the
  picture is the game's own 16-colour screen (the paper dump is what
  `tools/trd-to-zxp` and the core produce identically);
- the CSX 1.0.0 Windows bundle runs it headless (`--core <package> --firmware
  zx48.rom=<path> --dump-type imagesequence`): the title screen at 640x512, then
  the level;
- Chimera's `test-packages` passes 24/24 with the firmware declaration, and the
  disk edition's texts are in all 26 languages the package carries.

The one place this is not the loader's own work: the loader's saved registers
are zeroed rather than the TR-DOS session's, and the ~7 KB above the planes is
whatever the reset left. The game initialises what it uses, which the playable
screen shows; a state saved by the emulator after the loader ran would carry the
TR-DOS session's registers instead.

ATW2's conversion also ships as a BPS patch (`tools/trd-to-zxp/atw2_trd2zxp.bps`)
so it needs neither the reference jar nor a JDK: apply it to `atw2.trd` and
rename the result to `atw2.zxp`. The patch was checked against the format's
specification with `tools/trd-to-zxp/apply-bps.py`: source CRC32 `5A0BAB66`,
target `1BFE0A49`, patch `647DAB2A`, and the target is byte for byte the
converter's output (`cmp` reports no difference; 524,470 bytes). The applier's
checksums mean a wrong disk is refused rather than patched into nonsense.

The patch stays in the repository by the owner's decision (2026-11-18): it is a
delta against `atw2.trd`, whose CRC32 it checks, so it does nothing without the
game's own disk and is not the game itself. That is the reasoning `AGENTS.md`
records next to the rule that games stay outside the tree.

The firmware declaration names the ROM by SHA1 (`5EA7C2B8...`, the 1982 48K
image) rather than by size alone, for two reasons. The window identifies a
firmware file by its hash, not by its name, so the owner's ROM is found where it
lies and the row comes up green without anything being chosen - and choosing a
file from a long list is where a 1.0.0 frontend crashed while restoring the
window's scroll position (fixed in the fork as `86058435`). A project that
supplies the usual dump also has it recognised rather than questioned. A
different 16K dump is still accepted and shown as unrecognised - the engine's
own rule that a good dump may be one the package never saw - so the pin guides,
it does not refuse.

## 2026-11-18 - the sound rate the package declares

The package declared `rate: 48000` with `samplesPerFrame: 960`, which is the
reference's model: its buffer holds 48000/50 pairs per interrupt and its frame
is driven by a 50 Hz wall clock. This machine's frame is the Pentagon one,
71,680 T at 3.5 MHz = 20.48 ms, and the core fills the same 960 pairs for it, so
the pairs are sampled at 960 / 0.02048 = 46,875 Hz. The declared 48,000 was
therefore a promise the core did not keep.

Chimera resamples from the declared rate to 44,100 and plays one frame's worth
per frame: 960 x 44,100/48,000 = 882 pairs a frame at 48.828 frames a second =
43,066 Hz of sound into a 44,100 Hz device. A device fed 2.3% short every second
repeats buffers to keep up, and that is heard as a pitch that wobbles rather
than one that is a little flat. The owner reported exactly that.

The fix is the honest number: `rate: 46875`, which is 960 pairs over 20.48 ms
to the sample. The engine then resamples 46,875 to 44,100 - 903 pairs a frame -
and a frame's worth fills the device exactly at the machine's frame rate.

Measured: the package rebuilds and Chimera's `test-packages` passes 24 of 24;
the CSX 1.0.0 contract suites pass 17 and 14. The sound differential is
untouched, because the generated pairs are unchanged - only the rate that says
how fast they arrive. What was not measured here: listening to a device, which
the reasoning above and the owner's report have to stand on until someone does.

## 2026-11-18 - the halted CPU's return address

The owner reported that Alien8's title screen answered neither Enter nor Space.
The machine was not deaf: with the 48K ROM (the .zxp needs one) every key came
back from the port - 0xBFFE read 0xBE with Enter held, 0xBF otherwise, on all
four modules - and the read came from the ROM's own KEY-SCAN, exactly as in the
reference. The two machines were byte for byte the same at the frame before the
press.

The first difference was one instruction wide, in the ROM's PAUSE (`0x1F3D`):
PAUSE waits for the "new key" flag by HALTing and testing the flag after each
frame's interrupt. The reference leaves the HALT, checks the flag and leaves the
PAUSE; this port stayed on the HALT for ever. The cause is where the two agree
too well: the reference's `doHalt` steps PC back onto the HALT opcode, and the
port's wrapper keeps PC there as well - but the reference's `_resetHalt`, which
every interrupt and NMI runs first, then steps PC *past* the HALT before the
return address is pushed. The vendored `eZ80::Int` pushes PC as it stands, so
every interrupt returned to the HALT, the flag was never re-read, and any wait
built on HALT (the ROM's PAUSE, a game's keyboard wait) never ended. A key could
be read and the machine would still wait for it.

`Cpu::ResetHalt` now does what `_resetHalt` does - PC+1 and clear the halt - and
`StepOnce` calls it before `Int`/`Nmi`. The test in `core/tests/test_board.cpp`
is a six-instruction ROM program (XOR A; EI; HALT; INC A; LD (0x8000),A; HALT)
with RETI at 0x0038: without the fix the byte stays 0 and PC stays on the HALT,
with it the instruction after the HALT runs. 24 tests.

Measured after the change:

- Alien8 with the 48K ROM, Enter held at frames 300-400: the game starts (PC in
  0xBC0x, the title screen gone), and at frame 700 the 512K and the picture are
  byte for byte the reference's - **0 RAM bytes, 0 paper bytes** - with only the
  register file differing at the frame cut.
- The six editions at 120 and 300 frames: flyshark and OFCZXPOLY exact; Alien8
  and ComandoQuatro 0 RAM bytes and the refresh register (Alien8 was 3 bytes
  before this change); buratino the same 512K and picture, one instruction apart
  at the cut; SummerSanta2022 unchanged (8 bytes and the drift the earlier entry
  records, which is the per-prefix stepping departure).
- The boot (test ROM) at 60 and 210 frames: exact. The gate's 6 legs and
  `meson test`'s 3 suites pass.
- ATW2 with the 48K ROM at 300 frames: the picture is the reference's and 108 RAM
  bytes differ - the same number before this change, so that is the earlier,
  separate difference and not this one.

## 2026-11-18 - lag frames: the frame nobody polled

Chimera marks a frame as a lag frame when the core's `lag.inputWasRead` export
answers 0 after it - "a frame nobody polled", as its core contract puts it. This
port exported `InputWasRead` as a constant 0, so every frame of every game was a
lag frame in the frontend, and TAStudio's lag column and "skip lag frames" had
nothing to work with.

- `Board::ReadBusIo` sets the flag when a read reaches the player: the keyboard
  port (low byte 0xFE, the only address the keyboard answers at in ZX-Poly mode)
  or the Kempston joystick (0x1F). A read through the mapped-CPU window is memory
  and does not count. `Board::RunFrame` clears the flag before the frame runs, so
  the answer covers one frame together with its interrupt.
- `Machine::InputWasRead` reports it, the guest export answers from the machine,
  and the package declares it the way a core must:
  `"lag": { "inputWasRead": "InputWasRead" }` in `waterbox.config`.
- Both harnesses print `input=<the last frame>` and `lag=<frames nobody polled>`,
  and the gate now requires native and guest to agree on `input` as well as the
  state and the T-states.

Measured over 300 frames. With the 48K ROM, Alien8 has 1 lag frame: the ROM's
interrupt handler polls the keyboard every frame, so the game is never waiting on
a frame nobody polled. With the built-in test ROM - the machine's own behaviour,
not a constant - the boot is 300 of 300 lag (it scans keys only after its own
start-up), Alien8 300, SummerSanta2022 300, buratino 300, flyshark 289,
ComandoQuatro 280 and OFCZXPOLY 268. Native and guest agree on both fields (the
boot: `input=0 lag=60` in each). 25 board tests, three of them new: a program
that reads 0xFE or 0x1F polled, one that waits in a `JR` loop did not, and the
frame after starts the answer again.

## 2026-11-18 - Init answers 1: a project with no snapshot

The owner reported "ZX-Poly could not load this file." for a project with no
snapshot in the program slot. The message is the engine's, and it is shown for
exactly one reason (session.cpp): `Init` was called as an `int32_t` and did not
answer exactly 1. This export was declared `bool`, which the ABI returns in AL
alone, leaving the rest of RAX whatever the last call left there - a probe that
calls it the engine's way read `0xFF000001` for a machine that had started
correctly. With a snapshot mounted the same call can happen to answer 1, which is
why the failure looked like "only when nothing is selected".

- `Init` is `int32_t` and returns 1. Nothing mounted means nothing to load, and
  the machine boots the ROM, which is the ordinary state of a new project.
- A mounted file that is not a .zxp is refused: `Init` returns 0 and the new
  optional `GetLoadError` export answers "the file is not a ZX-Poly snapshot
  (this core reads .zxp files)". Booting an empty machine instead looked like the
  file loading and then doing nothing.
- `run-wbx` now requires exactly 1 and prints the refusal reason, because the
  engine's rule is exact: "nonzero is fine" is the check that hid this.
- The gate has a leg for the refusal (a document mounted in the program slot must
  be refused with that reason). Both halves were broken once and seen to fail:
  returning 1 after a failed load turned `m0-refuse` red, and putting the `bool`
  back made every parity leg red with "Init answered -16777215, not 1".

Verified through the engine and in the 1.0.0 bundle. `chimera-run` on a project
with no file printed "ZX-Poly could not load this file." before and runs 3 frames
after; the 1.0.0 bundle, given the same project and the pre-fix guest, showed the
same message and with the fix dumped 5 frames. A project whose program slot holds
a file that is not a snapshot now says "ZX-Poly: the file is not a ZX-Poly
snapshot (this core reads .zxp files)".

## 2026-11-18 - Covox, TurboSound and the border width

The owner asked for Covox and TurboSound as toggleable settings and for a border
width setting (full, short, none). The defaults are the reference's for the two
sound devices - both off - and the owner's 640x512 window for the border, which
is what this core has always drawn.

- **The mixer** is now `MixerUtilsABC`'s four pairs, chosen as the reference's
  `Beeper` chooses them from `covoxPresented`/`turboSoundPresented`: three
  0..255 channels (beeper + one AY), four with the Covox, five with the pair and
  six with both, each scaled by `Short.MAX_VALUE / (255 * N)` with the middle at
  0.7. The same loudest beeper reads 7646, 5734, 4587 and 3823 in the four.
- **The Covox** is `CovoxFb`: a write with 0xFB in its low byte sets the channel
  to the raw 0..255 value (the reference gates it on `!isTrdosActive()`, which
  this machine, having no TR-DOS, always satisfies). Off, the port is unused and
  the channel stays silent.
- **The AY** without the pair is `Zx128Ay8910`: the same ports, one chip, and
  the value written to an address port is a register number, so 0xFF latches
  register 15 instead of selecting a second chip. With the pair it is
  `TurboSoundNedoPc`, chip 0 by 0xFF and chip 1 by 0xFE.
- **The border width** is `VideoController`'s `BorderWidth`: full is the owner's
  640x512 (64 pixels of border each side), short 544x416 (16 pixels each side,
  the reference's `BORDER_SHORT`) and none 512x384 (the paper alone). The
  reference's own full border would be 768x608 and would change the picture the
  owner fixed; the sizes are otherwise the reference's. The picture size is
  reported by `GetVideoWidth`/`GetVideoHeight`, which the engine reads once
  after Init; the raster and the paper are kept whole, so a savestate taken in
  one width restores in another (the window is a display setting, not state).

Measured: the boot's mixed audio is unchanged by the defaults because the boot
is silent (a zero middle mixes to zero at any scale), and the gate's parity legs
report the same state in both flavors at `covox=1 ts=0`, `covox=0 ts=1`,
`video=544x416` and `video=512x384`. 27 board tests, three new (the single AY's
register latch, the Covox port with and without the card, the four mixes) and
one extended (the three picture sizes and the paper's corner in each). The gate
gained `m0-settings-covox`, `-turbo`, `-border-short` and `-border-none`, each
with a teeth leg that requires the setting to have arrived where the plain boot
had the other value. Broken once and seen to fail: a guest that ignored `covox`
and a native harness that ignored `--border` turned 6 of the 15 legs red.

The two disks the owner named for the test, `SpiderCovox.trd` and `fear.trd`,
are ordinary TR-DOS disks (`boot.B` loaders, no `ploader.C`): the converter
refuses them and this core has no TR-DOS, so the owner chose to add TR-DOS
support rather than substitute a synthetic test. That is the next entry.

The settings' texts and the three border labels are keys in all 25 language
tables of the package (English is the source; the other 24 are AI-assisted and
have not been reviewed by native speakers, as the rest of the tables' settings
texts).

## 2026-11-18 - The cursor keys, the auto boot and the ROM set tool

Four things the owner asked for on top of TR-DOS:

- **The cursor keys controller.** The package's last five buttons (bits 45-49,
  appended so every existing mask keeps its meaning) are the Spectrum's own
  cursor keys: Caps Shift held with 7, 6, 5 or 8 for up, down, left and right,
  and with 0 for fire. `Board::SetButtons` turns them into those two matrix keys
  each, so a game that reads the keyboard at 0xFE plays on the arrow keys, and a
  project can use either scheme - the Kempston joystick or the cursor keys. They
  are the package's **third player** (`"players"` in the input declaration, named
  "Cursor keys" in `playerNames`), so Chimera gives them their own column in
  Controller Config and their own group in TAStudio's piano roll, and
  `default_keybinds.json` puts the Kempston and the cursor keys both on the
  arrow keys.
- **The auto TR-DOS boot** (`trdosBoot`, on by default): a disk project presses
  the keys itself - Up and Enter at the 128 menu, R and Enter at the TR-DOS
  prompt - as input at frames 100, 115, 150 and 165, three frames each. Because
  it is the machine's input, a person's keys still reach it, and the run is the
  same machine as pressing them by hand: `--trdos-boot` and `--key-script` give
  the same state at 900 frames (`312ebc17800048a1`), which is what the gate's
  disk leg now compares.
- **`tools/make-zx128-rom.py`** builds the 48K ROM set (`zx128.rom`) from a folder
  or from the archive the reference fetches (`UKV12F5.ZIP`), printing each page's
  hash; the reference's set reproduces the pinned
  `F8427EB2083815E06B4BAE1F7370EBCEF95D7FB2` exactly.
- **The README** is restructured: the status is its own section, with the
  settings, the cursor keys and the disk boot in it, and "What a project supplies"
  says which firmware a `.zxp` project and a disk project need.

31 board tests (the cursor chords are one; broken once and seen red by removing
the Up chord) and the gate's disk leg now runs the auto boot against the key
script.

## 2026-11-18 - TR-DOS: the 128K board, the beta-disc and a disk boot

The owner asked for TR-DOS so `SpiderCovox.trd` and `fear.trd` run as disks. They
are ordinary TR-DOS images (a `boot.B` loader, no `ploader.C`), so the platform's
converter refuses them and they need a real TR-DOS machine.

**How ZX-Poly itself is set up** (`MainForm.loadRom`, `RomLoader`, `RomData`, and
`extern/zxpoly/current_project_notes.txt`): the ROM is one 48K image of three 16K
pages - 128 BASIC, 48 BASIC, TR-DOS (`new RomData(url, rom128, rom48, romTrdos)`,
or a local `bootstrap.rom` cut to three pages) - and the module reads the TR-DOS
page at `address + 0x8000`. The notes give the recipe for a disk: **Options ->
ZX-128**, Timing = PENTAGON128, a 128+TR-DOS ROM, the disk in drive A, then
**Up, Enter** at the 128 menu to enter TR-DOS and **R, Enter** at its prompt.

- **The board.** `BoardMode::kZx128` (the reference's `BoardMode.ZX128`): one CPU
  (module 0) stepped alone, the frame interrupt withheld by 7FFD's bit 7, the 48
  and 128 BASIC pages chosen by bit 4, the TR-DOS page paged in by the same M1
  trap at 0x3D00 and kept while the program runs below 0x4000, the 7FFD banks of
  the module's own 128K at 0xC000, and no 3D00, mapped-CPU or register logic.
  `.zxp` projects stay on the platform's board; the boot hash there is unchanged
  (`cd6fe0879284bfe5`).
- **The ROM set** is one 48K firmware, `zx128.rom`, in the reference's page order
  (the same image it wraps), and the disk is a project slot of its own (`disk`,
  format `trd`) with its firmware required when the slot is filled.
- **The chip** is `K1818VG93` ported as the state machine it is: a disk turn of
  four frames with a 4 ms index mark, a sector a sixteenth of a turn, the type-I
  status (TR00 and the index mark), a read sector positioning the head and then
  handing over one byte per iteration with the chip's two-byte timeout, a write
  sector taking the program's bytes the same way, read address's six bytes, and
  the track commands' paces. Two things were what actually unblocked it: the
  **index mark** (without it TR-DOS polls status 0x1F forever - every earlier
  "loop" was this) and a **clean status at the start of the sector commands**
  (the reference's `resetStatus(false)`).

Measured at 900 frames, both demos boot and run: `SpiderCovox.trd` reaches its
"COVOX / SPIDER" screen, and `fear.trd` its faces and "PeopLe do..." screen. The
owner's test then works: SpiderCovox's mixed audio changes with the Covox fitted
(`mhash` 2ff87d7ab865d0fb plain, 8a546da0068bd998 with `covox`) while its picture
does not (`bhash` 570129aeac83ba7d in both), and fear's audio changes with the
TurboSound pair (`ecc7952b7f6db84a` plain, `d144df8146111212` with `turboSound`)
- as does its picture, which the demo itself draws differently. The gate has a
disk leg that does exactly that comparison and skips in a checkout without the
ROM set and the disk. 30 board tests, the chip's timing exercised through a read
sector, a write sector, a record-not-found and read address.

Not modelled: write track (formatting) reports "not found", and a write sector
ends the way the chip does - the driver has to send its force interrupt, which
the test does.

## 2026-12-13 - the debugger: `trace_memory`, `trace_cpu` and the registers

The owner asked for the MCP server's debugging tools in this core. The engine
side was already there (the trace group, the memory callback group and the
register group; `source/engine/source/session.cpp`); the core now answers them.
The code is `core/debug.{h,cpp}`, the exports are in `waterbox/wbx-entry.cpp`,
and the board calls the hooks at each instruction and each memory access.

**One scope per CPU.** ZX-Poly is four CPUs over one 512K, and each module's
64K address space is its own view of that memory (heap, 7FFD banks, ROM page).
A single `System Bus` would make the same address mean four different places, so
the core names four scopes, `P1 System Bus` to `P4 System Bus`; `trace_memory`
takes the first when the caller does not name one, which is the master CPU. The
trace has no scope argument (the engine's `TraceSetEnabled` is one flag), so
every line starts with the CPU it belongs to and all four are traced together.
The header says so: `ZX-Poly: P1-P4, PC and opcode bytes | AF, BC, DE, HL, IX,
IY, SP`.

**The trace.** One line per instruction, for each CPU, appended after it ran:
`P1 PC:4AA8 OP:F3\tAF:FFFF BC:0000 ... SP:5FB0`. The registers are copied before
the instruction, so they are the state it started from; the bytes are the ones
it actually fetched, prefixes and operands included. Showing the operands is
harder than it looks in this CPU: only the opcode goes through `Fetch`; an
operand is `Read(pc++)`, and by the time the handler sees it the PC has already
moved. The core grows one hook, `Z80_Fetch(addr)` before the read (the vendored
CPU's own note is in `cpu/LOCAL_CHANGES.md`), and a read between the
instruction's first byte and the current PC is an operand. A data read at the
next instruction's address is at the PC itself, not before it, so it stays a
read. The one case this cannot tell apart is a program that reads a byte inside
its own instruction; that is reported as an instruction byte, and
`docs/BUILDING.md` says so.

The buffer is 8 MiB of `ECL_INVISIBLE` memory. The engine drains it once a
frame, so it needs a frame's lines and some room, not a session's; a full buffer
stops appending, keeps what fit and leaves the overflow flag for the next drain.
`TraceSetEnabled(0)` and `TraceClear` empty it, as the engine expects. The trace
is off at probe time (`session.cpp` calls `TraceSetEnabled(0)`).

**The watches.** A table of 64 addresses per kind (execute, read, write) and per
CPU scope, plus one any-address flag per kind and scope; a full table refuses
rather than dropping a watch. A read or a write reports its byte and may have it
replaced (the replaceable bits are `1 << 1 | 1 << 2`); an execute watch is the
instruction about to run. The callback address arrives before Init and is only
stored; the scopes are a constant. `GetMemoryCallbackPc` returns the address of
the instruction making the access, set before each call: the instruction's own
for an execute, and the current instruction for a read or write.

**The registers.** 22 per CPU, named `P1 A` to `P4 R`: A, F, B, C, D, E, H, L and
their shadows, IX, IY, SP, PC, I and R. `SetRegisterValue` writes any of them;
`GetRegisterRoles` names the first CPU's `pc`, `sp` and `flags`, which is what
the debugger's status line uses.

**Nothing is in a savestate.** The buffer, the table, the callback address and
the per-instruction scratch are all in the same invisible section. A state saved
with tracing on and one saved with it off are the same 2,828,424 bytes, and a
load keeps the watches because they were never part of the machine. The engine
turns tracing on again and clears the buffer after a load, which is the contract.

Measured (WSL, gcc 13, the build at this commit):

- The gate passes **21 legs, 0 failed** - the 16 from before, unchanged, and
  `trace:available`, `trace:lines`, `trace:determinism`, `trace:memory` and
  `trace:overflow`. The traced frame is byte for byte the same in the native and
  sandbox builds (12,192 lines at frame 1, 36,596 over three); the 12-frame
  undrained run fills the 8 MiB at the same line in both, with the flag set; a
  read, a write and an execute watch give the same hits with the same values and
  PCs.
- The board tests are **41** (31 before; ten new: the trace, four CPUs, overflow,
  determinism, watches, replacement, the full table, the scopes, a watch across
  a power-on, and the registers). The core suite passed.
- The CPU suites print **8,741 passed, 52 failed, 24 skipped**, the same numbers
  as `cpu/tests/results/` (the 52 are the fork's contended-R cases). The
  differential matched **195 of 200** and **491 of 500** cases, with 5 and 9 not
  comparable by design; no case differed.
- One traced frame of the boot is 12,192 lines; with ATW2 loaded, 13,732. The
  8 MiB buffer holds about 93,000 lines, so the once-a-frame drain has room.
- 20 frames take 0.72 s plain and 1.13 s traced on this machine (about 20 ms a
  frame of `snprintf` and the drain at four CPUs); a trace is for frames, not
  for minutes.
- In the MCP server without a window, against the package: `trace_cpu` for one
  frame answered 13,732 lines; its filter `PC:4AA8` gave the four CPUs' first
  instruction; `trace_memory` execute at `4AA8` gave one hit with `pc_hex`
  `0x4AA8`, a read at `4B02` gave two hits (first `value_hex` `0xEC`, PC
  `0x4AB0`) with all 88 registers on each, a write at `5FAF` gave one hit
  (`0x4A`, PC `0x4AD2`), and the P2 scope took the same execute watch and
  reported `P2 System Bus`. `registers` showed the 88 names and `P1 PC` was
  `0x4AA8`. The state was put back after every trace.

The read trace (`--read-trace LO:HI:MAX[:FROM]`, a harness-only survey of which
addresses a boot loader reads) was already in the working tree and is kept; its
fetch detection now uses the new hook instead of comparing the address with the
PC, so a data read at the byte about to be fetched is no longer called a fetch.
It is not part of the engine's tools.

Not there: a disassembly in the trace (the bytes are there; no mnemonics), a
per-CPU trace switch (all four are traced), and any stop inside a frame. The
waterbox ABI reports a hit during the frame and the frontend decides at the
boundary; single-step is still a frame at a time.
