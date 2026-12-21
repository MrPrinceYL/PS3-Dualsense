// Decompiles functions given as hex offsets (process addresses) into ghidra/out/<off>.c
// Usage (postScript): VshDecomp.java <outdir> <off1> <off2> ...
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.address.*;
import java.io.*;

public class VshDecomp extends GhidraScript {
  public void run() throws Exception {
    String[] a = getScriptArgs();
    DecompInterface di = new DecompInterface();
    di.openProgram(currentProgram);
    AddressSpace sp = currentProgram.getAddressFactory().getDefaultAddressSpace();
    for (int i = 1; i < a.length; i++) {
      long off = Long.parseUnsignedLong(a[i], 16);
      Address fa = sp.getAddress(off);
      Function f = getFunctionContaining(fa);
      if (f == null) { disassemble(fa); f = createFunction(fa, null); }
      if (f == null) { println("no function at " + a[i]); continue; }
      DecompileResults r = di.decompileFunction(f, 120, monitor);
      String c = r.decompileCompleted() ? r.getDecompiledFunction().getC() : ("// FAILED " + r.getErrorMessage());
      try (PrintWriter w = new PrintWriter(new File(a[0], a[i] + ".c"))) {
        w.println("// " + f.getName() + " @ " + f.getEntryPoint());
        w.print(c);
      }
    }
    di.dispose();
  }
}
