import struct
import sys

import kc
from capstone import CS_ARCH_ARM, CS_MODE_ARM, CS_MODE_THUMB, Cs

d = open("../build/fw10/kernelcache.macho", "rb").read()
m = kc.MachO(d)
BASE, SIZE = 0x80001000, 4001792


def movpairs():
    regs = {}
    o = 0
    while o < SIZE - 4:
        a, b = struct.unpack_from("<HH", d, o)
        if (a & 0xFBF0) in (0xF240, 0xF2C0) and not b & 0x8000:
            v = ((a & 15) << 12) | ((a >> 10 & 1) << 11) | ((b >> 12 & 7) << 8) | (b & 255)
            r = b >> 8 & 15
            if a & 0x80:
                if r in regs and o - regs[r][1] < 64:
                    yield regs[r][1], o, r, regs[r][0] | v << 16
            else:
                regs[r] = (v, o)
            o += 4
            continue
        if a == 0x4478 | (a & 7) and (a & 0xFF78) == 0x4478:
            pass
        o += 2


def xrefs(targets):
    out = []
    for lo, hi, r, v in movpairs():
        if v in targets:
            out.append((BASE + lo, r, v, "abs"))
            continue
        for q in range(hi + 4, min(hi + 80, SIZE - 2), 2):
            h = struct.unpack_from("<H", d, q)[0]
            if h & 0xFF78 == 0x4478 and (h & 7 | h >> 4 & 8) == r:
                w = (v + BASE + q + 4) & 0xFFFFFFFF
                if w in targets:
                    out.append((BASE + lo, r, w, "pc"))
                break
    return out


def dis(va, n, thumb=True):
    c = Cs(CS_ARCH_ARM, CS_MODE_THUMB if thumb else CS_MODE_ARM)
    c.skipdata = True
    o = va - BASE
    for i in c.disasm(d[o:o + n], va):
        print(hex(i.address), i.mnemonic, i.op_str)


if __name__ == "__main__":
    if sys.argv[1] == "x":
        for x in xrefs({int(a, 16) for a in sys.argv[2:]}):
            print(hex(x[0]), x[1], hex(x[2]), x[3])
    else:
        dis(int(sys.argv[2], 16), int(sys.argv[3], 0), sys.argv[1] == "t")
