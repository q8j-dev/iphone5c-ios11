#!/bin/sh
set -e
cd "$(dirname "$0")/.."
B=/opt/homebrew/opt/llvm/bin
o=build/rd/o
mkdir -p $o
F="--target=thumbv7s-none-eabihf -mfpu=neon-vfpv4 -O2 -fpie -ffreestanding -fno-stack-protector -fno-builtin -Wall -Wno-pointer-to-int-cast -Wno-int-to-pointer-cast"
objs=
for f in emu/start.S "$@"; do
    b=$o/$(basename $f).o
    $B/clang $F -c $f -o $b
    objs="$objs $b"
done
/opt/homebrew/bin/ld.lld -pie -z notext -z norelro --no-dynamic-linker -T emu/link.ld $objs -o build/rd/dyld.elf
./venv/bin/python emu/mkmacho.py build/rd/dyld.elf build/rd/dyld
./venv/bin/python emu/mkmacho.py stub build/rd/launchd
codesign -s - -f -i com.apple.dyld build/rd/dyld 2>/dev/null
codesign -s - -f -i com.apple.xpc.launchd build/rd/launchd 2>/dev/null
mkdir -p build/rd/root/usr/lib
cp build/rd/dyld build/rd/root/usr/lib/dyld
