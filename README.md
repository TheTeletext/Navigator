# Teletext Navigator

The retro internet client of [The Teletext](https://www.teletext.ca): one
Windows app with a client for each live retro service of The Teletext, each
speaking the real protocol to a real server rather than imitating it.

[![download](https://img.shields.io/badge/download-Teletext__Navigator__2.5.0.msi-blue)](https://github.com/TheTeletext/Navigator/releases/latest)
[![release](https://img.shields.io/github/v/release/TheTeletext/Navigator?label=release&color=blue)](https://github.com/TheTeletext/Navigator/releases/latest)
[![license](https://img.shields.io/badge/license-AGPL--3.0-blue)](COPYING)

Download: [Teletext_Navigator_2.5.0.msi](https://github.com/TheTeletext/Navigator/releases/latest)
(SHA-256 published beside it).

---

## Status

**2.5**, December 2026.

New in 2.5: The Newspaper, from its icon on the Active Desktop, opens The Teletext itself: the newest edition, page by page, with its back issues. PDF and DjVu documents on the Web open in the window, to read, save and print. Gemini is here, the small Internet of 2019, with The Teletext's own capsule to start from. The Dictionary looks words up in nine dictionaries over DICT, from Webster's and WordNet to the hackers' own Jargon File, with French and Greek both ways. Webster is back: the dictionary protocol of the 1980s answers again on port 2627, with the Webster of 1913 and a thesaurus of 30,000 words. The Terminal shows what arrives at the speed of a modem, 1200 baud unless you choose another, and a HOLD key with a red lamp stops the text while you read. WAIS searches four sources, Wikipedia and the CIA World Factbook among them, and lights lamps for the best matches.

---

## What it does

| tab | protocol | default server |
| --- | --- | --- |
| RIPscrip | RIPscrip 1.54 over telnet, with Zmodem downloads | ripscrip.teletext.ca:23 |
| BBS | an ANSI bulletin board terminal (CP437, 80 x 25) over telnet, with Zmodem downloads | bbs.teletext.ca:2026, and a Site list of 13 more boards |
| NABU | a built-in NABU PC on the NABU adapter protocol | nabu.teletext.ca:5816 |
| Videotex | Minitel (Telnet port 516, or WebSocket) and NAPLPS (port 1983) | minitel.teletext.ca:516, naplps.teletext.ca:1983 |
| Retro Web Browser | HTTP, W3C libwww 5.4.1; Flash movies through Ruffle | http://www.teletext.ca/ (plain HTTP, as the browsers of the period) |
| Gopher | RFC 1436 and Gopher+ | gopher.teletext.ca:70 |
| Gemini | Gemini over TLS 1.3 or 1.2, certificates trusted on first use, identities | gemini.teletext.ca:1965 |
| WAIS | Z39.50-1988, freeWAIS-sf | wais.teletext.ca:210, with four sources: Wikipedia, CIA World Factbook, World News, The Teletext |
| Archie | Prospero ARDP over UDP | archie.teletext.ca:1525, telnet on 2323 |
| FTP | RFC 959, anonymous, download only | ftp.teletext.ca:21 |
| Newsgroups | NNTP, RFC 3977, read-only | news.teletext.ca:119 |
| IRC | RFC 1459, read-only view | irc.teletext.ca:6667, channel `#retro` |
| CU-SeeMe Live TV | Cornell CU-SeeMe over UDP | cu-seeme.teletext.ca:7648 |
| Terminal | Telnet VT220, Finger, QOTD and a dict command, at modem speed | telnet.teletext.ca |
| Dictionary | DICT, RFC 2229, and the older Webster protocol | dict.teletext.ca:2628, and six more servers in its Site list; webster.teletext.ca:2627 |
| ARPANET FTP-Mail (an Active Desktop icon) | RFC 765 and RFC 691 | arpanet.teletext.ca:2121 |
| The Newspaper (an Active Desktop icon) | The Teletext's own editions, page by page | newspaper.teletext.ca |
| GW-BASIC (an Active Desktop icon) | Microsoft GW-BASIC on a built-in IBM PC | (local) |

The NABU tab emulates a NABU Personal Computer inside the app (the Marduk
core, booting on MGT IPL, this project's fork of OpenNabu IPL), and can also
act as a real NABU's Internet Adapter over a serial cable. GW-BASIC, opened
from the Active Desktop, is Microsoft's own 1983 GW-BASIC, unmodified, on the
libx86emu x86 core.

The Newspaper shows The Teletext as a newspaper: the newest edition opens first,
the pages turn, and Back Issues lays out the covers of recent editions. Save an
issue as a PDF file, or print it.

Click a link to a PDF or DjVu document in the Web tab and it opens in the window,
to read, save or print. Documents are drawn by MuPDF and DjVuLibre in a separate
process that has no access to the network or to your files.

Gemini is the youngest protocol here, begun in 2019 between Gopher and the Web:
text, links, and nothing else. Its tab leaves the grey of Windows 3.1 for a modern
look of its own. Navigator records each site's certificate on the first visit, and
can make you a pseudonym for the sites that ask who you are.

The Terminal shows what it receives at the speed of a modem, from 110 baud to 56k,
or at full speed (Settings, Terminal). HOLD, a key with a red lamp, stops the text
while you read; the Pause key does the same.

The Dictionary looks words up in the nine dictionaries of The Teletext
Dictionary Service, from Webster's of 1913 and WordNet to the Jargon File, The
Devil's Dictionary, and French and Greek both ways. The synonyms of Moby
Thesaurus II follow the definitions, or can be had alone by choosing it in the
Dictionary list. The Site list adds six public servers, with Russian,
Ukrainian, Chinese and Japanese among their languages; words can be typed in any
of them. Connect, then type a word; it stays in its box when you disconnect,
ready for the next server. Cross-references are links,
a misspelled word brings the nearest ones, and `dict://` addresses open there
from the Gopher and Web tabs. DICT is RFC 2229, written in 1997 by Rickard E.
Faith (University of North Carolina at Chapel Hill) and Bret Martin (Miranda
Productions) to serve many dictionaries at once, which the older webster
protocol was not suited to.

That older protocol is there too. Choose Webster in the Protocol list to open a
single book, Webster's Revised Unabridged Dictionary of 1913, at
webster.teletext.ca: define a word, complete it, list its endings, check its
spelling, find words by pattern, and follow the cross-references from entry to
entry, as readers of the network did on port 2627 before DICT. Turn on Thesaurus
and the same tools open Moby Thesaurus II, by Grady Ward: some 30,000 words and
their synonyms.

The Retro Web Browser plays Flash movies in the page (EMBED and OBJECT) and
fills the view when a `.swf` address is opened directly. The player is
[Ruffle](https://ruffle.rs) by the Ruffle contributors (MIT or Apache-2.0),
built from the vendored source in `third_party/ruffle/` into
`nav_ruffle.dll`, which ships in the installer; its licence and those of all
241 crates compiled into it are in `licenses/LICENSE.ruffle.txt` and
`licenses/LICENSE.ruffle-crates.txt`. Flash is a trademark of Adobe Inc.;
Ruffle is independent of Adobe.

Help (the Help menu, or F1 on any tab) opens in WinHelp, the help viewer of
Windows 3.1, brought back to Windows 11: **The Teletext WinHelp**
(`TTWINHLP.EXE`), a native port of the Wine project's WinHelp viewer, LGPL
2.1 or later, source at https://github.com/TheTeletext/WinHelp. The help
file, `help/TELETEXT.HLP`, is compiled from `help/src/` with the Microsoft
Help Compiler of the period. The 119-page *Teletext Navigator User's Guide*
(`manual/`, built with Typst) installs beside the app with a Start Menu
entry.

Files the app saves without asking where (the BBS and RIPscrip Zmodem
downloads) go to the Downloads directory chosen under Settings,
Configuration; the FTP tab starts there too.

---

## Screenshots

<p><img src="manual/shots/home.png" width="640" alt="Teletext Navigator at the Active Desktop"></p>
<p><em>START: the Active Desktop, with its Channel Bar. Windows 3.1 chrome on Windows 11.</em></p>

<p><img src="manual/shots/bbs.png" width="640" alt="The BBS tab at the main menu of The Teletext BBS"></p>
<p><em>The BBS tab, live at the main menu of The Teletext BBS (bbs.teletext.ca:2026).</em></p>

<p><img src="manual/shots/help_contents.png" width="480" alt="Teletext Navigator Help in The Teletext WinHelp"></p>
<p><em>Help, a real WinHelp file in The Teletext WinHelp.</em></p>

---

## Download

The installer, with its SHA-256, is on the download page:
https://www.teletext.ca/software

Run `Teletext_Navigator_2.5.0.msi`. It installs to
`Program Files\Teletext Navigator` for all users.

**The installer is not code-signed.** Windows SmartScreen will probably show
"Windows protected your PC" the first time: choose **More info**, then
**Run anyway**. Check the download against the SHA-256 on the download page
first.

The app checks for its own updates (Help, then Check for Updates) at
https://apps.teletext.ca/navigator/manifest.json, and verifies every
installer against the SHA-256 in that manifest before running it.

---

## Requirements

Tested on 64-bit Windows 10 22H2 and later, including Windows 11.
Earlier versions are untested. A screen of at least 1280 by 960 pixels. The
Newspaper uses the Microsoft Edge WebView2 Runtime, part of Windows 11 and of
most Windows 10 computers. Nothing else to install.

---

## Build

MSYS2 UCRT64, GCC 16. From the project root, first the two document libraries, in
a UCRT64 shell:

```
bash third_party/mupdf/nav_build_mupdf.sh
bash third_party/djvulibre/nav_build_djvulibre.sh
```

then, in a Command Prompt:

```
build_x64.bat
installer\build_navigator_msi.bat
```

The installer takes the help viewer (`TTWINHLP.EXE`, `TTWINHLP.HLP`,
`COPYING.LIB`) from a checkout of
[TheTeletext/WinHelp](https://github.com/TheTeletext/WinHelp) beside this one
(`..\mgt-winhelp`), or from `WINHELP_DIR`.

---

## License

Free software under the **GNU Affero General Public License, version 3 or
later**. See [COPYING](COPYING).

Third-party components keep their own licences, listed in
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md) and the `licenses/`
directory.

---

## Credits

The protocol authors and the projects this is built on are named in
[CREDITS.md](CREDITS.md).

---

Dedicated to the loving memory of

Basile Papadopoulos
and
Despina Kavalou-Papadopoulos

---

## Contact

The Teletext
https://www.teletext.ca
