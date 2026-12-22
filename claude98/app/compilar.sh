#!/bin/sh
# Compila Claude98.exe (Win95/98) con el túnel dentro, contra pimssl.dll.
# -D__USE_MINGW_ANSI_STDIO=0: el sscanf de mingw tira de _strtoi64, que el
#   MSVCRT de Windows 98 no tiene; así se usan los del sistema.
# -fexec-charset=CP1252: los textos con acentos del código, en ANSI. Los .rc
#   están en UTF-8 y se pasan a ANSI antes de windres.
set -e
cd "$(dirname "$0")/.."
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
for f in app/*.rc; do iconv -f UTF-8 -t CP1252 "$f" > "$TMP/$(basename "$f")"; done
cp app/recursos.h app/*.ico "$TMP/"
i686-w64-mingw32-windres -c 1252 -I"$TMP" -i "$TMP/claude98.rc" -o "$TMP/claude98.res.o"
i686-w64-mingw32-gcc -O2 -Wall -Wextra -march=i586 -mtune=generic \
  -mwindows -D__USE_MINGW_ANSI_STDIO=0 -DTUNEL_INTEGRADO \
  -finput-charset=UTF-8 -fexec-charset=CP1252 \
  -Iapp -Iapp/cw9x \
  -Wl,--major-subsystem-version,4 -Wl,--minor-subsystem-version,0 \
  -Wl,--major-os-version,4 -Wl,--minor-os-version,0 \
  -o win98/Claude98.exe app/claude98.c app/conexion.c app/idioma.c app/formato.c app/texto.c \
  app/cw9x/handlers.c app/cw9x/util.c app/cw9x/http.c app/cw9x/transfer.c \
  app/cw9x/third_party/cJSON.c src/tunel98.c "$TMP/claude98.res.o" \
  win98/pimssl.dll \
  -lws2_32 -lcomdlg32 -lcomctl32 -lgdi32 -luser32 -lkernel32
python3 herramientas/imports.py win98/Claude98.exe herramientas/w98sys
