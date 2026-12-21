#!/bin/bash
# usage: decomp_vsh.sh addr1 addr2 ...  -> re/ghidra/out/<addr>.c  (VSH process addresses, hex)
G=/e/PS3-Wifi/ghidra
export JAVA_HOME="$G/jdk-21"; export PATH="$JAVA_HOME/bin:$PATH"
"$G/ghidra_12.1.4_PUBLIC/support/analyzeHeadless.bat" 'E:\PS3-Dualsense\re\ghidra' VSH_484 -process vsh_0_8M.bin -noanalysis -scriptPath 'E:\PS3-Dualsense\tools\ghidra' -postScript VshDecomp.java 'E:\PS3-Dualsense\re\ghidra\out' "$@" > /e/PS3-Dualsense/re/ghidra/decomp.log 2>&1
grep -E "no function|Exception" /e/PS3-Dualsense/re/ghidra/decomp.log | head
