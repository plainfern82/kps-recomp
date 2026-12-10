#!/bin/sh
# Make "Kid Pix Studio.app" next to this folder. It holds the host program only:
# the translated programs and the disc's files stay in port/. The icon is the
# disc's own artwork, so none of this is for publishing.
set -e
case $(uname -s) in
MINGW*|MSYS*)
  # Windows: "Kid Pix Studio.exe" in build/, beside the libraries it needs, and a shortcut to it
  export PATH=/clang64/bin:$PATH
  cd "$(dirname "$0")"; PY="../venv/bin/python -X utf8"
  $PY src/icon.py
  printf '1 ICON "work/icon.ico"\n1 24 "src/win/app.manifest"\n' > build/obj/studio.rc
  windres build/obj/studio.rc -O coff -o build/obj/studio.res
  clang -std=gnu11 -O1 -w src/host.c build/obj/studio.res $(pkg-config --cflags sdl2 | sed 's/-Dmain=SDL_main//') -DSDL_MAIN_HANDLED \
    build/obj/libkpcore.a -lSDL2 -mwindows -Wl,--stack,67108864 -o "build/Kid Pix Studio.exe"
  cp /clang64/bin/ffmpeg.exe /clang64/bin/ffprobe.exe build/
  for f in build/*.exe build/*.dll; do ldd "$f"; done | awk '$3 ~ /^\/clang64\// { print $3 }' | sort -u |
    while read -r lib; do cp -n "$lib" build/ || true; done
  powershell -NoProfile -Command "\$s = (New-Object -ComObject WScript.Shell).CreateShortcut('$(cygpath -w "$PWD/..")\\Kid Pix Studio.lnk'); \$s.TargetPath = '$(cygpath -w "$PWD/build/Kid Pix Studio.exe")'; \$s.IconLocation = '$(cygpath -w "$PWD/build/Kid Pix Studio.exe"),0'; \$s.Save()"
  echo "made ../Kid Pix Studio.lnk"
  exit 0 ;;
esac
cd "$(dirname "$0")"; app="../Kid Pix Studio.app"; t=$(mktemp -d)
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources" "$t/i.iconset"
# the icon comes from your disc; a work/icon.svg of your own is kept
[ -f work/icon.svg ] || python3 src/icon.py
sips -s format png work/icon.svg --out "$t/square.png" >/dev/null
for s in 16 32 128 256 512; do
  sips -z $s $s "$t/square.png" --out "$t/i.iconset/icon_${s}x$s.png" >/dev/null
  sips -z $((s*2)) $((s*2)) "$t/square.png" --out "$t/i.iconset/icon_${s}x$s@2x.png" >/dev/null
done
iconutil -c icns "$t/i.iconset" -o "$app/Contents/Resources/icon.icns"
sed 's|<key>CFBundleName</key>|<key>CFBundleExecutable</key><string>Kid Pix Studio</string>\
  <key>CFBundleIconFile</key><string>icon</string>\
  <key>CFBundlePackageType</key><string>APPL</string>\
  <key>CFBundleName</key>|' src/Info.plist > "$app/Contents/Info.plist"
cp build/kphost "$app/Contents/MacOS/Kid Pix Studio"
pwd > "$app/Contents/Resources/port.txt"          # where the programs and the disc's files are
codesign --force -s - "$app" 2>/dev/null
touch "$app"
rm -rf "$t"
echo "made $app"
