# chimera-core-zxpoly

ZX-Poly as a core for [Chimera](https://github.com/ToolAssisted-run/chimera), the
frontend for tool-assisted speedruns. It builds one file,
`zxpoly-<version>.chimeraCore`, that goes in Chimera's `Cores` folder.

ZX-Poly is a platform of four ZX Spectrum 128s running in parallel on a shared
512K, each with its own screen, combined into one 16-colour picture. Its games
are Spectrum games adapted to use the four screens; the platform's own ROM is
built in, so nothing has to be supplied to boot it.

Upstream: [raydac/zxpoly](https://github.com/raydac/zxpoly) 2.4.1 (GPL-3.0),
kept in `extern/zxpoly` as the specification for the machine and as the
reference the ported CPU is compared with.

**This is an unofficial core.** It is not in Chimera's `official-cores.json`,
nothing publishes it automatically, and Chimera downloads nothing itself.
Releases are cut by hand from a clean build at the commit; see
[Publishing](#publishing).

## Install

1. Download `zxpoly-<commit>.chimeraCore` from this repository's **Releases**,
   or build it from a clean checkout - see [Building](#building).
2. Put it in Chimera's `Cores` folder (**File > Core Manager** shows where that
   is).
3. Supply the firmware and the game a project needs - see [What a project
   supplies](#what-a-project-supplies).

The package runs on Windows x86-64 and Linux x86-64, and states so in its
`runsOn`; Chimera refuses it on any other system. A package built from a tree
with tracked modifications stamps `-dirty`, and one with no git history stamps
`+local`; neither is the package a checkout at a commit builds.

## Status

**Complete for the agreed scope.** Every milestone of the port is done, and every
part of it is measured against the Java emulator it comes from:

- **The machine.** The four-CPU board, its 512K, registers, ports and frame clock
  are built and tested; the Z80 running on it has been compared instruction for
  instruction with the reference; the guest build agrees with the native
  reference frame for frame; the platform's own ROM is built in, so it boots.
- **The picture** is the platform's own, drawn as the beam moves: 512x384 of
  paper in the border raster, byte-identical to the reference in all eight video
  modes, and the border byte-identical at every frame checked.
- **The sound** is the machine's own too: the beeper and two AY chips through the
  reference's mixer at 960 stereo pairs a frame, 46,875 Hz.
- **The settings** are the project's: a Covox at port 0xFB and the TurboSound
  pair (both off by default, as the reference ships them), and the border width -
  full (640x512), short (544x416) or none (512x384).
- **The input** is 50 buttons in three players - the Kempston joystick, the
  keyboard, and the cursor keys controller: the Spectrum's own Caps Shift +
  5/6/7/8 chords, with Caps Shift + 0 for fire. Each player is its own column in
  Chimera's Controller Config, and the arrow keys drive both the Kempston and the
  cursor keys, so a game plays with either scheme.
- **The debugger.** The core feeds Chimera's debugger and the MCP server: the
  `trace_cpu` tool reads one line per instruction for each of the four CPUs,
  with the registers it started from and the opcode bytes it fetched; the
  `trace_memory` tool watches any address of each CPU's 64K view for reads,
  writes or instructions, and reports the value and the instruction that made
  the access; and the 88 registers (22 per CPU) read and write by name. The
  Trace Logger, breakpoints and watchpoints use the same exports, and none of
  that state is part of a savestate.
- **Projects.** A `.zxp` snapshot in the program slot loads and runs, so the
  platform's games start; a `.trd` disk in the disk slot runs as a TR-DOS disk on
  a 128K Spectrum, and with the auto boot on (the default) it enters TR-DOS from
  the 128 menu and starts the disk's boot file by itself. Savestates resume the
  machine exactly in both.

The editions the platform ships as TR-DOS disks are converted to `.zxp` with
`tools/trd-to-zxp` (ATW2 runs and plays, and comes as a ready-made BPS patch, so
the conversion needs no JDK). A project playing one supplies a 16K Spectrum ROM
as the `zx48.rom` firmware; a project with a disk supplies the 128K's ROM set as
`zx128.rom` (see below). Without them the core boots its built-in test ROM.

The ROM's own "press any key" wait is answered by both machines identically, and
the video test it leads to is byte-identical; the boot, the picture, the sound
and the six shipped editions match the reference (with the frame-cut differences
`docs/PLAN.md` records: the refresh register, a few stack bytes, and one edition
whose game state drifts). `docs/PLAN.md` is the design log: every decision with
the measurement behind it.

## What a project supplies

- **`zx48.rom`**, 16K, for a `.zxp` project: the 1982 48K Spectrum ROM
  (SHA1 `5EA7C2B824672E914525D1D5C419D71B84A426A2`). The platform's games call
  its routines, and the package names it by that hash.
- **`zx128.rom`**, 48K, for a project with a disk: the 128K's ROM set in one
  image, in the order ZX-Poly's `RomData` takes it - 16K of 128 BASIC, 16K of
  48 BASIC, 16K of TR-DOS. ZX-Poly fetches those three from the archive its
  `RomSource` names (`UKV12F5.ZIP`); `tools/make-zx128-rom.py` turns a folder or
  that archive into the image the package expects, and prints every hash.
- **The disk**, a `.trd`, in the disk slot. No game or disk is part of this
  repository.

## Building

See [docs/BUILDING.md](docs/BUILDING.md) for the requirements, the differential
runs and the traps. In short, in WSL Ubuntu:

```sh
tools/fetch-zxpoly.sh                          # the reference, for the differentials
meson setup build/native . && meson compile -C build/native
meson test -C build/native
```

The package is built beside a Chimera checkout (`../chimera` below):

```sh
tools/wsl/build-all.sh                         # native, guest, host driver, gate
waterbox/build-package.sh -r ../chimera        # dist/zxpoly-<commit>.chimeraCore
```

`build-all.sh` fetches and builds the miniBox guest toolchain on its first run.

## Publishing

There is no publish job and no schedule. A release is cut by hand from a
package built at a clean commit; the package stamps the commit and the commit's
date, and a tree with uncommitted or untracked files stamps `-dirty` (and one
with no git history `+local`), neither of which is released:

- tag `nightly-YYYY-MM-DD`, immutable once pushed;
- asset `zxpoly-<commit>.chimeraCore`;
- notes that say what changed, what a project must supply, and what was not
  proved.

## Licence

This repository, and the package it builds, is free software under the GNU
General Public License, version 3 or later. The full text is in `COPYING`, and
`LICENSE` says what is covered and what it is built from. Upstream and the
vendored Z80 are GPL-3.0-or-later too.

The machine's code is a port of upstream's Java; the Z80 is the QuickerSpeccyP
fork of UnrealSpeccyP's, by way of the vendored sources in `cpu/`.

This core is entirely AI-assisted, with OpenCode and DeepSeek V4.1 Flash.
