import json
import struct
import sys
from unicorn import *
from unicorn.arm_const import *
import kc


def run(kernel, by, names, mods, img):
    ctor = {names[n] & ~1 for n in names if n in ("__ZN11OSMetaClassC2EPKcPKS_j", "__ZN11OSMetaClassC1EPKcPKS_j")}
    uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    uc.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A15)
    uc.mem_map(0x80000000, 0x2000000)
    for s in kernel.segs:
        if s[4]:
            uc.mem_write(s[1], kernel.d[s[3]:s[3] + s[4]])
    uc.mem_map(0x10000000, 0x100000)
    STOP = 0x10000000
    uc.mem_write(STOP, b"\xfe\xff\xff\xea" * 4)
    got = {}
    cur = [None]

    def cstr(p):
        return bytes(uc.mem_read(p, 128)).split(b"\0")[0].decode("latin1")

    def hook(u, addr, size, ud):
        if addr in ctor:
            r = [u.reg_read(x) for x in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)]
            got[r[0]] = (cstr(r[1]), r[2], r[3], cur[0])
            u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))
        elif not cur[1] <= addr < cur[2] and addr != STOP:
            u.reg_write(UC_ARM_REG_R0, 0)
            u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))

    def page(u, access, addr, size, value, ud):
        try:
            u.mem_map(addr & ~0xFFF, 0x2000)
        except UcError:
            u.mem_map(addr & ~0xFFF, 0x1000)
        return True

    uc.hook_add(UC_HOOK_MEM_READ_UNMAPPED | UC_HOOK_MEM_WRITE_UNMAPPED, page)
    fails = 0
    for name, lo, hi, inits in mods:
        cur[:] = [name, lo, hi]
        uc.hook_del
        h = uc.hook_add(UC_HOOK_CODE, hook)
        for f in inits:
            uc.reg_write(UC_ARM_REG_CPSR, 0x1D3)
            uc.reg_write(UC_ARM_REG_SP, 0x10080000)
            uc.reg_write(UC_ARM_REG_LR, STOP)
            try:
                uc.emu_start(f, STOP, count=200000)
            except UcError as e:
                fails += 1
                print("  stopped:", name, hex(f), "at", hex(uc.reg_read(UC_ARM_REG_PC)), e)
        uc.hook_del(h)
    return got, fails


def inits(x, d, off):
    out = []
    for s in x.sects:
        if s[1] == "__mod_init_func":
            out += [v for v in struct.unpack_from("<%dI" % (s[3] // 4), d, off + s[4]) if v]
    return out


import audit as A
import kexts
res = {}
for tag, k, by, nm in (("old", A.old, A.oby, A.oname), ("new", A.new, A.nby, A.nname)):
    mods = [("kernel", 0x80001000, 0x80450000, inits(k, k.d, 0))]
    if tag == "old":
        for q in kexts.real:
            a = kexts.num(q["_PrelinkExecutableLoadAddr"])
            o = k.off(kexts.num(q.get("_PrelinkExecutableSourceAddr", a)))
            x = kc.MachO(k.d, o)
            mods.append((q["CFBundleIdentifier"], a, a + kexts.num(q["_PrelinkExecutableSize"]), inits(x, k.d, o)))
    g, f = run(k, by, nm, mods, None)
    res[tag] = g
    print(tag, "classes", len(g), "failed initialisers", f)
okern = {v[0]: v[2] for v in res["old"].values() if v[3] == "kernel"}
nkern = {v[0]: v[2] for v in res["new"].values()}
ch = {n: (okern[n], nkern.get(n)) for n in okern if okern[n] != nkern.get(n)}
print("kernel classes old", len(okern), "size changed", len(ch))
for n, v in sorted(ch.items()):
    print(" ", n, v)
g = res["old"]
hit = {}
for p, (n, sup, z, mod) in g.items():
    if mod == "kernel":
        continue
    s = sup
    while s in g and g[s][3] != "kernel":
        s = g[s][1]
    base = g[s][0] if s in g else hex(s)
    hit.setdefault(base, []).append((n, mod))
json.dump({"changed": ch, "subs": hit, "classes": {hex(k): v for k, v in g.items()}}, open("../build/classes.json", "w"), indent=1)
print("driver classes", sum(map(len, hit.values())))
bad = {b: v for b, v in hit.items() if b in ch}
print("driver classes built on a class whose size changed:", sum(map(len, bad.values())))
for b, v in bad.items():
    print(" ", b, ch[b], len(v), v[:6])
