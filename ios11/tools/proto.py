import os
import re
import collections
import audit as A


def protos(root, want):
    out = collections.defaultdict(set)
    rx = re.compile(r"([A-Za-z_][\w\s\*]*?[\s\*])(\w+)\s*\(([^;{}()]*(?:\([^()]*\)[^;{}()]*)*)\)\s*(?:__\w+[^;{]*)?;", re.S)
    for d in ("osfmk", "bsd", "libkern", "iokit", "pexpert", "security"):
        for r, _, fs in os.walk(os.path.join(root, d)):
            if "i386" in r or "x86_64" in r or "arm64" in r:
                continue
            for f in fs:
                if not f.endswith(".h"):
                    continue
                t = open(os.path.join(r, f), errors="replace").read()
                t = re.sub(r"/\*.*?\*/|//[^\n]*", " ", t, flags=re.S)
                t = re.sub(r"^\s*#.*$", "", t, flags=re.M)
                for m in rx.finditer(t):
                    n = m.group(2)
                    if n in want:
                        args = []
                        depth, cur = 0, ""
                        for ch in m.group(3):
                            if ch == "," and depth == 0:
                                args.append(cur)
                                cur = ""
                                continue
                            depth += ch in "([" and 1 or (ch in ")]" and -1 or 0)
                            cur += ch
                        args.append(cur)
                        na = []
                        for a in args:
                            a = re.sub(r"\b(__unused|const|struct|extern|register)\b", " ", a)
                            star = a.count("*") + a.count("[")
                            w = re.findall(r"\w+", a)
                            if "(" in a:
                                na.append("fn")
                            elif w:
                                if len(w) > 1 and w[-1] not in ("int", "long", "char", "void", "short"):
                                    w = w[:-1]
                                na.append(" ".join(w) + "*" * star)
                        out[n].add(tuple(na))
    return out


want = {n[1:] for n in A.refs if not n.startswith("__Z")}
o, n = protos("../src/xnu10", want), protos("../src/xnu", want)
print("C functions and data used", len(want), "with prototypes in both", len(set(o) & set(n)))
c = 0
for f in sorted(set(o) & set(n)):
    if not o[f] & n[f]:
        c += 1
        print(f, sorted(o[f])[0], "->", sorted(n[f])[0], "|", len(A.refs["_" + f]), sorted(A.refs["_" + f])[0].split(".")[-1])
print("changed", c)
nop = sorted(want - set(o) - set(n))
print("no prototype", len(nop), nop[:200])
