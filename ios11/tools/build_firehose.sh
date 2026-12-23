#!/bin/sh
set -e
R=$(cd "$(dirname "$0")/.." && pwd)
D=$R/src/libdispatch
O=$R/build/firehose
H=$R/build/xnu/obj/EXPORT_HDRS
mkdir -p $O $R/build/sdk/usr/local/lib/kernel
/Library/Developer/CommandLineTools/usr/bin/clang -arch armv7s -miphoneos-version-min=10.3 -O2 -w -std=gnu11 -nostdinc -ffreestanding -fno-builtin \
	-DKERNEL=1 -DKERNEL_PRIVATE -DPRIVATE -DTARGET_OS_EMBEDDED=1 -DDISPATCH_USE_DTRACE=0 -DOS_FIREHOSE_SPI=1 -DOS_VOUCHER_ACTIVITY_SPI_TYPES=1 \
	-D__ARM__ -DARM -Darm $FHFLAGS -DARM_BOARD_CONFIG_S5L8950X \
	-I$D -I$D/src -I$R/build/sdk/shim -I$R/src/libplatform/private -I$H/osfmk -I$H/bsd -I$H/libkern -I$H/iokit -I$H/pexpert -I$H/libkern/firehose -I$H/san -I$R/src/xnu -I$R/src/xnu/EXTERNAL_HEADERS -I$R/build/sdk/usr/local/include/kernel \
	-c $D/src/firehose/firehose_buffer.c -o $O/firehose_buffer.o
rm -f $R/build/sdk/usr/local/lib/kernel/libfirehose_kernel.a
/Library/Developer/CommandLineTools/usr/bin/libtool -static -o $R/build/sdk/usr/local/lib/kernel/libfirehose_kernel.a $O/firehose_buffer.o
