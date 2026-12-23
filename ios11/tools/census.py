import collections
import json
import os
import sys

import cache

R = "../build/mnt11"


def closure(c, exe, root=R):
    seen, outside, missing = {}, {}, set()
    d = open(root + exe, "rb").read()
    m = cache.Image()
    m.addr, m.path = 0, exe
    base = 0
    if d[:4] == b"\xca\xfe\xba\xbe":
        base = int.from_bytes(d[16:20], "big")
    c.parse(m, d, base)
    outside[exe] = m
    st = list(m.deps)
    while st:
        k, p = st.pop()
        if p in seen or p in outside or p in missing:
            continue
        i = c.bypath.get(p)
        if i:
            seen[p] = i
            st += i.deps
            continue
        f = root + p.replace("@rpath", "/System/Library/PrivateFrameworks")
        if os.path.exists(f):
            m = cache.Image()
            m.addr, m.path = 0, p
            c.parse(m, open(f, "rb").read(), 0)
            outside[p] = m
            st += m.deps
        else:
            missing.add(p)
    return seen, outside, missing


def sizes(ims):
    s = collections.Counter()
    for m in ims:
        for x in m.segs:
            s[x[0]] += x[2]
        for x in m.sects:
            if x[1] in ("__text", "__stubs", "__objc_stubs", "__stub_helper"):
                s["code:" + x[1]] += x[3]
    return s


if __name__ == "__main__":
    c = cache.Cache("../build/cache11")
    out = {}
    for e in ("/System/Library/CoreServices/SpringBoard.app/SpringBoard", "/usr/libexec/backboardd", "/sbin/launchd", "/Applications/Preferences.app/Preferences", "/Applications/MobileSafari.app/MobileSafari", "/usr/libexec/lsd", "/usr/sbin/cfprefsd", "/usr/libexec/runningboardd", "/usr/libexec/securityd"):
        if not os.path.exists(R + e):
            print(e, "absent")
            continue
        s, o, m = closure(c, e)
        z = sizes(s.values())
        out[e] = sorted(s)
        print(e.split("/")[-1], "cache images", len(s), "outside", len(o), "missing", len(m), {k: round(v / 1e6, 1) for k, v in z.items() if v > 1e5})
        if m and "SpringBoard" in e:
            print("  missing", sorted(m)[:20])
            print("  outside", sorted(o)[:20])
    z = sizes(c.images)
    print("whole cache", {k: round(v / 1e6, 1) for k, v in z.items() if v > 1e5})
    json.dump(out, open("../build/closure.json", "w"))
