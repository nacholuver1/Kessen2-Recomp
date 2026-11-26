// Local analysis helper: writes the decompilation of every function whose entry lies in an
// address range of an already analysed program. Arguments: <out file> <lo hex> <hi hex>
// The output is game-derived: keep it under work/ (gitignored), never commit or send it out.
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.address.AddressSpace;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionIterator;

import java.io.PrintWriter;

public class DumpFunctions extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        String out = args[0];
        long lo = Long.parseLong(args[1], 16);
        long hi = Long.parseLong(args[2], 16);
        AddressSpace sp = currentProgram.getAddressFactory().getDefaultAddressSpace();
        Address start = sp.getAddress(lo);

        DecompInterface ifc = new DecompInterface();
        ifc.openProgram(currentProgram);
        int count = 0;
        try (PrintWriter w = new PrintWriter(out, "UTF-8")) {
            FunctionIterator it = currentProgram.getFunctionManager().getFunctions(start, true);
            while (it.hasNext()) {
                Function f = it.next();
                if (f.getEntryPoint().getOffset() >= hi)
                    break;
                w.println("// ==== " + f.getName() + " @ " + f.getEntryPoint() + " size " + f.getBody().getNumAddresses());
                DecompileResults r = ifc.decompileFunction(f, 60, monitor);
                if (r != null && r.getDecompiledFunction() != null)
                    w.println(r.getDecompiledFunction().getC());
                else
                    w.println("// decompile failed");
                count++;
            }
        }
        println("DumpFunctions: " + count + " functions -> " + out);
    }
}
