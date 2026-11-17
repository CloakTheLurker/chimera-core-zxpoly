/* tools/cpu-oracle/CpuOracle.java - the reference CPU, run for comparison.
 *
 * The core is a port of the Java ZX-Poly emulator; this program runs that
 * emulator's own Z80 (zxpoly-z80) on generated instruction streams and writes
 * the starting state and the resulting state. core/tests/test_cpu_differential
 * runs the same cases through the C++ CPU and compares.
 *
 * What is compared: every register, R, IM, the interrupt flags, the total and
 * per-step T-states, and a hash of the 64K the CPU left behind. What is not:
 * the interrupt and wait lines, which the reference takes as levels in the
 * middle of an instruction and this port samples at instruction boundaries.
 *
 * Build and run through tools/run-cpu-differential.sh.
 */

import com.igormaznitsa.z80.Z80;
import com.igormaznitsa.z80.Z80CPUBus;

import java.io.BufferedWriter;
import java.io.FileWriter;
import java.io.PrintWriter;
import java.util.Random;

public final class CpuOracle {
    private static final int IDLE = Z80.SIGNAL_IN_nINT | Z80.SIGNAL_IN_nNMI
            | Z80.SIGNAL_IN_nRESET | Z80.SIGNAL_IN_nWAIT;

    private static final int PROGRAM_SIZE = 256;
    private static final int STEPS = 64;

    /** A flat 64K with an idle bus: no ports, no side effects. */
    private static final class FlatBus implements Z80CPUBus {
        final byte[] memory = new byte[0x10000];

        @Override public byte readMemory(Z80 cpu, int ctx, int address, boolean m1, boolean cmdOrPrefix) {
            return memory[address & 0xFFFF];
        }

        @Override public void writeMemory(Z80 cpu, int ctx, int address, byte data) {
            memory[address & 0xFFFF] = data;
        }

        @Override public int readPtr(Z80 cpu, int ctx, int reg, int valueInReg) { return valueInReg; }
        @Override public int readSpecRegValue(Z80 cpu, int ctx, int reg, int origValue) { return origValue; }
        @Override public int readSpecRegPairValue(Z80 cpu, int ctx, int regPair, int origValue) { return origValue; }
        @Override public int readRegPortAddr(Z80 cpu, int ctx, int reg, int valueInReg) { return valueInReg; }
        @Override public int postProcessXor(Z80 cpu, int ctx, int regIndex, int valueA, int value, int result) { return result; }
        @Override public int postProcessAnd(Z80 cpu, int ctx, int regIndex, int valueA, int value, int result) { return result; }
        @Override public int postProcessOr(Z80 cpu, int ctx, int regIndex, int valueA, int value, int result) { return result; }
        @Override public byte readPort(Z80 cpu, int ctx, int port) { return (byte) 0xFF; }
        @Override public void writePort(Z80 cpu, int ctx, int port, byte data) { }
        @Override public byte onCPURequestDataLines(Z80 cpu, int ctx) { return (byte) 0xFF; }
        @Override public void onRETI(Z80 cpu, int ctx) { }
        @Override public void onInterrupt(Z80 cpu, int ctx, boolean nmi) { }
    }

    private static long hash64(byte[] bytes) {
        long h = 0xCBF29CE484222325L;
        for (byte b : bytes) {
            h ^= (b & 0xFF);
            h *= 0x100000001B3L;
        }
        return h;
    }

    /**
     * False when the run left a prefix or a HALT in memory: the reference fetches
     * a prefix in a call of its own and this port's CPU reads it inside the
     * instruction, so a program that writes one into its own stream is not a
     * fair comparison. The initial program never contains one.
     */
    private static boolean comparable(byte[] memory) {
        for (byte b : memory) {
            final int v = b & 0xFF;
            if (v == 0xCB || v == 0xDD || v == 0xED || v == 0xFD || v == 0x76) return false;
        }
        return true;
    }

    public static void main(String[] args) throws Exception {
        String cases = "build/cpu-differential/cases.txt";
        String expected = "build/cpu-differential/expected.txt";
        int count = 200;
        long seed = 0x5A17C0DEL;
        int traceCase = -1;

        for (int i = 0; i < args.length; ++i) {
            if ("--cases".equals(args[i])) cases = args[++i];
            else if ("--expected".equals(args[i])) expected = args[++i];
            else if ("--count".equals(args[i])) count = Integer.parseInt(args[++i]);
            else if ("--seed".equals(args[i])) seed = Long.parseLong(args[++i], 16);
            else if ("--trace".equals(args[i])) traceCase = Integer.parseInt(args[++i]);
        }

        final Random random = new Random(seed);
        try (PrintWriter out = new PrintWriter(new BufferedWriter(new FileWriter(cases)));
             PrintWriter result = new PrintWriter(new BufferedWriter(new FileWriter(expected)))) {
            for (int caseIndex = 0; caseIndex < count; ++caseIndex) {
                final FlatBus bus = new FlatBus();
                final Z80 cpu = new Z80(bus);

                // A random program block. Prefixes and HALT are left out of the
                // whole block, so wherever a jump lands the two CPUs execute the
                // same one-call instruction: the reference's step() treats a
                // prefix fetch as a call of its own, which this port's CPU does
                // not, and a HALT ends the case early.
                final int programAt = (random.nextInt(0x10000 - PROGRAM_SIZE)) & ~0xF;
                final byte[] program = new byte[PROGRAM_SIZE];
                for (int i = 0; i < program.length; ++i) {
                    int v;
                    do {
                        v = random.nextInt(256);
                    } while (v == 0xCB || v == 0xDD || v == 0xED || v == 0xFD || v == 0x76);
                    program[i] = (byte) v;
                }
                System.arraycopy(program, 0, bus.memory, programAt, program.length);

                final int af = random.nextInt(0x10000);
                final int bc = random.nextInt(0x10000);
                final int de = random.nextInt(0x10000);
                final int hl = random.nextInt(0x10000);
                final int ix = random.nextInt(0x10000);
                final int iy = random.nextInt(0x10000);
                final int sp = random.nextInt(0x10000);
                final int pc = programAt;
                final int afx = random.nextInt(0x10000);
                final int bcx = random.nextInt(0x10000);
                final int dex = random.nextInt(0x10000);
                final int hlx = random.nextInt(0x10000);
                final int i = random.nextInt(256);
                final int r = random.nextInt(256);
                final int im = random.nextInt(3);
                final int iff1 = random.nextInt(2);
                final int iff2 = random.nextInt(2);

                cpu.setRegisterPair(Z80.REGPAIR_AF, af);
                cpu.setRegisterPair(Z80.REGPAIR_BC, bc);
                cpu.setRegisterPair(Z80.REGPAIR_DE, de);
                cpu.setRegisterPair(Z80.REGPAIR_HL, hl);
                cpu.setRegister(Z80.REG_IX, ix);
                cpu.setRegister(Z80.REG_IY, iy);
                cpu.setRegister(Z80.REG_SP, sp);
                cpu.setRegister(Z80.REG_PC, pc);
                cpu.setRegisterPair(Z80.REGPAIR_AF, afx, true);
                cpu.setRegisterPair(Z80.REGPAIR_BC, bcx, true);
                cpu.setRegisterPair(Z80.REGPAIR_DE, dex, true);
                cpu.setRegisterPair(Z80.REGPAIR_HL, hlx, true);
                cpu.setRegister(Z80.REG_I, i);
                cpu.setRegister(Z80.REG_R, r);
                cpu.setIM(im);
                cpu.setIFF(iff1 != 0, iff2 != 0);

                long total = 0;
                long timingHash = 0xCBF29CE484222325L;
                int haltedAt = 0;
                for (int step = 0; step < STEPS; ++step) {
                    final int pcBefore = cpu.getRegister(Z80.REG_PC);
                    final int opBefore = bus.memory[pcBefore & 0xFFFF] & 0xFF;
                    // One call is one iteration of the instruction, which is how the
                    // reference's board drives it: a repeating block instruction
                    // returns true here and is entered again on the next step.
                    cpu.step(0, IDLE);
                    final int spent = cpu.getStepTstates();
                    total += spent;
                    timingHash ^= spent;
                    timingHash *= 0x100000001B3L;
                    if (caseIndex == traceCase) {
                        System.out.printf("TRACE %d %d %04X %02X %04X %d%n", caseIndex, step, pcBefore,
                                opBefore, cpu.getRegisterPair(Z80.REGPAIR_AF), spent);
                    }
                    if ((cpu.getState() & Z80.SIGNAL_OUT_nHALT) == 0) {
                        haltedAt = step + 1;
                        break;
                    }
                }

                out.printf("%d %04X %04X %04X %04X %04X %04X %04X %04X %04X %04X %04X %04X %02X %02X %d %d %d %d ",
                        caseIndex, af, bc, de, hl, ix, iy, sp, pc, afx, bcx, dex, hlx, i, r, im, iff1, iff2,
                        programAt);
                for (byte b : program) out.printf("%02X", b & 0xFF);
                out.printf(" %d%n", STEPS);

                result.printf("%d %04X %04X %04X %04X %04X %04X %04X %04X %04X %04X %04X %04X %02X %02X %d %d %d %d %d %016X %016X %d%n",
                        caseIndex,
                        cpu.getRegisterPair(Z80.REGPAIR_AF),
                        cpu.getRegisterPair(Z80.REGPAIR_BC),
                        cpu.getRegisterPair(Z80.REGPAIR_DE),
                        cpu.getRegisterPair(Z80.REGPAIR_HL),
                        cpu.getRegister(Z80.REG_IX),
                        cpu.getRegister(Z80.REG_IY),
                        cpu.getRegister(Z80.REG_SP),
                        cpu.getRegister(Z80.REG_PC),
                        cpu.getRegisterPair(Z80.REGPAIR_AF, true),
                        cpu.getRegisterPair(Z80.REGPAIR_BC, true),
                        cpu.getRegisterPair(Z80.REGPAIR_DE, true),
                        cpu.getRegisterPair(Z80.REGPAIR_HL, true),
                        cpu.getRegister(Z80.REG_I),
                        cpu.getRegister(Z80.REG_R),
                        cpu.getIM(),
                        cpu.isIFF1() ? 1 : 0,
                        cpu.isIFF2() ? 1 : 0,
                        haltedAt,
                        total,
                        hash64(bus.memory),
                        timingHash,
                        comparable(bus.memory) ? 1 : 0);
            }
        }
        System.out.printf("cpu oracle: %d cases written to %s and %s%n", count, cases, expected);
    }
}
