#!/bin/sh
set -e
cd "$(dirname "$0")"
export D=../build/$1 X=../build/translator/xlate
export S="$(cat $D/skip)"
mkdir -p $D/h $D/n
rm -f $D/o/fix.o
seq 0 15 | xargs -P 4 -I{} sh -c '$X $D/job -part {} 16 -elf -live $D/live -hash $D/h/{} -o $D/o/{}.o $S 2>$D/o/{}.log || echo part {} failed'
