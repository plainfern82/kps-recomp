#!/bin/bash
# tests/run.sh NAME "KPSCRIPT"  - headless run in port/; @ in the script is the output prefix
cd "$(dirname "$0")/.."; export SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy
T=${KPT:-$(mktemp -d)}; name=$1; s=${2//@/tests\/out\/$name}
KPSAVE=$T KPPRINT=${KPPRINT:-$T/printed} KPSCRIPT="$s" perl -e 'alarm 60; exec @ARGV' ./build/kidpix work > tests/out/$name.log 2>&1; rc=$?
echo "$name: exit=$rc $(grep -v '^\[script\|^loaded' tests/out/$name.log | sed 's/ from .*//' | sort | uniq -c | head -6 | cut -c1-80 | tr '\n' ' ')"
