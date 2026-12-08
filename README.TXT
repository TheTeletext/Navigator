TELETEXT NAVIGATOR 2.5
The Teletext, December 2026

Teletext Navigator is the retro internet client of The Teletext
(http://www.teletext.ca): one Windows app with a client for each of
the live retro services of The Teletext, the way they were reached
in the 1980s and 1990s.

  RIPscrip     a RIPscrip 1.54 graphical terminal, with Zmodem
               downloads (ripscrip.teletext.ca)
  BBS          an ANSI bulletin board terminal (PC characters,
               sixteen colours, 80 x 25) with Zmodem downloads
               (bbs.teletext.ca, port 2026, and a Site list of 13
               more boards)
  NABU         a built-in NABU Personal Computer that boots onto
               The Teletext NABU channel (nabu.teletext.ca)
  Videotex     Minitel and NAPLPS terminals (minitel.teletext.ca,
               naplps.teletext.ca)
  Web          a Web 1.0 browser built on W3C libwww
               (http://www.teletext.ca)
  Gopher       Gopher, RFC 1436, and Gopher+ (gopher.teletext.ca)
  Gemini       the small Internet of 2019 (gemini.teletext.ca)
  WAIS         WAIS search over Z39.50-1988 via freeWAIS-sf
               (wais.teletext.ca: Wikipedia, CIA World Factbook,
               World News, The Teletext)
  Archie       Archie search of the anonymous FTP archive over
               the original Prospero/ARDP protocol
               (archie.teletext.ca)
  FTP          anonymous FTP, download only (ftp.teletext.ca)
  Newsgroups   a read-only Netnews reader, NNTP (news.teletext.ca)
  IRC          a read-only view of the #retro channel
               (irc.teletext.ca)
  CU-SeeMe     CU-SeeMe live television over UDP
               (cu-seeme.teletext.ca)
  Terminal     a VT220 Telnet terminal with Finger and QOTD
               shortcuts (telnet.teletext.ca)
  Dictionary   nine dictionaries by the DICT protocol, RFC 2229
               (dict.teletext.ca), and the Webster of 1913 by
               the older Webster protocol (webster.teletext.ca)

Three more open from their icons on the Active Desktop:

  ARPANET      FTP-Mail, RFC 765/691 (arpanet.teletext.ca)
  Newspaper    The Teletext itself, page by page
  GW-BASIC     Microsoft's own GW-BASIC, running inside the app

Every tab starts on its teletext.ca address.

The Videotex tab is a terminal for the two videotex formats of the
1980s, chosen with its Format menu. Minitel, the French Teletel
terminal: a 40 x 25 screen with the Minitel's own keyboard on
screen (SOMMAIRE, ENVOI, RETOUR and the rest), its PC keyboard
equivalents and optional CRT scan lines, on port 516. NAPLPS, the
North American format of Bell Canada's Alex service in Montreal:
drawn pages on the 256 x 200 videotex raster, on port 1983. Both
decoders were written for this project from the published
specifications.

The NABU tab is a built-in emulator of the 1980s NABU Personal
Computer. Press Connect and a NABU boots inside the app, in
seconds, straight onto The Teletext NABU channel. A custom host
and port reaches any other NABU server. The emulation is the
Marduk core (MIT) compiled in, booting on MGT IPL, this project's
fork of OpenNabu IPL (MIT). If you own a real NABU, the app can
also act as its Internet Adapter over a serial cable.

The Web tab plays Flash movies inside the page, the way a 1990s
browser with the Flash plug-in did: a movie placed in a page with
EMBED or OBJECT plays in its own box, and a .swf address opened
directly fills the window. Click a movie to give it the mouse and
keyboard; its sound plays through your normal speakers. A movie
that cannot be played shows a placeholder in its place. The player
is Ruffle (https://ruffle.rs), a Flash Player emulator by the
Ruffle contributors, MIT or Apache-2.0, built into the app as
nav_ruffle.dll; nothing is downloaded. Its licence texts, and those
of every component built into it, are in the LICENSES directory
(LICENSE.ruffle.txt, LICENSE.ruffle-crates.txt). Flash is a
trademark of Adobe Inc.; Ruffle is independent of Adobe.

The BBS tab calls The Teletext BBS, a text bulletin board drawn in
ANSI: news, weather, traffic, markets and numbers, public alerts,
text games and file areas. Files are received by Zmodem, as on a
1990s terminal program, into the Downloads directory set under
Settings, Configuration (the RIPscrip tab's downloads go there
too, and the FTP tab starts there). Its Site list also names 13
other boards, run by their own sysops; choosing one fills in Host
and Port, and Connect calls it.

The Newspaper shows The Teletext as a newspaper. The newest edition
opens first; Back Issues lays out the covers of recent ones. Save
an issue as a PDF file, or print it.

A link to a PDF or DjVu document in the Web tab opens the document
in the window, to read, save or print. MuPDF and DjVuLibre draw it,
in a separate process that has no access to the network or to your
files.

The Gemini tab reads capsules, as Gemini sites are called: text,
links, and nothing else. Every connection is encrypted. Navigator
records each capsule's certificate on the first visit, and can make
you a pseudonym for the capsules that ask who you are.

The Terminal tab shows what it receives at the speed of a modem,
from 110 baud to 56k, or at full speed: Settings, Terminal. HOLD, a
key with a red lamp, stops the text while you read; the Pause key
does the same.

The Dictionary tab looks words up in the nine dictionaries of The
Teletext Dictionary Service: Webster's of 1913 with later
additions, WordNet, the Free On-line Dictionary of Computing, the
Jargon File, The Devil's Dictionary, and French and Greek both
ways. The synonyms of Moby Thesaurus II follow the definitions,
or can be had alone by choosing it in the Dictionary list. The
Site list adds six public servers, with Russian, Ukrainian,
Chinese and Japanese among their languages. Connect, then type a
word; it stays in its box when you disconnect, ready for the next
server.
Cross-references are links, and a misspelled word brings the
nearest ones. In the Terminal, type dict and a word.

Choose Webster in its Protocol list for the service that came
before DICT: one dictionary, Webster's Revised Unabridged of 1913,
at webster.teletext.ca, port 2627. Define a word, complete it,
list its endings, check its spelling, or find words by pattern.
Turn on Thesaurus for synonyms, from Moby Thesaurus II by Grady
Ward.

GW-BASIC runs Microsoft's 1983 GW-BASIC source (MIT),
built by T. K. Chia's project, unmodified on a small IBM PC inside
the app (the libx86emu x86 core). LOAD and SAVE use the Teletext
BASIC folder in your Documents, which comes with two type-in
listings (LOAD "RETRO649" and LOAD "DIALUP"). Ctrl+V types in a
listing copied from the web.

NEW IN 2.5

The Newspaper, from its icon on the Active Desktop, opens The
Teletext itself: the newest edition, page by page, with its back
issues.

PDF and DjVu documents on the Web open in the window, to read, save
and print.

Gemini is here, the small Internet of 2019, with The Teletext's own
capsule to start from.

The Dictionary looks words up in nine dictionaries over DICT, from
Webster's and WordNet to the hackers' own Jargon File, with French
and Greek both ways.

Webster is back: the dictionary protocol of the 1980s answers again
on port 2627, with the Webster of 1913 and a thesaurus of 30,000
words.

The Terminal shows what arrives at the speed of a modem, 1200 baud
unless you choose another, and a HOLD key with a red lamp stops the
text while you read.

WAIS searches four sources, Wikipedia and the CIA World Factbook
among them, and lights lamps for the best matches.

HELP AND THE MANUAL

Help, Contents (or F1 on any tab) opens the help in WinHelp, the
help viewer of Windows 3.1, brought back to Windows 11: The
Teletext WinHelp (TTWINHLP.EXE), a native port of the Wine
project's WinHelp viewer, licensed under the GNU LGPL 2.1 or later
(COPYING.LIB; source at https://github.com/TheTeletext/WinHelp).
The help file, TELETEXT.HLP, was compiled with the Microsoft Help
Compiler of the period: a page for every tab and service, with
Search, Back, History and the glossary. Help, How to Use Help
explains the viewer itself.

The Teletext Navigator User's Guide, a 119-page PDF, installs
beside the app; the Start Menu entry "Teletext Navigator Manual"
opens it.

REQUIREMENTS

Tested on 64-bit Windows 10 22H2 and later, including Windows 11.
Earlier versions are untested. A screen of at least 1280 by 960
pixels. The Newspaper uses the Microsoft Edge WebView2 Runtime,
part of Windows 11 and of most Windows 10 computers. Nothing else
to install.

INSTALL

Run the installer, Teletext_Navigator_2.5.0.msi. It installs to
Program Files\Teletext Navigator for all users and adds a Start
Menu entry; the desktop shortcut is optional and can be turned off
during setup. Uninstall from Settings, Apps and features.

The installer is not code-signed, so Windows SmartScreen will
probably show "Windows protected your PC" the first time. Choose
More info, then Run anyway. You can check the download against the
SHA-256 published beside it before you do.

The app checks for its own updates: Help, then Check for Updates.

LICENSE

Teletext Navigator is free software, released under the GNU Affero
General Public License v3.0 or later; see LICENSE.TXT. Third-party
attribution and license texts are in NOTICES.TXT and the LICENSES
directory.

The complete Corresponding Source is at

  https://github.com/TheTeletext/Navigator

Build it under MSYS2 UCRT64: first the two document libraries
(third_party/mupdf/nav_build_mupdf.sh and
third_party/djvulibre/nav_build_djvulibre.sh), then build_x64.bat,
then the installer with installer\build_navigator_msi.bat (it takes
the help viewer from a checkout of github.com/TheTeletext/WinHelp
beside this one, or WINHELP_DIR). The GW-BASIC interpreter
the app embeds is built from firmware/gwbasic/ by mgt_build.sh
under the MSYS2 POSIX shell, and is checked against upstream's own
release.

CREDITS

CREDITS.TXT names the people whose protocols this app speaks, and
carries the dedication.

CONTACT

The Teletext
http://www.teletext.ca
