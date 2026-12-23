#!/bin/sh
cd "$(dirname "$0")/.."
tr -d '\r' <build/emu10.serial | grep -v '^$' | sed -n "${1:-1},${2:-60}p" | cut -c1-300
