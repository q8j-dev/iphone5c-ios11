#!/bin/sh
R=$(cd "$(dirname "$0")/.." && pwd); cd $R
C=/Library/Developer/CommandLineTools/usr/bin/clang
H=build/xnu/obj/EXPORT_HDRS
O=build/layout/ov
for v in xnu10 xnu; do
	S=src/$v
	X=build/layout/ov; [ $v = xnu10 ] && X=build/layout/ov10
	$C -arch armv7s -miphoneos-version-min=10.3 -nostdinc -isystem $($C -print-resource-dir)/include -ferror-limit=0 -w -ffreestanding -fsyntax-only \
		-DKERNEL -DKERNEL_PRIVATE -DPRIVATE -DAPPLE -DTARGET_OS_EMBEDDED=1 -DCONFIG_EMBEDDED=1 -DARM_BOARD_CONFIG_S5L8950X -DNeXT -DMACH_ASSERT=0 \
		-Xclang -fdump-record-layouts-complete -I$X -I$O/bsd -I$O/osfmk -I$O/libkern -I$O/pexpert -I$S/bsd -I$S/osfmk -I$S/libkern -I$S/iokit -I$S/pexpert -I$S/EXTERNAL_HEADERS -I$S \
		-I$H/osfmk -I$H/bsd -I$H/libkern -I$H/pexpert -I$H/iokit -I$H/san -Isrc/xnu/san -Isrc/xnu -Ibuild/layout/tc build/layout/t.c > build/layout/$v.txt 2> build/layout/$v.err &
done
wait
