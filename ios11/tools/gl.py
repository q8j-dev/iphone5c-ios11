import collections
import re
import struct

import cache

a = cache.Cache("../build/cache11")
b = cache.Cache("../build/mnt10/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7s")
QC = "/System/Library/Frameworks/QuartzCore.framework/QuartzCore"
GL = "/System/Library/Frameworks/OpenGLES.framework/OpenGLES"


def used(c, img, lib):
    ex = {}
    for p, m in c.bypath.items():
        if "OpenGLES" in p or "GLES" in p or "GLEngine" in p:
            for n, v in c.exports(m).items():
                if v[0] != "re":
                    ex[v[1] & ~1] = n
    m = c.bypath[img]
    hit = collections.Counter()
    for g, s, ad, z, *_ in m.sects:
        if g.startswith("__DATA") and s in ("__la_symbol_ptr", "__got", "__auth_got", "__nl_symbol_ptr"):
            w = 8 if c.is64 else 4
            for i in range(z // w):
                v = (c.u64(ad + 8 * i) & 0xFFFFFFFFF) if c.is64 else c.u32(ad + 4 * i)
                for q in (v, v + 0x180000000 if c.is64 else v):
                    if q & ~1 in ex:
                        hit[ex[q & ~1]] += 1
    return set(hit), ex


ua, ea = used(a, QC, GL)
ub, eb = used(b, QC, GL)
have = set(eb.values())
print("ios 11 QuartzCore imports from OpenGLES:", len(ua), "also imported by 10.3.3's:", len(ua & ub), "missing from 10.3.3 OpenGLES:", sorted(ua - have))
print("new vs 10.3.3 QuartzCore:", sorted(ua - ub))
for t, c in (("11", a), ("10", b)):
    m = c.bypath[QC]
    s = b"".join(c.d[c.off(x[2]):c.off(x[2]) + x[3]] for x in m.sects if x[1] in ("__cstring", "__const") and x[0].startswith("__TEXT"))
    v = [q.decode() for q in re.findall(rb"[\x20-\x7e\n\t]{6,}", s)]
    print(t, "GL extension names", sorted({q for q in v if q.startswith("GL_")}))
    print(t, "shader text", [q[:90] for q in v if "#version" in q or "gl_Position" in q or "gl_FragColor" in q][:6], "env", sorted({q for q in v if re.match(r"CA_[A-Z_]+$", q)})[:80])
