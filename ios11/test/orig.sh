#!/bin/sh
cd "$(dirname "$0")"
for p in "$@"; do (ONLY=orig GO=1 PART=$p timeout 60 ../venv/bin/python foundation.py >/tmp/o$p 2>&1) & done
wait
for p in "$@"; do echo "=== $p"; grep -v NextSearch /tmp/o$p | cut -c1-${C:-260} | tail -${T:-32}; done
