// Local analysis helper: labels an IOP module's import stubs, finds its functions and writes
// the decompilation to a file. Arguments: <out file> <text size hex> <entry addresses hex...>
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.address.AddressSpace;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionIterator;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.symbol.SourceType;

import java.io.PrintWriter;
import java.util.HashMap;
import java.util.Map;

public class DumpIrx extends GhidraScript {
    private static final String[] NAMES = {
        "thevent:4:CreateEventFlag", "thevent:5:DeleteEventFlag", "thevent:6:SetEventFlag", "thevent:7:iSetEventFlag",
        "thevent:8:ClearEventFlag", "thevent:9:iClearEventFlag", "thevent:10:WaitEventFlag", "thevent:11:PollEventFlag",
        "thevent:13:ReferEventFlagStatus", "thevent:14:iReferEventFlagStatus",
        "thsemap:4:CreateSema", "thsemap:5:DeleteSema", "thsemap:6:SignalSema", "thsemap:7:iSignalSema",
        "thsemap:8:WaitSema", "thsemap:9:PollSema",
        "thbase:4:CreateThread", "thbase:5:DeleteThread", "thbase:6:StartThread", "thbase:20:GetThreadId",
        "thbase:24:SleepThread", "thbase:25:WakeupThread", "thbase:26:iWakeupThread", "thbase:33:DelayThread",
        "thbase:34:GetSystemTime", "thbase:39:USec2SysClock",
        "libsd:4:sceSdInit", "libsd:5:sceSdSetParam", "libsd:6:sceSdGetParam", "libsd:7:sceSdSetSwitch",
        "libsd:8:sceSdGetSwitch", "libsd:9:sceSdSetAddr", "libsd:10:sceSdGetAddr", "libsd:11:sceSdSetCoreAttr",
        "libsd:12:sceSdGetCoreAttr", "libsd:15:sceSdProcBatch", "libsd:17:sceSdVoiceTrans", "libsd:18:sceSdBlockTrans",
        "libsd:19:sceSdVoiceTransStatus", "libsd:20:sceSdBlockTransStatus", "libsd:21:sceSdSetTransCallback",
        "libsd:22:sceSdSetIRQCallback", "libsd:23:sceSdSetEffectAttr", "libsd:26:sceSdSetTransIntrHandler",
        "libsd:27:sceSdSetSpu2IntrHandler",
        "sifcmd:14:sceSifInitRpc", "sifcmd:17:sceSifRegisterRpc", "sifcmd:19:sceSifSetRpcQueue", "sifcmd:22:sceSifRpcLoop",
        "sifcmd:23:sceSifGetOtherData",
        "sifman:5:sceSifInit", "sifman:7:sceSifSetDma", "sifman:8:sceSifDmaStat", "sifman:29:sceSifCheckInit",
        "cdvdman:4:sceCdInit", "cdvdman:6:sceCdRead", "cdvdman:8:sceCdGetError", "cdvdman:11:sceCdSync",
        "cdvdman:13:sceCdDiskReady",
        "intrman:17:CpuSuspendIntr", "intrman:18:CpuResumeIntr",
        "sysclib:12:memcpy", "sysclib:14:memset",
        "sysmem:4:AllocSysMemory", "sysmem:5:FreeSysMemory",
        "timrman:4:AllocHardTimer", "timrman:20:SetTimerHandler", "timrman:22:SetupHardTimer",
        "timrman:23:StartHardTimer", "timrman:24:StopHardTimer",
        "loadcore:5:FlushDcache", "loadcore:6:RegisterLibraryEntries",
    };

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        String out = args[0];
        long textSize = Long.parseLong(args[1], 16);
        Memory mem = currentProgram.getMemory();
        AddressSpace sp = currentProgram.getAddressFactory().getDefaultAddressSpace();
        long base = currentProgram.getMinAddress().getOffset();
        long end = base + textSize;

        Map<String, String> names = new HashMap<>();
        for (String n : NAMES) {
            String[] p = n.split(":");
            names.put(p[0] + ":" + p[1], p[2]);
        }

        // Import tables: magic, 0, version, 8-char name, then one 8-byte stub per ordinal.
        int stubs = 0;
        for (long a = base; a + 20 < end; a += 4) {
            if (mem.getInt(sp.getAddress(a)) != 0x41e00000 || mem.getInt(sp.getAddress(a + 4)) != 0)
                continue;
            byte[] nm = new byte[8];
            mem.getBytes(sp.getAddress(a + 12), nm);
            String lib = new String(nm, "US-ASCII").replace("\0", "").trim();
            long s = a + 20;
            while (s + 8 <= end && mem.getInt(sp.getAddress(s)) == 0x03e00008) {
                int ord = mem.getInt(sp.getAddress(s + 4)) & 0xffff;
                String known = names.get(lib + ":" + ord);
                String name = lib + "_" + ord + (known != null ? "_" + known : "");
                Address at = sp.getAddress(s);
                disassemble(at);
                Function f = createFunction(at, name);
                if (f != null)
                    f.setName(name, SourceType.USER_DEFINED);
                s += 8;
                stubs++;
            }
        }

        for (int i = 2; i < args.length; i++) {
            Address at = sp.getAddress(Long.parseLong(args[i], 16));
            disassemble(at);
            if (getFunctionAt(at) == null)
                createFunction(at, null);
        }
        analyzeAll(currentProgram);

        // Functions reached only through pointers: undisassembled code that opens a stack frame.
        for (int pass = 0; pass < 3; pass++) {
            int found = 0;
            for (long a = base; a < end; a += 4) {
                Address at = sp.getAddress(a);
                if (getInstructionAt(at) != null || getDataAt(at) != null)
                    continue;
                int w = mem.getInt(at);
                if ((w & 0xffff8000) == 0x27bd8000) { // addiu sp, sp, -N
                    disassemble(at);
                    if (getFunctionAt(at) == null)
                        createFunction(at, null);
                    found++;
                }
            }
            if (found == 0)
                break;
            analyzeAll(currentProgram);
        }

        DecompInterface ifc = new DecompInterface();
        ifc.openProgram(currentProgram);
        int count = 0;
        try (PrintWriter w = new PrintWriter(out, "UTF-8")) {
            FunctionIterator it = currentProgram.getFunctionManager().getFunctions(true);
            while (it.hasNext()) {
                Function f = it.next();
                long size = f.getBody().getNumAddresses();
                w.println("// ==== " + f.getName() + " @ " + f.getEntryPoint() + " size " + size);
                if (f.getName().matches("^[a-z0-9]+_[0-9]+(_.*)?$") && size <= 8) {
                    w.println("// import stub");
                    continue;
                }
                DecompileResults r = ifc.decompileFunction(f, 60, monitor);
                if (r != null && r.getDecompiledFunction() != null)
                    w.println(r.getDecompiledFunction().getC());
                else
                    w.println("// decompile failed");
                count++;
            }
        }
        println("DumpIrx: " + stubs + " import stubs, " + count + " functions decompiled -> " + out);
    }
}
