// Ghidra pre-analysis script: marks the data area, creates functions at every
// known start (out/core_funcs.json keys) and applies names from tools/names_*.txt.
// Args: <project root>
// @category Quarantine
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.SourceType;
import ghidra.program.database.SpecExtension;
import java.nio.file.*;
import java.util.*;
import java.util.regex.*;

public class QuarSeed extends GhidraScript {
    @Override
    protected void run() throws Exception {
        Path root = Paths.get(getScriptArgs()[0]);
        // Watcom C register calling convention: args EAX, EDX, EBX, ECX, then
        // stack (callee pops); the callee preserves everything except EAX.
        String watcall =
            "<prototype name=\"__watcall\" extrapop=\"unknown\" stackshift=\"4\">" +
            "<input>" +
            "<pentry minsize=\"1\" maxsize=\"4\"><register name=\"EAX\"/></pentry>" +
            "<pentry minsize=\"1\" maxsize=\"4\"><register name=\"EDX\"/></pentry>" +
            "<pentry minsize=\"1\" maxsize=\"4\"><register name=\"EBX\"/></pentry>" +
            "<pentry minsize=\"1\" maxsize=\"4\"><register name=\"ECX\"/></pentry>" +
            "<pentry minsize=\"1\" maxsize=\"500\" align=\"4\"><addr offset=\"4\" space=\"stack\"/></pentry>" +
            "</input><output>" +
            "<pentry minsize=\"4\" maxsize=\"10\" metatype=\"float\"><register name=\"ST0\"/></pentry>" +
            "<pentry minsize=\"1\" maxsize=\"4\"><register name=\"EAX\"/></pentry>" +
            "<pentry minsize=\"5\" maxsize=\"8\"><addr space=\"join\" piece1=\"EDX\" piece2=\"EAX\"/></pentry>" +
            "</output><unaffected>" +
            "<register name=\"EBX\"/><register name=\"ECX\"/><register name=\"EDX\"/>" +
            "<register name=\"ESI\"/><register name=\"EDI\"/><register name=\"EBP\"/><register name=\"ESP\"/>" +
            "</unaffected></prototype>";
        new SpecExtension(currentProgram).addReplaceCompilerSpecExtension(watcall, monitor);
        // Function starts from the capstone DB.
        String db = Files.readString(root.resolve("out/core_funcs.json"));
        Matcher m = Pattern.compile("\"([0-9a-f]+)\"\\s*:\\s*\\{").matcher(db);
        int created = 0;
        while (m.find()) {
            Address a = toAddr(Long.parseLong(m.group(1), 16));
            Function nf = getFunctionAt(a);
            if (nf == null && (nf = createFunction(a, null)) != null) created++;
            if (nf != null) nf.setCallingConvention("__watcall");
        }
        // Names (later files override earlier ones, like tools/annotate.py).
        Map<Long, String> names = new TreeMap<>();
        try (DirectoryStream<Path> ds = Files.newDirectoryStream(root.resolve("tools"), "names*.txt")) {
            List<Path> files = new ArrayList<>();
            ds.forEach(files::add);
            Collections.sort(files);
            for (Path f : files) {
                for (String line : Files.readAllLines(f)) {
                    line = line.split("#", 2)[0].trim();
                    if (line.isEmpty()) continue;
                    String[] p = line.split("\\s+", 2);
                    if (p.length < 2) continue;
                    names.put(Long.parseLong(p[0].replace("0x", ""), 16), p[1].trim().split("\\s+")[0]);
                }
            }
        }
        int named = 0;
        for (Map.Entry<Long, String> e : names.entrySet()) {
            Address a = toAddr(e.getKey());
            Function f = getFunctionAt(a);
            if (f == null && e.getKey() < 0x80000L) f = createFunction(a, null);
            try {
                if (f != null) f.setName(e.getValue(), SourceType.USER_DEFINED);
                else createLabel(a, e.getValue(), true, SourceType.USER_DEFINED);
                named++;
            } catch (Exception ex) {
                println("name failed at " + a + ": " + ex.getMessage());
            }
        }
        println("QuarSeed: created " + created + " functions, applied " + named + " names");
    }
}
