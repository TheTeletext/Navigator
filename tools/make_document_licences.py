#!/usr/bin/env python
"""make_document_licences.py - the licence texts of the Document viewer's
components, copied out of the vendored sources into licenses/.

Part of Teletext Navigator.
Copyright (C) 2026 Dimitri Papadopoulos and The Teletext
Licensed under the GNU Affero General Public License v3.0 or later.

docs/2026-12-06_Document_Viewer_B4.md. Nothing here is typed by hand: each
file in licenses/ is a vendored file, or the licence comments of vendored
files, word for word, each under a line naming where it came from.

    python tools/make_document_licences.py            write them
    python tools/make_document_licences.py --check    compare, change nothing

The two MinGW-w64 texts come from the MSYS2 toolchain that links the
program (they are not vendored); without MSYS2, --check leaves them alone.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MU = "third_party/mupdf/"
DJ = "third_party/djvulibre/"
MSYS = "C:/msys64/ucrt64/share/licenses/"
RULE = "=" * 72 + "\n"

MIT = """Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
"""


def read(rel):
    p = rel if os.path.isabs(rel) else os.path.join(ROOT, rel)
    b = open(p, "rb").read().replace(b"\r\n", b"\n")
    try:
        return b.decode("utf-8")
    except UnicodeDecodeError:
        return b.decode("latin-1")


def head(rel):
    return RULE + "From " + rel.replace("\\", "/") + "\n" + RULE + "\n"


def whole(rel):
    return head(rel) + read(rel).strip("\n") + "\n\n"


def comment(rel, must, n=0):
    """The n-th comment of a C file that holds the words `must`."""
    found = [c for c in re.findall(r"/\*.*?\*/", read(rel), re.S) if must in c]
    if len(found) <= n:
        sys.exit("no comment with %r in %s" % (must, rel))
    out = []
    for l in found[n][2:-2].split("\n"):
        l = re.sub(r"^\s*\*+ ?", "", l) if re.match(r"^\s*\*", l) else l
        out.append(l.rstrip().lstrip("\t") if l.startswith("\t") else l.rstrip())
    return head(rel) + "\n".join(out).strip("\n* ") + "\n\n"


def slashes(rel, first, last):
    """The // comment lines of a file from the one holding `first` to `last`."""
    L = read(rel).split("\n")
    a = next(i for i, l in enumerate(L) if first in l)
    z = next(i for i, l in enumerate(L) if i >= a and last in l)
    return head(rel) + "\n".join(re.sub(r"^//\s?", "", l).rstrip() for l in L[a:z + 1]) + "\n\n"


def postscript(rel):
    """The %%Copyright: lines of a CMap."""
    L = [l[len("%%Copyright:"):].strip() for l in read(rel).split("\n") if l.startswith("%%Copyright:")]
    return head(rel) + "\n".join(x for x in L if not x.startswith("---")) + "\n\n"


FZ = MU + "source/fitz/"
TP = MU + "thirdparty/"

FILES = {
    "LICENSE.mupdf.txt": lambda: whole(MU + "COPYING"),
    "CHANGES.mupdf.txt": lambda: whole(MU + "NAVIGATOR-CHANGES.md"),
    "LICENSE.mupdf-portions.txt": lambda: (
        "Parts of MuPDF that others wrote, with their own terms. Only the parts that\n"
        "are compiled into Teletext Navigator are listed.\n\n"
        + comment(FZ + "crypt-aes.c", "Christophe Devine")
        + comment(FZ + "crypt-arc4.c", "Kalle Kaukonen")
        + comment(FZ + "crypt-md5.c", "Alexander Peslyak")
        + comment(FZ + "crypt-sha2.c", "public domain")
        + comment(FZ + "ftoa.c", "Copyright (c) 2009 Florian Loitsch")
        + comment(FZ + "ucdn.c", "Grigori Goronzy")
        + comment(FZ + "icc34.h", "SunSoft")
        + head(FZ + "string.c (fz_strverscmp)")
        + "This strverscmp implementation is borrowed from musl.\n"
          "Copyright (C) 2005-2020 Rich Felker, et al.\nStandard MIT license:\n\n" + MIT + "\n"
        + comment(MU + "source/pdf/annotation-icons.h", "Waybury")
        + comment(MU + "source/pdf/annotation-icons.h", "Michael Amprimo")
        + "The MIT license both of those name:\n\n" + MIT),
    "LICENSE.freetype.txt": lambda: (
        "Teletext Navigator uses FreeType under the FreeType License (FTL).\n"
        "Portions of this software are copyright (C) 1996-2026 The FreeType Project\n"
        "(https://www.freetype.org). All rights reserved.\n\n"
        + whole(TP + "freetype/LICENSE.TXT") + whole(TP + "freetype/docs/FTL.TXT")
        + comment(TP + "freetype/src/base/fthash.c", "New Mexico State University")),
    "LICENSE.libjpeg.txt": lambda: (
        "This software is based in part on the work of the Independent JPEG Group.\n\n"
        + whole(TP + "libjpeg/README")),
    "LICENSE.lcms2.txt": lambda: whole(TP + "lcms2/LICENSE"),
    "LICENSE.openjpeg.txt": lambda: (
        whole(TP + "openjpeg/LICENSE")
        + slashes(TP + "openjpeg/src/lib/openjp2/ht_dec.c", "released under the 2-Clause BSD", "POSSIBILITY OF SUCH DAMAGE")),
    "LICENSE.zlib.txt": lambda: whole(TP + "zlib/LICENSE"),
    "LICENSE.jbig2dec.txt": lambda: (
        whole(TP + "jbig2dec/LICENSE")
        + "The GNU Affero General Public License it names is LICENSE.TXT, beside the program.\n"),
    "LICENSE.urw-fonts.txt": lambda: whole(MU + "resources/fonts/urw/OFL.txt"),
    "LICENSE.droid-font.txt": lambda: whole(MU + "resources/fonts/droid/NOTICE"),
    "LICENSE.adobe-cmaps.txt": lambda: whole(MU + "resources/README") + postscript(MU + "resources/cmaps/90ms-RKSJ-V"),
    "LICENSE.djvulibre.txt": lambda: (
        whole(DJ + "COPYRIGHT")
        + "The GNU General Public License, version 2, is GPL-2.0.txt in this folder.\n"),
    "CHANGES.djvulibre.txt": lambda: whole(DJ + "NAVIGATOR-CHANGES.md"),
    "LICENSE.mingw-w64.txt": lambda: whole(MSYS + "crt/COPYING.MinGW-w64-runtime.txt") + whole(MSYS + "winpthreads/COPYING"),
}


def main():
    check = "--check" in sys.argv[1:]
    bad = 0
    for name in sorted(FILES):
        p = os.path.join(ROOT, "licenses", name)
        if name == "LICENSE.mingw-w64.txt" and not os.path.isdir(MSYS):
            print("skipped  %s (no MSYS2 here)" % name)
            continue
        text = (FILES[name]().rstrip("\n") + "\n").replace("\f", "").encode("utf-8")
        if check:
            same = os.path.exists(p) and open(p, "rb").read().replace(b"\r\n", b"\n") == text
            bad += not same
            print("%s  %s" % ("same    " if same else "DIFFERS ", name))
        else:
            open(p, "wb").write(text.replace(b"\n", b"\r\n"))
            print("%7d  %s" % (len(text), name))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
