import struct
import sys
import urllib.request
import zlib

URL = "https://secure-appldnld.apple.com/ios11.0/091-31853-201700919-35B5A2B8-9027-11E7-B85A-3435B64D2808/iPhone_4.0_64bit_11.0_15A372_Restore.ipsw"
SIZE = 2606754958


def get(a, b):
    req = urllib.request.Request(URL, headers={"Range": f"bytes={a}-{b}"})
    with urllib.request.urlopen(req, timeout=60) as f:
        assert f.status == 206
        return f.read()


def entries():
    tail = get(SIZE - 65600, SIZE - 1)
    i = tail.rfind(b"PK\x05\x06")
    csize, coff = struct.unpack("<II", tail[i + 12:i + 20])
    if coff == 0xFFFFFFFF or csize == 0xFFFFFFFF:
        j = tail.rfind(b"PK\x06\x06")
        csize, coff = struct.unpack("<QQ", tail[j + 40:j + 56])
    cd = get(coff, coff + csize - 1)
    p = 0
    while cd[p:p + 4] == b"PK\x01\x02":
        method, = struct.unpack("<H", cd[p + 10:p + 12])
        zs, us = struct.unpack("<II", cd[p + 20:p + 28])
        nl, el, cl = struct.unpack("<HHH", cd[p + 28:p + 34])
        off, = struct.unpack("<I", cd[p + 42:p + 46])
        name = cd[p + 46:p + 46 + nl].decode()
        extra = cd[p + 46 + nl:p + 46 + nl + el]
        q = 0
        while off == 0xFFFFFFFF and q < len(extra):
            h, l = struct.unpack("<HH", extra[q:q + 4])
            if h == 1:
                off, = struct.unpack("<Q", extra[q + 4 + l - 8:q + 4 + l])
            q += 4 + l
        yield name, method, zs, us, off
        p += 46 + nl + el + cl


def member(e):
    name, method, zs, us, off = e
    h = get(off, off + 29)
    nl, el = struct.unpack("<HH", h[26:30])
    s = off + 30 + nl + el
    d = get(s, s + zs - 1)
    d = zlib.decompressobj(-15).decompress(d) if method == 8 else d
    assert len(d) == us
    return d


def tlv(d, p):
    l = d[p + 1]
    if l < 0x80:
        return p + 2, l
    n = l & 0x7F
    return p + 2 + n, int.from_bytes(d[p + 2:p + 2 + n], "big")


def im4p(d):
    p, _ = tlv(d, 0)
    for _ in range(3):
        s, l = tlv(d, p)
        p = s + l
    s, l = tlv(d, p)
    return d[s:s + l], d[s + l:]


def lzss(src, size):
    out = bytearray()
    win = bytearray(b" " * 4096)
    r, flags, x = 4096 - 18, 0, 0
    while len(out) < size:
        flags >>= 1
        if not flags & 256:
            flags = src[x] | 0xFF00
            x += 1
        if flags & 1:
            run = src[x:x + 1]
            x += 1
            out += run
            win[r] = run[0]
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


out = sys.argv[1]
for e in entries():
    if e[0] == "kernelcache.release.iphone6":
        body, rest = im4p(member(e))
        print("kernel im4p payload", len(body), "after payload", len(rest))
        assert body[:8] == b"complzss"
        usize, csize = struct.unpack(">II", body[12:20])
        k = lzss(body[0x180:0x180 + csize], usize)
        assert zlib.adler32(k) == struct.unpack(">I", body[8:12])[0]
        open(out + "/kernel.macho", "wb").write(k)
        print("kernel", len(k), "trailing", len(body) - 0x180 - csize)
    if e[0].endswith("DeviceTree.n51ap.im4p"):
        body, rest = im4p(member(e))
        open(out + "/devicetree.bin", "wb").write(body)
        print("device tree", len(body), body[:16].hex(), "after payload", len(rest))
