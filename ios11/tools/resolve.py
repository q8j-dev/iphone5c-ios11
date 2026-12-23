import ctypes
import json
import mmap
import struct

import cache
import unicorn as U
from unicorn import arm64_const as A6

COMM = 0xFFFFFFF0001FC000


def commpage():
    b = bytearray(0x4000)
    b[:16] = b"commpage 64-bit\0"
    struct.pack_into("<H", b, 0x1E, 3)
    struct.pack_into("<I", b, 0x20, 0x20 | 0x80 | 0x100 | 0x200 | 0x400 | 0x1000 | 0x2000 | 2 << 16)
    b[0x24], b[0x25] = 12, 14
    struct.pack_into("<H", b, 0x26, 64)
    struct.pack_into("<I", b, 0x2C, 1000)
    b[0x34] = b[0x35] = b[0x36] = 2
    b[0x37] = 12
    struct.pack_into("<Q", b, 0x38, 1 << 30)
    struct.pack_into("<I", b, 0x80, 0x37A09642)
    return bytes(b)


def stubs(c, m):
    for s in m.sects:
        if s[1] == "__stubs" and s[7] == 12:
            for a in range(s[2], s[2] + s[3], 12):
                i0, i1 = struct.unpack_from("<2I", c.d, c.off(a))
                pg = (a & ~0xFFF) + ((((i0 >> 5 & 0x7FFFF) << 2 | i0 >> 29 & 3) ^ 0x100000) - 0x100000) * 4096
                yield a, pg + (i1 >> 10 & 0xFFF) * 8


def main():
    c = cache.Cache("../build/cache11")
    helper = [(s[2], s[2] + s[3]) for m in c.images for s in m.sects if s[1] == "__stub_helper"]
    todo = {}
    for m in c.images:
        h = [(s[2], s[2] + s[3]) for s in m.sects if s[1] == "__stub_helper"]
        for _, slot in stubs(c, m):
            v = c.ptr(slot)
            if any(a <= v < b for a, b in h):
                todo[slot] = v
    f = open("../build/cache11", "rb")
    uc = U.Uc(U.UC_ARCH_ARM64, U.UC_MODE_ARM)
    keep = []
    for a, s, o, _, _ in c.maps[:2]:
        k = mmap.mmap(f.fileno(), s, flags=mmap.MAP_PRIVATE, prot=3, offset=o)
        keep.append(k)
        uc.mem_map_ptr(a, s, 7, ctypes.addressof(ctypes.c_char.from_buffer(k)))
    uc.mem_map(COMM, 0x4000)
    uc.mem_write(COMM, commpage())
    uc.mem_map(0x10000, 0x10000)
    uc.reg_write(A6.UC_ARM64_REG_CPACR_EL1, 3 << 20)
    out, bad = {}, []
    for slot, v in sorted(todo.items()):
        got = []
        h = uc.hook_add(U.UC_HOOK_MEM_WRITE, lambda u, t, a, z, x, _: (got.append(x), u.emu_stop()) if a == slot else None, begin=slot, end=slot + 7)
        uc.reg_write(A6.UC_ARM64_REG_SP, 0x1F000)
        try:
            uc.emu_start(v, 0, count=20000)
        except U.UcError as e:
            err = e
        uc.hook_del(h)
        if got:
            out[slot] = got[0] & 0xFFFFFFFFFFFFFFFF
        else:
            bad.append((hex(slot), hex(v), hex(uc.reg_read(A6.UC_ARM64_REG_PC)), str(err)))
    json.dump({"%x" % k: v for k, v in out.items()}, open("../build/resolved.json", "w"))
    print("resolved", len(out), "of", len(todo), bad[:5])


if __name__ == "__main__":
    main()
