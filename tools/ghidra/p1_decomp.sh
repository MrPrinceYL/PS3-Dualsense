#!/bin/bash
# usage: p1_decomp.sh hexaddr...  -> re/ps1emu/out/<addr>.c (ps1_netemu 4.84, project re/ps1emu/proj)
mkdir -p /e/PS3-Dualsense/re/ps1emu/out
cd /e/PS3-Wifi/ghidra
export JAVA_HOME="E:/PS3-Wifi/ghidra/jdk-21"; export PATH="$JAVA_HOME/bin:$PATH"
./ghidra_12.1.4_PUBLIC/support/analyzeHeadless.bat 'E:\PS3-Dualsense\re\ps1emu' proj -process ps1_netemu.elf -noanalysis -scriptPath 'E:\PS3-Wifi\ghidra\scripts' -postScript NEDecomp.java 'E:\PS3-Dualsense\re\ps1emu\out' "$@" > /e/PS3-Dualsense/re/ps1emu/decomp.log 2>&1
grep -E "no function|Exception" /e/PS3-Dualsense/re/ps1emu/decomp.log | head
