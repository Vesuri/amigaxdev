// Export the decompiled C of the functions whose entry point is in an address range.
// Args: OUT [START END [TIMEOUT]]: START and END inclusive, hex with 0x or decimal (the
// whole program without them); TIMEOUT per function in seconds (default 60).
// Each function starts with a "/* FUNC name entry - last */" line; one the decompiler
// cannot finish gets "/* decompile failed: reason */" and is counted at the end.
// It stops at once when the decompiler cannot start (no native decompiler in this Ghidra).
//@category AmigaXDev
import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.*;
import java.io.*;

public class ExportDecompiled extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        String out = args.length > 0 ? args[0] : "decompiled.c";
        Address lo = args.length > 2 ? toAddr(Long.decode(args[1])) : currentProgram.getMinAddress();
        Address hi = args.length > 2 ? toAddr(Long.decode(args[2])) : currentProgram.getMaxAddress();
        int timeout = args.length > 3 ? Integer.parseInt(args[3]) : 60;

        DecompInterface d = new DecompInterface();
        if (!d.openProgram(currentProgram))
            throw new RuntimeException("the decompiler does not start: " + d.getLastMessage());
        int done = 0, failed = 0;
        try (PrintWriter w = new PrintWriter(new BufferedWriter(new FileWriter(out)))) {
            for (Function f : currentProgram.getListing().getFunctions(true)) {
                Address a = f.getEntryPoint();
                if (a.compareTo(lo) < 0 || a.compareTo(hi) > 0 || f.isExternal()) continue;
                if (monitor.isCancelled()) break;
                w.printf("/* FUNC %s %s - %s */%n", f.getName(), a, f.getBody().getMaxAddress());
                DecompileResults r = d.decompileFunction(f, timeout, monitor);
                if (r != null && r.decompileCompleted() && r.getDecompiledFunction() != null) {
                    w.println(r.getDecompiledFunction().getC());
                    done++;
                } else {
                    String why = r == null ? "no result" : r.getErrorMessage();
                    w.printf("/* decompile failed: %s */%n%n", why == null ? "" : why.trim());
                    failed++;
                }
            }
        } finally {
            d.dispose();
        }
        println("wrote " + out + " (" + done + " functions decompiled, " + failed + " failed)");
    }
}
