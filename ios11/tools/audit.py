import bisect
import collections
import glob
import json
import struct
import kc
import kexts

NEW = "../build/xnu/obj/RELEASE_ARM_S5L8950X/mach.release.s5l8950x.unstripped"
old = kexts.m
new = kc.MachO(open(NEW, "rb").read())
lo, hi = 0x80001000, 0x8045A000


def table(x):
    by, names = collections.defaultdict(list), {}
    for n, t, s, desc, v in x.symbols():
        if t & 0xE0 or (t & 0xE) != 0xE:
            continue
        by[v & ~1].append(n)
        names[n] = v | (1 if desc & 8 else 0)
    return by, names


oby, oname = table(old)
nby, nname = table(new)
print("old kernel named symbols", len(oname), "new", len(nname))
refs = collections.defaultdict(set)
unnamed = collections.defaultdict(set)
stats = collections.Counter()
aliases = {}
for f in glob.glob("../src/xnu/config/*.exports"):
    for w in open(f).read().split():
        if ":" in w:
            a, b = w.split(":")
            aliases[a] = b
for a, b in aliases.items():
    if a not in nname and b in nname:
        nname[a] = nname[b]
perkext = {}
for k in kexts.real:
    a = kexts.num(k["_PrelinkExecutableLoadAddr"])
    o = old.off(kexts.num(k.get("_PrelinkExecutableSourceAddr", a)))
    x = kc.MachO(old.d, o)
    dy = x.dysymtab
    data = [s for s in x.segs if s[0] == "__DATA"]
    c = collections.Counter()
    for i in range(dy[17]):
        ra, r = struct.unpack_from("<iI", old.d, o + dy[16] + 8 * i)
        if r & 0xF0000000:
            stats["odd reloc"] += 1
        va = a + ra
        v = old.u32(va)
        stats["slots"] += 1
        if v is None or not lo <= v < hi:
            stats["internal or other driver"] += 1
            continue
        stats["kernel refs"] += 1
        n = oby.get(v & ~1)
        if not n and oby.get((v & ~1) - 2):
            n = oby[(v & ~1) - 2]
            stats["symbol plus 2"] += 1
        if n:
            for q in n[:1]:
                refs[q].add(k["CFBundleIdentifier"])
            c["named"] += 1
            if not any(q in nname for q in n):
                c["missing"] += 1
        else:
            unnamed[v].add(k["CFBundleIdentifier"])
            c["unnamed"] += 1
    perkext[k["CFBundleIdentifier"]] = dict(c)
print(dict(stats))
miss = {n: sorted(v) for n, v in refs.items() if not n in nname and not any(q in nname for q in oby[oname[n] & ~1])}
print("distinct named kernel symbols used", len(refs), "missing from ours", len(miss))
print("distinct unnamed targets", len(unnamed))
json.dump({"missing": miss, "unnamed": {hex(k): sorted(v) for k, v in unnamed.items()}, "perkext": perkext}, open("../build/audit.json", "w"), indent=1)
if __name__ == "__main__":
  for n, v in sorted(miss.items()):
      print(n, len(v), v[:3])
clean = [k for k, v in perkext.items() if not v.get("missing") and not v.get("unnamed")]
print("drivers with every reference matched:", len(clean), "of", len(perkext))
