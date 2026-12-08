#!/bin/bash
# One session: launcher -> program -> launcher, over and over, in one window.
cd "$(dirname "$0")/.."; o=tests/out; export KPALERT=No
go(){ echo "3 down 20 460; 3.2 up; 5 down $1 $2; 5.3 up"; }     # from the launcher, after its splash
rm -f $o/h[0-9]*.ppm
i=2; n=1
set -- "540 224" "322 256" "122 410" "322 440" ""
for next in "$@"; do
  export KPSCRIPT$i="6 shot $o/h$n.ppm; 7 cmd q"; i=$((i+1))
  if [ -n "$next" ]; then export KPSCRIPT$i="$(go $next)"; else export KPSCRIPT$i="1 shot $o/h6.ppm; 2 quit"; fi
  i=$((i+1)); n=$((n+1))
done
KPALARM=150 tests/app.sh studio hops "$(go 322 256)" >/dev/null
LC_ALL=C grep -a -o '^\[launch\] -> .*' $o/hops.log | tr '\n' ' '; echo
LC_ALL=C grep -a 'did not unload\|no function\|boundary' $o/hops.log | head -5
