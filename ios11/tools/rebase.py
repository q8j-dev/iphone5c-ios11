import struct
import sys

import cache
import numpy as np

DELTA = 0x170000000


def chains(c):
    d = c.d
    so = c.slide[0]
    a0, sz, fo, _, _ = c.maps[1]
    _, page, so1, c1, xo, xc, mask, add = struct.unpack_from("<6I2Q", d, so)
    sh = (mask & -mask).bit_length() - 1 - 2
    st = np.frombuffer(d, "<u2", c1, so + so1)
    ex = np.frombuffer(d, "<u2", xc, so + xo)
    p = []
    for i, s in enumerate(st.tolist()):
        if s & 0x8000:
            if s & 0x4000:
                continue
            j = s & 0x3FFF
            while True:
                e = int(ex[j])
                p.append(i * page + (e & 0x3FFF) * 4)
                j += 1
                if e & 0x8000:
                    break
        elif not s & 0x4000:
            p.append(i * page + s * 4)
    p = np.array(p, "i8")
    raw = np.frombuffer(d, "<u8", sz // 8, fo)
    b = np.frombuffer(d, "u1", sz, fo)
    A, V = [], []
    m = np.uint64(mask)
    while len(p):
        if (p & 7).any():
            r = np.array([struct.unpack_from("<Q", b, x)[0] for x in p.tolist()], "u8")
        else:
            r = raw[p // 8]
        v = r & ~m
        v = np.where(v != 0, v + np.uint64(add), v)
        A.append(p + a0)
        V.append(v)
        dl = ((r & m) >> np.uint64(sh)).astype("i8")
        p = (p + dl)[dl != 0]
    A, V = np.concatenate(A).astype("u8"), np.concatenate(V).astype("u8")
    o = np.argsort(A)
    return A[o], V[o]


if __name__ == "__main__":
    c = cache.Cache("../build/cache11")
    a, v = chains(c)
    np.save("../build/rebase11.npy", np.stack([a, v]))
    a0, sz, fo, _, _ = c.maps[1]
    d = np.frombuffer(c.d, "u1", sz, fo).copy()
    k = (a - np.uint64(a0)).astype("i8")
    n = np.where(v != 0, v - np.uint64(DELTA), v)
    if (k & 7).any():
        odd = (k & 7) != 0
        for x, y in zip(k[odd].tolist(), n[odd].tolist()):
            d[x:x + 8] = np.frombuffer(struct.pack("<Q", y), "u1")
        k, n = k[~odd], n[~odd]
    d.view("<u8")[k // 8] = n
    d.tofile("../build/data11")
    print(len(a), "pointers", [tuple(hex(x) for x in m[:3]) for m in c.maps])
