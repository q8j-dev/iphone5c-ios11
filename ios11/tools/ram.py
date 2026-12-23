import json

import cache

a = cache.Cache("../build/cache11")
b = cache.Cache("../build/mnt10/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s")
S = json.load(open("../build/closure.json"))


def classes(c):
    out = {}
    w = 8 if c.is64 else 4
    rd = c.ptr
    for m in c.images:
        for g, s, ad, z, *_ in m.sects:
            if s != "__objc_classlist":
                continue
            for i in range(z // w):
                k = rd(ad + w * i)
                try:
                    ro = rd(k + 4 * w) & ~7 if c.is64 else rd(k + 16) & ~3
                    sz = c.u32(ro + 8)
                    np = rd(ro + (24 if c.is64 else 16))
                    n = c.d[c.off(np):c.off(np) + 200].split(b"\0")[0].decode()
                    out[n] = (sz, m.path)
                except Exception:
                    pass
    return out


x, y = classes(a), classes(b)
both = set(x) & set(y)
print("classes ios 11", len(x), "10.3.3", len(y), "both", len(both))
r = [(x[n][0], y[n][0]) for n in both]
print("instance bytes in both: ios 11", sum(q[0] for q in r), "10.3.3", sum(q[1] for q in r), "ratio %.2f" % (sum(q[0] for q in r) / sum(q[1] for q in r)))
v = sorted(q[0] / max(q[1], 4) for q in r)
print("median ratio %.2f p90 %.2f" % (v[len(v) // 2], v[len(v) * 9 // 10]))

for e, v in S.items():
    import collections
    k = collections.Counter()
    for p in v:
        for g in a.bypath[p].segs:
            k[g[0]] += g[2]
    n = collections.Counter()
    for p in v:
        for g, s, ad, z, *_ in a.bypath[p].sects:
            if s == "__objc_data":
                n["objc_data"] += z
            if s in ("__bss", "__common"):
                n["zero"] += z
    print("%-14s writable %5.1f MB (DATA %.1f, DIRTY %.1f; class objects %.1f, zero fill %.1f) const data %.1f MB" % (e.split("/")[-1], (k["__DATA"] + k["__DATA_DIRTY"]) / 1e6, k["__DATA"] / 1e6, k["__DATA_DIRTY"] / 1e6, n["objc_data"] / 1e6, n["zero"] / 1e6, k["__DATA_CONST"] / 1e6))
