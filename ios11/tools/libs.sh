#!/bin/sh
set -e
cd "$(dirname "$0")"
D=../build/$1
shift
P=../venv/bin/python
X=../build/translator/xlate
mkdir -p $D/f $D/o
$P job.py $D/job + "$@"
K=$($P -c "
import cache
c = cache.Cache('../build/cache11')
m = c.bypath['/usr/lib/libobjc.A.dylib']
n = {k: v for v, k in c.locals(m) + c.symbols(m)}
print('%x' % n['__class_lookupMethodAndLoadCache3'])
print(' '.join('-skip %x' % n[k] for k in ('_objc_msgSend', '_objc_msgSendSuper', '_objc_msgSendSuper2', '_cache_getImp', '__objc_msgSend_uncached')))
")
S=$(echo "$K" | tail -1)
K=$(echo "$K" | head -1)
seq 0 15 | xargs -P 4 -I{} sh -c "$X $D/job -part {} 16 -facts $D/f/{} 2>$D/f/{}.log || echo facts {} failed"
$X -solve $D/live $D/f/[0-9] $D/f/[0-9][0-9] -keep $K
seq 0 15 | xargs -P 4 -I{} sh -c "$X $D/job -part {} 16 -elf -live $D/live -o $D/o/{}.o $S 2>$D/o/{}.log || echo part {} failed"
/opt/homebrew/opt/llvm/bin/llvm-size -A $D/o/*.o | awk '$1 ~ /^[.]text/ {t += $2} $1 ~ /ARM.ex|rodata/ {r += $2} END {print "code", t, "tables", r}'
cat $D/o/*.log | awk '/^functions/ {f += $2; n += $6; u += $8} /^high/ {m += $4; k += $6} END {printf "%d functions, %d instructions, %d unhandled, narrowed %.1f%%\n", f, n, u, 100 * (m - k) / m}'
