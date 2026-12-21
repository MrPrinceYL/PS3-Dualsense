// Seeds a raw PS3 user-process dump (loaded at 0, 32-bit pointers): sets r2 to the
// module's TOC in [lo,hi) and creates a function at every {u32 entry, u32 toc}
// descriptor whose toc matches.
// Usage (preScript): VshSeed.java <toc_hex> <lo_hex> <hi_hex>
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.mem.*;
import java.math.BigInteger;

public class VshSeed extends GhidraScript {
  public void run() throws Exception {
    String[] a = getScriptArgs();
    long toc = Long.parseLong(a[0], 16), lo = Long.parseLong(a[1], 16), hi = Long.parseLong(a[2], 16);
    Memory mem = currentProgram.getMemory();
    AddressSpace sp = currentProgram.getAddressFactory().getDefaultAddressSpace();
    currentProgram.getProgramContext().setValue(currentProgram.getRegister("r2"),
        sp.getAddress(lo), sp.getAddress(hi - 1), BigInteger.valueOf(toc));
    long size = mem.getMaxAddress().getOffset() + 1;
    int n = 0;
    for (long o = 0; o + 8 <= size; o += 4) {
      if ((mem.getInt(sp.getAddress(o + 4)) & 0xffffffffL) != toc) continue;
      long e = mem.getInt(sp.getAddress(o)) & 0xffffffffL;
      if (e < lo || e >= hi || (e & 3) != 0) continue;
      Address fa = sp.getAddress(e);
      disassemble(fa);
      if (getFunctionAt(fa) == null) createFunction(fa, String.format("FUN_%x", e));
      n++;
    }
    println("VshSeed: toc=" + Long.toHexString(toc) + " functions=" + n);
  }
}
