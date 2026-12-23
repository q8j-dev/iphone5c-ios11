#!/bin/sh
cd "$(dirname "$0")/.."
./venv/bin/python emu/boot.py -r build/rd/rd.dmg -t ${T:-13} "$@" >/dev/null &
sleep ${S:-8}
./venv/bin/python emu/hang.py build/emu10.gdb
wait
sh emu/log.sh 1 2000 | awk '/Dumping thread/{p=1} p' | grep -v continuation | awk '/thread/{if(b)print b; b=""} {b=b" "$1" "$2" "$3}END{print b}' | grep backtrace
