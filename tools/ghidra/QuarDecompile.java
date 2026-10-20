// Ghidra post-analysis script: decompiles every function in the game-code
// range to OUT/<addr>_<name>.c and writes OUT/index.tsv.
// Args: <output dir> [maxAddrHex]
// @category Quarantine
import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import java.nio.file.*;
import java.util.*;

public class QuarDecompile extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        Path out = Paths.get(args[0]);
        long max = args.length > 1 ? Long.parseLong(args[1], 16) : 0x5316aL;
        Files.createDirectories(out);
        DecompInterface di = new DecompInterface();
        DecompileOptions opts = new DecompileOptions();
        di.setOptions(opts);
        di.openProgram(currentProgram);
        // Every function uses the Watcom register convention added by QuarSeed.
        for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
            if (f.getEntryPoint().getOffset() <= max && !"__watcall".equals(f.getCallingConventionName()))
                f.setCallingConvention("__watcall");
        }
        StringBuilder index = new StringBuilder("addr\tname\tsize\tstatus\n");
        int ok = 0, fail = 0;
        for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
            long addr = f.getEntryPoint().getOffset();
            if (addr > max || monitor.isCancelled()) continue;
            DecompileResults r = di.decompileFunction(f, 60, monitor);
            String name = f.getName();
            String file = String.format("%06x_%s.c", addr, name.replaceAll("[^A-Za-z0-9_]", "_"));
            if (r != null && r.decompileCompleted()) {
                Files.writeString(out.resolve(file), r.getDecompiledFunction().getC());
                ok++;
                index.append(String.format("%x\t%s\t%d\tok\n", addr, name, f.getBody().getNumAddresses()));
            } else {
                fail++;
                index.append(String.format("%x\t%s\t%d\t%s\n", addr, name, f.getBody().getNumAddresses(),
                        r == null ? "null" : r.getErrorMessage().replace('\n', ' ')));
            }
        }
        Files.writeString(out.resolve("index.tsv"), index.toString());
        println("QuarDecompile: " + ok + " ok, " + fail + " failed");
    }
}
