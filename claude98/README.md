# Claude98

A native Windows 95/98 GUI client for the ClaudeWin9x server in this repository.
It is derived from the original `client/` by Ryan Deering and works with the
unmodified server in `server/`.

The download page and the guide to setting up the server are at
[srv.gundias.es](http://srv.gundias.es/descargas/claude98/?l=en), in English,
[Spanish](http://srv.gundias.es/descargas/claude98/?l=es) and
[French](http://srv.gundias.es/descargas/claude98/?l=fr).

*Claude98 es un cliente gráfico para Windows 95/98. Documentación en español:
[LEEME-FUENTE.TXT](LEEME-FUENTE.TXT) y la
[página de descarga y guía de montaje](http://srv.gundias.es/descargas/claude98/?l=es).*

What it adds to the original client:

- A windowed interface with formatted text, menus and file drag and drop,
  in Spanish, English and French.
- An installer and uninstaller (`SETUP.EXE`).
- A built-in TLS 1.2/1.3 tunnel with client certificates (`src/tunel98.c`,
  using wolfSSL), for a server behind something like stunnel. Without it, the
  connection to the server is not encrypted: use it on a local network only.
- A choice of model and of Claude account (`servidor/`).

## Changes in 1.2.2

File uploads through the tunnel no longer stall part way with TLS 1.3. A
blocking `wolfSSL_read()` consumed the session tickets sent after the handshake
and then waited for application data that the server only sends once the upload
is complete.

The fix was tested under Wine with uploads of up to 3 MB.

## Building

On Debian or Ubuntu, with `gcc-mingw-w64-i686` and `python3`:

1. Build `pimssl.dll` (wolfSSL 5.7.6 for Win9x) as described in
   `wolfssl-win9x/COMPILAR.TXT` and put it in `win98/`.
2. Run `sh app/compilar.sh`, then `sh app/compilar-instalador.sh`.

The results are `win98/Claude98.exe` and `win98/SETUP.EXE`.

## Acknowledgements

The TLS tunnel is based on Dialup.net's work on running wolfSSL on old
Windows, described in
[Modern TLS/SSL on 16-bit Windows](http://www.dialup.net/wingpt/tls/).
Many thanks to Dialup.net ([@DialupDotNet](https://twitter.com/DialupDotNet))
for sharing it.

## License

Claude98 (this folder) is under the GNU GPL v3 or later: see [COPYING](COPYING).
The parts taken from ClaudeWin9x (`app/cw9x/`) and cJSON are under the MIT
license. The rest of this repository keeps its original MIT license.
