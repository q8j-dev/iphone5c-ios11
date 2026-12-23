import struct
import sys
import zlib


def tags(d):
    p = 20
    while p + 12 <= len(d):
        t, tl, dl = struct.unpack("<4sII", d[p:p + 12])
        yield t[::-1].decode("latin1"), d[p + 12:p + 12 + dl]
        p += tl


def lzss(src, size):
    out = bytearray()
    win = bytearray(b" " * 4096)
    r, flags, x = 4078, 0, 0
    while len(out) < size:
        flags >>= 1
        if not flags & 256:
            flags = src[x] | 0xFF00
            x += 1
        if flags & 1:
            b = src[x]
            x += 1
            out.append(b)
            win[r] = b
            r = (r + 1) & 4095
        else:
            a, e = src[x], src[x + 1]
            x += 2
            a |= (e & 0xF0) << 4
            for y in range((e & 15) + 3):
                b = win[(a + y) & 4095]
                out.append(b)
                win[r] = b
                r = (r + 1) & 4095
    return bytes(out[:size])


src, dst = sys.argv[1:]
body = dict(tags(open(src, "rb").read()))["DATA"]
if body[:8] == b"complzss":
    want, usize, csize = struct.unpack(">III", body[8:20])
    body = lzss(body[0x180:0x180 + csize], usize)
    assert zlib.adler32(body) == want
open(dst, "wb").write(body)
print(dst, len(body))
