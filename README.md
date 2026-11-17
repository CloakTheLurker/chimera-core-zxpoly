# chimera-core-zxpoly

ZX-Poly as a core for [Chimera](https://github.com/ToolAssisted-run/chimera), the
frontend for tool-assisted speedruns. It will produce one file,
`zxpoly-<version>.chimeraCore`, that goes in Chimera's `Cores` folder.

**Status: milestone 2.** The four-CPU board, its memory, registers, ports and
frame clock are built and tested; the Z80 running on it has been compared
instruction for instruction with the Java emulator the port comes from; the
core builds into a package (`zxpoly-<commit>.chimeraCore`) whose guest build
agrees with the native reference frame for frame; and the platform's own ROM is
built in, so the machine boots.

The boot matches the reference exactly (every register, every module port, and
a hash of the 512K) up to about 210 frames; after that the ROM's path diverges
and the reason is not found yet. The picture and the sound are still not there:
the paper field cycles through the platform's colours so a frame is visibly a
frame, and the audio is silence. `docs/PLAN.md` says exactly what is done, what
is not, and what is being chased.

ZX-Poly is a platform of four ZX Spectrum 128s running in parallel on a shared
512K, each with its own screen, combined into one 16-colour picture. Its games
are Spectrum games adapted to use the four screens; the platform's own ROM is
built in, so nothing has to be supplied to boot it.

Upstream: [raydac/zxpoly](https://github.com/raydac/zxpoly) 2.4.1 (GPL-3.0),
kept in `extern/zxpoly` as the specification for the machine and as the
reference the ported CPU is compared with.

## Building

See [docs/BUILDING.md](docs/BUILDING.md). In short, in WSL Ubuntu:

```sh
tools/fetch-zxpoly.sh
meson setup build/native . && meson compile -C build/native
meson test -C build/native
```

## Licence

This repository, and the package it will build, is free software under the GNU
General Public License, version 3 or later. The full text is in `COPYING`, and
`LICENSE` says what is covered and what it is built from. Upstream and the
vendored Z80 are GPL-3.0-or-later too.

The machine's code is a port of upstream's Java; the Z80 is the QuickerSpeccyP
fork of UnrealSpeccyP's, by way of the vendored sources in `cpu/`.

This core is entirely AI-assisted, with OpenCode and DeepSeek V4.1 Flash.
