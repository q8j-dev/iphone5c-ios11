import struct
import sys


class Node:
    def __init__(s, name="", props=None, kids=None):
        s.p, s.k = props or [], kids or []

    def get(s, n, d=None):
        for k, v in s.p:
            if k == n:
                return v
        return d

    def set(s, n, v):
        if isinstance(v, int):
            v = struct.pack("<I", v)
        elif isinstance(v, str):
            v = v.encode() + b"\0"
        for i, (k, _) in enumerate(s.p):
            if k == n:
                s.p[i] = n, v
                return
        s.p.append((n, v))

    @property
    def name(s):
        return s.get("name", b"").rstrip(b"\0").decode("latin1")

    def child(s, n):
        return next((x for x in s.k if x.name == n), None)

    def path(s, p):
        for q in p.strip("/").split("/"):
            s = s.child(q)
            if s is None:
                return None
        return s


def parse(d, p=0):
    n, c = struct.unpack_from("<II", d, p)
    p += 8
    x = Node()
    for _ in range(n):
        k = d[p:p + 32].split(b"\0")[0].decode("latin1")
        z, = struct.unpack_from("<I", d, p + 32)
        z &= 0x7FFFFFFF
        x.p.append((k, d[p + 36:p + 36 + z]))
        p += 36 + (z + 3 & ~3)
    for _ in range(c):
        y, p = parse(d, p)
        x.k.append(y)
    return x, p


def build(x):
    o = struct.pack("<II", len(x.p), len(x.k))
    for k, v in x.p:
        o += k.encode("latin1").ljust(32, b"\0") + struct.pack("<I", len(v)) + v.ljust(len(v) + 3 & ~3, b"\0")
    return o + b"".join(build(y) for y in x.k)


def show(x, ind=0, only=None):
    if only is None or ind == 0 or only in x.name:
        print("  " * ind + x.name)
        for k, v in x.p:
            if k != "name":
                t = v.rstrip(b"\0")
                s = t.decode("latin1") if t and all(32 <= b < 127 or b == 0 for b in t) and len(t) > 2 else v[:48].hex(" ", 4) + ("" if len(v) <= 48 else "... %d" % len(v))
                print("  " * ind + "  | %s = %s" % (k, s.replace("\0", ",")))
    for y in x.k:
        show(y, ind + 1, only)


if __name__ == "__main__":
    show(parse(open(sys.argv[1], "rb").read())[0])
