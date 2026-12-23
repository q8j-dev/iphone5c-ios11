import sys

import gdb

g = gdb.Gdb(sys.argv[1])
g.ask("?")
g.set(0, 0x80391FE3)
g.set(15, 0x80026D80)
p = int.from_bytes(bytes.fromhex(g.ask("p19")), "little")
g.set(25, p | 0x20)
print("cpsr %x" % p)
g.send("D")
