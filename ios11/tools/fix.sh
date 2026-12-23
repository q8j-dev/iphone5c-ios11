#!/bin/sh
set -e
cd "$(dirname "$0")"
export D=../build/$1 X=../build/translator/xlate
export S="$(cat $D/skip)"
seq 0 15 | xargs -P 4 -I{} sh -c '$X $D/job -part {} 16 -elf -live $D/live -dry -hash $D/n/{} $S 2>/dev/null || echo part {} failed'
sort $D/h/* >$D/h.all
sort $D/n/* >$D/n.all
comm -13 $D/h.all $D/n.all | sed 's/g_//; s/ .*//' | sort -u >$D/fix.list
n=$(wc -l <$D/fix.list)
echo changed $n
[ $n -lt 3000 ] || exec sh lift.sh $1
[ ! -s $D/fix.list ] || $X $D/job -elf -live $D/live -list $D/fix.list -o $D/o/fix.o $S 2>$D/o/fix.log
