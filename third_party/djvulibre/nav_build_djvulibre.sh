#!/usr/bin/bash
# nav_build_djvulibre.sh - build the static DjVuLibre that Teletext
# Navigator links (docs/2026-12-06_Document_Viewer_B3.md). NOT part of
# upstream DjVuLibre; see NAVIGATOR-CHANGES.md.
#
# Run in an MSYS2 UCRT64 shell, from anywhere, like nav_build_mupdf.sh:
#     bash third_party/djvulibre/nav_build_djvulibre.sh
# Output: third_party/djvulibre/build/libdjvulibre.a, which build_x64.bat
# links.
#
# The library alone: the sources libdjvu/Makefile.am names, no utilities,
# no libtiff (README: only "some utility programs" read TIFF), no XML tools,
# no desktop files. nav/config.h is what upstream's configure writes for
# x86_64-w64-mingw32 (--enable-static --disable-shared --disable-xmltools
# --disable-desktopfiles), without HAVE_TIFF. Upstream's flags (-O3 -DNDEBUG)
# are used with -O2, as the rest of Navigator. DDJVUAPI, DJVUAPI and
# MINILISPAPI are empty: a static library neither exports nor imports.
#
# libjpeg: README, "A small number of DjVu files internally use JPEG
# encoding". MuPDF's copy cannot be shared: it is built with renamed entry
# points and a private allocator every caller must set up
# (third_party/mupdf/scripts/libjpeg/jconfig.h, source/fitz/jmemcust.c). So
# the same vendored IJG source is compiled a second time, in its stock form
# (jconfig.vc, jmemnobs.c), and EVERY symbol it defines gets the prefix
# navdj_, in it and in DjVuLibre's one caller, so the two cannot mix.
set -e
cd "$(dirname "$0")"
J=../mupdf/thirdparty/libjpeg
B=build
rm -rf $B; mkdir -p $B/jpeg $B/djvu
cp $J/jconfig.vc $B/jpeg/jconfig.h
CF="-O2 -fstack-protector-strong -ffunction-sections -fdata-sections"

JSRC="jaricom jcomapi jdapimin jdapistd jdarith jdatasrc jdcoefct jdcolor jddctmgr jdhuff
 jdinput jdmainct jdmarker jdmaster jdmerge jdpostct jdsample jerror jidctflt jidctfst
 jidctint jmemmgr jmemnobs jquant1 jquant2 jutils"
for f in $JSRC; do gcc $CF -I$B/jpeg -I$J -c -o $B/jpeg/$f.o $J/$f.c; done

DSRC="Arrays BSByteStream BSEncodeByteStream ByteStream DataPool DjVmDir DjVmDir0 DjVmDoc
 DjVmNav DjVuAnno DjVuDocEditor DjVuDocument DjVuDumpHelper DjVuErrorList DjVuFile
 DjVuFileCache DjVuGlobal DjVuGlobalMemory DjVuImage DjVuInfo DjVuMessage DjVuMessageLite
 DjVuNavDir DjVuPalette DjVuPort DjVuText DjVuToPS GBitmap GContainer GException GIFFManager
 GMapAreas GOS GPixmap GRect GScaler GSmartPointer GString GThreads GURL GUnicode
 IFFByteStream IW44EncodeCodec IW44Image JB2EncodeCodec JB2Image JPEGDecoder MMRDecoder MMX
 UnicodeByteStream XMLParser XMLTags ZPCodec atomic ddjvuapi debug miniexp"
export B J CF
echo $DSRC | tr ' ' '\n' | xargs -P 8 -I{} sh -c 'g++ $CF -w -DNDEBUG -DHAVE_CONFIG_H -DDDJVUAPI= -DDJVUAPI= -DMINILISPAPI= -DDIR_DATADIR=\"/nonexistent\" -Inav -Ilibdjvu -I$B/jpeg -I$J -c -o $B/djvu/{}.o libdjvu/{}.cpp || { echo FAILED {}; exit 255; }'

nm -g --defined-only $B/jpeg/*.o | awk 'NF==3 {print $3, "navdj_" $3}' | sort -u > $B/jpeg.syms
for o in $B/jpeg/*.o $B/djvu/JPEGDecoder.o; do objcopy --redefine-syms=$B/jpeg.syms $o; done

ar rcsD $B/libdjvulibre.a $B/djvu/*.o $B/jpeg/*.o
ls -l $B/libdjvulibre.a
