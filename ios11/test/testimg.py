import os
import struct
import subprocess
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../tools"))
import cache
import eh
import job
import numpy as np
import sigs

B = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../build/")
BASE = 0x1D0000000
DELTA = job.DELTA
LIBS = ["/usr/lib/libobjc.A.dylib", "/usr/lib/libSystem.B.dylib", "/usr/lib/libc++abi.dylib", "/usr/lib/libc++.1.dylib", "/usr/lib/libobjc-trampolines.dylib"]


def names(c):
    n = {}
    for m in c.images:
        if m.path in LIBS or m.path.startswith("/usr/lib/system/"):
            for k, v in c.exports(m).items():
                if v[0] != "re":
                    n.setdefault(k, v[1])
            for a, k in c.symbols(m):
                n.setdefault(k, a)
    m = c.bypath[LIBS[0]]
    for a, k in c.locals(m):
        n.setdefault(k, a)
    return n


def build(srcs, o=B + "objctest", flags=["-ffreestanding"]):
    objs = []
    for x in srcs:
        objs.append(o + "." + os.path.basename(x) + ".o")
        subprocess.check_call(["clang", "-target", "arm64-apple-ios11.0", "-Os", "-fno-objc-msgsend-selector-stubs", "-fno-stack-protector", "-fno-objc-arc", "-fexceptions", "-fobjc-exceptions", "-Wno-everything"] + flags + ["-c", x, "-o", objs[-1]])
    subprocess.check_call(["ld", "-dylib", "-arch", "arm64", "-platform_version", "ios", "11.0", "11.0", "-fixup_chains", "-undefined", "dynamic_lookup", "-install_name", "/test.dylib", "-no_uuid", "-L" + B, "-lSystem", "-o", o + ".dylib"] + objs, stderr=subprocess.DEVNULL)
    return o + ".dylib"


class Flat:
    def __init__(s, im):
        s.d = im

    def off(s, a):
        return a - BASE

    def u32(s, a):
        return struct.unpack_from("<I", s.d, a - BASE)[0]

    def ptr(s, a):
        v = struct.unpack_from("<Q", s.d, a - BASE)[0]
        return v + DELTA if v else 0


def flat(path, n):
    d = open(path, "rb").read()
    segs, sects, fx, fs, st = [], [], None, None, None
    q = 32
    for _ in range(struct.unpack_from("<I", d, 16)[0]):
        c, l = struct.unpack_from("<II", d, q)
        if c == 0x19:
            nm = d[q + 8:q + 24].rstrip(b"\0").decode()
            va, vs, fo, sz = struct.unpack_from("<4Q", d, q + 24)
            segs.append((nm, va, vs, fo, sz))
            for i in range(struct.unpack_from("<I", d, q + 64)[0]):
                r = q + 72 + 80 * i
                sects.append((d[r:r + 16].rstrip(b"\0").decode(),) + struct.unpack_from("<2Q", d, r + 32))
        elif c == 0x80000034:
            fx = struct.unpack_from("<II", d, q + 8)
        elif c == 0x26:
            fs = struct.unpack_from("<II", d, q + 8)
        elif c == 2:
            st = struct.unpack_from("<4I", d, q + 8)
        q += l
    im = bytearray(max(s[1] + s[2] for s in segs))
    for _, va, vs, fo, sz in segs:
        im[va:va + sz] = d[fo:fo + sz]
    struct.pack_into("<I", im, 12, 2)
    b = fx[0]
    _, so, io, sy, ic, fmt, _ = struct.unpack_from("<7I", d, b)
    imp = []
    for i in range(ic):
        x = struct.unpack_from("<I", d, b + io + 4 * i)[0]
        a = b + sy + (x >> 9)
        imp.append(d[a:d.index(b"\0", a)].decode())
    ptrs = {}
    for i in range(struct.unpack_from("<I", d, b + so)[0]):
        o = struct.unpack_from("<I", d, b + so + 4 + 4 * i)[0]
        if not o:
            continue
        o += b + so
        _, ps, pf, sf, _, pc = struct.unpack_from("<IHHQIH", d, o)
        assert pf in (2, 6)
        for p in range(pc):
            s = struct.unpack_from("<H", d, o + 22 + 2 * p)[0]
            if s == 0xFFFF:
                continue
            a = sf + p * ps + s
            while True:
                r = struct.unpack_from("<Q", im, a)[0]
                t = n[imp[r & 0xFFFFFF]] + (r >> 24 & 255) if r >> 63 else BASE + (r & 0xFFFFFFFFF)
                ptrs[a] = t
                struct.pack_into("<Q", im, a, t - DELTA)
                x = r >> 51 & 0xFFF
                if not x:
                    break
                a += 4 * x
    open(path + ".flat", "wb").write(im)
    t = [s for s in sects if s[0] == "__text"][0]
    a, fn = 0, []
    for x in job.uleb(d[fs[0]:fs[0] + fs[1]]):
        if not x:
            break
        a += x
        fn.append(a)
    sym = {}
    for i in range(st[1]):
        x, ty, _, _, v = struct.unpack_from("<IBBHQ", d, st[0] + 16 * i)
        if ty & 0xE == 0xE:
            sym[d[st[2] + x:d.index(b"\0", st[2] + x)].decode()] = v
    return im, sects, ptrs, fn, t, sym


def write(path, out, n, c, base=B + "objc.job"):
    im, sects, ptrs, fn, t, sym = flat(path, n)
    f = open(out, "w")
    known = {l.split()[1] for l in open(base) if l.startswith(("fn", "code"))}
    f.write(open(base).read())
    f.write("seg %x %x 0 %s\n" % (BASE, len(im), os.path.abspath(path + ".flat")))
    for a, b in zip(fn, fn[1:] + [t[1] + t[2]]):
        f.write("fn %x %x f\n" % (BASE + a, BASE + b))
    m = cache.Image()
    m.addr, m.sects = BASE, [("", s, BASE + a, z) for s, a, z in sects]
    for a, (l, q) in sorted(eh.table(Flat(im), m).items()):
        f.write("eh %x %x %x\n" % (a, l, q))
        if "%x" % q not in known:
            f.write("code %x\n" % q)
    for s, a, z in sects:
        if s == "__stubs":
            for k in range(z // 12):
                i0, i1, _ = struct.unpack_from("<3I", im, a + 12 * k)
                pg = (a + 12 * k & ~0xFFF) + ((((i0 >> 5 & 0x7FFFF) << 2 | i0 >> 29 & 3) ^ 0x100000) - 0x100000) * 4096
                v = ptrs[pg + (i1 >> 10 & 0xFFF) * 8]
                f.write("stub %x %x\n" % (BASE + a + 12 * k, v))
                if "%x" % v not in known:
                    f.write("code %x\n" % v)
        elif s == "__got":
            for k in range(z // 8):
                f.write("ptr %x %x\n" % (BASE + a + 8 * k, ptrs[a + 8 * k]))
    sg, imps = {}, []
    host = lambda x: x - (BASE - DELTA)
    word = lambda a: struct.unpack_from("<Q", im, a)[0]
    text = lambda a: im[host(a):im.index(b"\0", host(a))].decode()
    lists = []
    for s, a, z in sects:
        for k in range(z // 8 if s in ("__objc_classlist", "__objc_catlist") else 0):
            x = host(word(a + 8 * k))
            if s == "__objc_catlist":
                lists += [word(x + 16), word(x + 24)]
            else:
                lists += [word(host(word(y + 32) & ~7) + 32) for y in (x, host(word(x)))]
    for l in lists:
        if l:
            l = host(l)
            for k in range(struct.unpack_from("<I", im, l + 4)[0]):
                nm, ty, im_ = struct.unpack_from("<3Q", im, l + 8 + 24 * k)
                m, r = sigs.masks(text(ty))
                sg[text(nm)] = sg.get(text(nm), 0) | m
                imps.append((im_ + DELTA, m, r))
    t = np.dtype([("va", "<u8"), ("i", "<u4"), ("r", "<u4")])
    np.array(sorted(imps), t).tofile(out + ".imps")
    os.replace(out + ".imps", B + "testimps.bin")
    for s, a, z in sects:
        if s == "__objc_selrefs":
            for k in range(z // 8):
                n_ = text(word(a + 8 * k))
                if n_ in sg:
                    f.write("selref %x %x\n" % (BASE + a + 8 * k, sg[n_] | (1 << 2 * min(8, 2 + n_.count(":"))) - 1))
    f.close()
    return im, ptrs, sym
