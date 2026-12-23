import struct
import sys

P = 0x4000


def up(x):
    return (x + P - 1) & -P


def name(s):
    return s.encode().ljust(16, b"\0")


def elf(path):
    d = open(path, "rb").read()
    e = struct.unpack_from("<16sHHIIIIIHHHHHH", d)
    segs = []
    for i in range(e[10]):
        t, off, va, _, fs, ms, fl, _ = struct.unpack_from("<8I", d, e[5] + i * e[9])
        if t == 1:
            segs.append((va, d[off:off + fs], ms, fl))
    return e[4], segs


def dylinker(path, out):
    entry, segs = elf(path)
    assert segs[0][0] >= P
    cmds = []
    blob = bytearray(P)
    first = True
    for va, b, ms, fl in segs:
        lo = va & -P
        hi = up(va + ms)
        n = up(va + len(b)) - lo if b else 0
        prot = 5 if fl & 1 else 3 if fl & 2 else 1
        off = len(blob)
        blob += bytes(va - lo) + b
        blob += bytes(-len(blob) & (P - 1))
        fsize = len(blob) - off
        if first:
            assert lo == P and fl & 1, "first segment has to be code at 0x4000"
            lo, off, fsize = 0, 0, len(blob)
            first = False
        cmds.append(struct.pack("<2I16s8I", 1, 56, name("__TEXT" if off == 0 else "__D%d" % len(cmds)), lo, hi - lo, off, fsize, prot, prot, 0, 0))
        top = hi
    cmds.append(struct.pack("<2I16s8I", 1, 56, name("__LINKEDIT"), top, P, len(blob), 16, 1, 1, 0, 0))
    cmds.append(struct.pack("<6I", 2, 24, len(blob), 0, len(blob), 16))
    blob += bytes(16)
    s = b"/usr/lib/dyld\0"
    s += bytes(-len(s) & 3)
    cmds.append(struct.pack("<3I", 0xF, 12 + len(s), 12) + s)
    cmds.append(struct.pack("<2I16s", 0x1B, 24, b"translated ios11"))
    r = [0] * 17
    r[15] = entry & ~1
    r[16] = 0x20 if entry & 1 else 0
    cmds.append(struct.pack("<4I17I", 5, 16 + 68, 1, 17, *r))
    c = b"".join(cmds)
    blob[:28] = struct.pack("<7I", 0xFEEDFACE, 12, 11, 7, len(cmds), len(c), 0x85)
    blob[28:28 + len(c)] = c
    open(out, "wb").write(blob)


def stub(out):
    blob = bytearray(P)
    blob[0x1000:0x1004] = struct.pack("<2H", 0x2000, 0x4770)
    cmds = [struct.pack("<2I16s8I", 1, 56, name("__PAGEZERO"), 0, P, 0, 0, 0, 0, 0, 0)]
    cmds.append(struct.pack("<2I16s8I", 1, 56, name("__TEXT"), P, P, 0, P, 5, 5, 0, 0))
    cmds.append(struct.pack("<2I16s8I", 1, 56, name("__LINKEDIT"), 2 * P, P, P, 16, 1, 1, 0, 0))
    cmds.append(struct.pack("<6I", 2, 24, P, 0, P, 16))
    blob += bytes(16)
    s = b"/usr/lib/dyld\0\0\0"
    cmds.append(struct.pack("<3I", 0xE, 12 + len(s), 12) + s)
    cmds.append(struct.pack("<2I16s", 0x1B, 24, b"first program  ."))
    cmds.append(struct.pack("<2IQQ", 0x80000028, 24, 0x1000, 0))
    c = b"".join(cmds)
    blob[:28] = struct.pack("<7I", 0xFEEDFACE, 12, 11, 2, len(cmds), len(c), 0x200085)
    blob[28:28 + len(c)] = c
    open(out, "wb").write(blob)


if sys.argv[1] == "stub":
    stub(sys.argv[2])
else:
    dylinker(sys.argv[1], sys.argv[2])
