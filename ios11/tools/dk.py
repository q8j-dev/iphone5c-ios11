import struct
import sys

import kc
from capstone import CS_ARCH_ARM, CS_MODE_ARM, CS_MODE_THUMB, Cs

d = open(__file__.rsplit("/", 1)[0] + "/../build/fw10/kernelcache.macho", "rb").read()
m = kc.MachO(d)


def off(va):
    for n, a, vs, fo, fs in m.segs:
        if a <= va < a + fs:
            return fo + va - a


def text(va):
    o = off(va)
    if o is None:
        return None
    s = d[o:o + 90].split(b"\0")[0]
    if len(s) > 3 and all(32 <= c < 127 or c in (9, 10) for c in s):
        return s.decode()


def word(va):
    o = off(va)
    return struct.unpack_from("<I", d, o)[0] if o is not None else None


def dis(va, n, thumb=True):
    c = Cs(CS_ARCH_ARM, CS_MODE_THUMB if thumb else CS_MODE_ARM)
    c.skipdata = True
    o = off(va)
    regs = {}
    for i in c.disasm(d[o:o + n], va):
        note = ""
        p = i.op_str.split(", ")
        if i.mnemonic == "movw":
            regs[p[0]] = int(p[1][1:], 0)
        elif i.mnemonic == "movt" and p[0] in regs:
            regs[p[0]] = regs[p[0]] & 0xFFFF | int(p[1][1:], 0) << 16
        elif i.mnemonic.startswith("ldr") and p[1].startswith("[pc"):
            v = word((i.address + 4 & ~3) + int(p[2].strip("#]"), 0))
            regs[p[0]] = v or 0
        elif i.mnemonic == "add" and p[-1] == "pc" and p[0] in regs:
            a = regs[p[0]] = regs[p[0]] + i.address + 4 & 0xFFFFFFFF
            note = " ; %x %r" % (a, text(a) or (word(a) is not None and hex(word(a))))
        elif p[0] in regs and not i.mnemonic.startswith(("str", "cmp", "b")):
            regs.pop(p[0], None)
        print("%x %s %s%s" % (i.address, i.mnemonic, i.op_str, note))


if __name__ == "__main__":
    for a in sys.argv[1:]:
        a, n = a.split("+")
        print("==", a)
        dis(int(a, 16), int(n, 16))
