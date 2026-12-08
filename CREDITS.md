# Credits

Dedicated to the loving memory of

Basile Papadopoulos
and
Despina Kavalou-Papadopoulos

---

## Protocol lineage

The Retro Mode of this app speaks protocols designed by other people, most of
them decades ago. Their work is the reason any of this runs.

Attributions below were taken from the specifications themselves wherever a
specification exists. Where an individual could not be confirmed from a primary
source, the project or institution is credited instead.

### Archie (1989-1996)

**Alan Emtage, Bill Heelan and Peter Deutsch**
Creators of Archie, the first Internet search engine, McGill University, 1989

**Bunyip Information Systems, Inc.**
Commercial development of Archie, through the final 3.5 release, 1996
The Retro Web forms were built and checked against Bunyip's own Archie 3.5
query forms as archie.teletext.ca serves them; no code of the gateway is in
Navigator.

**ICM, University of Warsaw**
Preserved the last surviving copy of the Archie source

**Mark Price and Ben Grubbs, [The Serial Port](https://serialport.org/)**
Tracked down the last surviving copy of Archie and published it, 2024

Navigator's Archie client is original code. It speaks the Prospero ARDP
protocol rather than reusing any part of the original implementation.

### Prospero and ARDP

**B. Clifford Neuman**, USC Information Sciences Institute
Author of the Prospero file system and of ARDP, the reliable datagram protocol
that carries an Archie query

### DICT and the dictionaries

**Rickard E. Faith**, University of North Carolina at Chapel Hill, and
**Bret Martin**, Miranda Productions
Authors of the Dictionary Server Protocol, RFC 2229, 1997

**Rickard E. Faith and Aleksey Cheusov**
Authors of dictd, the server of The Teletext Dictionary Service (GPL). It runs
on the server; no code of it is in Navigator

The dictionaries are on the server, not in Navigator. Navigator shows their
text as it is sent, each under its own title:

- **GCIDE**, the GNU version of the Collaborative International Dictionary of
  English, from Webster's Revised Unabridged Dictionary (G. & C. Merriam Co.,
  1913, edited by Noah Porter) with additions by volunteers (GPL 2 or later)
- **WordNet 3.0**, Copyright 2006 by Princeton University. All rights reserved.
  Provided under the WordNet licence
- **The Free On-line Dictionary of Computing**, http://www.foldoc.org/, Editor
  Denis Howe (GNU Free Documentation License 1.1 or later)
- **The Jargon File**, version 4.4.7, 29 Dec 2003 (public domain)
- **The Devil's Dictionary**, Ambrose Bierce, in the Internet Wiretap edition
  of 1993 (public domain)
- **FreeDict**, the English-French and French-English dictionaries,
  https://freedict.org/, the FreeDict contributors (GPL 2 or later)
- **FreeDict**, the English-Greek dictionary, version 0.1.1, from the XDXF
  project's English-Greek dictionary, converted by Piotr Bański; the FreeDict
  contributors (GPL 2 or later)
- **FreeDict and WikDict**, the Greek-English dictionary, version 2024.10.10,
  the FreeDict contributors (Creative Commons Attribution-ShareAlike 3.0)
- **Moby Thesaurus II**, Grady Ward (public domain by the author's grant,
  January 2001), from Project Gutenberg eBook #3202,
  https://www.gutenberg.org/ebooks/3202

Navigator's DICT client is original code, written from RFC 2229.

### Webster

The webster protocol, on port 2627, served readers of the network before DICT:
one dictionary to a server, with a thesaurus at some sites.

The dictionary at webster.teletext.ca is **Webster's Revised Unabridged
Dictionary**, 1913 (G. & C. Merriam Co., edited by Noah Porter), from the text of
Project Gutenberg eBook #29765, https://www.gutenberg.org/ebooks/29765, prepared
by Graham Lawrence (public domain in the United States).

Its thesaurus is **Moby Thesaurus II**, by **Grady Ward**: "Public Domain material
by grant from the author, January, 2001". The text is that of Project Gutenberg
eBook #3202, https://www.gutenberg.org/ebooks/3202.

Both are on the server, not in Navigator.

Navigator's Webster client and The Teletext's Webster server are original code.

### Archie clients used as parser authorities

**George Ferguson**, author of **xarchie**, the X11 Archie client
**Brendan Kehoe**, author of the **archie** C client

Both are cited by file and line throughout this project's protocol notes. Their
parsers settled several questions about the wire format that the documentation
alone could not.

### WAIS

**Brewster Kahle, Harry Morris, Franklin Davis and Jonny Goldman**
Authors of WAIS

**Jane Smith and Jim Fullton**, CNIDR
Maintained and released the free WAIS implementation

**Ulrich Pfeifer and Norbert Govert**
Authors of freeWAIS-sf, the code this client's Z39.50-1988 layer is built from

### Gopher

**Farhad Anklesaria, Mark McCahill, Paul Lindner, David Johnson, Daniel Torrey
and Bob Alberti**, University of Minnesota
Authors of the Internet Gopher Protocol, RFC 1436, March 1993. Gopher was
created at Minnesota in 1991 by the team McCahill led.

### Gemini

**Solderpunk**
Began the Gemini protocol and its text format, gemtext, in June 2019. The
specification, worked out with the readers of Geminispace, is at
geminiprotocol.net.

### Electronic mail and ARPANET FTP-Mail

**Ray Tomlinson**
Sent the first network email on the ARPANET in 1971, and chose the @ sign to
separate the user from the host

**Jon Postel**, USC Information Sciences Institute
Author of RFC 765, the File Transfer Protocol, June 1980, which this module
implements

**Brian Harvey**
Author of RFC 691, "One More Try on the FTP", which defines the mail extensions
this module uses

### Internet Relay Chat

**Jarkko Oikarinen**
Created IRC in 1988, and co-author with **Darren Reed** of RFC 1459, the IRC
protocol specification

### CU-SeeMe

**Tim Dorcey** and the CU-SeeMe team at **Cornell University**
Authors of CU-SeeMe, the first widely used Internet video conferencing system

### Telnet and the terminal

**Jon Postel and Joyce Reynolds**
Authors of RFC 854, the Telnet Protocol Specification

**Digital Equipment Corporation**
The VT220 terminal this module emulates

### Bulletin boards (the BBS tab's Site list)

**The sysops of the boards in the BBS tab's Site list**
CVCFED BBS, MtlGeek, Vertrauen BBS, The Keep BBS, Diamond Mine Online, The
Crazy Terminal BBS, The Gate BBS, Slimelite BBS, Reign of Fire BBS, Nuclear
Reactor BBS, Rolling BBS, Atari Gateway and 13th Floor BBS are independent
boards; Navigator only names their public telnet addresses, and no code of
theirs is in Navigator

### Finger

**Les Earnest**
Wrote the original FINGER program at the Stanford Artificial Intelligence
Laboratory, as recorded in RFC 1288 itself

**David Zimmerman**
Author of RFC 1288, the Finger User Information Protocol

### Quote of the Day

**Jon Postel**, USC Information Sciences Institute
Author of RFC 865, the Quote of the Day Protocol

### The World Wide Web

**Tim Berners-Lee**
Invented the World Wide Web and HTTP, which this app's retro browser speaks

**Tim Berners-Lee and the W3C**
Authors of libwww, the reference HTTP library the retro browser is built on

### The NABU Network

**NABU Manufacturing Corporation** (Ottawa, 1982-1985)
Built the NABU Personal Computer and ran the first consumer network computer
service, delivering software and pages over cable television

**brijohn**
Author of the NABU PC emulation driver the NABU tab's bundled emulator is
built from

**S. V. Nickolas** (buricco)
Author of Marduk, the NABU emulator the in-window NABU tab is a port
of, and of OpenNabu IPL, the openly licensed replacement boot firmware that
tab starts the machine on. Both are MIT. Navigator's own MGT IPL is a fork
of the latter, cut down to load the channel and nothing else, and it is his
work that made a NABU tab possible without a line of preserved firmware

**Marcin Wołoszczuk** (zdebel)
Co-author of Marduk's NABU emulation

**Nicolas Allemand**, **Troy Schrapel** and **Mitsutaka Okazaki**
Authors of the Z80, TMS9918 and AY-3-8910 emulation cores that Marduk
carries and the NABU tab therefore runs on. All three are MIT

**Jason R. Thorpe**
Author of nabud, the adaptor server the Montreal Greek Times NABU channel
runs on. No nabud code is in Navigator, but its source is what settled the
channel-change exchange and the native serial rate. See
`THIRD-PARTY-NOTICES.md`

**The NABU preservation community**
The Vintagecomputer.ca archive, **Leo Binkowski**, and NabuNetwork.com, who
dumped and published the NABU boot ROMs. Without that work there would be
nothing to boot

### NAPLPS videotex

**The joint ANSI X3L2.1 Task Group and CSA Working Group on Videotex**
Authors of ANSI X3.110-1983 / CSA T500-1983, "Videotex/Teletext Presentation
Level Protocol Syntax (North American PLPS)", published December 1983. The
Navigator's NAPLPS decoder is a clean-room implementation written from that
standard. No NAPLPS decoder or renderer source was copied or adapted

**The Canadian Communications Research Centre** and **Norpak Corporation**
(Kanata, Ontario)
Developers of Telidon, the Canadian videotex system the North American PLPS
grew out of, and of the decoder hardware that made it a product

**Bell Canada**
Ran Alex, the Montreal videotex service, from 1988 to 1994. Its ALEXTEL
terminal, designed by Norpak and manufactured by Northern Telecom, is the
compatibility target this tab is built toward. Alex and Alextel are named
here as historical context and as that target, not as branding

**Nick Fox-Gieg**
Author of naplps.js (MIT), used as an independent black-box cross-check
oracle while this decoder was written, and of the annotated sample frame
that the segmentation gate is measured against. No code was ported

**Microstar Software Ltd.** (Nepean, Ontario, 1992)
Authors of Personality+III, the period NAPLPS terminal used as a black-box
rendering oracle, and of its README, which is the only source found for the
ALEXTEL emulation profile: a 7 data bit, even parity, 1 stop bit character
frame, the ESC % A and ESC % @ presentation mode switch, and the default
function key sequences

**John Durno**, University of Victoria Libraries
Author of the two technical notes on displaying and interacting with NAPLPS
graphics on a modern computer, which established the DOSBox and virtual
serial method the real-client gate uses

### Minitel videotex (the Videotex tab's Minitel mode)

**France Telecom**
Authors of the "Specifications Techniques d'Utilisation du Minitel 1B"
(STUM1B). Navigator's Minitel decoder is a clean-room implementation
written from that specification, its code tables read from the scanned
pages. No Minitel decoder, emulator or emitter source was read, copied or
adapted

**The volunteer transcribers of STUM1B** at jbellue.github.io/stum1b,
whose HTML transcription was used as a reading aid beside the scan

**Jean-Francois Del Nero**
Author of VDT2BMP, used as a black-box rendering oracle: the same pages in,
BMPs out, compared cell by cell. No code was read or used

**Dylan "Asphox" Soton**
Author of eMinitel (MIT), used as a black-box oracle by earlier gates and
assessed for reuse from its README and licence. It was not reused (the
reasons are in `docs/2026-09-27_SUITE_MINITEL_MODE.md`), and no code of it
is in Navigator

**Frederic Bisson** and **the MiniPavi project**
Authors of the Minitel web emulator MiniPavi hosts, run as a black-box
oracle in a browser; its key map is the model for the tab's PC keys, and
the tab's CRT scan lines reproduce its Scanlines effect as measured from
its rendered pixels (switch on and off, same page). No code was read or
used

### Web Minitel terminal (web/minitel/, phase W1)

**The Emscripten authors**
Emscripten 6.0.10 compiles Navigator's own Minitel decoder and renderer,
unchanged, to WebAssembly for the web terminal; the page it builds carries
small parts of Emscripten's runtime (MIT or University of Illinois/NCSA),
of musl libc (MIT) and of LLVM compiler-rt (Apache 2.0 with LLVM
Exceptions). Licence texts: `web/minitel/site/third-party-licenses.txt`,
served beside the page

**Jean-Arthur Silve** and **the MiniPavi project**
Author of the MiniPavi gateway (GPL), of which the estate runs its own copy
at ws://minitel.teletext.ca/; the web terminal connects to it. It
runs on the server and no code of it is in the page. Navigator's Minitel
Site list also names the public MiniPavi gateway, go.minipavi.fr, which
Navigator reaches over plain WebSocket; no code of the gateway is in
Navigator

---

## Third-party code

Full licence texts are in `THIRD-PARTY-NOTICES.md` and the `licenses/`
directory. The components are freeWAIS-sf (CNIDR, 1993), W3C libwww 5.4.1,
FFmpeg TrueSpeech (LGPL 2.1 or later), minimp3 (CC0) and the Ubuntu Font.

The web Minitel terminal (`web/minitel/`, not part of the installer) is the
Navigator's own Minitel engine compiled to WebAssembly by Emscripten; the built
page carries small parts of the Emscripten runtime, musl libc and LLVM
compiler-rt, whose licences are served with it.

The NABU tab links in the emulation core of Marduk (MIT), together
with the Z80, TMS9918 and AY-3-8910 cores it carries, and boots the machine
on MGT IPL, Navigator's fork of OpenNabu IPL (MIT). Those are compiled into
Navigator itself rather than launched beside it.

GW-BASIC is Microsoft's own GW-BASIC (the 1983 source Microsoft
released under MIT in 2020), as completed and built by T. K. Chia with OEM
modules by Diomidis Spinellis, S. Gros and T. K. Chia (MIT). The interpreter
is embedded unmodified and runs on libx86emu (SciTech Software, David
Mosberger-Tang, Egbert Eich and SUSE; X11-style licence), compiled into the
Navigator. Its screen font is "Modern DOS" by Jayvee Enaguas (CC0).

PDF and DjVu documents are drawn by MuPDF (Artifex Software, AGPL v3 or later)
and DjVuLibre (Leon Bottou, Yann Le Cun, AT&T and LizardTech, GPL v2 or later),
both modified for Navigator and compiled into it, with FreeType, Little CMS,
OpenJPEG, zlib, jbig2dec and the Independent JPEG Group's software. They run in
a separate process that has no network access. The fonts for documents without
their own are (URW)++'s base fonts and Droid Sans Fallback.

The NAPLPS (videotex) tab contains NO third-party code at all. Its decoder
and raster are clean-room from ANSI X3.110-1983 / CSA T500-1983, its 5x7
glyphs are original work for this project, and naplps.js and
Personality+III were used only as black-box oracles, which ships none of
them and so owes no notice. The standard itself is an ANSI and CSA
copyrighted document held outside the repository as a reference copy, in
the same way RIPSCRIP-1.54.DOC is held, and is not redistributed.

---

## Acknowledgement

Written by **Dimitri Papadopoulos** for The Teletext, with the
assistance of modern AI tools.

Thanks to the archives, mirrors and volunteers who kept this source code
readable thirty years after the servers it spoke to were switched off. Without
the people who preserved it, none of it could have been rebuilt.

---

The Teletext
http://www.teletext.ca
