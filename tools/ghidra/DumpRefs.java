// Local analysis helper: decompiles every function that references one of the given data addresses.
// Arguments: <out file> <addr hex> [<addr hex> ...]
// The output is game-derived: keep it under work/ (gitignored), never commit or send it out.
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.address.AddressSpace;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Reference;

import java.io.PrintWriter;
import java.util.LinkedHashMap;
import java.util.Map;

public class DumpRefs extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        AddressSpace sp = currentProgram.getAddressFactory().getDefaultAddressSpace();
        Map<Function, StringBuilder> funcs = new LinkedHashMap<>();
        for (int i = 1; i < args.length; i++) {
            Address target = sp.getAddress(Long.parseLong(args[i], 16));
            for (Reference ref : getReferencesTo(target)) {
                Function f = getFunctionContaining(ref.getFromAddress());
                if (f == null)
                    continue;
                funcs.computeIfAbsent(f, k -> new StringBuilder())
                     .append(" ").append(target).append("<-").append(ref.getFromAddress())
                     .append("(").append(ref.getReferenceType()).append(")");
            }
        }
        DecompInterface ifc = new DecompInterface();
        ifc.openProgram(currentProgram);
        try (PrintWriter w = new PrintWriter(args[0], "UTF-8")) {
            for (Map.Entry<Function, StringBuilder> e : funcs.entrySet()) {
                Function f = e.getKey();
                w.println("// ==== " + f.getName() + " @ " + f.getEntryPoint() + " size "
                          + f.getBody().getNumAddresses() + " refs:" + e.getValue());
                DecompileResults r = ifc.decompileFunction(f, 60, monitor);
                if (r != null && r.getDecompiledFunction() != null)
                    w.println(r.getDecompiledFunction().getC());
                else
                    w.println("// decompile failed");
            }
        } finally {
            ifc.dispose();
        }
        println("DumpRefs: " + funcs.size() + " functions");
    }
}
