@echo off
rem Build the camera-side FL4 control helper (static ARMv7, no libc).
rem   host\fl4ctl  <- uploaded to /tmp_bt/fl4ctl by host\fl4_stat.py
rem Needs an arm-none-eabi GCC; the prebuilt binary is already in host\,
rem so this is only for rebuilding after editing host\fl4ctl.c.
setlocal
set GCC=C:\tools\arm-gnu\bin\arm-none-eabi-gcc.exe
cd /d "%~dp0"
if not exist "%GCC%" (
    echo [!] missing %GCC%
    echo     prebuilt host\fl4ctl is already usable; only rebuilds need the toolchain.
    exit /b 1
)
"%GCC%" -O2 -march=armv7-a -marm -mfloat-abi=soft -mno-unaligned-access ^
    -ffreestanding -fno-builtin -fno-pic -fno-pie -fno-stack-protector ^
    -nostdlib -static -Wl,-e,_start -Wl,--build-id=none -o fl4ctl fl4ctl.c || exit /b 1
for %%F in (fl4ctl) do echo built host\fl4ctl  (%%~zF bytes)
endlocal
