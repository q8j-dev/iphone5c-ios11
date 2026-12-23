#!/bin/sh
set -e
cd "$(dirname "$0")"
O=../build/translator
mkdir -p $O
L=/opt/homebrew/opt/llvm
for f in guest lift scalar simd facts main; do
	[ $O/$f.o -nt $f.cpp ] && [ $O/$f.o -nt lift.h ] && [ $O/$f.o -nt guest.h ] && [ $O/$f.o -nt facts.h ] || $L/bin/clang++ -O2 -std=c++17 -isysroot $(xcrun --show-sdk-path) -I$L/include -D__STDC_CONSTANT_MACROS -D__STDC_FORMAT_MACROS -D__STDC_LIMIT_MACROS -Wno-everything -c $f.cpp -o $O/$f.o &
done
wait
$L/bin/clang++ -isysroot $(xcrun --show-sdk-path) $O/guest.o $O/lift.o $O/scalar.o $O/simd.o $O/facts.o $O/main.o -L$L/lib -lLLVM-23 -Wl,-rpath,$L/lib -o $O/xlate
