#!/bin/sh
set -e
cd "$(dirname "$0")/.."
out=build/rd/rd.dmg
mnt=build/rd/mnt
size=${SIZE:-8m}
rm -f $out
hdiutil create -quiet -size $size -fs HFS+ -layout NONE -volname rd $out
mkdir -p $mnt
hdiutil attach -quiet -nobrowse -noautoopen -owners off -mountpoint $mnt $out
trap "hdiutil detach -quiet -force $mnt" EXIT
mkdir -p $mnt/sbin $mnt/dev $mnt/tmp $mnt/private/var $mnt/usr/lib $mnt/System
cp build/rd/launchd $mnt/sbin/launchd
chmod 755 $mnt/sbin/launchd
if [ -d build/rd/root ]; then cp -R build/rd/root/. $mnt/; fi
