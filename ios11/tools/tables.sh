#!/bin/sh
set -e
cd "$(dirname "$0")"
export D=../build/$1 X=../build/translator/xlate
mkdir -p $D/t
seq 0 15 | xargs -P 4 -I{} sh -c '$X $D/job -part {} 16 -data $D/t/{} 2>/dev/null || echo tables {} failed'
cat $D/t/[0-9]* | awk '$1 == "data" {print $2}' | sort -u >$D/tables
awk 'NR == FNR {t[$1] = 1; next} !(($1 == "fn" || $1 == "code") && $2 in t)' $D/tables $D/job >$D/job.new
mv $D/job.new $D/job
echo tables $(wc -l <$D/tables)
