#!/bin/sh
# Rebuild from your own disc image. Everything under work/ and gen/ is game-derived: never publish.
#   ./build.sh [--lift] [program ...]     programs are listed in apps.txt; default: those already translated
set -e
case $(uname -s) in MINGW*|MSYS*) win=1; export PATH=/clang64/bin:$PATH MSYS2_ARG_CONV_EXCL=/Source ;; *) win=; export PATH=/opt/homebrew/bin:$PATH ;; esac
cd "$(dirname "$0")"; K=$(cd .. && pwd); MR=$K/tools/macrecomp; PY="$K/venv/bin/python -X utf8"
[ -d work/forks ] || $PY -I $MR/tools/extract_resources.py $K/original/studio.iso -o work --file "/Source/Kid Pix" --forks work/forks
[ -f work/forks/manifest.tsv ] || $PY src/files.py
[ -d work/movies ] || $PY src/movies.py
lift=; [ "$1" = "--lift" ] && { lift=1; shift; }
apps="$*"
[ -n "$apps" ] || apps=$(grep -v '^#' apps.txt | while IFS='|' read -r n disc dir gen; do [ -d "$gen" ] && echo $n; done)
mkdir -p build/obj
SDLC=$(pkg-config --cflags sdl2); SDLL=$(pkg-config --libs sdl2)
BUILD_ID=$(git -C "$K" rev-parse --short HEAD 2>/dev/null) || BUILD_ID=dev
[ "$BUILD_ID" = dev ] || { [ -z "$(git -C "$K" status --porcelain --untracked-files=no 2>/dev/null)" ] || BUILD_ID="$BUILD_ID+"; }
FLAGS="-std=gnu11 -O1 -g -w -Werror=implicit-function-declaration -I$MR/include -DMACRECOMP_SDL -DMACRECOMP_NO_TRAP_STUB -DQD_W=640 -DQD_H=480 -DKP_BUILD_ID=\"$BUILD_ID\" -Isrc -I$MR/runtime"
if [ -n "$win" ]; then
  SDLC=$(echo "$SDLC" | sed 's/-Dmain=SDL_main//')
  SDLL=-lSDL2
  FLAGS="$FLAGS $SDLC -DSDL_MAIN_HANDLED -include src/win/compat.h"
  so=dll
else
  FLAGS="$FLAGS $SDLC"
  so=dylib
fi
# the parts that stay loaded while programs come and go: menus, boxes and the system font
if [ -n "$win" ]; then
  clang -std=gnu11 -O1 -g -w -shared src/win/native.c src/win/font.c $SDLC -DSDL_MAIN_HANDLED $SDLL \
    -lgdi32 -luser32 -lole32 -lshell32 -lcomdlg32 -luuid -Wl,--export-all-symbols,--out-implib,build/obj/libkpcore.a -o build/kpcore.dll
fi
objs=
for f in src/cqd.c src/cplat.c src/cversion.c src/cwindow.c src/csound.c src/cfiles.c $MR/runtime/m68k.c $MR/runtime/toolbox.c $MR/runtime/dialog.c $MR/runtime/textedit.c; do
  o=build/obj/$(basename "$f").o; clang $FLAGS -c "$f" -o "$o"; objs="$objs $o"
done
for app in $apps; do
  line=$(grep "^$app|" apps.txt) || { echo "unknown program $app"; exit 1; }
  IFS='|' read -r name disc dir gen <<EOL
$line
EOL
  [ -d "$dir/code" ] || $PY -I $MR/tools/extract_resources.py $K/original/studio.iso -o "$dir" --file "$disc" > /dev/null
  if [ -n "$lift" ] || [ ! -d "$gen" ]; then
    mkdir -p "$gen"
    for c in "$dir"/code/CODE_*.bin; do n=${c##*CODE_}; n=${n%.bin}; [ "$n" = 0 ] || $PY -I $MR/tools/lift68k.py "$c" --seg "$n" --jt "$dir/jumptable.json" -o "$gen" > /dev/null; done
  fi
  # the list of this program's segments, for main.c
  segs=$(ls "$gen"/code_*.c | sed 's/.*code_//; s/\.c$//' | sort -n)
  { echo '#include <stdint.h>'
    for n in $segs; do echo "void register_seg_$n(uint32_t);"; done
    echo "const char *app_dir = \"$dir\", *app_build = \"$app\", *app_name = \"${disc##*/}\";"
    echo "const int app_segs[] = { $(echo $segs | tr ' ' ','), 0 };"
    echo 'void app_register(void){'
    for n in $segs; do echo "  register_seg_$n(0x300000u + 0x10000u * $n);"; done
    echo '}'; } > build/obj/$app.segs.c
  # the translated code changes rarely: compile only what is out of date, in parallel
  od=build/obj/$app; mkdir -p $od
  for c in "$gen"/code_*.c; do o=$od/$(basename "${c%.c}").o; [ "$o" -nt "$c" ] || echo "$c"; done |
    FLAGS="$FLAGS" xargs -P 8 -I{} sh -c 'clang $FLAGS -c "$1" -o "$2/$(basename "${1%.c}").o"' _ {} $od
  if [ -n "$win" ]; then
    clang $FLAGS -shared src/main.c build/obj/$app.segs.c $od/code_*.o $objs build/obj/libkpcore.a $SDLL -lm -lpthread -o build/$app.dll
  else
    clang $FLAGS -dynamiclib -undefined dynamic_lookup src/main.c build/obj/$app.segs.c $od/code_*.o $objs $SDLL -lm -o build/$app.dylib
    rm -f build/$app; ln -s kphost build/$app
  fi
  echo "built build/$app"
done
# the program that owns the window and loads the others
if [ -n "$win" ]; then
  windres src/win/app.rc -O coff -o build/obj/app.res
  # a deep stack: the translated code recurses where the 68k code did
  clang -std=gnu11 -O1 -g -w src/host.c build/obj/app.res $SDLC -DSDL_MAIN_HANDLED build/obj/libkpcore.a $SDLL \
    -Wl,--stack,67108864 -o build/kphost.exe
  for app in $(grep -v '^#' apps.txt | cut -d'|' -f1); do [ -f build/$app.dll ] && cp build/kphost.exe build/$app.exe; done
else
  clang $FLAGS src/host.c src/cnative.m src/csysfont.c $SDLL -framework Cocoa -framework CoreText -framework CoreGraphics \
    -Wl,-sectcreate,__TEXT,__info_plist,src/Info.plist -o build/kphost
fi
echo "built build/kphost"
