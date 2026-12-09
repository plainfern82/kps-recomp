#!/bin/bash
# Headless regression check: sound, stamps, save and reopen. Run from port/.
export SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
export KPSAVE="$T/saved" KPPRINT="$T/printed"
mkdir -p "$KPSAVE"
fail=0
run(){ KPSOUNDLOG=1 KPPCM="$T/mix.pcm" KPSCRIPT="$1" perl -e 'alarm 60; exec @ARGV' ./build/kidpix work > "$T/log" 2>&1 || { echo "FAIL: crashed or hung"; fail=1; }; }
sounds_after(){ sed -n "/^\[script $1/,\$p" "$T/log" | grep -c '^\[snd\] queue 8'; }
ok(){ if [ "$1" -gt 0 ]; then echo "ok:   $2"; else echo "FAIL: $2"; fail=1; fi; }

# stamp, draw a line, save
run "2.5 down 20 240; 2.7 up; 3.2 down 150 150; 3.4 up; 4 down 20 60; 4.2 up; 4.6 down 100 300; 4.8 move 400 350; 5 up; 5.6 shot $T/a.ppm; 6 cmd s; 6.5 key z; 7 down 430 236; 7.2 up; 8.5 quit"
ok "$(grep -c '^\[snd\] queue 8' "$T/log")" "sound plays"
ok "$(sounds_after 3.2)" "sound still plays once stamps are loaded"
ok "$([ -s "$T/saved/z" ] && echo 1 || echo 0)" "picture saved"

# reopen in a fresh run; the canvas must match what was saved
run "2.5 cmd o; 3.2 down 220 122; 3.4 up; 3.8 down 420 362; 4 up; 5.5 shot $T/b.ppm; 6 down 20 60; 6.2 up; 7 quit"
ok "$(python3 -I - "$T/a.ppm" "$T/b.ppm" <<'PY'
import sys
def canvas(p):
    d=open(p,'rb').read(); d=d[d.index(b'255\n')+4:]
    return b''.join(d[(y*640+50)*3:(y*640+610)*3] for y in range(30,430))
a,b=map(canvas,sys.argv[1:3])
print(int(a==b and len(set(a[i:i+3] for i in range(0,len(a),3)))>2))
PY
)" "reopened picture matches, stamp included"
ok "$(sounds_after 6.0)" "sound still plays after opening a picture"

# a stamp on a painted background must be see-through around its shape
run "2.5 down 25 363; 2.7 up; 3 down 20 140; 3.2 up; 3.6 down 300 200; 3.8 up; 5 down 20 240; 5.2 up; 5.8 down 200 150; 6 up; 7 shot $T/c.ppm; 7.5 quit"
ok "$(python3 -I - "$T/c.ppm" <<'PY'
import sys
d=open(sys.argv[1],'rb').read(); d=d[d.index(b'255\n')+4:]
px=lambda x,y: d[(y*640+x)*3:(y*640+x)*3+3]
box={px(x,y) for y in range(135,166) for x in range(185,216)}
red=px(400,300)
print(int(red!=b'\xff\xff\xff' and px(186,136)==red and len(box)>2 and sum(px(x,y)==b'\xff\xff\xff' for y in range(135,166) for x in range(185,216))<100))
PY
)" "stamp is see-through on a painted background"

# the moving truck has no cursor of its own: its outline must follow the mouse
run "2.5 down 20 260; 2.7 up; 3.5 move 300 200; 3.8 move 306 206; 5 shot $T/d.ppm; 5.5 quit"
ok "$(python3 -I - "$T/d.ppm" <<'PY'
import sys
d=open(sys.argv[1],'rb').read(); d=d[d.index(b'255\n')+4:]
n=sum(d[(y*640+x)*3:(y*640+x)*3+3]!=b'\xff\xff\xff' for y in range(135,280) for x in range(230,385))
print(int(100 < n < 6000))
PY
)" "truck outline follows the mouse"

# the bezel's top and bottom lines must survive the truck running along them
run "2.5 down 20 260; 2.7 up; 3.5 move 300 30; 3.8 move 306 26; 4.2 move 300 435; 4.5 move 306 438; 5 move 20 300; 5.8 shot $T/e.ppm; 6.3 quit"
ok "$(python3 -I - "$T/e.ppm" <<'PY'
import sys
d=open(sys.argv[1],'rb').read(); d=d[d.index(b'255\n')+4:]
print(int(all(d[(y*640+x)*3:(y*640+x)*3+3]==b'\0\0\0' for y in (21,441) for x in range(43,619))))
PY
)" "paint area keeps its border"

# a ColorMe fills one shape, not the whole picture (keys must not stick after Cmd-G)
run "3 cmd g; 4.5 down 248 219; 4.7 up; 5.5 down 514 208; 5.7 up; 7 down 514 208; 7.2 up; 10.2 down 20 140; 10.4 up; 10.6 down 25 363; 10.8 up; 11 down 310 77; 11.2 up; 13 shot $T/f.ppm; 13.5 quit"
ok "$(python3 -I - "$T/f.ppm" <<'PY'
import sys
d=open(sys.argv[1],'rb').read(); d=d[d.index(b'255\n')+4:]
n=sum(d[i:i+3]==b'\xff\xff\xff' for i in range(0,len(d),3))
r=d[(77*640+310)*3:(77*640+310)*3+3]
print(int(n>100000 and r!=b'\xff\xff\xff'))
PY
)" "paint can fills one ColorMe shape"

# movie: pick Jackalopes, play it on the TV, hear it
run "3 cmd y; 6 down 240 175; 6.2 up; 7 down 220 175; 7.2 up; 7.6 down 422 362; 7.8 up; 9 down 483 196; 9.2 up; 12 shot $T/g.ppm; 14 shot $T/h.ppm; 15 quit"
ok "$(grep -c '^\[movie\]' "$T/log")" "movie opens"
ok "$(cmp -s "$T/g.ppm" "$T/h.ppm" && echo 0 || echo 1)" "movie picture moves"

# cut with the moving van, then paste it somewhere else
run "3 down 20 80; 3.2 up; 3.4 down 91 461; 3.6 up; 4 down 150 100; 4.3 move 300 250; 4.5 up; 5 down 20 260; 5.2 up; 5.4 down 475 461; 5.6 up; 6 down 120 70; 6.4 move 250 200; 6.7 move 340 280; 7 up; 8.5 cmd c; 9.5 cmd x; 10.5 shot $T/i.ppm; 11 cmd v; 12 move 400 300; 12.4 move 420 310; 13.5 down 420 310; 13.7 up; 15 down 20 40; 15.2 up; 16 shot $T/j.ppm; 17 quit"
ok "$(python3 -I - "$T/i.ppm" "$T/j.ppm" <<'PY'
import sys
def ink(p):
    d=open(p,'rb').read(); d=d[d.index(b'255\n')+4:]
    return sum(d[(y*640+x)*3:(y*640+x)*3+3]==b'\0\0\0' for y in range(25,438) for x in range(46,615))
print(int(ink(sys.argv[1])<20 and ink(sys.argv[2])>400))
PY
)" "cut and paste"

# printing makes a page picture
run "3 down 20 120; 3.2 up; 3.6 down 100 100; 4 move 400 300; 4.3 up; 5 cmd p; 6.5 down 417 214; 6.7 up; 10 quit"
ok "$(ls "$T/printed" 2>/dev/null | grep -Ec '(png|bmp)$')" "print makes a page"

# an edited stamp is still edited on the next launch
run "3 down 20 240; 3.2 up; 4 cmd e; 6 down 160 340; 6.3 move 260 340; 6.6 move 370 340; 6.8 up; 8 down 470 294; 8.2 up; 11 quit"
run "3 down 20 240; 3.2 up; 4 cmd e; 6.5 shot $T/k.ppm; 7 quit"
ok "$(python3 -I - "$T/k.ppm" <<'PY'
import sys
d=open(sys.argv[1],'rb').read(); d=d[d.index(b'255\n')+4:]
px=lambda x,y: d[(y*640+x)*3:(y*640+x)*3+3]
green=sum(px(x,y)[1]>90 and px(x,y)[0]<80 and px(x,y)[2]<80 for y in range(130,230) for x in range(190,340))
print(int(all(px(x,340)==b'\0\0\0' for x in range(180,350)) and green>500))
PY
)" "edited stamp is kept, colours intact"
exit $fail
