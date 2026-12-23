#!/bin/sh
cd "$(dirname "$0")/.."
./venv/bin/python emu/boot.py "$@"
tr -d '\r' <build/emu10.serial | grep -v '^$' | tail -${T:-60}
echo ---- io
tail -${E:-20} build/emu10.err
