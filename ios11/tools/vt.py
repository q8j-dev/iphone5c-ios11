import json
import re
import struct
import subprocess
import audit as A

old, new = A.old, A.new


def vtables(x, by, names):
    out = {}
    ends = sorted(set(v & ~1 for v in names.values()))
    import bisect
    for n, v in names.items():
        if not n.startswith("__ZTV"):
            continue
        e = v + 8
        i = bisect.bisect_right(ends, v)
        lim = ends[i] if i < len(ends) else v + 4096
        sl = []
        while e < lim:
            t = x.u32(e)
            if t is None or t == 0:
                break
            sl.append((t, by.get(t & ~1, [None])))
            e += 4
        out[n] = sl
    return out


ov, nv = vtables(old, A.oby, A.oname), vtables(new, A.nby, A.nname)
dem = lambda l: subprocess.run(["xcrun", "c++filt"] + ["_" + x[2:] if 0 else x for x in l], capture_output=True, text=True).stdout.split("\n") if l else []
print("vtables old", len(ov), "new", len(nv))
same = diff = 0
for n in sorted(ov):
    if n not in nv:
        print("GONE", n)
        continue
    a, b = [set(x[1]) for x in ov[n]], [set(x[1]) for x in nv[n]]
    bad = [i for i in range(max(len(a), len(b))) if i >= len(a) or i >= len(b) or not (a[i] & b[i])]
    if bad:
        diff += 1
        i = bad[0]
        print(n, "old", len(a), "new", len(b), "first diff at", i, sorted(map(str, a[i]))[:2] if i < len(a) else "-", sorted(map(str, b[i]))[:2] if i < len(b) else "-")
    else:
        same += 1
print("identical vtables", same, "changed", diff)
