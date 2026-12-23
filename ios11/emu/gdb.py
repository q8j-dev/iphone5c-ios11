import socket
import struct


class Gdb:
    def __init__(self, path):
        self.s = socket.socket(socket.AF_UNIX)
        self.s.connect(path)
        self.b = b""

    def recv(self):
        while True:
            a = self.b.find(b"$")
            e = self.b.find(b"#", a)
            if a >= 0 and 0 <= e and len(self.b) >= e + 3:
                r = self.b[a + 1:e]
                self.b = self.b[e + 3:]
                self.s.sendall(b"+")
                return r.decode("latin1")
            d = self.s.recv(65536)
            if not d:
                raise EOFError
            self.b += d

    def send(self, c):
        c = c.encode()
        self.s.sendall(b"$" + c + b"#%02x" % (sum(c) & 255))

    def ask(self, c):
        self.send(c)
        return self.recv()

    def regs(self):
        r = bytes.fromhex(self.ask("g"))
        return list(struct.unpack_from("<16I", r))

    def set(self, n, v):
        return self.ask("P%x=%s" % (n, struct.pack("<I", v).hex()))

    def read(self, a, n):
        o = b""
        while n:
            k = min(n, 1024)
            r = self.ask("m%x,%x" % (a, k))
            if r.startswith("E"):
                return None
            o += bytes.fromhex(r)
            a += k
            n -= k
        return o

    def write(self, a, b):
        return self.ask("M%x,%x:%s" % (a, len(b), b.hex()))

    def word(self, a):
        r = self.read(a, 4)
        return struct.unpack("<I", r)[0] if r else None
