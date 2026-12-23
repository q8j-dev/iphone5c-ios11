#!/bin/sh
set -e
R=$(cd "$(dirname "$0")/.." && pwd)
C=${1:-RELEASE}
SDK=$R/build/sdk
D=/Library/Developer/CommandLineTools
B=$D/usr/bin
mkdir -p $SDK/usr/local/include/kernel $SDK/usr/local/lib/kernel $R/build/xnu/obj $R/build/xnu/sym $R/build/xnu/dst
cd $R/src/xnu
exec make -k -j4 all \
	ARCH_CONFIGS=ARM KERNEL_CONFIGS=$C MACHINE_CONFIGS=S5L8950X \
	PLATFORM=iPhoneOS PLATFORMPATH=$SDK SDKROOT=$SDK SDKROOT_RESOLVED=$SDK SDKVERSION=10.3 \
	HOST_SDKROOT_RESOLVED=$(xcrun --sdk macosx --show-sdk-path) EMBEDDED_DEVICE_MAP=/usr/bin/true \
	CC=${KCC:-$B/clang} CXX=${KCXX:-$B/clang++} MIG=$B/mig MIGCOM=$R/build/mig/migcom MIGCC=$B/clang \
	STRIP=$B/strip LIPO=$B/lipo LIBTOOL=$B/libtool NM=$B/nm UNIFDEF=$B/unifdef DSYMUTIL=$B/dsymutil \
	CTFCONVERT=/usr/bin/true CTFMERGE=/usr/bin/true CTFINSERT=/usr/bin/true NMEDIT=$B/nmedit \
	HOST_CC=$B/clang HOST_FLEX=$B/flex HOST_BISON=$B/bison HOST_GM4=$B/gm4 HOST_CODESIGN_ALLOCATE=$B/codesign_allocate \
	OBJROOT=$R/build/xnu/obj SYMROOT=$R/build/xnu/sym DSTROOT=$R/build/xnu/dst \
	CWARNFLAGS='-w -std=gnu11 -ferror-limit=0 -fno-color-diagnostics -fno-caret-diagnostics' CXXWARNFLAGS='-w -ferror-limit=0 -fno-color-diagnostics -fno-caret-diagnostics' \
	BUILD_WERROR=0 BUILD_LTO=0 DO_CTFCONVERT=0 DO_CTFMERGE=0 DO_CTFMACHO=0 BUILD_DSYM=0 VERBOSE=${VERBOSE:-NO}
