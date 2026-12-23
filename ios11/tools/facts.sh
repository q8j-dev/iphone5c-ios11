#!/bin/sh
set -e
cd "$(dirname "$0")"
J=${1:-../build/sb.job}
O=${J%.job}
N=${2:-24}
mkdir -p $O.facts.d
rm -f $O.facts.d/*
seq 0 $((N - 1)) | xargs -P 4 -I{} sh -c "../build/translator/xlate $J -part {} $N -facts $O.facts.d/{} 2>$O.facts.d/{}.log || echo part {} failed"
../build/translator/xlate -solve $O.live $O.facts.d/[0-9] $O.facts.d/[0-9][0-9] -keep $(../venv/bin/python -c "import cache; c = cache.Cache('../build/cache11'); print('%x' % {k: v for v, k in c.locals(c.bypath['/usr/lib/libobjc.A.dylib'])}['__class_lookupMethodAndLoadCache3'])")
