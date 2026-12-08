#!/bin/bash
# tests/app.sh PROGRAM NAME "KPSCRIPT" - like run.sh for any of the Studio's programs
cd "$(dirname "$0")/.."; export SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy
T=${KPT:-$(mktemp -d)}; app=$1; name=$2; s=${3//@/tests\/out\/$name}
KPSAVE=$T KPPRINT=${KPPRINT:-$T/printed} KPSCRIPT="$s" perl -e 'alarm shift; exec @ARGV' ${KPALARM:-60} ./build/$app work > tests/out/$name.log 2>&1; rc=$?
echo "$name: exit=$rc"; LC_ALL=C grep -a -v '^\[script\|^loaded' tests/out/$name.log | LC_ALL=C sed 's/ from .*//' | LC_ALL=C sort | uniq -c | head -${LINES_:-10} | cut -c1-120
