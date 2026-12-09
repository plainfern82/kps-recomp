#!/bin/sh
# Rebuild from your own disc image. Everything under work/ and gen/ is game-derived: never publish.
#   ./build.sh [--lift] [program ...]     programs are listed in apps.txt; default: those already translated
set -e
export PATH=/opt/homebrew/bin:$PATH
cd "$(dirname "$0")"; K=$(cd .. && pwd); MR=$K/tools/macrecomp; PY=$K/venv/bin/python
[ -d work/forks ] || $PY -I $MR/tools/extract_resources.py $K/original/studio.iso -o work --file "/Source/Kid Pix" --forks work/forks
[ -f work/forks/manifest.tsv ] || python3 src/files.py
[ -d work/movies ] || python3 src/movies.py
lift=; [ "$1" = "--lift" ] && { lift=1; shift; }
apps="$*"
[ -n "$apps" ] || apps=$(grep -v '^#' apps.txt | while IFS='|' read -r n disc dir gen; do [ -d "$gen" ] && echo $n; done)
mkdir -p build/obj
FLAGS="-std=gnu11 -O1 -g -w -Werror=implicit-function-declaration -I$MR/include $(pkg-config --cflags sdl2) -DMACRECOMP_SDL -DMACRECOMP_NO_TRAP_STUB -DQD_W=640 -DQD_H=480 -Isrc -I$MR/runtime"
objs=
for f in src/cqd.c src/cplat.c src/csound.c src/cfiles.c $MR/runtime/m68k.c $MR/runtime/toolbox.c $MR/runtime/dialog.c $MR/runtime/textedit.c; do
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
  clang $FLAGS -dynamiclib -undefined dynamic_lookup src/main.c build/obj/$app.segs.c $od/code_*.o $objs $(pkg-config --libs sdl2) -lm \
    -o build/$app.dylib
  rm -f build/$app; ln -s kphost build/$app
  echo "built build/$app"
done
# the program that owns the window and the menu bar, and loads the others
clang $FLAGS src/host.c src/cnative.m src/csysfont.c $(pkg-config --libs sdl2) -framework Cocoa -framework CoreText -framework CoreGraphics \
  -Wl,-sectcreate,__TEXT,__info_plist,src/Info.plist -o build/kphost
echo "built build/kphost"
