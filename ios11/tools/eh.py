import struct
import sys

import cache


def dwarf_ptr(c, a, enc, d=None):
    if enc == 0xFF:
        return 0, a
    p, f = a, enc & 15
    if f == 1:
        v = s = 0
        while True:
            x = c.d[c.off(p)]
            p += 1
            v |= (x & 127) << s
            s += 7
            if x < 128:
                break
    else:
        n, k = {0: (8, "<Q"), 2: (2, "<H"), 3: (4, "<I"), 4: (8, "<Q"), 0xA: (2, "<h"), 0xB: (4, "<i"), 0xC: (8, "<q")}[f]
        v = struct.unpack_from(k, c.d, c.off(p))[0]
        p += n
    if not v:
        return 0, p
    if enc & 0x70 == 0x10:
        v += a
    if enc & 0x80:
        v = c.ptr(v)
    return v & 0xFFFFFFFFFFFFFFFF, p


def frames(c, sec):
    a, e = sec
    out, cie = {}, {}
    while a < e:
        n = c.u32(a)
        if not n:
            break
        s, q = a, a + 4
        a = q + n
        i = c.u32(q)
        if not i:
            o = c.off(q) + 5
            z = c.d.find(b"\0", o)
            aug = c.d[o:z].decode()
            p = q + 5 + len(aug) + 1
            for _ in range(3):
                _, p = dwarf_ptr(c, p, 1)
            pers = le = 0
            fe, le = 0, 0xFF
            if aug[:1] == "z":
                _, p = dwarf_ptr(c, p, 1)
                for ch in aug[1:]:
                    if ch == "P":
                        x = c.d[c.off(p)]
                        pers, p = dwarf_ptr(c, p + 1, x)
                    elif ch == "L":
                        le = c.d[c.off(p)]
                        p += 1
                    elif ch == "R":
                        fe = c.d[c.off(p)]
                        p += 1
            cie[s] = pers, fe, le
            continue
        pers, fe, le = cie[q - i]
        f, p = dwarf_ptr(c, q + 4, fe)
        _, p = dwarf_ptr(c, p, fe & 15)
        l, p = dwarf_ptr(c, p, 1)
        if le != 0xFF:
            v, _ = dwarf_ptr(c, p, le)
            if v:
                out[f] = v, pers
    return out


def table(c, m):
    s = {x[1]: (x[2], x[2] + x[3]) for x in m.sects}
    out = {}
    if "__eh_frame" in s:
        out.update(frames(c, s["__eh_frame"]))
    if "__unwind_info" not in s:
        return out
    b = s["__unwind_info"][0]
    _, _, _, po, pc, io, ic = struct.unpack_from("<7I", c.d, c.off(b))
    pers = [c.ptr(m.addr + c.u32(b + po + 4 * i)) for i in range(pc)]
    idx = [struct.unpack_from("<3I", c.d, c.off(b + io + 12 * i)) for i in range(ic)]
    enc = {}
    cm = struct.unpack_from("<2I", c.d, c.off(b + 4))
    com = struct.unpack_from("<%dI" % cm[1], c.d, c.off(b + cm[0]))
    for f, p, l in idx[:-1]:
        if not p:
            continue
        q = b + p
        k = c.u32(q)
        if k == 2:
            eo, en = struct.unpack_from("<2H", c.d, c.off(q + 4))
            for i in range(en):
                x = struct.unpack_from("<2I", c.d, c.off(q + eo + 8 * i))
                enc[x[0]] = x[1]
        elif k == 3:
            eo, en, zo, zn = struct.unpack_from("<4H", c.d, c.off(q + 4))
            loc = struct.unpack_from("<%dI" % zn, c.d, c.off(q + zo)) if zn else ()
            for x in struct.unpack_from("<%dI" % en, c.d, c.off(q + eo)):
                z = x >> 24
                enc[f + (x & 0xFFFFFF)] = com[z] if z < len(com) else loc[z - len(com)]
    if idx:
        for a in range(b + idx[0][2], b + idx[-1][2], 8):
            f, l = struct.unpack_from("<2I", c.d, c.off(a))
            e = enc.get(f, 0)
            k = e >> 28 & 3
            if k:
                out[m.addr + f] = m.addr + l, pers[k - 1]
    return out


if __name__ == "__main__":
    c = cache.Cache("../build/cache11")
    for p in sys.argv[1:]:
        t = table(c, c.bypath[p])
        ps = {}
        for l, q in t.values():
            ps[q] = ps.get(q, 0) + 1
        print(p, len(t), {hex(k): v for k, v in ps.items()})
