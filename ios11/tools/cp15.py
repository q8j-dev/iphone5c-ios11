import collections
import struct

import kc

A = ("../build/fw10/kernelcache.macho", "../build/xnu/obj/RELEASE_ARM_S5L8950X/mach.release.s5l8950x.unstripped")


def scan(p):
    d = open(p, "rb").read()
    m = kc.MachO(d)
    out = collections.defaultdict(list)
    for g, s, a, z, o, *_ in m.sects:
        if g not in ("__TEXT", "__TEXT_EXEC") or s != "__text":
            continue
        for q in range(0, z - 3, 2):
            for t in (0, 1):
                if t == 0 and q & 3:
                    continue
                w = struct.unpack_from("<I", d, o + q)[0] if t == 0 else struct.unpack_from("<H", d, o + q)[0] << 16 | struct.unpack_from("<H", d, o + q + 2)[0]
                if w >> 28 != 14 or w >> 8 & 15 != 15 or w >> 24 & 15 != 14 or not w & 16:
                    continue
                k = ("mrc" if w >> 20 & 1 else "mcr", w >> 21 & 7, w >> 16 & 15, w & 15, w >> 5 & 7)
                if k[2] in (0, 1, 2, 3, 5, 6, 7, 8, 9, 10, 12, 13, 14, 15) and w >> 12 & 15 < 15:
                    out[k].append((a + q, t))
    return out


o, n = map(scan, A)
for k in sorted(set(o) | set(n), key=lambda k: k[1:] + k[:1]):
    if bool(o.get(k)) != bool(n.get(k)):
        print("%s p15,%d,c%d,c%d,%d" % k, "old", [hex(x[0]) for x in o.get(k, [])[:5]], "new", [hex(x[0]) for x in n.get(k, [])[:5]])
