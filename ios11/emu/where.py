import collections
import re
import socket
import sys
import time

sys.path.insert(0, __file__.rsplit("/", 1)[0] + "/../tools")
s = socket.socket(socket.AF_UNIX)
s.connect(sys.argv[1])
s.settimeout(2)


def ask(c):
    if c:
        s.sendall(c.encode() + b"\n")
    o = b""
    while not o.endswith(b"(qemu) "):
        o += s.recv(65536)
    return o.decode("latin1").replace("\r", "")


ask("")
n = collections.Counter()
for _ in range(int(sys.argv[2])):
    ask("stop")
    r = dict((a, int(b, 16)) for a, b in re.findall(r"R(\d\d)=([0-9a-f]{8})", ask("info registers")))
    chain = [r["15"]]
    fp = r["07"]
    for _ in range(9):
        if fp < 0x80000000:
            break
        w = re.findall(r"0x([0-9a-f]{8})", ask("x/2xw 0x%x" % fp).split("\n", 1)[1])
        if len(w) < 2:
            break
        fp = int(w[0], 16)
        chain.append(int(w[1], 16) & ~1)
    n[" ".join("%x" % x for x in chain)] += 1
    ask("cont")
    time.sleep(0.05)
for k, v in n.most_common(12):
    print(v, k)
