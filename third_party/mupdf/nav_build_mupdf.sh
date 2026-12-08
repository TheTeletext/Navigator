#!/usr/bin/bash
# nav_build_mupdf.sh - build the lean static MuPDF that Teletext Navigator
# links (docs/2026-12-06_Document_Viewer_B2.md). NOT part of upstream MuPDF;
# see NAVIGATOR-CHANGES.md.
#
# Run from an MSYS2 UCRT64 shell (or: C:\msys64\usr\bin\bash.exe -lc with
# MSYSTEM=UCRT64), from anywhere:
#     bash third_party/mupdf/nav_build_mupdf.sh
# Output: third_party/mupdf/build/release-tofu-tofu_cjk_ext/libmupdf.a and
# libmupdf-third.a, which build_x64.bat links.
#
# The recipe is MuPDF's own Makefile, as MSYS2's mingw-w64-mupdf PKGBUILD
# builds 1.28.7 for UCRT64 with GCC (Artifex dropped its MinGW makefile
# sections in 1.26), but static and with MuPDF's bundled third-party
# libraries instead of system ones, and lean:
#   mujs=no      FZ_ENABLE_JS=0: no JavaScript engine at all
#   html=no      no HTML/EPUB/FB2/MD/MOBI/OFFICE/TXT agents, no HTML engine
#                (and so no harfbuzz, gumbo, cmark)
#   xps=no svg=no extract=no brotli=no
#   tofu=yes     -DTOFU: no Noto/SIL fonts; the URW base 14 stay
#   tofu_cjk_ext=yes  -DTOFU_CJK_EXT (B3, the operator's size decision): no
#                Source Han Serif and no DroidSansFallbackFull; the smaller
#                DroidSansFallback stays for CJK text without its own font
#   XCFLAGS      the remaining agents and features off: CBZ, IMG, OCR/ODT/
#                DOCX output, hyphenation, barcodes; ARCH_HAS_SSE=0 (MuPDF
#                picks its SSE4.1 deskew path with no runtime CPU check
#                under MinGW, system.h; plain C keeps every x64 CPU working
#                and avoids MSYS2's global -msse4.1)
# JPX (JPEG 2000) stays compiled in: it is switched per document at run
# time (fz_nav_set_jpx_allowed, NAVIGATOR-CHANGES.md).
set -e
OUT=build/release-tofu-tofu_cjk_ext      # MuPDF's own name for this set of options
cd "$(dirname "$0")"
make -j8 build=release \
  HAVE_X11=no HAVE_GLUT=no HAVE_CURL=no HAVE_OBJCOPY=no HAVE_WIN32=no \
  mujs=no html=no xps=no svg=no extract=no brotli=no tofu=yes tofu_cjk_ext=yes \
  XCFLAGS="-DFZ_ENABLE_CBZ=0 -DFZ_ENABLE_IMG=0 -DFZ_ENABLE_OCR_OUTPUT=0 -DFZ_ENABLE_ODT_OUTPUT=0 -DFZ_ENABLE_DOCX_OUTPUT=0 -DFZ_ENABLE_HYPHEN=0 -DFZ_ENABLE_BARCODE=0 -DARCH_HAS_SSE=0" \
  libs
ls -l $OUT/libmupdf.a $OUT/libmupdf-third.a
