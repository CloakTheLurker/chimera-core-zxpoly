# BUILDING

The core is built the way the other cores in this workspace are: in WSL Ubuntu
with meson and the host's compiler. This covers the native build, the CPU
suites, and the waterbox package - the guest build, the gate and
`build-package.sh`.

## What you need

- WSL Ubuntu 24.04 (this workspace's build host), with `meson` (>= 0.63),
  `ninja`, `gcc`/`g++` 13 and `git`.
- A JDK 17 or newer for the CPU differential (`javac` and `java`). The Windows
  JDK on this machine is enough for the oracle; the comparison itself runs the
  Linux binary, so the `.ps1` script calls into WSL.
- The reference tree, ZX-Poly 2.4.1, in `extern/zxpoly` (ignored by git):

      tools/fetch-zxpoly.sh

  It is not built: it is the specification and the emulator the port is
  compared with.

## The CPU test data

`cpu/tests/data/Program` and the small instruction corpora are committed. The
SingleStep corpus is 106 MB in 1,617 files and is not: it is the one suite that
needs a checkout of MrKWatkins' EmulatorTestSuites 0.9.4.

    tools/link-cpu-test-data.sh <path to EmulatorTestSuites-0.9.4>

Without it, `zxpoly-cpu-tests` still runs the other suites and reports the
missing directory; the singlestep numbers are then absent, not passing.

## Build

In WSL, from the repository root (the path contains spaces and that is fine):

    meson setup build/native .
    meson compile -C build/native

Targets:

    build/native/cpu/zxpoly-cpu-tests           the Z80 suites (the vendored core)
    build/native/core/zxpoly-core-tests         the board and CPU of this machine
    build/native/core/zxpoly-cpu-differential   the comparison with the reference

## Test

    meson test -C build/native            # the two fast CPU suites and the board
    tools/run-cpu-tests.sh                # every CPU suite, about eight minutes
    tools/run-cpu-differential.sh         # or .ps1 on Windows, see above
    tools/run-boot-differential.sh        # or .ps1: the booted machine against the reference

`tools/run-cpu-tests.sh` writes its report to `build/cpu-tests-results/`, in the
same form as `cpu/tests/results/`, which is the fork's recorded run and the
baseline: the numbers must stay the same.

`tools/run-cpu-differential.sh [cases] [seed]` compiles the reference's
`zxpoly-z80` with `javac`, generates the cases, and runs both CPUs. It prints one
line per difference and, at the end, how many cases were compared and how many
could not be (a program that writes a prefix into its own instruction stream,
which the two CPUs step differently by design).

`tools/run-boot-differential.sh [frames [mask [from [to]]]] [snapshot]` is the
machine's version of the same idea: the reference's own `Motherboard`, booted
headless with the platform's ROM (or loaded with a `.zxp` given as the fifth
argument), against this core. It needs the reference's jar
(`bin/zxpoly-emul-2.4.1.jar`) and a JDK 22 or newer, because the reference's
classes are class-file version 66; the reference builds a `java.awt.Robot` for
its mouse device, so a machine with no display runs it under `xvfb-run -a`.
It diffs the CPU registers, the module ports, the paper, the border and the
512K. The reference is run on to the port's frame counter, because a frame
boundary can land on a different instruction in the two machines; a run that
matches in the 512K and the picture but not in the CPU's position at the cut is
reported as that, not as an exact match.

## The package

The core is built and packaged the way every core is: a guest build in the
sandbox (`core.wbx`), the declarations Chimera reads, and a zip with the
licences and the language tables.

    waterbox/build-native.sh                 # build/native/run-native
    MINIBOX_DIR=<chimera>/extern/chimera-common-minibox waterbox/build-guest.sh
    sh tools/wsl/guest-legs.sh --build-only  # build/guest/run-wbx (the host driver)
    waterbox/run-gate.sh                     # native against guest, leg by leg
    waterbox/build-package.sh -r <chimera>   # dist/zxpoly-<commit>.chimeraCore

The gate's legs are a plain boot, an input window, a `.zxp` game file built by
the gate itself (so the leg runs in a checkout without the games), a mounted file
that is not a snapshot (which must be refused, with a reason), the project's
settings (a Covox, the TurboSound pair, and each border width, with the size the
picture must then report), a savestate taken halfway and resumed, a check that
the picture follows the frame, and the debugger: the exports, a traced frame
byte for byte between the two builds, tracing's determinism, a read, write and
execute watch, and the trace buffer's overflow. Where a game file is present the
gate adds a game savestate leg, with a button held across the save.
`guest-legs.sh <frames> --game ROMs/flyshark.zxp` runs a real edition through the
host driver's mounts, the same way the engine mounts one.

The machine's fit and display are settings, read by the guest's Init from the
engine's mounted `settings` file and by `run-native`'s flags: `covox`, `turboSound`
(both off by default, as in the reference) and `border` (`full`, `short`,
`none`). The guest reports the picture's size through `GetVideoWidth`/
`GetVideoHeight`, and both harnesses print `video=WxH covox=0/1 ts=0/1` so the
settings can be compared; `run-wbx --settings-json FILE` feeds the guest the same
JSON the engine would.

## TR-DOS disks

A project with a file in the **disk** slot is not the platform's board: it is a
128K Spectrum (the reference's `BoardMode.ZX128`), which is what TR-DOS needs.
The project supplies the 128K's ROM set as one 48K firmware, `zx128.rom`, in the
order ZX-Poly's `RomData` uses - 16K of 128 BASIC, 16K of 48 BASIC, 16K of
TR-DOS - which is the same image the reference is given as `bootstrap.rom`
(`RomSource.ZX128_*` names the archives it fetches it from). The core loads it,
inserts the disk, and powers on at the 128 menu. With the **auto TR-DOS boot**
setting on (its default) the core presses the keys the reference's notes give -
**Up, Enter** at the menu and **R, Enter** at the TR-DOS prompt - and the disk's
boot file starts by itself; off, TR-DOS waits at its menu for a person.

`tools/make-zx128-rom.py` builds that image from the reference's own set:

    tools/make-zx128-rom.py --from-zip UKV12F5.ZIP build/zx128.rom

It prints each page's SHA1 and the image's; the set the package pins is
`F8427EB2083815E06B4BAE1F7370EBCEF95D7FB2` (a different set is accepted and
shown as unrecognised, and the pin is unchanged).

The harness presses those keys from a schedule, or lets the core's auto boot do
it:

    run-native --zx128 --trdos-boot --rom-set build/zx128.rom --disk ROMs/SpiderCovox.trd --frames 900
    run-native --zx128 --rom-set build/zx128.rom --disk ROMs/SpiderCovox.trd \
      --key-script build/trdos-keys.txt --frames 900

with `build/trdos-keys.txt` holding one press a line ("from to mask", the mask in
the package's button order: Caps Shift 5, "7" 28, Enter 35, "R" 18):

    100 103 0x10000020     # Up (Caps Shift + 7) at the 128 menu
    115 118 0x800000000    # Enter: into TR-DOS
    150 153 0x40000        # R at the TR-DOS prompt
    165 168 0x800000000    # Enter: run the boot file

`ZXPOLY_DISK_TRACE=1` prints the chip's commands, the sector it found and the
track/side it is on.

`tools/wsl/build-all.sh` runs all of that in order, and builds the miniBox
guest toolchain first if it is not there (the first run fetches GCC, about
84 MB, and builds the guest libstdc++; several minutes). Under WSL the miniBox
source and build are mirrored to `$HOME/mb` because musl's and libstdc++'s
configure cannot handle the space in this workspace's path; `tools/wsl/env.sh`
does that, and `mb-sync.sh` re-runs it after a miniBox update.

`build-package.sh` stamps the commit and the commit's date into the package
(never the build date: one commit is one package) and marks a tree with
uncommitted or untracked files `-dirty`.

The package also declares the `lag.inputWasRead` export, which is how Chimera
learns that a frame polled nobody: both harnesses print `input=` (the last
frame) and `lag=` (how many of the frames nobody polled) so the two can be
compared.

`Init` is the engine's load answer and its rule is exact: called as an `int32_t`,
it must return 1 to start, and anything else refuses the file (session.cpp). A
core whose `Init` is a C++ `bool` answers in AL alone and the rest of the
register is stale, which the engine reads as a refusal. A file the core cannot
read is refused with a reason: the optional `GetLoadError` export answers a
sentence the engine shows after the core's name. `run-wbx` applies the same rule,
so a core that breaks it fails the gate rather than the frontend.

## The contract tests

Chimera's own tests read a package without running it:

    CHIMERA_CORES_DIR=<folder with the .chimeraCore> \
      <chimera>/build/meson-linux/source/ui/test-packages <folder>

`test-packages` lives under `source/ui`, which meson includes only when
`qt_ui` is allowed, so the Chimera build has to be configured with Qt 6.12
present (`-Dqt_ui=auto` or `enabled`); the target itself links no Qt. `gl_bridge`
must stay on: the engine refers to the bridge's `ce_gl_rebuild_on_state_load`
even when the target does not draw.

The same package is what a CSX build reads. Its 1.0.0 test suite is C#
(`dotnet build source/gui/Chimera.Tests.Client.Common`), needs the 1.0.0
engine's DLLs beside it, and finds the package through `CHIMERA_CORES_DIR`; the
package tests and the language and mnemonic tests are the ones that judge a
package. The build's output goes to `<tree>/build/tests`, which is where the
engine's DLLs are copied; the filters are `FullyQualifiedName~InstalledCorePackages`
(17) and `FullyQualifiedName~CoreLanguageTable|FullyQualifiedName~Mnemonic` (14).

A 1.0.0 Windows bundle runs the package for real, with no display:

    Chimera.exe --headless --chromeless --core <package>.chimeraCore \
      --dump-type imagesequence --dump-name <folder>\shot.png \
      --dump-length 120 --dump-close <game>.zxp

That opens the `.zxp` as Chimera opens a rom, runs 120 frames and writes each
one as a PNG (the image writer needs the name to end in `.png` or `.jpg`);
`shot_0.png` is what the machine drew. `--dump-frames` lists particular frame
indices instead.

## The debugger tools

Chimera probes a core after Init for optional tooling, and offers a tool only
when its exports answer: a trace group for the Trace Logger and the MCP server's
`trace_cpu`, a memory-callback group for breakpoints, watchpoints and
`trace_memory`, and a register group for the CPU Registers panel, `registers`
and `set_register`. This core answers all three; the machine side is
`core/debug.cpp`, and the guests' exports are in `waterbox/wbx-entry.cpp`.

- **The trace** is one line per instruction, for each of the four CPUs. A line
  starts `P1` to `P4`, then `PC`, the opcode and operand bytes it fetched, a
  tab, and `AF`, `BC`, `DE`, `HL`, `IX`, `IY`, `SP` as they were before the
  instruction. The line is appended after the instruction, so the bytes are the
  exact ones it fetched; the registers are the ones it started from. The
  header says so; the Trace Logger's two columns are the split at the tab.
- The buffer is 8 MiB of invisible memory. The engine drains it once a frame;
  turning tracing off or clearing empties it; a full buffer stops appending,
  keeps what fit and sets the overflow flag. Twelve undrained frames of the
  booted machine fill it.
- **The watches** have one scope per CPU, `P1 System Bus` to `P4 System Bus`,
  because each module has its own 64K view of the shared 512K. A watch is an
  execute, read or write on an address, or any address of the scope; 64
  addresses of a kind and scope are kept, and a request for more is refused
  (never silently dropped). A read or a write carries its byte and may have it
  replaced; an execute watch is the instruction about to run. Each call reports
  the instruction that made the access, which is what `trace_memory`'s `pc_hex`
  is.
- **The registers** are 22 per CPU, `P1 A` to `P4 R`: A, F, B, C, D, E, H, L and
  their shadows, IX, IY, SP, PC, I and R. `set_register` writes them; the roles
  the engine reads by name are the first CPU's `pc`, `sp` and `flags`.

The trace buffer, the watch table and the engine's callback address are in
`.ldata.invis`: a savestate carries none of them, so a load keeps the watches,
and a state is the same size whether tracing is on or off. `SetMemoryCallback`
lands before Init, as the engine sends it; `GetMemoryCallbackScopes` is therefore
a constant.

The harnesses take the same options, so the gate can compare native and sandbox:

    run-native --trace-info                        # header, scopes, 88 registers
    run-native --frames 1 --trace-out build/trace.txt
    run-native --watch exec:0:0 --watch read:0:4B02 --watch write:0:any
    run-native --frames 12 --trace-hold --trace-out build/hold.txt   # overflow
    run-wbx --frames 1 --trace-out build/trace.txt <core.wbx>
    run-wbx --watch exec:0:0 --watch read:0:4B02 <core.wbx>

`--watch` takes `exec`/`read`/`write` or 0/1/2, a scope 0 to 3, and an address
or `any`; `--watch-max` caps the hits printed and `--watch-replace` gives the
byte a watched read or write is answered with. `--trace-hold` does not drain
between frames, which is how the overflow leg fills the buffer; the normal
`--trace-out` drains after every frame, as the engine does.

The MCP server without a window is the other way in:

    chimera-mcp --cores <folder> --work <folder> --files <folder>

`open_game` (a `.zxp` in the `program` slot, `zx48.rom` as firmware),
`trace_cpu {"frames":1,"max_lines":10}`, `trace_memory {"kind":"read",
"address":"0x4B02","frames":1}`, `trace_memory {"kind":"exec","address":
"0x4AA8","scope":"P2 System Bus"}`, and `registers` with no names (all 88) or
names such as `P1 PC`. `trace_memory` says `pc_hex` on each hit; `registers` at
a hit lists all 88 for a core that lets them be read during a callback.

There is no single-step and no stop at a hit: the waterbox ABI cannot pause
inside a frame, so a hit is reported during the frame and the frontend decides
at the frame boundary what to show. The trace and the registers are the way to
step through, a frame at a time.

# What is not there yet

- The trace line names the bytes by PC and opcode, not by a disassembly: there
  is no mnemonic column, and the `trace_cpu` filter is text (a `PC:` prefix, a
  register value). All four CPUs are traced together; a per-CPU trace is not a
  switch.
- A read inside the bytes of the instruction executing (a program reading its
  own operand) is shown as an instruction byte, not a read; the CPU reads
  operands with `Read(pc++)`, and the range between the instruction's first byte
  and the PC is what tells them apart. Ordinary data reads are unaffected.
- There is no single-step and no stopping at a breakpoint: a hit is delivered
  during the frame and the frontend sees it at the frame boundary.

- A `.zxp` in the project's slot and a `.trd` in the disk slot are read; tape
  images are not. The platform's disk editions can also be turned into a `.zxp`
  beforehand with `tools/trd-to-zxp/run-trd-to-zxp.sh` (see below).
- TR-DOS reads disks; writing one is not modelled. A write track (formatting)
  reports not-found, and a write sector ends with the driver's force interrupt.
- The Z80's refresh register, a few stack bytes and one edition's game state
  differ from the reference at the frame cut: `docs/PLAN.md` records each one
  and its reason.
- The machine's ROM is the platform's built-in test ROM unless the project
  supplies one as firmware: `zx48.rom`, a 16K Spectrum ROM image. The platform's
  games call the ROM's own routines (ATW2 uses its `LDIR;RET` at 0x33C3 and its
  interrupt handler at 0x0038), so a project playing one needs it. The
  declaration names the image by SHA1 -
  `5EA7C2B824672E914525D1D5C419D71B84A426A2`, the 1982 48K ROM - and a file's
  hash is its identity to the Firmware window, not its name: put the ROM
  anywhere the window searches and the ZX-Poly row comes up found, without being
  chosen (which is also how a 1.0.0 frontend's crash while choosing a file stays
  out of the way). A different 16K dump is accepted and shown as unrecognised
  rather than refused: a good dump may be one the core never saw.
- Savestates resume the machine exactly (the waterbox arena carries it; the
  gate's `m0-state` legs prove it), but the engine's own savestate container is
  the frontend's business and is not exercised by this repository's tests.

## Turning a disk edition into a `.zxp`

Some of the platform's editions ship as TR-DOS disks. The core reads snapshots,
so make one first:

    tools/trd-to-zxp/run-trd-to-zxp.sh ROMs/atw2.trd ROMs/atw2.zxp

It reads the disk's loader and its four per-CPU files and writes the machine
they leave behind with the reference's own snapshot writer, so the result is a
`.zxp` like the others. It needs the reference jar and a JDK 22 or newer, and no
TR-DOS ROM and no typing (docs/PLAN.md tells the story).

ATW2 also comes as a ready-made BPS patch, `tools/trd-to-zxp/atw2_trd2zxp.bps`,
which needs neither the jar nor a JDK: apply it to `ROMs/atw2.trd` with any BPS
tool, or with the applier there (`python3` here, `python` on Windows), and rename
the result to `atw2.zxp`:

    python3 tools/trd-to-zxp/apply-bps.py tools/trd-to-zxp/atw2_trd2zxp.bps \
        ROMs/atw2.trd ROMs/atw2.zxp

Then a project with that `.zxp` in its slot and a 16K Spectrum ROM as the
`zx48.rom` firmware plays it. `tools/trd-to-zxp/README.md` has the patch's
checksums and both routes.

On the command line, the 1.0.0 Windows bundle runs one without the GUI:

    Chimera.exe --headless --config <folder>\config.ini --core <package> \
      --firmware zx48.rom=<rom> --dump-type imagesequence \
      --dump-name <folder>\shot.png --dump-length 400 --dump-close <game>.zxp
