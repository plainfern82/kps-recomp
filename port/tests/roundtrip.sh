#!/bin/bash
# Open each program from the Studio launcher and quit it. A pass lists build/<program> then build/studio.
cd "$(dirname "$0")/.."
for t in "wacky 102 224" "kidpix 322 256" "slides 540 224" "moopies 122 410" "stampi 322 440" "puppets 520 412"; do
  set -- $t
  KPALERT=No KPSCRIPT2="7 shot tests/out/r$1.ppm; 8 cmd q" tests/app.sh studio rt$1 "8 down $2 $3; 8.3 up; 20 quit" >/dev/null 2>&1 &
  p=$!; ( sleep 25; pkill -f "build/studio work" ) >/dev/null 2>&1 & w=$!; wait $p; kill $w 2>/dev/null
  echo "$1: $(LC_ALL=C grep -a -o '^\[launch\] -> .*' tests/out/rt$1.log | tr '\n' ' ')| gaps: $(LC_ALL=C grep -a 'unimplemented\|no function\|boundary\|stub' tests/out/rt$1.log | LC_ALL=C sort -u | head -3 | tr '\n' ' ')"
done
