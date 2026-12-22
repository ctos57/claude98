#!/bin/sh
# Compila win98/SETUP.EXE: el instalador, con Claude98.exe, pimssl.dll y
# LEEME.TXT dentro. Compila antes Claude98.exe (app/compilar.sh).
set -e
cd "$(dirname "$0")/.."
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
for f in app/*.rc; do iconv -f UTF-8 -t CP1252 "$f" > "$TMP/$(basename "$f")"; done
cp app/recursos.h app/*.ico win98/Claude98.exe win98/pimssl.dll win98/LEEME.TXT win98/README.TXT win98/LISEZMOI.TXT win98/LICENCIA.TXT "$TMP/"
i686-w64-mingw32-windres -c 1252 -I"$TMP" -i "$TMP/instalar.rc" -o "$TMP/instalar.res.o"
i686-w64-mingw32-gcc -O2 -Wall -Wextra -march=i586 -mtune=generic \
  -mwindows -D__USE_MINGW_ANSI_STDIO=0 \
  -finput-charset=UTF-8 -fexec-charset=CP1252 -Iapp \
  -Wl,--major-subsystem-version,4 -Wl,--minor-subsystem-version,0 \
  -Wl,--major-os-version,4 -Wl,--minor-os-version,0 \
  -o win98/SETUP.EXE app/instalar.c app/conexion.c app/idioma.c "$TMP/instalar.res.o" \
  -lole32 -luuid -lshell32 -lcomdlg32 -ladvapi32 -luser32 -lkernel32
python3 herramientas/imports.py win98/SETUP.EXE herramientas/w98sys
