#!/bin/sh
# Compila tunel98.exe (Win95/98) contra pimssl.dll = tu wolfSSL 5.7.6 para Win9x.
cd "$(dirname "$0")/.." && i686-w64-mingw32-gcc -O2 -Wall -Wextra -march=i586 -mtune=generic \
  -fno-stack-protector -nostartfiles -Wl,-e,_entrada \
  -Wl,--major-subsystem-version,4 -Wl,--minor-subsystem-version,0 \
  -Wl,--major-os-version,4 -Wl,--minor-os-version,0 \
  -o win98/tunel98.exe src/tunel98.c win98/pimssl.dll -lws2_32 -luser32 -lkernel32 -lgcc
