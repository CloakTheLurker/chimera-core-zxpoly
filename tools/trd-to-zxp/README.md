# tools/trd-to-zxp - the platform's disk editions as `.zxp`

Some of the platform's editions ship as TR-DOS disks rather than snapshots
(ATW2 and ZXWord among them). The core reads `.zxp` files, so a disk has to be
converted first. This folder has both ways to do it.

## `atw2_trd2zxp.bps` - the ready-made conversion for ATW2

`atw2_trd2zxp.bps` is a BPS patch that turns `ROMs/atw2.trd` into the same
`atw2.zxp` the converter below writes, byte for byte. It is a delta, not the
game: applying it needs the disk, whose CRC32 it checks, so it does nothing on
its own.

| file | size | CRC32 |
| --- | --- | --- |
| `atw2.trd` (source) | 655,360 | `5A0BAB66` |
| `atw2.zxp` (target) | 524,470 | `1BFE0A49` |
| `atw2_trd2zxp.bps` (patch) | 363,261 | `647DAB2A` |

Apply it with any BPS tool (Flips, beat, `MultiPatch`, an online patcher) or
with the applier here, which needs only Python 3 and checks the patch's three
checksums (the interpreter is `python3` on Linux and WSL, `python` or `py` on
Windows):

    python3 tools/trd-to-zxp/apply-bps.py tools/trd-to-zxp/atw2_trd2zxp.bps \
        ROMs/atw2.trd ROMs/atw2.zxp

The patch's output carries no file name of its own: the patchers ask where to
put it, or write something like `atw2.patched`. **Rename the result to
`atw2.zxp`** - the core and Chimera pick the core by that extension.

Playing it still needs the machine's ROM: add `atw2.zxp` to a project's program
slot and give the project a 16K Spectrum ROM as the `zx48.rom` firmware (the
1982 48K image, SHA1 `5EA7C2B824672E914525D1D5C419D71B84A426A2`; the package
names it by that hash, and a different dump is accepted but shown as
unrecognised). See "Turning a disk edition into a .zxp" in
`docs/BUILDING.md`.

## `TrdToZxp.java` - the converter, for any edition

The patch covers ATW2 only and was made with this converter, so the tool comes
first:

    tools/trd-to-zxp/run-trd-to-zxp.sh ROMs/zxword.trd ROMs/zxword.zxp
    tools/trd-to-zxp/run-trd-to-zxp.ps1 -Trd ROMs\zxword.trd -Out ROMs\zxword.zxp

It reads the disk's catalogue, its loader (`ploader.C`) and the four per-CPU
files (`a1 0C` .. `a1 3C`), builds the machine the loader leaves behind - the
planes in each module's heap, the loader's region in every module, its register
block, the module ports, PC = `RUNCODE`, and 3D00 = 0x91 - and saves it with the
reference's own snapshot writer. It needs the reference jar
(`bin/zxpoly-emul-2.4.1.jar`) and a JDK 22 or newer; `docs/PLAN.md` tells what
the loader does and why the state can be built without a TR-DOS run.

The patch is the same result without a JDK: take the tool's output as the
authority if the two ever disagree, and check the target's CRC32 against the
table above.
