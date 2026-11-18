#!/usr/bin/env python3
"""make-zx128-rom.py - build the 128K ROM set the core's disk projects use.

A ZX128 machine needs three 16K ROM pages, and ZX-Poly loads them as one 48K
image (MainForm.loadRom's predefined ROM data, RomData's page order):

    page 0   128 BASIC      the 128 editor and menu
    page 1    48 BASIC      its 48K BASIC page
    page 2    TR-DOS        the disk system's ROM

The reference fetches exactly these three from the archive its RomSource names
("ZX-128 Tr-Dos", UKV12F5.ZIP: 128tr.rom, 48.rom, trdos.rom). This tool reads
them from a folder or straight out of that zip (or any zip with those names) and
writes the 48K image the package's `zx128.rom` firmware expects, printing every
hash so a project can pin them.

    tools/make-zx128-rom.py --from-zip UKV12F5.ZIP build/zx128.rom
    tools/make-zx128-rom.py --from-dir my-roms -o build/zx128.rom

    [--rom-128 NAME] [--rom-48 NAME] [--rom-trdos NAME]   the names inside the
                                                          folder or the archive

The image it writes for the reference's own set has SHA1
F8427EB2083815E06B4BAE1F7370EBCEF95D7FB2 (the package's pin).
"""

import argparse
import hashlib
import pathlib
import sys
import zipfile

DEFAULT_NAMES = ("128tr.rom", "48.rom", "trdos.rom")
PINNED_SHA1 = "F8427EB2083815E06B4BAE1F7370EBCEF95D7FB2"
PAGE = 0x4000


def read_page(source_dir, source_zip, name):
    if source_zip is not None:
        with zipfile.ZipFile(source_zip) as archive:
            matches = [n for n in archive.namelist() if n.lower().split("/")[-1] == name.lower()]
            if not matches:
                raise SystemExit(f"{source_zip}: no {name}")
            return archive.read(matches[0])
    path = pathlib.Path(source_dir) / name
    if not path.is_file():
        raise SystemExit(f"{path}: not found")
    return path.read_bytes()


def main():
    ap = argparse.ArgumentParser(description="Build the ZX128 ROM set (128 BASIC, 48 BASIC, TR-DOS) as one 48K image.")
    source = ap.add_mutually_exclusive_group(required=True)
    source.add_argument("--from-dir", help="a folder holding the three ROMs")
    source.add_argument("--from-zip", help="an archive holding the three ROMs (the reference's UKV12F5.ZIP)")
    ap.add_argument("--rom-128", default=DEFAULT_NAMES[0], help="the 128 BASIC page's name (default: 128tr.rom)")
    ap.add_argument("--rom-48", default=DEFAULT_NAMES[1], help="the 48 BASIC page's name (default: 48.rom)")
    ap.add_argument("--rom-trdos", default=DEFAULT_NAMES[2], help="the TR-DOS page's name (default: trdos.rom)")
    ap.add_argument("-o", "--out", default="build/zx128.rom", help="the image to write (default: build/zx128.rom)")
    args = ap.parse_args()

    names = (args.rom_128, args.rom_48, args.rom_trdos)
    pages = []
    for name in names:
        page = read_page(args.from_dir, args.from_zip, name)
        if len(page) != PAGE:
            raise SystemExit(f"{name}: {len(page)} bytes, a ROM page is {PAGE}")
        sha1 = hashlib.sha1(page).hexdigest().upper()
        print(f"  {name:<12} {PAGE} bytes  sha1 {sha1}")
        pages.append(page)

    image = b"".join(pages)
    out = pathlib.Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(image)
    sha1 = hashlib.sha1(image).hexdigest().upper()
    print(f"wrote {out} ({len(image)} bytes, sha1 {sha1})")
    if sha1 == PINNED_SHA1:
        print("  this is the set the package pins")
    else:
        print("  a different set: Chimera will show it as unrecognised, and the package's pin is unchanged")
    return 0


if __name__ == "__main__":
    sys.exit(main())
