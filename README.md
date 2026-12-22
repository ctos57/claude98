# Claude98

**Claude Code on Windows 95 and 98, in a window.**

[![Support Claude98 on Ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/carlosad)

![Claude98 on Windows 98: Claude looks through the computer for the Outlook 98 account settings](claude98/docs/screenshot.png)

Claude98 is a graphical client for Claude Code that runs on Windows 95 and 98.
You type in a window with menus, see formatted replies, drag files onto it, and
Claude can look at and work with the files on the old computer. It talks to a
small bridge server on a modern Linux machine, which runs Claude Code.

*Claude98 es un cliente gráfico de Claude Code para Windows 95/98. Descarga y
guía de montaje [en español](http://srv.gundias.es/descargas/claude98/?l=es).
Claude98 est un client graphique de Claude Code pour Windows 95/98. Téléchargement
et guide d'installation [en français](http://srv.gundias.es/descargas/claude98/?l=fr).*

## Features

- A windowed interface with formatted text, menus and file drag and drop,
  in Spanish, English and French.
- An installer and uninstaller (`SETUP.EXE`).
- A built-in TLS 1.2/1.3 tunnel with client certificates, so the connection to
  the server can cross the Internet encrypted even though Windows 98 cannot
  speak modern TLS on its own.
- A choice of model and of Claude account.

## Download

The installer, the source code and a step-by-step guide to setting up the
server are on the
[download page](http://srv.gundias.es/descargas/claude98/?l=en), in English,
[Spanish](http://srv.gundias.es/descargas/claude98/?l=es) and
[French](http://srv.gundias.es/descargas/claude98/?l=fr). The page is plain
HTML, so it also opens in the browsers of Windows 95 and 98.

## How it works

```
Windows 95/98                           Linux server
+--------------------+   Internet,     +---------+    +--------------------+
| Claude98           |   TLS 1.2/1.3   |         |    | ClaudeWin9x bridge |
| (+ its TLS tunnel) | --------------> | stunnel | -> | server (server/)   | -> Claude Code
+--------------------+                 +---------+    +--------------------+
```

On a local network Claude98 can also connect straight to the bridge, without
TLS.

## This repository

| Folder | What it is |
| --- | --- |
| [`claude98/`](claude98/) | Claude98: the Windows 95/98 client, its installer and TLS tunnel. [Build instructions](claude98/README.md). |
| [`server/`](server/) | The ClaudeWin9x bridge server by Ryan Deering, unchanged. Claude98 uses it as it is. |
| [`client/`](client/) | The original ClaudeWin9x console client by Ryan Deering. |

The original ClaudeWin9x documentation, for the bridge server and the console
client, is in [README-ClaudeWin9x.md](README-ClaudeWin9x.md).

## Support

If Claude98 is useful to you, you can buy its author a coffee on
[Ko-fi](https://ko-fi.com/carlosad).

## Credits

- **[ClaudeWin9x](https://github.com/ryandeering/claudewin9x) by Ryan Deering**
  is the base of Claude98: the bridge server, the protocol and the original
  client that Claude98 grew from
  ([blog post](https://ryandeering.ie/posts/claudewin9x/)). If you would like
  to support his work, he has a [Ko-fi page](https://ko-fi.com/ryandeering).
- **[Dialup.net](http://www.dialup.net/)** ([@DialupDotNet](https://twitter.com/DialupDotNet)):
  the TLS tunnel is based on their work on running wolfSSL on old Windows,
  [Modern TLS/SSL on 16-bit Windows](http://www.dialup.net/wingpt/tls/).
  Many thanks for sharing it.
- [wolfSSL](https://www.wolfssl.com/) 5.7.6 and [cJSON](https://github.com/DaveGamble/cJSON).

Claude and Claude Code are made by Anthropic. Claude98 is not an Anthropic
product.

## License

Claude98 (`claude98/`) is under the GNU GPL v3 or later: see
[claude98/COPYING](claude98/COPYING). It includes wolfSSL (GPL v2 or later) and
parts under the MIT license: the code taken from ClaudeWin9x and cJSON.
Everything outside `claude98/` is ClaudeWin9x by Ryan Deering, under its
original [MIT license](LICENSE).
