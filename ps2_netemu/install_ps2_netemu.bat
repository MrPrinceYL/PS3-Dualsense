@echo off
setlocal
cd /d "%~dp0"
title DualSense for the PS2 emulator (ps2_netemu)

set "PY="
where py >nul 2>nul && set "PY=py -3"
if not defined PY where python >nul 2>nul && set "PY=python"
if not defined PY (
  echo Python 3 is not installed.
  echo Install it from https://www.python.org/downloads/ ^(tick "Add python.exe to PATH"^),
  echo then start this file again.
  pause
  exit /b 1
)
if not exist "scetool\scetool.exe" (
  echo scetool is missing.
  echo Put scetool.exe and its "data" folder ^(with the keys^) into:
  echo   %~dp0scetool\
  echo See README.txt.
  pause
  exit /b 1
)
echo The PS3 must be on, in the XMB, with webMAN MOD running.
set /p "IP=IP address of your PS3 (e.g. 192.168.1.50): "
%PY% make_ps2_netemu.py --ps3 %IP% --scetool "scetool\scetool.exe" %*
echo.
pause
