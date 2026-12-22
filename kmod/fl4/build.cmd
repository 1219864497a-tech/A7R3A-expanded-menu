@echo off
rem Build the A7R3A FL4 kernel module from this directory.
rem   build\a7r3_fl4_r3a.ko        real module (patches the running av-cam)
rem   build\a7r3_fl4_r3a_probe.ko  read-only probe: reports MATCH/MISMATCH, writes nothing
rem
rem ARM mode (-marm) on purpose: the module area is too far from the kernel
rem text for Thumb BL, and every module proven to load on this camera is ARM.
rem Needs arm-none-eabi-gcc (tested with Arm GNU Toolchain 13.3) and python.
setlocal
if not defined ARM_GCC set ARM_GCC=C:\tools\arm-gnu\bin\arm-none-eabi-gcc.exe
if not defined ARM_LD set ARM_LD=C:\tools\arm-gnu\bin\arm-none-eabi-ld.exe
set GCC=%ARM_GCC%
set LD=%ARM_LD%
if not exist "%GCC%" (
    echo [!] missing %GCC%
    exit /b 1
)
cd /d "%~dp0"

set CFLAGS=-O2 -march=armv7-a -mtune=cortex-a9 -marm -mfloat-abi=soft -mno-unaligned-access -ffreestanding -fno-builtin -fno-pic -fno-pie -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-delete-null-pointer-checks -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wa,--noexecstack -I.

if not exist build mkdir build

"%GCC%" %CFLAGS% -c fl4.c -o build\fl4.o || exit /b 1
"%GCC%" %CFLAGS% -c fl4_stubs.S -o build\fl4_stubs.o || exit /b 1
"%GCC%" %CFLAGS% -c fl4_meta.S -o build\fl4_meta.o || exit /b 1
"%LD%" -r -o build\a7r3_fl4_r3a.ko build\fl4.o build\fl4_stubs.o build\fl4_meta.o || exit /b 1

"%GCC%" %CFLAGS% -DFL4_DRYRUN -DFL4_PROBE -Wno-unused-function -c fl4.c -o build\fl4_probe.o || exit /b 1
"%GCC%" %CFLAGS% -DFL4_DRYRUN -DFL4_PROBE -c fl4_stubs.S -o build\fl4_stubs_probe.o || exit /b 1
"%GCC%" %CFLAGS% -DFL4_DRYRUN -DFL4_PROBE -c fl4_meta.S -o build\fl4_meta_probe.o || exit /b 1
"%LD%" -r -o build\a7r3_fl4_r3a_probe.ko build\fl4_probe.o build\fl4_stubs_probe.o build\fl4_meta_probe.o || exit /b 1

python "%~dp0fix_flags.py" build\a7r3_fl4_r3a.ko || exit /b 1
python "%~dp0fix_flags.py" build\a7r3_fl4_r3a_probe.ko || exit /b 1

echo built build\a7r3_fl4_r3a.ko and build\a7r3_fl4_r3a_probe.ko
endlocal
