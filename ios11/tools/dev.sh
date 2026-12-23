#!/bin/sh
set -e
cd "$(dirname "$0")"
export D=../build/$1 X=../build/translator/xlate
export S="$(cat $D/skip)"
mkdir -p $D/d
cat $D/cover.* | sort -u >$D/reach
echo functions $(wc -l <$D/reach)
seq 0 15 | xargs -P 4 -I{} sh -c '$X $D/job -part {} 16 -list $D/reach -elf -live $D/live -o $D/d/{}.o $S 2>$D/d/{}.log || echo part {} failed'
