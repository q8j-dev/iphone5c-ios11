import sys
import kc

m = kc.MachO(open("../build/fw10/kernelcache.macho", "rb").read())
info = kc.prelink(m)
ks = info["_PrelinkInfoDictionary"]
print("bundles", len(ks))
num = lambda v: int(v, 16) if isinstance(v, str) else v
real = [k for k in ks if "_PrelinkExecutableLoadAddr" in k and not k.get("OSKernelResource")]
print("with code", len(real))
if __name__ == "__main__":
    for k in real:
        a, z = num(k["_PrelinkExecutableLoadAddr"]), num(k["_PrelinkExecutableSize"])
        o = m.off(num(k.get("_PrelinkExecutableSourceAddr", a)))
        x = kc.MachO(m.d, o)
        s = ",".join("%s:%x" % (t[1], t[3]) for t in x.sects)
        print(k["CFBundleIdentifier"], hex(a), hex(z), "syms", x.symtab and x.symtab[1], s[:230])
