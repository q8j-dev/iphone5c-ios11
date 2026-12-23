import plistlib
import re
import struct


class MachO:
    def __init__(self, d, base=0):
        self.d, self.base = d, base
        magic, self.cpu, self.sub, self.ftype, n, size, self.flags = struct.unpack_from("<7I", d, base)
        self.is64 = magic == 0xFEEDFACF
        p = base + (32 if self.is64 else 28)
        self.segs, self.sects, self.syms, self.uuid = [], [], [], None
        self.symtab = self.dysymtab = None
        for _ in range(n):
            c, l = struct.unpack_from("<II", d, p)
            if c in (1, 0x19):
                w = c == 0x19
                name = d[p + 8:p + 24].rstrip(b"\0").decode()
                if w:
                    va, vs, fo, fs = struct.unpack_from("<4Q", d, p + 24)
                    ns, q, sl = struct.unpack_from("<I", d, p + 64)[0], p + 72, 80
                else:
                    va, vs, fo, fs = struct.unpack_from("<4I", d, p + 24)
                    ns, q, sl = struct.unpack_from("<I", d, p + 48)[0], p + 56, 68
                self.segs.append((name, va, vs, fo, fs))
                for i in range(ns):
                    s = d[q:q + 16].rstrip(b"\0").decode()
                    g = d[q + 16:q + 32].rstrip(b"\0").decode()
                    if w:
                        a, z = struct.unpack_from("<2Q", d, q + 32)
                        o, al, ro, nr, f, r1, r2 = struct.unpack_from("<7I", d, q + 48)
                    else:
                        a, z, o, al, ro, nr, f, r1, r2 = struct.unpack_from("<9I", d, q + 32)
                    self.sects.append((g, s, a, z, o, f, r1, r2, ro, nr))
                    q += sl
            elif c == 2:
                self.symtab = struct.unpack_from("<4I", d, p + 8)
            elif c == 0xB:
                self.dysymtab = struct.unpack_from("<18I", d, p + 8)
            elif c == 0x1B:
                self.uuid = d[p + 8:p + 24].hex()
            p += l

    def symbols(self):
        if not self.symtab:
            return []
        so, n, st, _ = self.symtab
        out = []
        for i in range(n):
            if self.is64:
                x, t, s, desc, v = struct.unpack_from("<IBBHQ", self.d, so + 16 * i)
            else:
                x, t, s, desc, v = struct.unpack_from("<IBBHI", self.d, so + 12 * i)
            e = self.d.index(b"\0", st + x)
            out.append((self.d[st + x:e].decode("latin1"), t, s, desc, v))
        return out

    def off(self, va):
        for _, a, vs, fo, fs in self.segs:
            if a <= va < a + fs:
                return fo + va - a
        return None

    def u32(self, va):
        o = self.off(va)
        return struct.unpack_from("<I", self.d, o)[0] if o is not None and o + 4 <= len(self.d) else None


def prelink(m):
    g = [s for s in m.sects if s[0] == "__PRELINK_INFO"][0]
    x = m.d[g[4]:g[4] + g[3]].split(b"\0")[0].decode("utf8", "replace")
    pool = {}

    def grab(mt):
        return mt.group(0)
    ids = dict(re.findall(r'<(?:integer|string|data)[^>]* ID="(\d+)"[^>]*>([^<]*)<', x))
    x = re.sub(r'<(integer|string|data)([^>]*) IDREF="(\d+)"([^>]*)/>', lambda t: "<%s>%s</%s>" % (t.group(1), ids.get(t.group(3), ""), t.group(1)), x)
    x = re.sub(r'<(\w+)((?: \w+="[^"]*")+)(/?)>', lambda t: "<%s%s>" % (t.group(1), t.group(3)), x)
    x = re.sub(r"<integer>0x([0-9a-fA-F]+)</integer>", lambda t: "<integer>%d</integer>" % int(t.group(1), 16), x)
    return plistlib.loads(('<?xml version="1.0"?><plist version="1.0">' + x + "</plist>").encode())
