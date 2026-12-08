# MuPDF in Teletext Navigator: what was taken, what was changed

This directory is MuPDF 1.28.7 by Artifex Software, licensed under the GNU
Affero General Public License, version 3 or (at your option) any later
version (`COPYING`). Teletext Navigator compiles it into its program to
render PDF documents (the Document module), and Teletext Navigator is under
the same licence.

## Origin

`mupdf-1.28.7-source.tar.lz` from https://mupdf.com/downloads/archive/,
sha256 `4e6c9868a88b38156b34911bfbc41fff752cdfa9efa4107210b7f93a5cb9e221`
(the hash MSYS2's `mingw-w64-mupdf` package pins for the same release).

## Taken (unchanged, except as listed under "Changed")

The build files (`Makefile`, `Makerules`, `Makelists`, `Makethird`),
`include/`, `source/`, `scripts/`, `generated/` (without hyphenation),
`resources/icc`, `resources/cmaps`, `resources/fonts/urw`,
`resources/fonts/droid` (without DroidSansFallbackFull), and the bundled libraries
`thirdparty/freetype`, `libjpeg`, `lcms2`, `openjpeg`, `zlib`, `jbig2dec`,
each with its own licence file.

## Left out

Everything the build below does not compile: curl, zint, zxing-cpp,
tesseract, leptonica, freeglut, harfbuzz, gumbo-parser, cmark-gfm, brotli,
MuJS (the JavaScript engine), extract, the Noto and SIL fonts, Source Han
Serif and DroidSansFallbackFull (since the font trim of 2026-12-06), the
hyphenation patterns, and the documentation. They are in the full release
named above.

## Build

`nav_build_mupdf.sh` (in this directory, written for Teletext Navigator)
builds the two static libraries with MuPDF's own Makefile and these
options: no JavaScript, PDF only, the base 14 fonts and one CJK fallback
(DroidSansFallback) only,
no SSE4.1 path. The options are explained in the script.

## Changed (marked `TELETEXT NAVIGATOR MODIFICATION` in the source)

2026-12-06: a process-wide switch for JPX (JPEG 2000) images.

- `source/fitz/load-jpx.c`: `fz_nav_set_jpx_allowed()` /
  `fz_nav_jpx_allowed()`, on by default. When off, `fz_load_jpx()` and
  `fz_load_jpx_info()`, the only two callers of OpenJPEG, refuse before
  reading any byte of the image.
- `source/pdf/pdf-image.c`: when off, a JPXDecode image in a PDF is replaced
  by a 1 x 1 light grey image, drawn scaled to the image's box, so the page
  shows a plain grey box.
- `include/mupdf/fitz/image.h`: the two declarations.

Why: Teletext Navigator renders each document in an isolated helper
process and turns JPX off for documents from hosts other than The
Teletext's own, because JPEG 2000 decoders have a long record of security
flaws (MuPDF's `config.h` says the same of its JPX switch).
