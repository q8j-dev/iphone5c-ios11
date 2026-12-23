import json
import os
import struct
import sys

import cache
import eh
import resolve
import numpy as np

DELTA = 0x170000000


JMP = {"_setjmp": "G_setjmp", "__setjmp": "G_setjmp_bare", "_sigsetjmp": "G_sigsetjmp", "_longjmp": "G_longjmp", "__longjmp": "G_longjmp_bare", "_siglongjmp": "G_siglongjmp"}


def starts(d, off, segva):
    n = struct.unpack_from("<I", d, off + 16)[0]
    q = off + 32
    for _ in range(n):
        c, l = struct.unpack_from("<II", d, q)
        if c == 0x26:
            return struct.unpack_from("<II", d, q + 8)
        q += l
    return None


def uleb(b):
    out, r, s = [], 0, 0
    for x in b:
        r |= (x & 127) << s
        s += 7
        if x < 128:
            out.append(r)
            r = s = 0
    return out


def functions(d, off, m, base=0):
    fs = starts(d, off, m.addr)
    a, out = m.addr, []
    for x in uleb(d[base + fs[0]:base + fs[0] + fs[1]]):
        if not x:
            break
        a += x
        out.append(a)
    t = [(s[2], s[2] + s[3]) for s in m.sects if s[1] == "__text"][0]
    out = [x for x in out if t[0] <= x < t[1]]
    return out, t


def refs(d, o, t):
    w = np.frombuffer(d, "<i4", (t[1] - t[0]) // 4, o)
    u = w.view("<u4")
    i = np.nonzero((u & 0x7C000000) == 0x14000000)[0]
    x = ((w[i].astype(np.int64) & 0x3FFFFFF) ^ 0x2000000) - 0x2000000
    return set((t[0] + 4 * i + 4 * x).tolist())


def fixed(c):
    over = {int(k, 16): v for k, v in json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../build/resolved.json"))).items()}
    raw = c.ptr
    thru = {}
    for m in c.images:
        st = dict(resolve.stubs(c, m))
        if any(x in over for x in st.values()):
            thru.update(st)

    def ptr(a):
        v = over.get(a) or raw(a)
        while v in thru:
            v = over.get(thru[v]) or raw(thru[v])
        return v

    c.over, c.thru, c.raw, c.ptr = over, {a: ptr(s) for a, s in thru.items()}, raw, ptr
    return c


def closure(c, roots, skip=()):
    seen, st = [], list(roots)
    while st:
        p = st.pop()
        if p in seen or p not in c.bypath or p in skip:
            continue
        seen.append(p)
        st += [d for _, d in c.bypath[p].deps]
    return seen


def make(c, path, out, images, extra=()):
    f = open(out, "w")
    f.write("delta %x\n" % DELTA)
    for a, s, o, _, _ in c.maps[:2]:
        f.write("seg %x %x %x %s\n" % (a, s, o, os.path.abspath(path)))
    ext, own, st = set(), set(), set()
    for p in images:
        m = c.bypath[p]
        fn, t = functions(c.d, c.off(m.addr), m)
        own |= set(fn)
        for a, b in zip(fn, fn[1:] + [t[1]]):
            f.write("fn %x %x f\n" % (a, b))
        for a, (l, q) in sorted(eh.table(c, m).items()):
            f.write("eh %x %x %x\n" % (a, l, q))
            ext.add(q)
        ext |= {x for x in refs(c.d, c.off(t[0]), t) if not t[0] <= x < t[1]}
        for g, s, a, z, *_ in m.sects:
            if s == "__stubs":
                for k in range(z // 12):
                    i0, i1, _ = struct.unpack_from("<3I", c.d, c.off(a + 12 * k))
                    pg = (a + 12 * k & ~0xFFF) + ((((i0 >> 5 & 0x7FFFF) << 2 | i0 >> 29 & 3) ^ 0x100000) - 0x100000) * 4096
                    v = c.ptr(pg + (i1 >> 10 & 0xFFF) * 8)
                    f.write("stub %x %x\n" % (a + 12 * k, v))
                    st.add(a + 12 * k)
                    ext.discard(a + 12 * k)
                    ext.add(v)
            if (s in ("__got", "__la_symbol_ptr") and g == "__DATA_CONST") or s in ("__objc_selrefs", "__objc_classrefs", "__objc_superrefs"):
                for k in range(z // 8):
                    f.write("ptr %x %x\n" % (a + 8 * k, c.ptr(a + 8 * k)))
    for k, v in c.exports(c.bypath["/usr/lib/libobjc.A.dylib"]).items():
        if k.startswith("_objc_msgSend"):
            f.write("msg %x\n" % v[1])
    p = "/usr/lib/system/libsystem_platform.dylib"
    if p in images:
        for a, k in sorted(set(c.symbols(c.bypath[p]))):
            if k in JMP:
                f.write("special %x %s\n" % (a, "twice" if "set" in k else "native"))
    for x in sorted(ext - own - st):
        if c.maps[0][0] <= x < c.maps[0][0] + c.maps[0][1]:
            f.write("code %x\n" % x)
    f.close()


if __name__ == "__main__":
    c = fixed(cache.Cache("../build/cache11"))
    im = sys.argv[2:]
    if im[0] == "+":
        im = closure(c, im[1:], ("/usr/lib/system/libdyld.dylib", "/usr/lib/system/libunwind.dylib"))
    if im[0].startswith("@"):
        im = [p for k, v in json.load(open("../build/closure.json")).items() if k.endswith(im[0][1:]) for p in v if p in c.bypath]
    make(c, "../build/cache11", sys.argv[1], im)
