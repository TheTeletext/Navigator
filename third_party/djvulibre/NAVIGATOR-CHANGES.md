# DjVuLibre in Teletext Navigator: what was taken, what was changed

This directory is the library part of DjVuLibre 3.5.30 (Leon Bottou, Yann
Le Cun, AT&T; derived from the DjVu Reference Library of LizardTech, Inc.),
under the GNU General Public License, version 2 or (at your option) any
later version (`COPYING`, `COPYRIGHT`). `COPYRIGHT` also carries
LizardTech's patent grant; LizardTech's two letters are in `doc/`. Teletext
Navigator compiles it into its program to show DjVu documents (the Document
module).

## Origin

`djvulibre-3.5.30.tar.gz`, https://downloads.sourceforge.net/djvu/, sha256
`ee5e457d4cfebe566f94b99e5e3d3cc7f5c79ddb741c2ac2ba2e456f00329644` (the hash
MSYS2's `mingw-w64-djvulibre` package pins). The release calls itself 3.5.29
in `configure.ac` and `NEWS`: upstream raised the number only after the
release tag.

## Taken

`libdjvu/`, `COPYING`, `COPYRIGHT`, `README`, `NEWS`, `AUTHORS`, `ChangeLog`,
`INSTALL`, `configure.ac`, `doc/lizard2002.djvu`, `doc/lizard2007.djvu`.

## Left out

The command-line utilities (`tools/`, the only users of libtiff), the XML
tools, the desktop files, the localized messages (`share/`) and the rest of
the documentation. They are in the full release named above.

## Added for Teletext Navigator

- `nav_build_djvulibre.sh`: builds the static library; the options are
  explained in the script. It also compiles the IJG libjpeg source of
  `third_party/mupdf/thirdparty/libjpeg` in its stock form, with every symbol
  prefixed `navdj_`, for the few DjVu files that hold JPEG data.
- `nav/config.h`: what upstream's `configure` writes for
  x86_64-w64-mingw32, without libtiff.

- `nav/patches/`: the upstream security fixes below, each as applied.

## Changed

### 1. A compiler fix

TELETEXT NAVIGATOR MODIFICATION, 2026-12-06, `libdjvu/GString.cpp`, `GStringRep::UTF8::getValidUCS4()`: MSYS2's
patch `0001-fix-utf8-pointer-aliasing.patch` (Oleg Tolmatcev, sha256
`ee085fc71967b1e0fddbe2e901b18a13c7a10d70bf4606c620f0f7b32e0d8da7`),
unaltered. It removes a strict-aliasing violation that newer GCC versions
compile into wrong code.

### 2. Security fixes from upstream, newer than any release that has them

TELETEXT NAVIGATOR MODIFICATIONS, 2026-12-06. DjVuLibre's git repository
(https://git.code.sf.net/p/djvu/djvulibre-git) has fixes for hostile files
that came after 3.5.30. Its one later tag, `release.3.5.30.1` (2026-06-16),
has only the first of them. These commits are applied to `libdjvu/`, in this
order, with upstream's own lines and no others:

| commit | date | file | what it stops |
| --- | --- | --- | --- |
| `aacf21be31119f6d436d2e6a5e995c928b633167` | 2026-06-15 | DjVuText.cpp | text zones nested without end (stack overflow) |
| `69e23da9876baa7fc052d6b2e03e62e3095ec2f1` (in part) | 2026-06-30 | MMRDecoder.cpp | reading past the run buffer of a fax mask |
| `69935aa3e82bc47623e10c4833d5044939e75474` | 2026-10-14 | MMRDecoder.cpp | a fax line stepping left of column 0 |
| `fbb34d0155b7773b0642783321ae293f7c498cc0` | 2026-10-26 | DjVuFile.cpp | files that include each other (stack overflow) |
| `c332a31c809d72be0d0dfd62492b0e931c1505a4` (in part) | 2026-11-04 | IW44Image.cpp | a size that overflows 32 bits (memory corruption) |
| `4f2359aa9533f6f125102cec874aaf6e718585f0` | 2026-11-04 | IW44Image.cpp | the same, for the drawing buffer |
| `68d71aaf9e07091cb7b7443b2dab91891e4d99b9` | 2026-12-05 | DjVuDocument.cpp | endless recursion on a corrupt thumbnail (bug 372) |
| `5099075399386c6878e29cc925003ca9c963d4ad` | 2026-12-05 | GURL.cpp, DjVuMessageLite.cpp | two endless loops (bug 373) |

**Two parts of these commits are left out, because they are wrong:**

- `c332a31`, the `GRect.cpp` part. It makes the coordinate arithmetic
  unsigned but still tests `x >= 0`, so negative coordinates come out as
  garbage (-100 maps to -1283437321 where -35 is right). It fixes no
  security problem: the 64-bit product it replaces could not overflow.
- `69e23da`, the two hunks in `MMRDecoder::scanline()`. They compare against
  a pointer that is never set. Nothing calls `scanline()`.

Not taken, as they are not fixes for hostile files on this platform:
`a39dfbd` (the djvused tool), `2af270a` and `4847901` (memory-mapped files,
not compiled on Windows), `3075699` (a thread that cannot be created; the
helper's watchdog covers that wait), `b29f734` and `af7431e` (texts, version).
