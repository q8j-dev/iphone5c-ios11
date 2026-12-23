import sys

import cache
import capstone

c = cache.Cache("../build/cache11")
cs = capstone.Cs(capstone.CS_ARCH_ARM64, 0)
for a in sys.argv[1:]:
    va, _, n = a.partition("+")
    va, n = int(va, 16), int(n or "40", 16)
    o = c.off(va)
    for k in range(0, n, 4):
        i = next(cs.disasm(c.d[o + k:o + k + 4], va + k), None)
        print("%x %s" % (va + k, i.mnemonic + " " + i.op_str if i else "word " + c.d[o + k:o + k + 4][::-1].hex()))
    print()
