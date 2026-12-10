#!/bin/bash
# Digital Puppets: every key press must move a part (and rest it on key up), not just the first.
# Prints the rows of the picture that changed for each press; all of them should be non-empty.
cd "$(dirname "$0")/.."; export KPNATIVE=1
S="6 down 276 396; 6.2 up; 6.8 shot tests/out/pk0.ppm; 7 key a; 7.2 shot tests/out/pk1.ppm; 7.4 keyup a; 8 key b; 8.2 shot tests/out/pk2.ppm; 8.4 keyup b; 9 key c; 9.2 shot tests/out/pk3.ppm; 9.4 keyup c; 10 quit"
KPSCRIPT2="$S" KPALARM=60 tests/app.sh studio pk "3 down 510 330; 3.3 up" > /dev/null
../venv/bin/python -I - <<'P'
W = 640
px = lambda i: open(f'tests/out/pk{i}.ppm', 'rb').read()[15:]
bad = 0
for i in (1, 2, 3):
    a, b = px(i - 1), px(i)
    rows = [y for y in range(125, 400) if a[y*W*3:(y+1)*W*3] != b[y*W*3:(y+1)*W*3]]
    print(f'key {i}: {len(rows)} rows changed'); bad += not rows
raise SystemExit(bad)
P
