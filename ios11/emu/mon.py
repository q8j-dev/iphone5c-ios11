import socket
import sys
import time

s = socket.socket(socket.AF_UNIX)
s.connect(sys.argv[1])
s.settimeout(1)
o = b""
for c in [""] + sys.argv[2:]:
    if c:
        s.sendall(c.encode() + b"\n")
    try:
        while True:
            b = s.recv(65536)
            o += b
            if b.endswith(b"(qemu) "):
                break
    except socket.timeout:
        pass
print(o.decode("latin1").replace("\r", ""))
