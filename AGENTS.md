# AGENTS.md - chimera-core-zxpoly

ZX-Poly as a Chimera waterbox core. The machine is a native port of the Java
emulator at <https://github.com/raydac/zxpoly> (2.4.1, GPL-3.0), which is kept
in `extern/zxpoly` as the specification and as the reference the CPU is
compared with. Read `docs/PLAN.md` before changing how the machine works: it is
the design log, with every decision and the measurement behind it.

The scope was set by the owner on 2026-11-17: ZX-Poly board mode only, `.zxp`
snapshots only, a 640x512 picture with the full border. The owner published the
repository on 2026-11-20 at
<https://github.com/CloakTheLurker/chimera-core-zxpoly>, and its packages are
built locally and released by hand (README, Publishing).

## Layout

- `cpu/` - the Z80, vendored from the QuickerSpeccyP fork of UnrealSpeccyP at
  commit `29df5a9`, with its device headers, its test runner, the suites' data
  and the fork's recorded results. `cpu/README.md` says what is where;
  `cpu/LOCAL_CHANGES.md` says what this repository changed and why.
- `core/` - the machine: `cpu.{h,cpp}` (one Z80, one instruction per step),
  `board.{h,cpp}` (the 512K, the four modules, the scheduler, the ports, the
  frame), `debug.{h,cpp}` (the instruction trace, the memory watches and the
  registers that Chimera's debugger, the MCP server's `trace_cpu` and
  `trace_memory`, and the Trace Logger use), `device_layer.cpp` (the base
  classes the vendored Z80 expects), `zxpoly.h` (the platform's constants),
  `rom/` (the platform's built-in ROM and the C array generated from it), and
  `tests/`.
- `waterbox/` - the adapter and the package: `machine.{h,cpp}` (the machine the
  guest ABI and the native harness drive), `wbx-entry.cpp` (the guest ABI),
  `run-native.cpp` and `run-wbx.c` (the two harnesses), `build-native.sh`,
  `guest-link.sh`, `build-guest.sh`, `build-package.sh`, `run-gate.sh`,
  `check-wbx.sh`, and the declarations (`waterbox.config`, `file_slots.json`,
  `default_keybinds.json`, `package-licenses.json`, `languages/`, `licenses/`).
- `tools/` - the differentials and their data: `cpu-oracle/` with the CPU
  comparison, `boot-oracle/` with the booted machine's, the runners for both,
  the CPU suite runner, the SingleStep data linker, the ROM generator, the
  reference fetcher, `trd-to-zxp/` (turns an edition's TR-DOS disk into a `.zxp`),
  and `tools/wsl/` (the WSL legs: `env.sh` derives every path, `build-all.sh`
  builds the miniBox toolchain if needed and then everything else).
- `docs/` - `PLAN.md` (design log) and `BUILDING.md` (requirements and steps).
- `extern/zxpoly.pin` - the reference's tag and commit. The tree itself is
  fetched by `tools/fetch-zxpoly.sh` and ignored by git: upstream carries
  adapted commercial game data, which this repository must not contain.

## Commands (in order)

    tools/fetch-zxpoly.sh                          # once, if extern/zxpoly is absent
    meson setup build/native . && meson compile -C build/native
    meson test -C build/native                     # fast CPU suites + the board
    tools/run-cpu-tests.sh                         # every CPU suite (~8 min)
    tools/run-cpu-differential.sh                  # or .ps1; see docs/BUILDING.md
    tools/run-boot-differential.sh                 # the booted machine against the reference
    tools/wsl/build-all.sh                         # native, guest, host driver, gate
    waterbox/build-package.sh -r <chimera>         # dist/zxpoly-<commit>.chimeraCore

Build in WSL Ubuntu, as the rest of this workspace does. The path contains
spaces; meson, ninja and the scripts handle it, and `tools/wsl/env.sh` keeps the
miniBox toolchain in `$HOME/mb` where musl's configure needs it.

## Rules

- **The vendored CPU is not edited casually.** A hook it needs is added with a
  note in `cpu/LOCAL_CHANGES.md`, and the suites must print the same numbers as
  `cpu/tests/results/` afterwards. They are the reason this CPU was chosen; a
  change that lowers a number is a red test.
- **The debugger's state is not the machine's.** The trace buffer, the watch
  table and the engine's callback address live in invisible memory
  (`core/debug.cpp`), so a savestate carries none of them and a load keeps the
  watches, as the engine promises. Never move them into `Board` or `Machine`,
  and never let a trace or a watch change a byte the machine sees.
- **The differential is the port's proof.** When the CPU changes, run
  `tools/run-cpu-differential.sh` with several seeds and say how many cases
  matched. A case that cannot be compared is reported as such, never counted as
  a pass.
- **The reference is the specification.** Where this port departs from it
  (virtual frame time, instruction-boundary signals, deterministic noise), the
  departure is written in `docs/PLAN.md` with its reason, and the differential's
  skips are the visible edge of it.
- **No game, no `.trd` and no `.sze` is committed.** The platform's own ROM
  (`core/rom/zxpolytest.prom`, GPL-3.0, from the reference's jar) is part of the
  platform and is committed with the array generated from it; the provided games
  stay outside the repository. The ROM a game calls is the project's to supply:
  the package declares it as the `zx48.rom` firmware and ships none. The
  conversion patches under `tools/trd-to-zxp` (`atw2_trd2zxp.bps`) are the one
  exception the owner made (2026-11-18): a patch needs the game's own disk, whose
  CRC32 it checks, so it is not playable on its own and is not the game.
- **Plain language**, as in the rest of this workspace: write "test" rather than
  "leg", "passes" rather than "is green", and say what was skipped and why.
- **Commits.** Subject `type(scope): what changed`; body what changed, why, and
  how it was tested, with the numbers. Stage explicit paths. No amending, no
  force push.

## What is the owner's to decide

Publishing a repository or a package, a place in Chimera's list of cores,
anything a licence does not plainly allow, and any change to the agreed scope
(a board mode, the media that are accepted, the picture's size).
