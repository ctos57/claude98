Claude98 1.2.2 - Claude Code on Windows 98
==========================================

Claude works on a server (for example a Raspberry Pi running
ClaudeWin9x-Server) and, with your permission, reads, writes and runs
things on this PC.
Claude98 author: http://www.gundias.es/~carlos/

Installing
----------
1. If you were given certificates (ca.pem, cliente.pem and cliente.key),
   put them in the same folder as SETUP.EXE. If you already had Claude98 in
   C:\CLAUDE98, setup takes the server and the certificates from there.
2. Check that the Windows date and time are right (otherwise the
   certificates are not accepted).
3. Run SETUP.EXE. It offers to install in Program Files\Claude98. Under
   "Claude server" click Set up... and choose:
     - Over the Internet, with an encrypted tunnel: server name, port (443)
       and the three certificates. cliente.key is your access key: do not
       share it.
     - Direct, on the local network: IP of the PC running
       ClaudeWin9x-Server and its first port (5000; it also uses 5001 and
       5002). Unencrypted.
4. Click Install. It creates Start > Programs > Claude98 (Claude98, Read me
   and Uninstall), Send To > Claude98 and, if you want, a desktop icon.

Using it
--------
- Open Claude98. It connects by itself; the bottom bar says "Connected".
- Type at the bottom and press Enter. To work in a folder, tell Claude:
  "work in C:\MYPROJECT".
- Files for Claude: drag them onto the window (or onto the Claude98 icon,
  or right-click > Send To > Claude98, or Files > Attach). Text files are
  read by Claude straight from this PC; pictures, PDFs and big files are
  uploaded to the server first.
- When Claude wants to write or run something, a box shows what it is
  going to do: Yes, No (the default) or Yes to all.
- "Allow everything" button (or Session menu): Claude stops asking until
  you turn it off or close Claude98. It is always off when Claude98 starts.
- While Claude is thinking or working, the hourglass next to Send moves and
  the bottom right corner says so.
- Claude menu: change the model (Opus, Sonnet, Haiku...) and turn the
  advisor on. You can also type Claude Code commands: /model, /advisor,
  /compact, /clear...
- Session > Settings: change the server or the certificates.
- Session > Claude account: choose which Claude account to work with, if
  the server has several (see below). Also /account NAME.
- Help > Language: Spanish, English or French.
- Closing the window closes the session on the server.

Several Claude accounts
-----------------------
The server can have several Claude accounts set up (for example a work one
and a personal one), each with a short name. Type those names in Session >
Claude account > Account names, separated by commas, and pick the account
in the same menu. Changing it closes the session and opens another one
with the new account: Claude starts afresh. "The server's default" uses
the account the server has by default. How to set up the server:
claude98-cuenta and LEEME-cuentas.txt, with the Claude98 source code.

If something goes wrong
-----------------------
- The whole conversation is kept in claude98.log, in the Claude98 folder.
- Session > Test the tunnel. For more detail, set detalle=1 in tunel98.ini
  and look at tunel98.log.

Uninstalling
------------
Start > Programs > Claude98 > Uninstall Claude98 (or Control Panel >
Add/Remove Programs). It asks whether to delete the settings and the
certificates too.

Based on ClaudeWin9x by Ryan Deering (MIT licence). TLS by wolfSSL.
