#!/bin/bash
# Random tool, option, drag and menu use, headless. ./monkey.sh FIRST LAST
# A seed replays the same actions. Failing logs are kept in monkey-logs/.
cd "$(dirname "$0")"; export SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy; mkdir -p monkey-logs; : > monkey-logs/stubs.txt; bad=0
for seed in $(seq ${1:-1} ${2:-10}); do
  T=$(mktemp -d); log=monkey-logs/$seed.log
  KPSAVE=$T KPPRINT=$T/printed KPSCRIPT="$(python3 -I monkey.py $seed)" perl -e 'alarm 45; exec @ARGV' ./build/kidpix work > $log 2>&1; rc=$?
  grep -h 'unimpl\|\[stub\]' $log | sed 's/ from.*//' | sort -u >> monkey-logs/stubs.txt
  if [ $rc = 0 ]; then rm $log; else echo "seed $seed exit=$rc"; grep -v '^\[script' $log | tail -4 | cut -c1-1500; bad=1; fi
  rm -rf "$T"
done
echo "unhandled calls reached:"; sort monkey-logs/stubs.txt | uniq -c | head -20
[ $bad = 0 ] && echo "all ok"; exit $bad
