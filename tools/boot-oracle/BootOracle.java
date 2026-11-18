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
import com.igormaznitsa.zxpoly.components.KeyboardKempstonAndTapeIn;
import com.igormaznitsa.zxpoly.components.Motherboard;
import com.igormaznitsa.zxpoly.components.RomData;
import com.igormaznitsa.zxpoly.components.ZxPolyModule;
import com.igormaznitsa.zxpoly.components.betadisk.BetaDiscInterface;
import com.igormaznitsa.zxpoly.components.betadisk.TrDosDisk;
import com.igormaznitsa.zxpoly.components.sound.Beeper;
import com.igormaznitsa.zxpoly.components.sound.TurboSoundNedoPc;
import com.igormaznitsa.zxpoly.components.sound.VolumeProfile;
import com.igormaznitsa.zxpoly.formats.FormatZXP;
import com.igormaznitsa.zxpoly.components.video.BorderWidth;
import com.igormaznitsa.zxpoly.components.video.VirtualKeyboardLook;
import com.igormaznitsa.zxpoly.components.video.VideoController;
import com.igormaznitsa.zxpoly.components.video.timings.TimingProfile;

import java.nio.file.Files;
import java.nio.file.Path;

public final class BootOracle {

    private static final int RAM_BYTES = 512 * 1024;
    private static final long FNV_SEED = 0xCBF29CE484222325L;
    private static final long FNV_PRIME = 0x100000001B3L;
    /** With --no-int the frame interrupt is never delivered: both machines then
     * run the same instruction stream whatever the frame cut does. */
    private static boolean noInt = false;
    /** BOOT_TRACE_T=from:to prints every step whose frame counter lands in the
     * window, in the form the port's --trace-t prints. */
    private static long traceTFrom = -1;
    private static long traceTTo = -1;
    /** The last button mask given to the reference, so a key event is only sent
     * when its bit changes. */
    private static long appliedInput = 0L;

    private static void step(final Motherboard board, final boolean intReached) {
        // The tick step carries both the T-state interrupt and the host's
        // wall-clock pulse, exactly as the emulator's own loop passes them; the
        // flash counter advances on the wall-clock pulse.
        board.step(intReached, intReached, false, intReached, true);
        if (traceTFrom >= 0) {
            final long t = board.getFrameTiStates();
            if (t >= traceTFrom && t < traceTTo) {
                printT(board, t);
            }
        }
    }

    private static void printT(final Motherboard board, final long t) {
        final StringBuilder line = new StringBuilder();
        line.append("T ").append(t)
                .append(" 3D00=").append(String.format("%02X", board.get3D00()));
        for (int i = 0; i < 4; ++i) {
            final ZxPolyModule module = board.getModules()[i];
            final Z80 cpu = module.getCpu();
            final byte[] ports = new byte[5];
            module.fillArrayByPortValues(ports);
            line.append(String.format(" pc%d=%04X sp%d=%04X r%d=%02X h%d=%d m%d=%04X regs%d=%02X,%02X,%02X,%02X",
                    i, cpu.getRegister(Z80.REG_PC), i, cpu.getRegister(Z80.REG_SP),
                    i, cpu.getRegister(Z80.REG_R), i,
                    (cpu.getState() & Z80.SIGNAL_OUT_nHALT) == 0 ? 1 : 0,
                    i, module.getLastM1Address(),
                    i, ports[1] & 0xFF, ports[2] & 0xFF, ports[3] & 0xFF, ports[4] & 0xFF));
            line.append(String.format(" n%d=%s l%d=%s i%d=%s w%d=%s s%d=%s c%d=%s a%d=%s L%d=%s",
                    i, field(module, "nmiTiStatesCounter"), i, field(module, "localNmi"),
                    i, field(module, "intTiStatesCounter"), i, field(module, "waitSignal"),
                    i, field(module, "stopAddressWait"), i, field(module, "registerReadingCounter"),
                    i, field(module, "activeRegisterReading"), i, field(module, "localResetCounter")));
        }
        System.out.println(line);
    }

    /** A private field of the reference module, for the trace: its internals are
     * the only place the difference between the two machines becomes visible. */
    private static Object field(final Object o, final String name) {
        try {
            final java.lang.reflect.Field f = o.getClass().getDeclaredField(name);
            f.setAccessible(true);
            return f.get(o);
        } catch (final ReflectiveOperationException e) {
            return "?";
        }
    }

    /** Writes an int array as little-endian words, the layout the C++ dumps use. */
    private static void writeInts(final String path, final int[] values) {
        final byte[] out = new byte[values.length * 4];
        for (int i = 0; i < values.length; ++i) {
            out[i * 4] = (byte) values[i];
            out[i * 4 + 1] = (byte) (values[i] >>> 8);
            out[i * 4 + 2] = (byte) (values[i] >>> 16);
            out[i * 4 + 3] = (byte) (values[i] >>> 24);
        }
        try {
            Files.write(Path.of(path), out);
        } catch (final java.io.IOException e) {
            throw new RuntimeException(e);
        }
    }

    public static void main(String[] args) throws Exception {
        String romPath = "core/rom/zxpolytest.prom";
        int frames = 2;
        String rom128 = null;
        String rom48 = null;
        String romTrdos = null;
        String trdPath = null;
        int trdosAtFrame = -1;
        boolean boot48 = false;
        BoardMode boardMode = BoardMode.ZXPOLY;
        for (int i = 0; i < args.length; ++i) {
            if ("--rom".equals(args[i])) romPath = args[++i];
            else if ("--rom-128".equals(args[i])) rom128 = args[++i];
            else if ("--rom-48".equals(args[i])) rom48 = args[++i];
            else if ("--rom-trdos".equals(args[i])) romTrdos = args[++i];
            else if ("--trd".equals(args[i])) trdPath = args[++i];
            else if ("--trdos-at".equals(args[i])) trdosAtFrame = Integer.parseInt(args[++i]);
            else if ("--boot-48".equals(args[i])) boot48 = true;
            else if ("--board".equals(args[i])) boardMode = BoardMode.valueOf(args[++i].toUpperCase());
            else if ("--frames".equals(args[i])) frames = Integer.parseInt(args[++i]);
            else if ("--no-int".equals(args[i])) noInt = true;
            else if ("--help".equals(args[i])) {
                System.out.println("usage: BootOracle [--rom FILE] [--frames N] [--no-int]"
                        + " [--iterations N] [--until-tstates T] [--until-pc HEX] [--snapshot FILE]"
                        + " [--rom-128 FILE --rom-48 FILE --rom-trdos FILE] [--trd FILE]");
                System.out.println("  --rom-128/--rom-48/--rom-trdos: a ROM set with the TR-DOS page,"
                        + " as the reference's ZX-128 Tr-Dos set has it (three 16K pages).");
                System.out.println("  --trd: a TR-DOS disk for drive A; the machine starts in TR-DOS"
                        + " (the 48K ROM selected, PC 0x3D00).");
                System.out.println("env: BOOT_TRACE_FRAMES, BOOT_TRACE_T=FROM:TO, BOOT_ITER_TRACE=FROM:COUNT,"
                        + " BOOT_RAM_HEAPS, BOOT_DUMP_RAM=FILE, BOOT_DUMP_PAPER=FILE,"
                        + " BOOT_DUMP_BORDER=FILE, BOOT_RENDER_MODE=N, BOOT_DUMP_AUDIO=FILE,"
                        + " BOOT_SOUND_SCRIPT=FILE");
                return;
            }
        }

        final byte[] romBytes = Files.readAllBytes(Path.of(romPath));
        // A ROM set with the TR-DOS page (RomData: page 0 the 128 BASIC, page 1
        // the 48 BASIC, page 2 the TR-DOS ROM, which readAdress reaches at
        // +0x8000). Without the three the oracle boots the platform's test ROM.
        final RomData romData = romTrdos != null
                ? new RomData("trdos-set", Files.readAllBytes(Path.of(rom128)),
                        Files.readAllBytes(Path.of(rom48)), Files.readAllBytes(Path.of(romTrdos)))
                : new RomData("zxpolytest.prom", romBytes);
        final Motherboard board = new Motherboard(
                BorderWidth.FULL,
                VolumeProfile.EXPONENTIAL,
                TimingProfile.PENTAGON128,
                romData,
                null,
                boardMode,
                false,  // sync repaint
                false,  // ACB sound scheme
                false,  // Covox
                true,   // TurboSound: the platform's two AY chips
                false,  // no Kempston mouse: its device builds a java.awt.Robot, which a headless run cannot have
                false,  // attribute port FF
                VirtualKeyboardLook.DEFAULT.load(),
                false,  // ULA+
                false); // try to consume less resources

        board.reset();
        board.getVideoController().init(false);
        board.set3D00(0, true);
        fillRam(board);

        // The modules hold their CPUs in reset for three iterations after a
        // system reset, so a start state set before them is cleared again. Run
        // those steps first, then put the machine where the run wants it.
        if (boot48 || (trdPath != null && trdosAtFrame < 0)) {
            for (int i = 0; i < 3; ++i) {
                step(board, false);
            }
        }
        if (boot48) {
            // 48K BASIC: 7FFD bit 4 set, the ROM page TR-DOS's 0x3D00 hook lives
            // in (the 128 menu's own TR-DOS entry starts from BASIC too).
            board.writeBusIo(board.getModules()[0], 0x7FFD, 0x10);
        }

        // A TR-DOS disk: insert it in drive A. A cold boot into TR-DOS sets the
        // 48K ROM and the entry point at 0x3D00, where the module's M1 trap pages
        // the TR-DOS ROM in (the reference's readMemory); with --trdos-at the
        // machine boots BASIC first and the jump happens at that frame, which is
        // what a person pressing TR-DOS does.
        if (trdPath != null) {
            final BetaDiscInterface beta = board.getBetaDiskInterface();
            if (beta == null) {
                throw new IllegalStateException("the ROM set has no TR-DOS page (--rom-trdos)");
            }
            beta.insertDiskIntoDrive(0, new TrDosDisk(null, TrDosDisk.SourceDataType.TRD,
                    Files.readAllBytes(Path.of(trdPath)), false));
            // The chip logs its commands at FINE, which a plain run does not show.
            final java.util.logging.Logger betaLog =
                    java.util.logging.Logger.getLogger("com.igormaznitsa.zxpoly.components.betadisk");
            final java.util.logging.Handler handler = new java.util.logging.ConsoleHandler();
            handler.setLevel(java.util.logging.Level.ALL);
            betaLog.addHandler(handler);
            betaLog.setLevel(java.util.logging.Level.ALL);
            if (trdosAtFrame < 0) {
                board.writeBusIo(board.getModules()[0], 0x7FFD, 0x10);
                board.getModules()[0].getCpu().setRegister(Z80.REG_PC, 0x3D00);
                board.getModules()[0].getCpu().setRegister(Z80.REG_SP, 0x7FF0);
            }
        }

        // A .zxp snapshot, loaded the way the emulator's own UI loads one: the
        // CPUs and the devices are reset, then FormatZXP writes the registers,
        // the module ports and the pages over them. The load lands on a running
        // machine, so no reset line is armed and the frame counter starts at 0.
        String snapshotPath = null;
        for (int i = 0; i < args.length; ++i) {
            if ("--snapshot".equals(args[i])) snapshotPath = args[++i];
        }
        boolean normalised = false;
        if (snapshotPath != null) {
            setField(board, "totalReset", false);
            setField(board, "resetCounter", 0);
            setField(board, "frameTiStatesCounter", 0);
            board.forceResetAllCpu();
            board.resetIoDevices();
            new FormatZXP().loadFromArray(Path.of(snapshotPath).toFile(), board,
                    board.getVideoController(), Files.readAllBytes(Path.of(snapshotPath)));
            normaliseAy(board, true);
            normalised = true;
        }

        final String audioPath = System.getenv("BOOT_DUMP_AUDIO");
        final AudioRecorder audio = audioPath == null ? null : installAudioRecorder(board, audioPath);
        final String inputMaskText = System.getenv("BOOT_INPUT_MASK");
        final long inputMask = inputMaskText == null ? 0L : Long.decode(inputMaskText);
        final int inputFrom = Integer.parseInt(System.getenv().getOrDefault("BOOT_INPUT_FROM", "-1"));
        final int inputTo = Integer.parseInt(System.getenv().getOrDefault("BOOT_INPUT_TO", "-1"));
        final String soundScript = System.getenv("BOOT_SOUND_SCRIPT");
        // A key schedule: "from to mask" lines (frames, and the package's mask
        // as 0x hexadecimal), OR-ed into the frame's input - the way a movie
        // presses keys, for a menu that wants several presses.
        final java.util.List<long[]> keySchedule = new java.util.ArrayList<>();
        final String keyScript = System.getenv("BOOT_KEY_SCRIPT");
        if (keyScript != null) {
            for (final String line : Files.readAllLines(Path.of(keyScript))) {
                final String trimmed = line.trim();
                if (trimmed.isEmpty() || trimmed.startsWith("#")) {
                    continue;
                }
                final String[] parts = trimmed.split("\\s+");
                if (parts.length == 3) {
                    keySchedule.add(new long[] {
                        Long.parseLong(parts[0]), Long.parseLong(parts[1]), Long.decode(parts[2])});
                }
            }
        }
        final java.util.List<int[]> soundWrites = new java.util.ArrayList<>();
        if (soundScript != null) {
            for (final String line : Files.readAllLines(Path.of(soundScript))) {
                final String trimmed = line.trim();
                if (trimmed.isEmpty() || trimmed.startsWith("#")) {
                    continue;
                }
                final String[] parts = trimmed.split("\\s+");
                if (parts.length == 3) {
                    soundWrites.add(new int[] {
                        Integer.parseInt(parts[0], 10),
                        Integer.parseInt(parts[1], 16),
                        Integer.parseInt(parts[2], 16)});
                }
            }
        }
        final int tstatesFrame = TimingProfile.PENTAGON128.tstatesFrame;
        final boolean traceFrames = System.getenv("BOOT_TRACE_FRAMES") != null;
        final String traceT = System.getenv("BOOT_TRACE_T");
        if (traceT != null && traceT.contains(":")) {
            final String[] parts = traceT.split(":");
            traceTFrom = Long.parseLong(parts[0]);
            traceTTo = Long.parseLong(parts[1]);
        }
        int iterations = -1;
        long untilTstates = -1;
        int untilPc = -1;
        long alignCounter = -1;
        for (int i = 0; i < args.length; ++i) {
            if ("--iterations".equals(args[i])) iterations = Integer.parseInt(args[++i]);
            else if ("--until-tstates".equals(args[i])) untilTstates = Long.parseLong(args[++i]);
            else if ("--until-pc".equals(args[i])) untilPc = Integer.parseInt(args[++i], 16);
            else if ("--align-counter".equals(args[i])) alignCounter = Long.parseLong(args[++i]);
        }
        if (untilPc >= 0) {
            while (board.getModules()[0].getCpu().getRegister(Z80.REG_PC) != untilPc
                    && board.getFrameTiStates() < 200000000) {
                step(board, false);
            }
            dump(board, 0, tstatesFrame);
            return;
        }
        if (untilTstates >= 0) {
            // Run until the T-state total reaches the target, stopping where the
            // port's own run stopped: a whole instruction's worth of T-states is
            // also a boundary in the reference's finer (per-prefix) accounting.
            while (board.getFrameTiStates() < untilTstates) {
                step(board, false);
            }
            dump(board, 0, tstatesFrame);
            return;
        }
        if (iterations >= 0) {
            // Instruction-boundary mode: no frame loop and no interrupt, so the
            // two machines run the same step sequence and a difference is a real
            // difference, not a frame cut.
            for (int i = 0; i < iterations; ++i) {
                step(board, false);
            }
            dump(board, 0, tstatesFrame);
            return;
        }
        final String iterTrace = System.getenv("BOOT_ITER_TRACE");
        int iterFrom = -1, iterCount = 0;
        if (iterTrace != null && iterTrace.contains(":")) {
            final String[] parts = iterTrace.split(":");
            iterFrom = Integer.parseInt(parts[0]);
            iterCount = Integer.parseInt(parts[1]);
        }
        int iteration = 0;
        for (int frame = 0; frame < frames; ++frame) {
            // The engine's packed button mask for this frame, in the package's
            // order: the Kempston joystick's five, then the 40 matrix keys.
            final boolean held = inputFrom >= 0 && frame >= inputFrom
                    && (inputTo < 0 || frame < inputTo);
            long scheduleMask = 0L;
            for (final long[] key : keySchedule) {
                if (frame >= key[0] && frame <= key[1]) {
                    scheduleMask |= key[2];
                }
            }
            applyInput(board, (held ? inputMask : 0L) | scheduleMask);
            final int target = (frame + 1) * tstatesFrame;
            if (noInt) {
                while (board.getFrameTiStates() < target) {
                    step(board, false);
                    if (iteration >= iterFrom && iteration < iterFrom + iterCount) {
                        printIteration(board, iteration);
                    }
                    ++iteration;
                }
            } else {
                while (board.getFrameTiStates() < tstatesFrame) {
                    step(board, false);
                    if (!normalised) {
                        // The AY chips seed their counter phase from nanoTime;
                        // the port starts it at 0, so the reference is set to the
                        // same after its first (reset) step.
                        normaliseAy(board, false);
                        normalised = true;
                    }
                    if (iteration >= iterFrom && iteration < iterFrom + iterCount) {
                        printIteration(board, iteration);
                    }
                    ++iteration;
                }
                step(board, true);
                ++iteration;
            }
            if (trdosAtFrame >= 0 && frame == trdosAtFrame) {
                // What RANDOMIZE USR 15616 does from BASIC: the 48K ROM is selected
                // and the entry at 0x3D00 pages the TR-DOS ROM in.
                board.getModules()[0].getCpu().setRegister(Z80.REG_PC, 0x3D00);
            }
            for (final int[] write : soundWrites) {
                if (write[0] == frame) {
                    board.writeBusIo(board.getModules()[0], write[1], write[2]);
                }
            }
            if (traceFrames) {
                System.out.printf("frame %d counter=%d 3D00=%02X%n", frame, board.getFrameTiStates(),
                        board.get3D00());
                for (int i = 0; i < 4; ++i) {
                    final ZxPolyModule module = board.getModules()[i];
                    final Z80 cpu = module.getCpu();
                    final byte[] ports = new byte[5];
                    module.fillArrayByPortValues(ports);
                    System.out.printf(
                            "  m%d pc=%04X af=%04X bc=%04X de=%04X hl=%04X sp=%04X halt=%d regs=%02X,%02X,%02X,%02X 7ffd=%02X m1=%04X%n",
                            i, cpu.getRegister(Z80.REG_PC), cpu.getRegisterPair(Z80.REGPAIR_AF),
                            cpu.getRegisterPair(Z80.REGPAIR_BC), cpu.getRegisterPair(Z80.REGPAIR_DE),
                            cpu.getRegisterPair(Z80.REGPAIR_HL), cpu.getRegister(Z80.REG_SP),
                            (cpu.getState() & Z80.SIGNAL_OUT_nHALT) == 0 ? 1 : 0,
                            ports[1] & 0xFF, ports[2] & 0xFF, ports[3] & 0xFF, ports[4] & 0xFF,
                            module.read7FFD(), module.getLastM1Address());
                }
            }
        }

        if (alignCounter >= 0) {
            // Run to the port's frame counter, which is a boundary of both
            // machines: the port stops at whole instructions, and every one of
            // them ends on a reference step boundary.
            while (board.getFrameTiStates() < alignCounter) {
                step(board, false);
            }
        }

        dump(board, frames, tstatesFrame);
        if (audio != null) {
            audio.dispose();
        }
    }

    /** One scheduler iteration: what every CPU's PC is and where the frame is. */
    private static void printIteration(final Motherboard board, final int iteration) {
        final StringBuilder line = new StringBuilder();
        line.append("it ").append(iteration)
                .append(" t=").append(board.getFrameTiStates())
                .append(" 3D00=").append(String.format("%02X", board.get3D00()));
        for (int i = 0; i < 4; ++i) {
            line.append(" pc").append(i).append('=')
                    .append(String.format("%04X", board.getModules()[i].getCpu().getRegister(Z80.REG_PC)));
        }
        System.out.println(line);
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

        final long tstates = noInt
                ? board.getFrameTiStates()
                : (long) frames * tstatesFrame + board.getFrameTiStates();
        System.out.printf("state frames=%d tstates=%d ram=%016x frameCounter=%d board3D00=%02X mapped=%d"
                        + " flash=%d mode=%d%n",
                frames, tstates, hash, board.getFrameTiStates(), board.get3D00(),
                board.getMappedCpuIndex(), board.isFlashActive() ? 1 : 0,
                board.getVideoController().getVideoMode());

        if (System.getenv("BOOT_RAM_HEAPS") != null) {
            for (int heap = 0; heap < 8; ++heap) {
                m0.fillPortByValues(ports[0] & 0xFF, heap, ports[2] & 0xFF, ports[3] & 0xFF,
                        ports[4] & 0xFF);
                long h = FNV_SEED;
                for (int i = 0; i < 0x10000; ++i) {
                    h ^= m0.readHeap(i) & 0xFF;
                    h *= FNV_PRIME;
                }
                System.out.printf("ramheap %d %016x%n", heap, h);
            }
            m0.fillPortByValues(ports[0] & 0xFF, ports[1] & 0xFF, ports[2] & 0xFF, ports[3] & 0xFF,
                    ports[4] & 0xFF);
        }

        if (System.getenv("BOOT_DUMP_RAM") != null) {
            final byte[] ram = new byte[RAM_BYTES];
            for (int heap = 0; heap < 8; ++heap) {
                m0.fillPortByValues(ports[0] & 0xFF, heap, ports[2] & 0xFF, ports[3] & 0xFF,
                        ports[4] & 0xFF);
                for (int i = 0; i < 0x10000; ++i) {
                    ram[heap * 0x10000 + i] = (byte) m0.readHeap(i);
                }
            }
            m0.fillPortByValues(ports[0] & 0xFF, ports[1] & 0xFF, ports[2] & 0xFF, ports[3] & 0xFF,
                    ports[4] & 0xFF);
            try {
                Files.write(Path.of(System.getenv("BOOT_DUMP_RAM")), ram);
            } catch (final java.io.IOException e) {
                throw new RuntimeException(e);
            }
        }

        if (System.getenv("BOOT_DUMP_PAPER") != null) {
            // The 512x384 paper, rendered from the memory the frame ended with.
            final VideoController video = board.getVideoController();
            final String renderMode = System.getenv("BOOT_RENDER_MODE");
            if (renderMode != null) {
                video.setVideoMode(Integer.parseInt(renderMode));
            }
            video.syncUpdateBuffer(0, 192, VideoController.LineRenderMode.ALL);
            writeInts(System.getenv("BOOT_DUMP_PAPER"), video.makeCopyOfVideoBuffer(false));
        }

        if (System.getenv("BOOT_DUMP_BORDER") != null) {
            // The border raster: one pixel per T-state, 224 per line.
            writeInts(System.getenv("BOOT_DUMP_BORDER"),
                    (int[]) field(board.getVideoController(), "borderImageRgbData"));
        }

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

    /** The frame's samples as the reference's SndBufferContainer makes them:
     * 960 per tick, a level holding from the sample the last step reached to the
     * one this step reaches. It is installed as the beeper's WAV writer, which
     * is the public hook that receives the same levels the sound line does and
     * needs no audio device or thread. */
    private static final class AudioRecorder implements Beeper.IWavWriter {        private static final int SAMPLES = 960;
        private static final int FRAME_STATES = 71680;
        private final java.io.OutputStream out;
        private final int[] pairs = new int[SAMPLES * 2];
        private int tstates;
        private int last;
        private int lastLeft;
        private int lastRight;
        private int frames;

        AudioRecorder(final java.io.OutputStream out) {
            this.out = out;
        }

        @Override
        public void updateState(final boolean tiStatesInt, final boolean wallClockInt,
                                final int spentTiStates, final int levelLeft, final int levelRight) {
            lastLeft = levelLeft;
            lastRight = levelRight;
            if (spentTiStates > 0) {
                tstates += spentTiStates;
                final long index = (tstates * (long) SAMPLES + FRAME_STATES / 2L) / FRAME_STATES;
                if (index >= 0 && index <= SAMPLES) {
                    final int end = (int) index;
                    for (int i = last; i < end; ++i) {
                        pairs[i * 2] = levelLeft;
                        pairs[i * 2 + 1] = levelRight;
                    }
                    if (end > last) {
                        last = end;
                    }
                }
            }
            if (wallClockInt) {
                flush();
            }
        }

        private void flush() {
            for (int i = last; i < SAMPLES; ++i) {
                pairs[i * 2] = lastLeft;
                pairs[i * 2 + 1] = lastRight;
            }
            final byte[] bytes = new byte[SAMPLES * 4];
            for (int i = 0; i < SAMPLES; ++i) {
                final int l = pairs[i * 2];
                final int r = pairs[i * 2 + 1];
                bytes[i * 4] = (byte) l;
                bytes[i * 4 + 1] = (byte) (l >> 8);
                bytes[i * 4 + 2] = (byte) r;
                bytes[i * 4 + 3] = (byte) (r >> 8);
            }
            try {
                out.write(bytes);
            } catch (final java.io.IOException e) {
                throw new RuntimeException(e);
            }
            tstates = 0;
            last = 0;
            ++frames;
        }

        @Override
        public void dispose() {
            try {
                out.close();
            } catch (final java.io.IOException e) {
                throw new RuntimeException(e);
            }
        }
    }

    /** The package's 45 buttons, as the engine sends them: bits 0-4 are the
     * Kempston joystick (up, down, left, right, fire) and bits 5-44 the matrix
     * keys in the platform's half-row order. The reference's own input path is
     * used: a KeyEvent per key (which maps the AWT code to the ZXKEY layout) and
     * the joystick's public methods. */
    private static void applyInput(final Motherboard board, final long mask) {
        final KeyboardKempstonAndTapeIn keyboard =
                board.findIoDevice(KeyboardKempstonAndTapeIn.class);
        if (keyboard == null) {
            return;
        }
        keyboard.doKempstonCenterX();
        keyboard.doKempstonCenterY();
        keyboard.doKempstonFire(false);
        if ((mask & (1L << 0)) != 0) keyboard.doKempstonUp();
        if ((mask & (1L << 1)) != 0) keyboard.doKempstonDown();
        if ((mask & (1L << 2)) != 0) keyboard.doKempstonLeft();
        if ((mask & (1L << 3)) != 0) keyboard.doKempstonRight();
        if ((mask & (1L << 4)) != 0) keyboard.doKempstonFire(true);

        for (int i = 5; i < 45; ++i) {
            final boolean now = (mask & (1L << i)) != 0;
            final boolean before = (appliedInput & (1L << i)) != 0;
            if (now != before) {
                sendKey(keyboard, i, now);
            }
        }
        appliedInput = mask;
    }

    private static void sendKey(final KeyboardKempstonAndTapeIn keyboard, final int index,
                                final boolean pressed) {
        final java.awt.event.KeyEvent event = new java.awt.event.KeyEvent(KEY_SOURCE,
                pressed ? java.awt.event.KeyEvent.KEY_PRESSED
                        : java.awt.event.KeyEvent.KEY_RELEASED,
                System.currentTimeMillis(), 0, KEY_CODES[index - 5],
                java.awt.event.KeyEvent.CHAR_UNDEFINED);
        keyboard.onKeyEvent(event);
    }

    /** An AWT source for the key events; nothing is drawn or shown. */
    private static final java.awt.Component KEY_SOURCE = new java.awt.Canvas();

    /** The AWT key code of each of the 40 matrix buttons, in the package's
     * half-row order (Caps Shift, Z X C V, ... Space, Symbol Shift, M N B). */
    private static final int[] KEY_CODES = {
        java.awt.event.KeyEvent.VK_SHIFT,
        java.awt.event.KeyEvent.VK_Z, java.awt.event.KeyEvent.VK_X,
        java.awt.event.KeyEvent.VK_C, java.awt.event.KeyEvent.VK_V,
        java.awt.event.KeyEvent.VK_A, java.awt.event.KeyEvent.VK_S,
        java.awt.event.KeyEvent.VK_D, java.awt.event.KeyEvent.VK_F,
        java.awt.event.KeyEvent.VK_G,
        java.awt.event.KeyEvent.VK_Q, java.awt.event.KeyEvent.VK_W,
        java.awt.event.KeyEvent.VK_E, java.awt.event.KeyEvent.VK_R,
        java.awt.event.KeyEvent.VK_T,
        java.awt.event.KeyEvent.VK_1, java.awt.event.KeyEvent.VK_2,
        java.awt.event.KeyEvent.VK_3, java.awt.event.KeyEvent.VK_4,
        java.awt.event.KeyEvent.VK_5,
        java.awt.event.KeyEvent.VK_0, java.awt.event.KeyEvent.VK_9,
        java.awt.event.KeyEvent.VK_8, java.awt.event.KeyEvent.VK_7,
        java.awt.event.KeyEvent.VK_6,
        java.awt.event.KeyEvent.VK_P, java.awt.event.KeyEvent.VK_O,
        java.awt.event.KeyEvent.VK_I, java.awt.event.KeyEvent.VK_U,
        java.awt.event.KeyEvent.VK_Y,
        java.awt.event.KeyEvent.VK_ENTER, java.awt.event.KeyEvent.VK_L,
        java.awt.event.KeyEvent.VK_K, java.awt.event.KeyEvent.VK_J,
        java.awt.event.KeyEvent.VK_H,
        java.awt.event.KeyEvent.VK_SPACE, java.awt.event.KeyEvent.VK_ALT,
        java.awt.event.KeyEvent.VK_M, java.awt.event.KeyEvent.VK_N,
        java.awt.event.KeyEvent.VK_B,
    };

    private static AudioRecorder installAudioRecorder(final Motherboard board, final String path)
            throws Exception {
        final AudioRecorder recorder = new AudioRecorder(
                new java.io.BufferedOutputStream(new java.io.FileOutputStream(path)));
        final java.lang.reflect.Field f = Beeper.class.getDeclaredField("activeWavWriter");
        f.setAccessible(true);
        @SuppressWarnings("unchecked")
        final java.util.concurrent.atomic.AtomicReference<Beeper.IWavWriter> ref =
                (java.util.concurrent.atomic.AtomicReference<Beeper.IWavWriter>) f.get(board.getBeeper());
        ref.set(recorder);
        return recorder;
    }

    /** Ay8910Chip.reset seeds its counter phase from System.nanoTime(), so the
     * reference's own runs differ; the port starts at 0, and this sets the
     * reference's counters to the same value. The machine-cycle counter keeps
     * what the reset step spent, as the port's does. */
    private static void normaliseAy(final Motherboard board, final boolean wholeChip) throws Exception {
        final TurboSoundNedoPc ts = board.findIoDevice(TurboSoundNedoPc.class);
        if (ts == null) {
            return;
        }
        for (final String chipName : new String[] {"chipAy0", "chipAy1"}) {
            final Object chip = fieldOf(ts, chipName);
            for (final String counter : new String[] {
                "counterA", "counterB", "counterC", "counterE", "counterN"}) {
                setIntField(chip, counter, 0);
            }
            setIntField(chip, "signalNcba", 0);
            setIntField(chip, "rngReg", 1);
            if (wholeChip) {
                setIntField(chip, "machineCycleCounter", 0);
            }
        }
    }

    private static void setField(final Object o, final String name, final Object value)
            throws Exception {
        final java.lang.reflect.Field f = o.getClass().getDeclaredField(name);
        f.setAccessible(true);
        f.set(o, value);
    }

    private static Object fieldOf(final Object o, final String name) throws Exception {
        final java.lang.reflect.Field f = o.getClass().getDeclaredField(name);
        f.setAccessible(true);
        return f.get(o);
    }

    private static void setIntField(final Object o, final String name, final int value)
            throws Exception {
        final java.lang.reflect.Field f = o.getClass().getDeclaredField(name);
        f.setAccessible(true);
        f.setInt(o, value);
    }
}
