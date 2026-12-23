#!/bin/sh
set -e
cd "$(dirname "$0")"
export D=../build/$1 X=../build/translator/xlate
[ -f $D/keep ] || ../venv/bin/python -c "
import cache
c = cache.Cache('../build/cache11')
m = c.bypath['/usr/lib/libobjc.A.dylib']
print('%x' % {k: v for v, k in c.locals(m) + c.symbols(m)}['__class_lookupMethodAndLoadCache3'])
" >$D/keep
seq 0 15 | xargs -P 4 -I{} sh -c '$X $D/job -part {} 16 -facts $D/f/{} 2>$D/f/{}.log || echo facts {} failed'
$X -solve $D/live $D/f/[0-9] $D/f/[0-9][0-9] -keep $(cat $D/keep)
