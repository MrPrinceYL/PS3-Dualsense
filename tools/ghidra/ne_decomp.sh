#!/bin/bash
# usage: ne_decomp.sh hexaddr...  -> re/netemu/out/<addr>.c (ps2_netemu 4.84, project re/netemu/proj)
cd /e/PS3-Wifi/ghidra
export JAVA_HOME="E:/PS3-Wifi/ghidra/jdk-21"; export PATH="$JAVA_HOME/bin:$PATH"
./ghidra_12.1.4_PUBLIC/support/analyzeHeadless.bat 'E:\PS3-Dualsense\re\netemu' proj -process ps2_netemu.elf -noanalysis -scriptPath 'E:\PS3-Wifi\ghidra\scripts' -postScript NEDecomp.java 'E:\PS3-Dualsense\re\netemu\out' "$@" > /e/PS3-Dualsense/re/netemu/decomp.log 2>&1
grep -E "no function|Exception" /e/PS3-Dualsense/re/netemu/decomp.log | head
