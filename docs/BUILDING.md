# BUILDING

The core is built the way the other cores in this workspace are: in WSL Ubuntu
with meson and the host's compiler. The waterbox guest build and the package are
milestone 8 and not here yet.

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

`tools/run-cpu-tests.sh` writes its report to `build/cpu-tests-results/`, in the
same form as `cpu/tests/results/`, which is the fork's recorded run and the
baseline: the numbers must stay the same.

`tools/run-cpu-differential.sh [cases] [seed]` compiles the reference's
`zxpoly-z80` with `javac`, generates the cases, and runs both CPUs. It prints one
line per difference and, at the end, how many cases were compared and how many
could not be (a program that writes a prefix into its own instruction stream,
which the two CPUs step differently by design).

## What is not here yet

- The guest build (`waterbox/`), the package and the frontend tests: milestone 8.
- The video, sound, input, `.zxp` loader and savestates: milestones 3-7.
- Nothing in this repository has been run inside a sandbox, and no game has been
  loaded: milestone 2 is the built-in ROM and the first boot.
