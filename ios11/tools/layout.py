import re


def load(p):
    out = {}
    for b in open(p).read().split("*** Dumping AST Record Layout\n")[1:]:
        b = b.split("\n\n")[0].splitlines()
        n = b[0].split("|", 1)[1].strip()
        n = re.sub(r"\(.*?at [^)]*\)", "(anon)", n)
        if "anon" in n:
            continue
        out[n] = [re.sub(r"at [^)]*/([^/)]*):\d+:\d+", r"at \1", x) for x in b]
    return out


def sig(b):
    return [re.sub(r"\s+", " ", x) for x in b]


a, b = load("../build/layout/xnu10.txt"), load("../build/layout/xnu.txt")
both = set(a) & set(b)
ch = [n for n in sorted(both) if sig(a[n]) != sig(b[n])]
print("structs in both", len(both), "changed", len(ch), "only old", len(set(a) - set(b)))
for n in ch:
    x, y = sig(a[n]), sig(b[n])
    print("==", n, x[-1], "->", y[-1])
    for l in x:
        if l not in y:
            print("   -", l)
    for l in y:
        if l not in x:
            print("   +", l)
print(sorted(set(a) - set(b)))
