/* TrdToZxp.java - turns a ZX-Poly edition's TR-DOS disk into a .zxp snapshot.
 *
 * The platform's disk editions are loaded by a small multi-CPU loader
 * (ploader.C) that TR-DOS reads from the disk: four files, one per CPU module,
 * each the module's memory from 0x5FB4 up, are copied into the module's heap,
 * the loader's own region is copied into every module, and the board is put
 * into ZX-Poly mode with all four CPUs started at the loader's code.
 *
 * This tool builds exactly that machine state without a TR-DOS run (the
 * reference needs a TR-DOS ROM and a user typing RUN, and its loader is the
 * same work), and writes it as a .zxp with the reference's own FormatZXP, so
 * the file is the reference's format byte for byte. What it cannot know is the
 * loader's saved registers: the block is left zeroed (the game's code sets what
 * it needs), and the stack is put below the game's data as CLEAR 24499 does.
 *
 * usage: TrdToZxp --trd <disk.trd> --out <out.zxp> [--loader NAME]
 *                 [--plane PREFIX] [--reference-jar <jar>]
 *
 * The tool drives the reference's classes, so it is compiled and run against
 * the reference jar (bin/zxpoly-emul-2.4.1.jar), like tools/boot-oracle.
 */

import com.igormaznitsa.zxpoly.components.BoardMode;
import com.igormaznitsa.zxpoly.components.Motherboard;
import com.igormaznitsa.zxpoly.components.RomData;
import com.igormaznitsa.zxpoly.components.ZxPolyModule;
import com.igormaznitsa.zxpoly.components.sound.VolumeProfile;
import com.igormaznitsa.zxpoly.components.video.BorderWidth;
import com.igormaznitsa.zxpoly.components.video.VirtualKeyboardLook;
import com.igormaznitsa.zxpoly.components.video.timings.TimingProfile;
import com.igormaznitsa.zxpoly.formats.FormatZXP;
import com.igormaznitsa.z80.Z80;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;

public final class TrdToZxp {
    private static final int SECTOR = 256;
    private static final int SECTORS_PER_TRACK = 16;
    /** The module's own memory starts here in the platform's snapshot format. */
    private static final int PLANE_ADDRESS = 0x5FB4;
    /** CLEAR 24499 leaves the stack just below the game's data. */
    private static final int STACK_TOP = 0x5FB0;
    private static final int RAMTOP = 0x5FB3;

    /** One TR-DOS catalogue entry. */
    private static final class Entry {
        final String name;
        final char type;
        final int start;
        final int length;
        final int sectors;
        final int sector;
        final int track;

        Entry(String name, char type, int start, int length, int sectors, int sector, int track) {
            this.name = name;
            this.type = type;
            this.start = start;
            this.length = length;
            this.sectors = sectors;
            this.sector = sector;
            this.track = track;
        }
    }

    private static List<Entry> catalogue(final byte[] disk) {
        final List<Entry> entries = new ArrayList<>();
        for (int i = 0; i < 128; ++i) {
            final int at = i * 16;
            if (at + 16 > disk.length || disk[at] == 0) continue;
            final StringBuilder name = new StringBuilder();
            for (int c = 0; c < 8; ++c) {
                final char ch = (char) (disk[at + c] & 0xFF);
                if (ch != ' ') name.append(ch);
                else if (name.length() > 0) name.append(' ');
            }
            entries.add(new Entry(name.toString().trim(), (char) (disk[at + 8] & 0xFF),
                    (disk[at + 9] & 0xFF) | ((disk[at + 10] & 0xFF) << 8),
                    (disk[at + 11] & 0xFF) | ((disk[at + 12] & 0xFF) << 8),
                    disk[at + 13] & 0xFF, disk[at + 14] & 0xFF, disk[at + 15] & 0xFF));
        }
        return entries;
    }

    private static Entry find(final List<Entry> entries, final String name, final char type) {
        for (final Entry e : entries) {
            if (e.name.equals(name) && e.type == type) return e;
        }
        throw new IllegalArgumentException("the disk has no " + name + "." + type);
    }

    private static byte[] readFile(final byte[] disk, final Entry entry) {
        final byte[] out = new byte[entry.length];
        int sector = entry.sector;
        int track = entry.track;
        int at = 0;
        for (int s = 0; s < entry.sectors && at < out.length; ++s) {
            final int offset = (track * SECTORS_PER_TRACK + sector) * SECTOR;
            final int n = Math.min(SECTOR, out.length - at);
            System.arraycopy(disk, offset, out, at, n);
            at += n;
            if (++sector >= SECTORS_PER_TRACK) {
                sector = 0;
                ++track;
            }
        }
        return out;
    }

    /** The heap offset of a CPU address in the board's ZX-Poly mapping: page 5
     * for 0x4000-0x7FFF, page 2 for 0x8000-0xBFFF, the 7FFD bank above that. */
    private static int heapOffsetOf(final int address) {
        if (address < 0x4000) return address;
        if (address < 0x8000) return 0x14000 + (address - 0x4000);
        if (address < 0xC000) return 0x08000 + (address - 0x8000);
        return (address - 0xC000);
    }

    /** RUNCODE begins with DI; LD A,30; LD BC,7FFD; OUT (C),A, and the saved
     * register block address is the LD SP,(nn) that follows. */
    private static int findRunCode(final byte[] loader) {
        final byte[] pattern = {(byte) 0xF3, 0x3E, 0x30, 0x01, (byte) 0xFD, 0x7F, (byte) 0xED, 0x79};
        for (int i = 0; i + pattern.length < loader.length; ++i) {
            boolean match = true;
            for (int c = 0; c < pattern.length; ++c) {
                if (loader[i + c] != pattern[c]) { match = false; break; }
            }
            if (match) return i;
        }
        throw new IllegalArgumentException("the loader has no RUNCODE sequence");
    }

    private static int findRegisterSlot(final byte[] loader, final int from) {
        for (int i = from; i + 3 < loader.length; ++i) {
            if ((loader[i] & 0xFF) == 0xED && (loader[i + 1] & 0xFF) == 0x7B) {
                return (loader[i + 2] & 0xFF) | ((loader[i + 3] & 0xFF) << 8);
            }
        }
        throw new IllegalArgumentException("the loader has no LOADREGS sequence");
    }

    public static void main(final String[] args) throws Exception {
        String trd = null, out = null, loaderName = "ploader", planePrefix = "a1";
        for (int i = 0; i < args.length; ++i) {
            switch (args[i]) {
                case "--trd": trd = args[++i]; break;
                case "--out": out = args[++i]; break;
                case "--loader": loaderName = args[++i]; break;
                case "--plane": planePrefix = args[++i]; break;
                case "--help":
                    System.out.println("usage: TrdToZxp --trd <disk.trd> --out <out.zxp>"
                            + " [--loader NAME] [--plane PREFIX]");
                    return;
                default: throw new IllegalArgumentException("unknown " + args[i]);
            }
        }
        if (trd == null || out == null) throw new IllegalArgumentException("--trd and --out are needed");

        final byte[] disk = Files.readAllBytes(Path.of(trd));
        final List<Entry> entries = catalogue(disk);
        final Entry loaderEntry = find(entries, loaderName, 'C');
        final byte[] loader = readFile(disk, loaderEntry);
        final List<byte[]> planes = new ArrayList<>();
        for (int m = 0; m < 4; ++m) {
            final Entry e = find(entries, planePrefix + "     " + m, 'C');
            planes.add(readFile(disk, e));
        }
        System.out.printf("disk: %d bytes, loader %s at 0x%04X (%d bytes), 4 planes of %d%n",
                disk.length, loaderName, loaderEntry.start, loader.length, planes.get(0).length);

        final int runCode = findRunCode(loader);
        final int registerSlot = findRegisterSlot(loader, runCode);
        final int blockStart = registerSlot - 0x16;
        System.out.printf("loader: RUNCODE 0x%04X, register slot 0x%04X, block 0x%04X%n",
                loaderEntry.start + runCode, registerSlot, blockStart);

        final Motherboard board = new Motherboard(
                BorderWidth.FULL, VolumeProfile.EXPONENTIAL, TimingProfile.PENTAGON128,
                new RomData("zxpolytest.prom", new byte[0x4000]), null, BoardMode.ZXPOLY,
                false, false, false, true, false, false,
                VirtualKeyboardLook.DEFAULT.load(), false, false);
        board.reset();
        board.getVideoController().init(false);
        board.set3D00(0, true);
        board.resetIoDevices();

        final ZxPolyModule[] modules = board.getModules();
        for (int m = 0; m < 4; ++m) {
            final byte[] plane = planes.get(m);
            final int base = m * 0x20000;
            for (int i = 0; i < plane.length; ++i) {
                board.writeRam(modules[m], base + heapOffsetOf(PLANE_ADDRESS + i), plane[i]);
            }
        }
        for (int i = 0; i < loader.length; ++i) {
            board.writeRam(modules[0], heapOffsetOf(loaderEntry.start + i), loader[i]);
        }
        // The register block LOADREGS pops from: zeroed registers, the stack as
        // CLEAR 24499 leaves it. (registerSlot) holds the block's first address.
        board.writeRam(modules[0], heapOffsetOf(registerSlot), blockStart & 0xFF);
        board.writeRam(modules[0], heapOffsetOf(registerSlot + 1), blockStart >> 8);
        board.writeRam(modules[0], heapOffsetOf(registerSlot + 2), STACK_TOP & 0xFF);
        board.writeRam(modules[0], heapOffsetOf(registerSlot + 3), STACK_TOP >> 8);
        board.writeRam(modules[0], heapOffsetOf(0x5CB2), RAMTOP & 0xFF);
        board.writeRam(modules[0], heapOffsetOf(0x5CB3), RAMTOP >> 8);
        // COPY2CPU 1..3,#4000,#1FB3: the loader's own region in every module.
        for (int m = 1; m < 4; ++m) {
            final int base = m * 0x20000;
            for (int a = 0x14000; a < 0x14000 + (PLANE_ADDRESS - 0x4000); ++a) {
                board.writeRam(modules[m], base + a, modules[0].readHeap(a));
            }
        }
        for (int m = 0; m < 4; ++m) {
            final int reg0 = m == 0 ? 0x00 : (m * 2) | 0x10;   // the slaves: IO write off
            modules[m].fillPortByValues(0x30, reg0, 0x00, 0x00, 0x00);
            final Z80 cpu = modules[m].getCpu();
            cpu.setRegister(Z80.REG_PC, loaderEntry.start + runCode);
            cpu.setRegister(Z80.REG_SP, STACK_TOP);
            cpu.setIM(1);
            cpu.setIFF(false, false);
        }
        // 0x91: ZX-Poly 16 colours, the slaves released, the ports blocked; the
        // reset bit stays clear because the CPUs already start at RUNCODE.
        board.set3D00(0x91, true);

        Files.write(Path.of(out), new FormatZXP().saveToArray(board, board.getVideoController()));
        System.out.println("wrote " + out);
    }
}
