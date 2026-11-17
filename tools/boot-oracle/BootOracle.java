/* tools/boot-oracle/BootOracle.java - the reference machine, booted headless.
 *
 * The core is a port of the Java ZX-Poly emulator; this program runs that
 * emulator's own Motherboard with the platform's ROM and prints the machine
 * state after a number of frames in the same format as waterbox/run-native
 * --dump-state, so the two can be diffed.
 *
 * It is driven the way the emulator's own loop does, with the wall clock
 * removed: run until the frame's T-states are used, then one step with the
 * interrupt tick, which restarts the frame. RAM is filled with the core's fixed
 * sequence first (the reference fills it from an unseeded Random, so its own
 * runs differ from each other), and 3D00 is forced to 0 because the reference
 * starts it from nanoTime.
 *
 * Build and run through tools/run-boot-differential.sh; needs a JDK 22 or newer
 * (the reference's classes are class-file version 66).
 */

import com.igormaznitsa.z80.Z80;
import com.igormaznitsa.zxpoly.components.BoardMode;
import com.igormaznitsa.zxpoly.components.Motherboard;
import com.igormaznitsa.zxpoly.components.RomData;
import com.igormaznitsa.zxpoly.components.ZxPolyModule;
import com.igormaznitsa.zxpoly.components.sound.VolumeProfile;
import com.igormaznitsa.zxpoly.components.video.BorderWidth;
import com.igormaznitsa.zxpoly.components.video.VirtualKeyboardLook;
import com.igormaznitsa.zxpoly.components.video.timings.TimingProfile;

import java.nio.file.Files;
import java.nio.file.Path;

public final class BootOracle {

    private static final int RAM_BYTES = 512 * 1024;
    private static final long FNV_SEED = 0xCBF29CE484222325L;
    private static final long FNV_PRIME = 0x100000001B3L;

    public static void main(String[] args) throws Exception {
        String romPath = "core/rom/zxpolytest.prom";
        int frames = 2;
        for (int i = 0; i < args.length; ++i) {
            if ("--rom".equals(args[i])) romPath = args[++i];
            else if ("--frames".equals(args[i])) frames = Integer.parseInt(args[++i]);
            else if ("--help".equals(args[i])) {
                System.out.println("usage: BootOracle [--rom FILE] [--frames N]");
                return;
            }
        }

        final byte[] romBytes = Files.readAllBytes(Path.of(romPath));
        final Motherboard board = new Motherboard(
                BorderWidth.FULL,
                VolumeProfile.EXPONENTIAL,
                TimingProfile.PENTAGON128,
                new RomData("zxpolytest.prom", romBytes),
                null,
                BoardMode.ZXPOLY,
                false,  // sync repaint
                false,  // ACB sound scheme
                false,  // Covox
                false,  // TurboSound
                false,  // no Kempston mouse: its device builds a java.awt.Robot, which a headless run cannot have
                false,  // attribute port FF
                VirtualKeyboardLook.DEFAULT.load(),
                false,  // ULA+
                false); // try to consume less resources

        board.reset();
        board.getVideoController().init(false);
        board.set3D00(0, true);
        fillRam(board);

        final int tstatesFrame = TimingProfile.PENTAGON128.tstatesFrame;
        final boolean traceFrames = System.getenv("BOOT_TRACE_FRAMES") != null;
        for (int frame = 0; frame < frames; ++frame) {
            while (board.getFrameTiStates() < tstatesFrame) {
                board.step(false, false, false, false, true);
            }
            board.step(false, false, false, true, true);
            if (traceFrames) {
                System.out.printf("frame %d counter=%d 3D00=%02X%n", frame, board.getFrameTiStates(),
                        board.get3D00());
            }
        }

        dump(board, frames, tstatesFrame);
    }

    /** The core's power-on RAM: xorshift32 from a fixed seed, over the whole 512K. */
    private static void fillRam(final Motherboard board) {
        final ZxPolyModule m0 = board.getModules()[0];
        final byte[] ports = new byte[5];
        m0.fillArrayByPortValues(ports);
        long s = 0x5A17C0DEL;
        for (int heap = 0; heap < 8; ++heap) {
            m0.fillPortByValues(ports[0] & 0xFF, heap, ports[2] & 0xFF, ports[3] & 0xFF, ports[4] & 0xFF);
            for (int page = 0; page < 4; ++page) {
                final byte[] data = new byte[0x4000];
                for (int i = 0; i < data.length; ++i) {
                    s = (s ^ (s << 13)) & 0xFFFFFFFFL;
                    s = (s ^ (s >>> 17)) & 0xFFFFFFFFL;
                    s = (s ^ (s << 5)) & 0xFFFFFFFFL;
                    data[i] = (byte) s;
                }
                m0.writeHeapPage(page, data);
            }
        }
        m0.fillPortByValues(ports[0] & 0xFF, ports[1] & 0xFF, ports[2] & 0xFF, ports[3] & 0xFF,
                ports[4] & 0xFF);
    }

    private static void dump(final Motherboard board, final int frames, final int tstatesFrame) {
        final ZxPolyModule m0 = board.getModules()[0];
        final byte[] ports = new byte[5];
        m0.fillArrayByPortValues(ports);

        long hash = FNV_SEED;
        for (int heap = 0; heap < 8; ++heap) {
            m0.fillPortByValues(ports[0] & 0xFF, heap, ports[2] & 0xFF, ports[3] & 0xFF,
                    ports[4] & 0xFF);
            for (int i = 0; i < 0x10000; ++i) {
                hash ^= m0.readHeap(i) & 0xFF;
                hash *= FNV_PRIME;
            }
        }
        m0.fillPortByValues(ports[0] & 0xFF, ports[1] & 0xFF, ports[2] & 0xFF, ports[3] & 0xFF,
                ports[4] & 0xFF);

        final long tstates = (long) frames * tstatesFrame + board.getFrameTiStates();
        System.out.printf("state frames=%d tstates=%d ram=%016x frameCounter=%d board3D00=%02X mapped=%d%n",
                frames, tstates, hash, board.getFrameTiStates(), board.get3D00(),
                board.getMappedCpuIndex());

        for (int i = 0; i < 4; ++i) {
            final ZxPolyModule module = board.getModules()[i];
            final Z80 cpu = module.getCpu();
            System.out.printf(
                    "cpu%d pc=%04X af=%04X bc=%04X de=%04X hl=%04X ix=%04X iy=%04X sp=%04X"
                            + " im=%d iff1=%d iff2=%d halted=%d r=%02X%n",
                    i,
                    cpu.getRegister(Z80.REG_PC),
                    cpu.getRegisterPair(Z80.REGPAIR_AF),
                    cpu.getRegisterPair(Z80.REGPAIR_BC),
                    cpu.getRegisterPair(Z80.REGPAIR_DE),
                    cpu.getRegisterPair(Z80.REGPAIR_HL),
                    cpu.getRegister(Z80.REG_IX),
                    cpu.getRegister(Z80.REG_IY),
                    cpu.getRegister(Z80.REG_SP),
                    cpu.getIM(),
                    cpu.isIFF1() ? 1 : 0,
                    cpu.isIFF2() ? 1 : 0,
                    (cpu.getState() & Z80.SIGNAL_OUT_nHALT) == 0 ? 1 : 0,
                    cpu.getRegister(Z80.REG_R));
            final byte[] modulePorts = new byte[5];
            module.fillArrayByPortValues(modulePorts);
            System.out.printf("module%d p7ffd=%02X regs=%02X,%02X,%02X,%02X heap=%06X%n",
                    i, module.read7FFD(),
                    modulePorts[1] & 0xFF, modulePorts[2] & 0xFF, modulePorts[3] & 0xFF,
                    modulePorts[4] & 0xFF,
                    (modulePorts[1] & 7) * 0x10000);
        }
    }
}
