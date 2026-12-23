import cache
import numpy as np

ALL = (1 << 27) - 1
QUAL = set("rnNoORVAj")


class Bail(Exception):
    pass


def skip(s, i):
    while s[i] in QUAL:
        i += 1
    c = s[i]
    if c == "^":
        return skip(s, i + 1)
    if c in "{([":
        e = {"{": "}", "(": ")", "[": "]"}[c]
        d = 0
        q = False
        while True:
            x = s[i]
            if x == '"':
                q = not q
            elif not q:
                if x in "{([":
                    d += 1
                elif x in "})]":
                    d -= 1
                    if not d:
                        return i + 1
            i += 1
    if c == "b":
        i += 1
        while i < len(s) and s[i].isdigit():
            i += 1
        return i
    if c == "@":
        i += 1
        if i < len(s) and s[i] == "?":
            i += 1
            if i < len(s) and s[i] == "<":
                d = 0
                while True:
                    d += {"<": 1, ">": -1}.get(s[i], 0)
                    i += 1
                    if not d:
                        break
        elif i < len(s) and s[i] == '"':
            i = s.index('"', i + 1) + 1
        return i
    return i + 1


SZ = {"c": 1, "C": 1, "B": 1, "s": 2, "S": 2, "i": 4, "I": 4, "l": 4, "L": 4, "q": 8, "Q": 8, "@": 8, "#": 8, ":": 8, "*": 8, "^": 8, "f": 4, "d": 8, "D": 8, "?": 8, "t": 16, "T": 16}


def layout(s, i, off, out):
    while s[i] in QUAL:
        i += 1
    c = s[i]
    e = skip(s, i)
    if c == "{" or c == "(":
        j = i + 1
        while s[j] not in "=})":
            j += 1
        if s[j] != "=":
            raise Bail
        j += 1
        al, o, mx = 1, 0, 0
        sub = []
        while s[j] not in "})":
            if s[j] == '"':
                j = s.index('"', j + 1) + 1
                continue
            if s[j] == "b":
                raise Bail
            z, a, j2, part = layout(s, j, 0, None)
            al = max(al, a)
            if c == "{":
                o = (o + a - 1) & -a
                sub += [(o + x, t) for x, t in part]
                o += z
            else:
                sub += part
                mx = max(mx, z)
            j = j2
        o = max(o, mx)
        return (o + al - 1) & -al, al, e, sub
    if c == "[":
        j = i + 1
        while s[j].isdigit():
            j += 1
        n = int(s[i + 1:j] or 0)
        if s[j] == "]":
            raise Bail
        z, a, _, part = layout(s, j, 0, None)
        if n * len(part) > 64:
            return n * z, a, e, [(0, "x")]
        return n * z, a, e, [(k * z + x, t) for k in range(n) for x, t in part]
    if c == "v":
        return 0, 1, e, []
    if c not in SZ:
        raise Bail
    return SZ[c], SZ[c], e, [(0, c)]


def hfa(z, part):
    t = {x[1] for x in part}
    return len(t) == 1 and t <= {"f", "d", "D"} and 1 <= len(part) <= 4 and z == len(part) * SZ[next(iter(t))]


def masks(s):
    i = 0
    m, r = 1 << 18, 0
    z, a, i, part = layout(s, 0, 0, None)
    if hfa(z, part):
        r = ((1 << len(part)) - 1) << 4
    elif z > 16:
        m |= 3 << 16
    elif z:
        r = 1 if z <= 4 else 3 if z <= 8 else 15
    n = v = 0
    while True:
        while i < len(s) and (s[i].isdigit() or s[i] in "-+"):
            i += 1
        if i >= len(s):
            break
        z, a, i, part = layout(s, i, 0, None)
        if hfa(z, part):
            k = len(part)
            if v + k > 8:
                v = 8
            else:
                m |= ((1 << k) - 1) << 19 + v
                v += k
        elif z:
            if z > 16:
                z = 8
            k = (z + 7) // 8
            if a == 16:
                n = n + 1 & ~1
            if n + k > 8:
                n = 8
            else:
                b = 1 if z <= 4 else (1 << 2 * k) - 1
                m |= b << 2 * n
                n += k
    return m, r


def main():
    c = cache.Cache("../build/cache11")
    seen, imps, sels, bad = {}, {}, {}, 0

    def cstr(a):
        o = c.off(a)
        if o is None:
            raise Bail
        return c.d[o:c.d.find(b"\0", o)]

    lists = set()

    def mlist(a):
        nonlocal bad
        if not a or a in lists:
            return
        lists.add(a)
        n, es = c.u32(a + 4), c.u32(a) & 0xFFFC
        for k in range(n):
            q = a + 8 + k * es
            nm, ty, im = c.ptr(q), c.ptr(q + 8), c.ptr(q + 16)
            if ty not in seen:
                try:
                    seen[ty] = masks(cstr(ty).decode("latin1"))
                except (Bail, IndexError, ValueError, KeyError):
                    seen[ty] = (ALL, 255)
                    bad += 1
            m, r = seen[ty]
            if im:
                x = imps.get(im, (0, 0))
                imps[im] = (x[0] | m, x[1] | r)
            sels[nm] = sels.get(nm, 0) | m

    def cls(a):
        d = c.ptr(a + 32) & ~7
        mlist(c.ptr(d + 32))

    protos = set()

    def proto(p):
        if not p or p in protos:
            return
        protos.add(p)
        for o in (24, 32, 40, 48):
            mlist(c.ptr(p + o))

    for m in c.images:
        for g, s, a, z, *_ in m.sects:
            if s == "__objc_classlist":
                for k in range(z // 8):
                    x = c.ptr(a + 8 * k)
                    cls(x)
                    cls(c.ptr(x))
            elif s == "__objc_catlist":
                for k in range(z // 8):
                    x = c.ptr(a + 8 * k)
                    mlist(c.ptr(x + 16))
                    mlist(c.ptr(x + 24))
            elif s == "__objc_protolist":
                for k in range(z // 8):
                    proto(c.ptr(a + 8 * k))
    for a in sels:
        n = 2 + cstr(a).count(b":")
        sels[a] |= (1 << 2 * min(n, 8)) - 1
    t = np.dtype([("va", "<u8"), ("i", "<u4"), ("r", "<u4")])
    np.array(sorted((a, m, r) for a, (m, r) in imps.items()), t).tofile("../build/imps.bin")
    np.array(sorted((a, m, 255) for a, m in sels.items()), t).tofile("../build/sels.bin")
    print("methods", len(imps), "selectors", len(sels), "encodings", len(seen), "unparsed", bad)
    ex = {x[1] for m in c.images for x in c.exports(m).values() if x[0] == "fn"}
    np.array(sorted(ex), "u8").tofile("../build/exports.bin")
    print("exports", len(ex))
    va, v = np.load("../build/rebase11.npy")
    txt = c.maps[0]
    imp = set()
    skipr = []
    for m in c.images:
        for g, s, a, z, *_ in m.sects:
            if s in ("__got", "__la_symbol_ptr", "__objc_selrefs"):
                skipr.append((a, a + z))
    skipr.sort()
    b = np.array([x[0] for x in skipr], "u8")
    e = np.array([x[1] for x in skipr], "u8")
    k = np.searchsorted(b, va, "right") - 1
    ok = ~((k >= 0) & (va < e[np.maximum(k, 0)]))
    ml = []
    for a in lists:
        n, es = c.u32(a + 4), c.u32(a) & 0xFFFC
        ml += [a + 8 + j * es + 16 for j in range(n)]
    ok &= ~np.isin(va, np.array(ml, "u8"))
    ok &= (v >= txt[0]) & (v < txt[0] + txt[1])
    x = np.unique(v[ok])
    x.tofile("../build/dataptrs.bin")
    print("other pointers into text", len(x))


if __name__ == "__main__":
    main()
