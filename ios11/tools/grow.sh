#!/bin/sh
cd "$(dirname "$0")"
C=../build/fnd/cover
sh dev.sh fnd >/dev/null
for i in $(seq ${N:-40}); do
	: >$C.more
	DEV=1 GO=1 PART=$1 timeout 100 ../venv/bin/python ../test/foundation.py >$C.log 2>&1
	[ -s $C.more ] || break
	cat $C.more $C.kept | sort -u >$C.new
	mv $C.new $C.kept
	sh dev.sh fnd >/dev/null
done
echo "$i rounds"
tail -${T:-14} $C.log | cut -c1-250
