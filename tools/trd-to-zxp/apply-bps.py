"""Applies a BPS patch, checking the patch's three CRC32s on the way.

    python3 tools/trd-to-zxp/apply-bps.py <patch.bps> <source> <out>

A small applier for the .bps files in this folder, so the patch needs no other
tool: Python 3 is enough. The format is byuu's BPS1 (see
https://github.com/Alcaro/Flips/blob/master/bps_spec.md):

    "BPS1", source size, target size, metadata size (variable-length numbers),
    the metadata, then actions until 12 bytes from the end. An action is a
    variable-length number whose low two bits are the kind and whose rest is
    the length - 1: 0 copies from the source at the same offset, 1 copies
    literal bytes from the patch, 2 copies from the source as a dictionary
    (a signed offset from the source's read cursor), 3 from what has already
    been written (a signed offset from the target's). The last 12 bytes are the
    CRC32 of the source, of the target and of the patch.

The exit code is 0 only when all three checksums match.
"""
import binascii
import sys


def decode(buf, pos):
    """A BPS variable-length number: seven bits a byte, the high bit ends it."""
    data = 0
    shift = 1
    while True:
        x = buf[pos]
        pos += 1
        data += (x & 0x7F) * shift
        if x & 0x80:
            break
        shift <<= 7
        data += shift
    return data, pos


def apply(patch, source):
    if patch[:4] != b"BPS1":
        raise ValueError("not a BPS1 patch")
    pos = 4
    source_size, pos = decode(patch, pos)
    target_size, pos = decode(patch, pos)
    meta_size, pos = decode(patch, pos)
    if source_size != len(source):
        raise ValueError("the source is %d bytes, the patch wants %d"
                         % (len(source), source_size))
    pos += meta_size
    end = len(patch) - 12

    out = bytearray(target_size)
    source_relative = 0
    target_relative = 0
    written = 0
    while pos < end:
        number, pos = decode(patch, pos)
        length = (number >> 2) + 1
        kind = number & 3
        if kind == 0:                       # SourceRead
            out[written:written + length] = source[written:written + length]
            written += length
        elif kind == 1:                     # TargetRead
            out[written:written + length] = patch[pos:pos + length]
            pos += length
            written += length
        elif kind == 2:                     # SourceCopy
            word, pos = decode(patch, pos)
            source_relative += (-1 if (word & 1) else 1) * (word >> 1)
            for _ in range(length):
                out[written] = source[source_relative]
                source_relative += 1
                written += 1
        else:                               # TargetCopy
            word, pos = decode(patch, pos)
            target_relative += (-1 if (word & 1) else 1) * (word >> 1)
            for _ in range(length):
                out[written] = out[target_relative]
                target_relative += 1
                written += 1
    if written != target_size:
        raise ValueError("wrote %d bytes, the header says %d" % (written, target_size))

    crcs = patch[-12:]
    want = [int.from_bytes(crcs[i * 4:(i + 1) * 4], "little") for i in range(3)]
    got = [binascii.crc32(source) & 0xFFFFFFFF,
           binascii.crc32(bytes(out)) & 0xFFFFFFFF,
           binascii.crc32(patch[:-4]) & 0xFFFFFFFF]
    ok = True
    for name, got_crc, want_crc in zip(("source", "target", "patch"), got, want):
        if got_crc != want_crc:
            ok = False
            print("%s crc32 %08X does not match the patch's %08X"
                  % (name, got_crc, want_crc), file=sys.stderr)
    return bytes(out), ok


def main():
    if len(sys.argv) != 4:
        print("usage: apply-bps.py <patch.bps> <source> <out>", file=sys.stderr)
        return 2
    patch = open(sys.argv[1], "rb").read()
    source = open(sys.argv[2], "rb").read()
    out, ok = apply(patch, source)
    if not ok:
        return 1
    with open(sys.argv[3], "wb") as f:
        f.write(out)
    print("wrote %s (%d bytes), the patch's checksums match" % (sys.argv[3], len(out)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
