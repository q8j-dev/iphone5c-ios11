#!/bin/sh
set -e
cd "$(dirname "$0")/../build/qemu"
nice ninja -j4 qemu-system-arm >ninja.log 2>&1 || { grep -A6 "error:" ninja.log; exit 1; }
