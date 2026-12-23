#!/bin/sh
cd "$(dirname "$0")"
export T=${TMPDIR:-/tmp}/fnd.$$
mkdir -p $T
echo ${*:-0 1 2 3 4 5 6 7 8 9 10 11 12} | tr ' ' '\n' | xargs -P 4 -I{} sh -c 'PART={} timeout 60 ../venv/bin/python foundation.py >$T/{} 2>&1'
for i in ${*:-0 1 2 3 4 5 6 7 8 9 10 11 12}; do
	echo "--- $i"
	grep -v '^built\|booted in\|^ran in\|NextSearchPath' $T/$i | cut -c1-${C:-220} | head -${H:-30}
done
rm -r $T
