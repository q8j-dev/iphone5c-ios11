import bisect
import mmap
import struct

import numpy as np


class Image:
    __slots__ = ("addr", "path", "segs", "sects", "deps", "exp", "sym", "dsym", "uuid", "ilocal")


class Cache:
    def __init__(self, p):
        f = open(p, "rb")
        self.d = mmap.mmap(f.fileno(), 0, prot=mmap.PROT_READ)
        d = self.d
        self.magic = d[:16].rstrip(b"\0").decode()
        self.is64 = "arm64" in self.magic
        mo, mc, io, ic = struct.unpack_from("<4I", d, 16)
        self.maps = [struct.unpack_from("<3Q2I", d, mo + 32 * i) for i in range(mc)]
        self.slide = struct.unpack_from("<2Q", d, 0x38)
        self.local = struct.unpack_from("<2Q", d, 0x48)
        self.images, self.bypath = [], {}
        for i in range(ic):
            a, _, _, po, _ = struct.unpack_from("<3Q2I", d, io + 32 * i)
            m = Image()
            m.addr = a
            m.path = d[po:d.find(b"\0", po)].decode()
            self.parse(m)
            self.images.append(m)
            self.bypath[m.path] = m
        self._idx = None
        q = self.slide[0]
        self.pm, self.pa = (1 << 64) - 1, 0
        if q and struct.unpack_from("<I", d, q)[0] == 2:
            mk, self.pa = struct.unpack_from("<2Q", d, q + 24)
            self.pm = ~mk & ((1 << 64 if self.is64 else 1 << 32) - 1)

    def ptr(self, va):
        v = (self.u64(va) if self.is64 else self.u32(va)) & self.pm
        return v + self.pa if v else 0

    def off(self, va):
        for a, s, o, _, _ in self.maps:
            if a <= va < a + s:
                return o + va - a
        return None

    def u32(self, va):
        return struct.unpack_from("<I", self.d, self.off(va))[0]

    def u64(self, va):
        return struct.unpack_from("<Q", self.d, self.off(va))[0]

    def parse(self, m, d=None, base=None):
        d = d or self.d
        o = self.off(m.addr) if base is None else base
        w = struct.unpack_from("<I", d, o)[0] == 0xFEEDFACF
        n = struct.unpack_from("<I", d, o + 16)[0]
        q = o + (32 if w else 28)
        m.segs, m.sects, m.deps, m.exp, m.sym, m.dsym, m.uuid = [], [], [], None, None, None, None
        for _ in range(n):
            c, l = struct.unpack_from("<II", d, q)
            if c in (1, 0x19):
                t, h = ("<4Q", 72) if w else ("<4I", 56)
                nm = d[q + 8:q + 24].rstrip(b"\0").decode()
                m.segs.append((nm,) + struct.unpack_from(t, d, q + 24))
                ns = struct.unpack_from("<I", d, q + h - 8)[0]
                for i in range(ns):
                    r = q + h + i * (80 if w else 68)
                    s = d[r:r + 16].rstrip(b"\0").decode()
                    a, z = struct.unpack_from("<2Q" if w else "<2I", d, r + 32)
                    x = struct.unpack_from("<7I", d, r + (48 if w else 40))
                    m.sects.append((nm, s, a, z, x[0], x[4], x[5], x[6]))
            elif c & 0x7FFFFFFF in (0xC, 0x18, 0x1F, 0x23) or c == 0x8000001F:
                no = struct.unpack_from("<I", d, q + 8)[0]
                m.deps.append((c, d[q + no:q + l].split(b"\0")[0].decode()))
            elif c == 2:
                m.sym = struct.unpack_from("<4I", d, q + 8)
            elif c == 0xB:
                m.dsym = struct.unpack_from("<18I", d, q + 8)
            elif c in (0x22, 0x80000022):
                m.exp = struct.unpack_from("<2I", d, q + 40)
            elif c == 0x1B:
                m.uuid = d[q + 8:q + 24].hex()
            q += l
        return m

    def exports(self, m):
        if not m.exp or not m.exp[1]:
            return {}
        d, b, n = self.d, m.exp[0], m.exp[1]
        out, st = {}, [(0, b"")]

        def ul(p):
            r = s = 0
            while True:
                x = d[p]
                p += 1
                r |= (x & 127) << s
                s += 7
                if x < 128:
                    return r, p

        while st:
            o, pre = st.pop()
            p = b + o
            t, p = ul(p)
            if t:
                fl, q = ul(p)
                if fl & 8:
                    od, q = ul(q)
                    out[pre.decode("latin1")] = ("re", od, d[q:d.find(b"\0", q)].decode("latin1"))
                else:
                    a, q = ul(q)
                    r = None
                    if fl & 16:
                        r, q = ul(q)
                    out[pre.decode("latin1")] = ("abs" if fl & 3 == 2 else "tlv" if fl & 3 == 1 else "fn", a if fl & 3 == 2 else m.addr + a, fl)
            p += t
            for _ in range(d[p]) if True else ():
                if _ == 0:
                    p += 1
                e = d.find(b"\0", p)
                s = d[p:e]
                c, p = ul(e + 1)
                st.append((c, pre + s))
        return out

    def symbols(self, m, exp_only=False):
        if not m.sym:
            return []
        so, n, st, _ = m.sym
        out, k = [], 16 if self.is64 else 12
        for i in range(n):
            x, t, s, desc, v = struct.unpack_from("<IBBHQ" if self.is64 else "<IBBHI", self.d, so + k * i)
            if t & 0xE0 or not t & 0xE:
                continue
            out.append((v, self.d[st + x:self.d.find(b"\0", st + x)].decode("latin1")))
        return out

    def locals(self, m):
        lo, _ = self.local
        if not lo:
            return []
        no, nc, so, sc, eo, ec = struct.unpack_from("<6I", self.d, lo)
        want = m.addr - self.maps[0][0]
        for i in range(ec):
            a, s, c = struct.unpack_from("<3I", self.d, lo + eo + 12 * i)
            if a == want:
                break
        else:
            return []
        k, out = 16 if self.is64 else 12, []
        for j in range(s, s + c):
            x, t, sec, desc, v = struct.unpack_from("<IBBHQ" if self.is64 else "<IBBHI", self.d, lo + no + k * j)
            e = self.d.find(b"\0", lo + so + x)
            out.append((v, self.d[lo + so + x:e].decode("latin1")))
        return out

    def image_at(self, va):
        if self._idx is None:
            self._idx = sorted((s[1], s[1] + s[2], m, s[0]) for m in self.images for s in m.segs if s[0] != "__LINKEDIT")
            self._k = [x[0] for x in self._idx]
        i = bisect.bisect_right(self._k, va) - 1
        if i >= 0 and self._idx[i][0] <= va < self._idx[i][1]:
            return self._idx[i][2], self._idx[i][3]
        return None

    def rebases(self):
        so, _ = self.slide
        d = self.d
        v = struct.unpack_from("<I", d, so)[0]
        a0, sz, fo, _, _ = self.maps[1]
        res = []
        if v == 2:
            _, page, so1, c1, xo, xc, mask, add = struct.unpack_from("<6I2Q", d, so)
            sh = (mask & -mask).bit_length() - 1 - 2
            starts = np.frombuffer(d, "<u2", c1, so + so1)
            extra = np.frombuffer(d, "<u2", xc, so + xo)
            for i, s in enumerate(starts):
                s = int(s)
                if s == 0xFFFF:
                    continue
                chains = [s]
                if s & 0x8000 and s != 0x4000:
                    chains, j = [], s & 0x3FFF
                    while True:
                        e = int(extra[j])
                        chains.append(e & 0x3FFF)
                        j += 1
                        if e & 0x8000:
                            break
                elif s & 0x4000:
                    continue
                for c in chains:
                    o = c * 4
                    while True:
                        p = i * page + o
                        r = struct.unpack_from("<Q", d, fo + p)[0]
                        dl = (r & mask) >> sh
                        x = r & ~mask & 0xFFFFFFFFFFFFFFFF
                        if x:
                            x += add
                        res.append((a0 + p, x))
                        if not dl:
                            break
                        o += dl
        return v, res


if __name__ == "__main__":
    import sys
    c = Cache(sys.argv[1])
    print(c.magic, len(c.images), [tuple(hex(x) for x in m) for m in c.maps])
