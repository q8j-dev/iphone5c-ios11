import os
import struct
import subprocess
import sys
import time

H = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, H + "/../tools")
import dt
import kc

B = H + "/../build/"
RAM, SIZE = 0x80000000, 0x3E000000
RTC = (0x803186FC, 0xFC23AC00, 100000000), (0x803186DA, 0x2206, 0x2200), (0x8059B3E6, 0x201E, 0x2000)
KEEP = {"aic", "pmgr", "uart6"}


def nvram():
    def part(sig, name, size, body=b""):
        n = name.encode().ljust(12, b"\0")
        h = struct.pack("<H", size // 16) + n
        c = sig
        for b in h:
            c += b
            c = (c & 255) + (c >> 8)
        return (bytes((sig, c)) + h + body).ljust(size, b"\0")

    return part(0x5A, "nvram", 0x20) + part(0x70, "common", 0x800, b"auto-boot=false\0") + part(0x7F, "free", 0x2000 - 0x820)


def tree(ramdisk):
    t, _ = dt.parse(open(B + "fw10/devicetree.bin", "rb").read())
    io = t.child("arm-io")
    io.k = [x for x in io.k if x.name in KEEP]
    t.k = [x for x in t.k if x.name in ("chosen", "options", "cpus", "memory", "pram", "vram", "arm-io", "defaults", "product")]
    t.child("product").k = []
    t.set("clock-frequency", 24000000)
    cpus = t.child("cpus")
    cpus.k = cpus.k[:1]
    c = cpus.k[0]
    for k, v in (("clock-frequency", 1300000000), ("timebase-frequency", 24000000), ("fixed-frequency", 24000000), ("bus-frequency", 100000000), ("peripheral-frequency", 24000000), ("memory-frequency", 200000000)):
        c.set(k, v)
    io.set("clock-frequencies", struct.pack("<96I", *[24000000] * 96))
    io.set("chip-revision", 0x10)
    io.child("aic").set("#main-cpus", 1)
    io.child("pmgr").set("voltage-states1", struct.pack("<16I", *[x for i, f in enumerate((0x10000, 0xE7E2, 0xC942, 0xA000, 0x8000, 0x6000, 0x4000, 0x2000)) for x in (f, 1200 - 50 * i)]))
    u = io.child("uart6")
    u.p = [x for x in u.p if not x[0].startswith("function")]
    t.child("memory").set("reg", struct.pack("<2I", RAM, SIZE))
    t.child("pram").set("reg", struct.pack("<2I", 0xBFF00000, 0x10000))
    t.child("vram").set("reg", struct.pack("<2I", 0xBF000000, 0x800000))
    ch = t.child("chosen")
    for k, v in (("chip-id", 0x8950), ("board-id", 0xE), ("production-cert", 1), ("secure-boot", 1), ("debug-enabled", 1), ("development-cert", 0), ("effective-production-status-ap", 1), ("effective-security-mode-ap", 1), ("certificate-production-status", 1), ("certificate-security-mode", 1)):
        ch.set(k, v)
    ch.set("unique-chip-id", bytes(range(1, 9)))
    ch.set("random-seed", bytes((i * 73 + 5) & 255 for i in range(64)))
    ch.set("firmware-version", "iBoot-3406.60.10")
    for n in ("mac-address-wifi0", "mac-address-ethernet0", "mac-address-bluetooth0"):
        ch.set(n, b"\x02\0\0\0\0\x01")
    t.p = [x for x in t.p if x[0] != "secure-root-prefix"]
    ch.set("nvram-proxy-data", nvram())
    ch.set("nvram-total-size", 0x2000)
    mm = ch.child("memory-map")
    mm.p = [x for x in mm.p if not x[0].startswith("MemoryMapReserved")]
    if ramdisk:
        mm.set("RAMDisk", struct.pack("<2I", *ramdisk))
    return t


def build(kernel, args, ramdisk, out):
    d = open(kernel, "rb").read()
    m = kc.MachO(d)
    img = bytearray()
    top = 0
    for n, va, vs, fo, fs in m.segs:
        if va < RAM or not vs:
            continue
        o = va - RAM
        if len(img) < o + vs:
            img += bytes(o + vs - len(img))
        img[o:o + fs] = d[fo:fo + fs]
    if b"3789.70.16" in d:
        for a, old, new in RTC:
            f = "<H" if old < 0x10000 else "<I"
            assert struct.unpack_from(f, img, a - RAM)[0] == old
            struct.pack_into(f, img, a - RAM, new)
    entry = 0
    p = 28
    for _ in range(struct.unpack_from("<I", d, 16)[0]):
        c, l = struct.unpack_from("<II", d, p)
        if c == 5:
            entry = struct.unpack_from("<I", d, p + 16 + 15 * 4)[0]
        p += l

    def add(b):
        img.extend(bytes(-len(img) & 0x3FFF))
        a = RAM + len(img)
        img.extend(b)
        return a

    rd = None
    if ramdisk:
        b = open(ramdisk, "rb").read()
        rd = add(b), len(b)
    t = dt.build(tree(rd))
    ta = add(t)
    ba = add(bytes(4096))
    img.extend(bytes(-len(img) & 0x3FFF))
    b = struct.pack("<HH4I6I", 2, 2, RAM, RAM, SIZE, RAM + len(img), 0, 0, 0, 0, 0, 0) + struct.pack("<3I", 0, ta, len(t)) + args.encode().ljust(256, b"\0") + struct.pack("<2I", 0, 0x40000000)
    img[ba - RAM:ba - RAM + len(b)] = b
    open(out + ".img", "wb").write(img)
    stub = struct.pack("<6I", 0xE59F0004, 0xE59F1004, 0xE12FFF11, ba, entry, 0)
    open(out + ".rom", "wb").write(stub)
    print("entry %x args %x tree %x top %x" % (entry, ba, ta, RAM + len(img)), "ramdisk %x %x" % rd if rd else "")
    return ["-M", "a6", "-m", "1G", "-display", "none", "-device", "loader,file=%s.img,addr=0x80000000,force-raw=on" % out, "-device", "loader,file=%s.rom,addr=0,force-raw=on" % out, "-no-reboot"]


if __name__ == "__main__":
    import argparse
    a = argparse.ArgumentParser()
    a.add_argument("-k", default=B + "fw10/kernelcache.macho")
    a.add_argument("-r")
    a.add_argument("-a", default="serial=3 debug=0x14e -v rd=md0 cs_enforcement_disable=1 amfi_get_out_of_my_way=1")
    a.add_argument("-t", type=float, default=30)
    a.add_argument("-o", default=B + "emu10")
    a.add_argument("-u", help="stop once the console shows this text")
    a.add_argument("rest", nargs="*")
    x = a.parse_args()
    q = [B + "qemu/qemu-system-arm"] + build(x.k, x.a, x.r, x.o) + ["-serial", "file:%s.serial" % x.o, "-monitor", "unix:%s.mon,server,nowait" % x.o, "-gdb", "unix:%s.gdb,server,nowait" % x.o] + x.rest
    p = subprocess.Popen(q, stderr=open(x.o + ".err", "w"))
    end = time.time() + x.t
    while p.poll() is None and time.time() < end:
        time.sleep(0.1)
        s = open(x.o + ".serial", "rb").read() if os.path.exists(x.o + ".serial") else b""
        if b"We are hanging here" in s or x.u and x.u.encode() in s:
            time.sleep(0.2)
            break
    print("exit %d" % p.returncode if p.returncode is not None else "stopped after %.1f s" % (x.t - end + time.time()))
    p.kill()
