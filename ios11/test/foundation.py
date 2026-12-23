import ctypes
import errno
import os
import re
import shutil
import struct
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import run
import testimg
from testimg import B, BASE, DELTA

import cache
import job
import numpy as np
import resolve
import unicorn as U
from unicorn import arm64_const as A6
from unicorn import arm_const as A7

ROOT = B + "mnt11"
CODE, HOOK, VMB, VME, INFO, STK, SSZ, LOG = 0x70000000, 0x7E000000, 0x62000000, 0x6D000000, 0x6D000000, 0x6E000000, 0x800000, 0x6DF00000
STOP = HOOK + 0xFF000
FND = "/System/Library/Frameworks/Foundation.framework/Foundation"
CSI = "/System/Library/PrivateFrameworks/CoreServicesInternal.framework/CoreServicesInternal"
SKIP = ("/usr/lib/system/libdyld.dylib", "/usr/lib/system/libunwind.dylib")
M64 = (1 << 64) - 1


TAG = "fndtest" + os.environ.get("PART", "")
DEV = "DEV" in os.environ
SEQ = HOOK + 0xFE000


HOME = {}


def real(p):
    for d in ("/private/tmp", "/tmp", "/private/var/tmp", "/private/var/mobile", "/var/mobile"):
        if p == d or p.startswith(d + "/"):
            return HOME["at"] + "/" + d.split("/")[-1] + p[len(d):]
    return B + "app" + p[22:] if p.startswith("/Applications/Test.app") else ROOT + p


class Err(Exception):
    pass


class Thread:
    def __init__(s, name):
        s.name, s.seqs, s.start, s.wait, s.until, s.ret, s.done, s.x1 = name, [], None, None, None, None, None, 0
        s.tport = s.kq = s.srp = 0
        s.mgr, s.ctx = False, None

    def expire(s, k):
        s.wait, s.until, s.ret = None, None, s.late
        k.ready.append(s)

    late = (0, 0)


class Timer:
    def __init__(s, until, f):
        s.until, s.f = until, f

    def expire(s, k):
        k.timers.remove(s)
        s.f()


class Sys(run.VM):
    def __init__(s, c, n, im, libs, arm, hooks):
        s.arm, s.c, s.n, s.libs = arm, c, n, libs
        s.uc = U.Uc(U.UC_ARCH_ARM, U.UC_MODE_THUMB) if arm else U.Uc(U.UC_ARCH_ARM64, U.UC_MODE_ARM)
        uc = s.uc
        if arm:
            uc.ctl_set_cpu_model(A7.UC_CPU_ARM_CORTEX_A15)
        s.keep = []
        t, d, l = c.maps
        for path, off, m in ((c.path, t[2], t), (B + "data11", 0, d), (c.path, l[2], l)):
            k, p = run.filemap(path, off, m[1])
            s.keep.append(k)
            uc.mem_map_ptr(m[0] - DELTA, m[1], U.UC_PROT_READ | (U.UC_PROT_WRITE if m is d else U.UC_PROT_EXEC if m is t and not arm else 0), p)
        s.tb = BASE - DELTA
        uc.mem_map(s.tb, (len(im) + 0x3FFF) & ~0x3FFF)
        uc.mem_write(s.tb, bytes(im))
        uc.mem_map(VMB, VME - VMB, 3)
        uc.mem_map(INFO, 0x100000, 3)
        uc.mem_map(STK, SSZ, 3)
        uc.mem_map(LOG, 0x100000, 3)
        uc.mem_map(HOOK, 0x100000, 5)
        cp = 0x0FFFC000 if arm else resolve.COMM
        uc.mem_map(cp, 0x4000, 1)
        uc.mem_write(cp, resolve.commpage())
        s.vm, s.info = VMB, INFO
        s.tick, s.faulted, s.ids, s.text, s.fds, s.depth = 1000000, None, {}, b"", {0: None, 1: None, 2: None}, 0
        s.port, s.imgs, s.after, s.trace = 0x1003, [], [], "SYS" in os.environ
        s.notify = None
        s.main = Thread("main")
        s.main.tport, s.main.no, s.made = 0x203, 0, 0
        s.threads, s.ready, s.timers, s.cur, s.stop, s.jump, s.at = [s.main], [], [], s.main, False, False, 0
        s.recv, s.owner, s.bound, s.manager = set(), {}, {}, None
        s.xattr, s.mutexes, s.sems, s.mq, s.sets, s.reqs, s.idle, s.kev, s.mk = {}, {}, {}, {}, {}, [], [], {}, {}
        s.ids[SEQ] = "SEQ"
        uc.mem_write(SEQ, struct.pack("<2H", 0xDF00, 0x4770) if arm else struct.pack("<2I", 0xD4000001, 0xD65F03C0))
        uc.hook_add(U.UC_HOOK_INTR, s.intr)
        uc.hook_add(U.UC_HOOK_MEM_INVALID, s.fault)
        if arm:
            uc.reg_write(A7.UC_ARM_REG_C1_C0_2, 0xF << 20)
            uc.reg_write(A7.UC_ARM_REG_FPEXC, 1 << 30)
        else:
            uc.reg_write(A6.UC_ARM64_REG_CPACR_EL1, 3 << 20)

    def fault(s, uc, ty, a, z, v, _):
        g = a + DELTA
        if s.arm and DEV and ty in (U.UC_MEM_FETCH_PROT, U.UC_MEM_FETCH_UNMAPPED) and g in s.fnset:
            with open(B + "fnd/cover.more", "a") as o:
                o.write("%x\n" % g)
        return super().fault(uc, ty, a, z, v, _)

    def put(s, b):
        a = s.info
        s.uc.mem_write(a, b)
        s.info += len(b) + 15 & ~15
        return a

    def die(s, *m):
        s.faulted = " ".join(str(x) for x in m)
        s.uc.emu_stop()

    def intr(s, uc, no, _):
        pc = s.at = s.pc()
        k = s.ids.get((pc - 2) & ~1 if s.arm else pc - 4)
        s.jump = False
        if k == "SEQ":
            return s.step()
        if s.arm:
            q = [uc.reg_read(A7.UC_ARM_REG_R0 + i) for i in range(4)] + list(struct.unpack("<28I", uc.mem_read(uc.reg_read(A7.UC_ARM_REG_SP), 112)))
        if k is None and not s.arm and s.r(pc - 4, 4) == 0xD4001001:
            a = [uc.reg_read(A6.UC_ARM64_REG_X0 + i) for i in range(9)]
            v, e = s.kernel(uc.reg_read(A6.UC_ARM64_REG_X16) & 0xFFFFFFFF, a)
            how = "sys"
        elif k == "rt_svc":
            a = [q[1 + 2 * i] | q[2 + 2 * i] << 32 for i in range(9)]
            s.cur.x1 = q[3]
            v, e = s.kernel(q[0], a)
            how = "sys"
        elif k is None:
            return s.die("trap", no, hex(pc))
        else:
            a = [q[2 * i] | q[2 * i + 1] << 32 for i in range(8)] if s.arm else [uc.reg_read(A6.UC_ARM64_REG_X0 + i) for i in range(8)]
            f = getattr(s, "d_" + k.lstrip("_"), None)
            if s.trace:
                print("T" if s.arm else "O", k, [hex(x) for x in a[:4]])
            if not f and k.startswith("g_"):
                with open(B + "fnd/cover.more", "a") as o:
                    o.write(k[2:] + "\n")
                return s.die("not translated", k, s.name(int(k[2:], 16)))
            if not f:
                return s.die("no loader function", k, [hex(x) for x in a])
            v, e, how = f(*a[:f.__code__.co_argcount - 1]) or 0, 0, "fn"
        if s.faulted:
            return
        if s.jump:
            return s.step()
        if s.stop:
            if s.cur in s.ready:
                s.cur.ret = v, e
            if "UNB" in os.environ:
                sys.stdout.flush()
            uc.emu_stop()
            return
        s.result(how, v, e)

    def enter(s, f, a, sp, lr):
        uc = s.uc
        sp &= ~15
        if s.arm:
            q = []
            for x in list(a) + [0] * (9 - len(a)):
                q += [x & 0xFFFFFFFF, x >> 32 & 0xFFFFFFFF]
            sp -= 0x200
            for i in range(4):
                uc.reg_write(A7.UC_ARM_REG_R0 + i, q[i])
            uc.mem_write(sp, struct.pack("<14I", *q[4:]) + struct.pack("<I", sp + 0x100) + bytes(68))
            uc.reg_write(A7.UC_ARM_REG_SP, sp)
            uc.reg_write(A7.UC_ARM_REG_LR, lr | 1)
        else:
            for i in range(9):
                uc.reg_write(A6.UC_ARM64_REG_X0 + i, a[i] & M64 if i < len(a) else 0)
            uc.reg_write(A6.UC_ARM64_REG_SP, sp)
            uc.reg_write(A6.UC_ARM64_REG_LR, lr)

    def seq(s, calls, ret=0):
        "run guest functions one after another, then return from the hook"
        sp = s.uc.reg_read(A7.UC_ARM_REG_SP if s.arm else A6.UC_ARM64_REG_SP)
        lr = s.uc.reg_read(A7.UC_ARM_REG_LR if s.arm else A6.UC_ARM64_REG_LR)
        s.cur.seqs.append([list(calls), lr, sp, ret])
        s.jump = True

    def step(s):
        fr = s.cur.seqs[-1]
        PC = A7.UC_ARM_REG_PC if s.arm else A6.UC_ARM64_REG_PC
        if fr[0]:
            f, *a = fr[0].pop(0)
            s.enter(f, a, fr[2] - 0x400, SEQ)
            s.uc.reg_write(PC, f)
            return
        s.cur.seqs.pop()
        if s.arm:
            for x, v in ((A7.UC_ARM_REG_R0, fr[3] & 0xFFFFFFFF), (A7.UC_ARM_REG_R1, fr[3] >> 32), (A7.UC_ARM_REG_SP, fr[2]), (A7.UC_ARM_REG_LR, fr[1])):
                s.uc.reg_write(x, v)
        else:
            for x, v in ((A6.UC_ARM64_REG_X0, fr[3]), (A6.UC_ARM64_REG_SP, fr[2]), (A6.UC_ARM64_REG_LR, fr[1])):
                s.uc.reg_write(x, v)
        s.uc.reg_write(PC, fr[1])

    def result(s, how, v, e=0):
        uc = s.uc
        v &= M64
        if not s.arm:
            uc.reg_write(A6.UC_ARM64_REG_X0, v)
            if how == "sys":
                uc.reg_write(A6.UC_ARM64_REG_NZCV, e << 29)
            return
        r = (v & 0xFFFFFFFF, v >> 32, s.cur.x1, e) if how == "sys" else (v & 0xFFFFFFFF, v >> 32, 0xDEAD0002, 0xDEAD0003, 0xDEAD0009, 0xDEAD000C)
        for x, y in zip((A7.UC_ARM_REG_R0, A7.UC_ARM_REG_R1, A7.UC_ARM_REG_R2, A7.UC_ARM_REG_R3, A7.UC_ARM_REG_R9, A7.UC_ARM_REG_R12), r):
            uc.reg_write(x, y)

    def block(s, key, until=None, done=None):
        "park the running thread until wake(key) or a deadline"
        t = s.cur
        t.wait, t.until, t.done, t.ret = key, until, done, None
        s.stop = True
        return 0

    def wake(s, key, n=1, v=0, e=0):
        k = 0
        for t in s.threads:
            if k < n and t.wait == key:
                t.wait, t.until, t.ret = None, None, (v, e)
                s.ready.append(t)
                k += 1
        return k

    def spawn(s, f, a, sp, name):
        t = Thread(name)
        t.no = s.made = s.made + 1
        t.start = f, a, sp
        s.threads.append(t)
        s.ready.append(t)
        return t

    def newport(s):
        s.port += 0x100
        return s.port

    def switch(s, pc):
        uc, old = s.uc, s.cur
        if old:
            old.ctx, old.pc = uc.context_save(), pc
        while not s.ready:
            w = [t for t in s.threads if t.until is not None] + s.timers
            if not w:
                s.faulted = "every thread is waiting: " + ", ".join("%s on %s" % (t.name, t.wait) for t in s.threads)
                return None
            t = min(w, key=lambda x: x.until)
            s.tick = max(s.tick, t.until)
            t.expire(s)
        t = s.ready.pop(0)
        s.cur = t
        if t.start:
            f, a, sp = t.start
            t.start = None
            if s.trace:
                print("T" if s.arm else "O", "-- start", t.name)
            if t.ctx:
                uc.context_restore(t.ctx)
            else:
                uc.reg_write(A7.UC_ARM_REG_C13_C0_3 if s.arm else A6.UC_ARM64_REG_TPIDRRO_EL0, 0)
            t.ret = t.done = None
            s.enter(f, a, sp, STOP)
            return f
        if s.trace:
            print("T" if s.arm else "O", "-- run", t.name)
        uc.context_restore(t.ctx)
        if t.ret:
            v, e = t.ret
            if t.done:
                v = t.done(v)
                if isinstance(v, tuple):
                    v, e = v
            s.result("sys", v, e)
            t.ret = t.done = None
        return t.pc | (1 if s.arm else 0)

    def call(s, f, *a):
        uc = s.uc
        m = s.main
        s.cur, m.pc = m, None
        s.enter(f, a, STK + SSZ - 0x4000, STOP)
        pc = f | (1 if s.arm else 0)
        t0 = time.time()
        while True:
            s.stop = False
            try:
                uc.emu_start(pc, STOP, timeout=40000000)
            except U.UcError as e:
                s.faulted = s.faulted or str(e)
            if s.faulted or s.pc() & ~1 == STOP and s.cur is m:
                break
            if time.time() - t0 > 20:
                s.faulted = "stuck"
                break
            if not s.stop and s.pc() & ~1 != STOP:
                s.faulted = "stopped"
                break
            pc = s.switch(s.at)
            if pc is None:
                break
        if s.faulted:
            raise Err("%s %s failed at %x: %s\n%s" % ("translated" if s.arm else "original", s.cur.name, s.pc(), s.faulted, s.where()))
        if s.arm:
            return uc.reg_read(A7.UC_ARM_REG_R0) | uc.reg_read(A7.UC_ARM_REG_R1) << 32
        return uc.reg_read(A6.UC_ARM64_REG_X0)

    def name(s, va):
        i = np.searchsorted(s.fn[0], va, "right") - 1
        return "%x %s+%x" % (va, s.fn[1][i], va - int(s.fn[0][i]))

    def where(s):
        pc = s.pc()
        sp = s.uc.reg_read(A7.UC_ARM_REG_SP if s.arm else A6.UC_ARM64_REG_SP)
        if s.arm:
            r = [s.uc.reg_read(A7.UC_ARM_REG_R0 + i) for i in range(13)]
            q = [pc, s.uc.reg_read(A7.UC_ARM_REG_LR)]
            st = struct.unpack("<700I", s.uc.mem_read(sp, 2800))
            q += [x for x in st if CODE < x < CODE + s.csz and x & 1 and s.iscall(x)]
            z = []
            for x in q[:26]:
                i = np.searchsorted(s.syms[0], x & ~1, "right") - 1
                g = s.syms[1][i]
                z.append("%x+%x %s" % (x, (x & ~1) - int(s.syms[0][i]), s.name(int(g[2:], 16)) if g.startswith("g_") else g))
        else:
            r = [s.uc.reg_read(A6.UC_ARM64_REG_X0 + i) for i in range(29)]
            z = [s.name(pc + DELTA), s.name(s.uc.reg_read(A6.UC_ARM64_REG_LR) + DELTA)]
            fp = r[29 - 1 + 0] if False else s.uc.reg_read(A6.UC_ARM64_REG_FP)
            for _ in range(24):
                if not STK <= fp < STK + SSZ:
                    break
                z.append(s.name(s.r(fp + 8) + DELTA))
                fp = s.r(fp)
        return " ".join("%x" % x for x in r) + " sp %x\n" % sp + "\n".join(z)

    def iscall(s, x):
        a, b = struct.unpack("<2H", s.uc.mem_read((x & ~1) - 4, 4))
        return (a & 0xF800 == 0xF000 and b & 0xC000 == 0xC000) or b & 0xFF87 == 0x4780

    def alloc(s, n, al=0x4000):
        n = n + 0x3FFF & ~0x3FFF
        s.vm = s.vm + al - 1 & -al
        a = s.vm
        s.vm += n
        if s.vm > VME:
            s.die("out of memory", hex(n))
        return a

    def kernel(s, no, a):
        n = no - (1 << 32) if no >> 31 and no != 0x80000000 else no
        f = getattr(s, ("k_%d" % n) if n >= 0 else "t_%d" % -n, None)
        if no == 0x80000000:
            f = s.machdep
        if s.trace:
            print("T" if s.arm else "O", "call", n, f.__doc__ if f else "", [hex(x) for x in a[:6]])
        if not f:
            s.die("no kernel call", n, [hex(x) for x in a])
            return 0, 0
        try:
            return f(*a[:f.__code__.co_argcount - 1]) or 0, 0
        except OSError as e:
            return e.errno, 1

    def machdep(s, a0, a1, a2, a3):
        "machdep"
        if a3 & 0xFFFFFFFF == 2:
            s.uc.reg_write(A7.UC_ARM_REG_C13_C0_3 if s.arm else A6.UC_ARM64_REG_TPIDRRO_EL0, a0)
            return 0
        if a3 & 0xFFFFFFFF == 0:
            return 0
        s.die("machdep", a3)

    def t_3(s):
        "absolute time"
        s.tick += 100
        return s.tick

    t_4 = t_3

    def t_10(s, t, p, n, fl):
        "vm_allocate"
        if fl & 1:
            s.w(p, s.alloc(n))
        elif not VMB <= s.r(p) < VME:
            return 3
        return 0

    def t_12(s, t, a, n):
        "vm_deallocate"
        return 0

    def t_14(s, t, a, n, m, p):
        "vm_protect"
        return 0

    def t_15(s, t, p, n, mask, fl):
        "vm_map"
        if fl & 1:
            s.w(p, s.alloc(n, max(0x4000, mask + 1)))
        elif not VMB <= s.r(p) < VME:
            return 3
        return 0

    def t_16(s, t, r, p):
        "port_allocate"
        s.w(p, s.newport(), 4)
        if r & 0xFFFFFFFF == 3:
            s.sets[s.port] = []
        else:
            s.recv.add(s.port)

    def t_24(s, t, o, c, p):
        "port_construct"
        s.w(p, s.newport(), 4)
        s.recv.add(s.port)

    def t_17(s, t, p):
        "port_destroy"
        s.recv.discard(p)

    def t_25(s, t, p, a, g):
        "port_destruct"
        s.recv.discard(p)

    def t_20(s, t, p, q):
        "port_move_member"
        for v in s.sets.values():
            if p in v:
                v.remove(p)
        if q:
            s.sets.setdefault(q, []).append(p)

    def t_22(s, t, p, q):
        "port_insert_member"
        s.sets.setdefault(q, []).append(p)

    def t_41(s, t, p, g, x):
        "port_guard"

    def t_42(s, t, p, g):
        "port_unguard"

    def t_18(s, t, p):
        "port_deallocate"

    def t_19(s, t, p):
        "port_mod_refs"

    def t_21(s, t, p):
        "insert_right"

    def t_23(s, t, p, q):
        "port_extract_member"
        if p in s.sets.get(q, []):
            s.sets[q].remove(p)

    def t_26(s):
        "reply_port"
        s.recv.add(s.newport())
        return s.port

    def t_27(s):
        "thread_self"
        return s.cur.tport

    def t_28(s):
        "task_self"
        return 0x103

    def t_29(s):
        "host_self"
        return 0x303

    def msg(s, m, opt, ss, rs, rp, to, rm):
        ss, rs, rp, to = ss & 0xFFFFFFFF, rs & 0xFFFFFFFF, rp & 0xFFFFFFFF, to & 0xFFFFFFFF
        out = rm or m
        if opt & 1:
            bits, _, dest, loc, _, id_ = struct.unpack("<6I", s.uc.mem_read(m, 24))
            f = getattr(s, "m_%d" % id_, None)
            if s.trace:
                print("   message", id_, "to", hex(dest), "size", ss, "options", hex(opt))
            if dest in s.recv:
                s.post(dest, bits >> 8 & 0xFF | (bits & 0xFF) << 8 | bits & 0x80000000, loc, bytes(s.uc.mem_read(m, ss))[16:])
            elif not f or not opt & 2:
                return 0x10000003
            else:
                body = f(m, dest)
                if body is None:
                    return 0x10000003
                s.uc.mem_write(out, struct.pack("<6I", bits >> 8 & 0x1F | (0x80000000 if body[0] else 0), 24 + len(body[1]), 0, rp or loc, 0, id_ + 100) + body[1] + struct.pack("<2I", 0, 8))
                return 0
        if not opt & 2:
            return 0
        x = s.fetch(rp)
        if x:
            return s.deliver(out, opt, *x)
        if opt & 0x100 and not to:
            return 0x10004003
        s.cur.late = 0x10004003, 0
        return s.block(("msg", rp), s.ns(to * 10**6) if opt & 0x100 else None, lambda v: s.deliver(out, opt, *v) if v != 0x10004003 else v)

    def t_31(s, m, opt, ss, rs, rp, to):
        "mach_msg"
        return s.msg(m, opt, ss, rs, rp, to, 0)

    def t_32(s, m, opt, ss, rs, rp, to, nt, rm):
        "mach_msg_overwrite"
        return s.msg(m, opt, ss, rs, rp, to, rm)

    def post(s, port, bits, reply, rest):
        fix = {16: 16, 17: 17, 18: 18, 19: 17, 20: 17, 21: 18}
        bits = bits & 0x80000000 | fix.get(bits & 0x1F, 0) | fix.get(bits >> 8 & 0x1F, 0) << 8
        if bits >> 31:
            rest, at = bytearray(rest), 12
            for _ in range(struct.unpack_from("<I", rest, 8)[0]):
                if rest[at + 11] == 0:
                    rest[at + 10] = fix.get(rest[at + 10], rest[at + 10])
                    at += 12
                else:
                    at += 16
            rest = bytes(rest)
        s.mq.setdefault(port, []).append((bits, reply, rest))
        for q in [port] + [k for k, v in s.sets.items() if port in v]:
            for t in s.threads:
                if t.wait == ("msg", q):
                    s.wake(("msg", q), 1, s.fetch(q))
                    return
        s.kicks()

    def fetch(s, name):
        for p in [name] + s.sets.get(name, []):
            if s.mq.get(p):
                return (p,) + s.mq[p].pop(0)

    def deliver(s, out, opt, port, bits, reply, rest):
        n = 16 + len(rest)
        t = {0: 8, 1: 12, 2: 20, 3: 52, 4: 60, 7: 68}[opt >> 24 & 15]
        s.uc.mem_write(out, struct.pack("<4I", bits, n, reply, port) + rest + struct.pack("<2I", 0, t) + bytes(t - 8))
        return 0

    NDR = b"\0\0\0\0\x01\0\0\0"

    def rep(s, ret, b=b""):
        return 0, s.NDR + struct.pack("<I", ret) + b

    def portrep(s, p):
        return 1, struct.pack("<IIII", 1, p, 0, 17 << 16)

    def m_200(s, m, d):
        fl, cnt = s.r(m + 32, 4), s.r(m + 36, 4)
        if fl == 1:
            v = [2, 2, 1 << 30, 12, 1, 0x1000, 2, 2, 2, 2, 0, 1 << 30, 0][:cnt]
            v = [2, 2, 1 << 30, 12, 1, 0, 2, 2, 2, 2, 1 << 30, 0][:cnt]
            return s.rep(0, struct.pack("<I%dI" % len(v), len(v), *v))
        if fl == 5:
            v = [0, 0, 10, 10, 0, 0, 0, 0][:cnt]
            return s.rep(0, struct.pack("<I%dI" % len(v), len(v), *v))
        return s.rep(4)

    def m_206(s, m, d):
        return s.portrep(s.newport())

    def m_3409(s, m, d):
        return s.portrep(s.newport())

    def m_3418(s, m, d):
        return s.portrep(s.newport())

    def m_412(s, m, d):
        return s.portrep(s.newport())

    def m_3405(s, m, d):
        return s.rep(4)

    def m_3213(s, m, d):
        return 1, struct.pack("<IIII", 1, 0, 0, 18 << 16)

    def k_97(s, d, t, p):
        "socket"
        s.bad(errno.EPERM)

    def m_3218(s, m, d):
        return s.rep(0)

    def m_3410(s, m, d):
        return s.rep(0)

    def t_33(s, p):
        "semaphore_signal"
        if not s.wake(("sem", p)):
            s.sems[p] = s.sems.get(p, 0) + 1

    def t_34(s, p):
        "semaphore_signal_all"
        s.wake(("sem", p), 1 << 30)

    def t_36(s, p, until=None):
        "semaphore_wait"
        if s.sems.get(p, 0) > 0:
            s.sems[p] -= 1
            return 0
        s.cur.late = 49, 0
        return s.block(("sem", p), until)

    def t_37(s, p, q):
        "semaphore_wait_signal"
        s.t_33(q)
        return s.t_36(p)

    def ns(s, n):
        return s.tick + n * 3 // 125

    def t_38(s, p, sec, ns):
        "semaphore_timedwait"
        return s.t_36(p, s.ns((sec & 0xFFFFFFFF) * 10**9 + (ns & 0xFFFFFFFF)))

    def t_39(s, p, q, sec, ns):
        "semaphore_timedwait_signal"
        s.t_33(q)
        return s.t_38(p, sec, ns)

    def yld(s):
        s.ready.append(s.cur)
        s.stop = True
        return 0

    def t_50(s):
        "special_reply_port"
        if not s.cur.srp:
            s.cur.srp = s.newport()
            s.recv.add(s.port)
        return s.cur.srp

    def t_59(s):
        "swtch_pri"
        return s.yld()

    t_60 = t_59

    def t_61(s, a, b, c):
        "thread_switch"
        if b == 2:
            s.cur.late = 0, 0
            return s.block(("sleep",), s.ns(c * 10**6))
        return s.yld()

    def t_90(s, d):
        "mach_wait_until"
        s.cur.late = 0, 0
        return s.block(("sleep",), max(d, s.tick)) if d > s.tick else 0

    def t_43(s, t, n, p):
        "mach_generate_activity_id"
        s.port += 1
        s.w(p, 0x10000 + s.port * n)
        s.port += 0xFF

    def t_70(s, h, k, z, p):
        "host_create_voucher"
        s.w(p, s.newport(), 4)

    def t_89(s, p):
        "timebase"
        s.uc.mem_write(p, struct.pack("<II", 125, 3))

    def t_91(s):
        "mk_timer_create"
        s.recv.add(s.newport())
        return s.port

    def t_92(s, p):
        "mk_timer_destroy"
        s.t_94(p, 0)

    def t_93(s, p, d):
        "mk_timer_arm"
        s.t_94(p, 0)
        s.mk[p] = Timer(d, lambda: s.post(p, 0, 0, bytes(8) + bytes(12)))
        s.timers.append(s.mk[p])

    def t_94(s, p, o):
        "mk_timer_cancel"
        t = s.mk.pop(p, None)
        if t in s.timers:
            s.timers.remove(t)

    def t_95(s, p, u, d, l):
        "mk_timer_arm_leeway"
        s.t_93(p, d)

    def path(s, a):
        p, s.base = s.base + s.cstr(a).decode(), ""
        return p

    base = ""

    def bad(s, e):
        raise OSError(e, "")

    def k_1(s, c):
        "exit"
        s.die("exit", c)

    def k_3(s, fd, p, n):
        "read"
        f = s.fds.get(fd & 0xFFFFFFFF)
        if not f:
            s.bad(errno.EBADF)
        b = f.read(n)
        s.uc.mem_write(p, b)
        return len(b)

    k_396 = k_3

    def k_153(s, fd, p, n, o):
        "pread"
        f = s.fds.get(fd & 0xFFFFFFFF) or s.bad(errno.EBADF)
        at = f.tell()
        f.seek(o)
        b = f.read(n)
        f.seek(at)
        s.uc.mem_write(p, b)
        return len(b)

    k_414 = k_153

    def k_4(s, fd, p, n):
        "write"
        b = bytes(s.uc.mem_read(p, n))
        f = s.fds.get(fd & 0xFFFFFFFF)
        if f:
            f.write(b)
        elif fd & 0xFFFFFFFF > 2:
            s.bad(errno.EBADF)
        else:
            s.text += b
        return n

    k_397 = k_4

    def k_42(s):
        "pipe"
        r, w = os.pipe()
        os.set_blocking(r, False)
        q = s.newfd(os.fdopen(r, "rb", 0)), s.newfd(os.fdopen(w, "wb", 0))
        s.cur.x1 = q[1]
        if not s.arm:
            s.uc.reg_write(A6.UC_ARM64_REG_X1, q[1])
        return q[0]

    def newfd(s, f):
        fd = next(i for i in range(3, 9999) if i not in s.fds)
        s.fds[fd] = f
        return fd

    def k_136(s, p, m):
        "mkdir"
        os.mkdir(real(s.path(p)), m & 0o777)

    def k_128(s, p, q):
        "rename"
        os.rename(real(s.path(p)), real(s.path(q)))

    def k_10(s, p):
        "unlink"
        os.unlink(real(s.path(p)))

    def k_137(s, p):
        "rmdir"
        os.rmdir(real(s.path(p)))

    def rel(s, d, p):
        d &= 0xFFFFFFFF
        if d == 0xFFFFFFFE or s.uc.mem_read(p, 1) == b"/":
            s.base = ""
        else:
            f = s.fds.get(d) or s.bad(errno.EBADF)
            s.base = f + "/"

    def k_475(s, d, p, m):
        "mkdirat"
        s.rel(d, p)
        s.k_136(p, m)

    def k_472(s, d, p, fl):
        "unlinkat"
        s.rel(d, p)
        (s.k_137 if fl & 0x80 else s.k_10)(p)

    def k_465(s, d, p, e, q):
        "renameat"
        s.rel(d, p)
        x = real(s.path(p))
        s.rel(e, q)
        os.rename(x, real(s.path(q)))

    def k_470(s, d, p, b, fl):
        "fstatat64"
        s.rel(d, p)
        (s.k_340 if fl & 0x20 else s.k_338)(p, b)

    def k_466(s, d, p, m, fl):
        "faccessat"
        s.rel(d, p)
        s.k_33(p, m)

    def k_237(s, fd, n, v, z, p, o):
        "fsetxattr"
        s.xattr[os.fstat(s.fds[fd].fileno()).st_ino, s.cstr(n)] = bytes(s.uc.mem_read(v, z))

    def attr(s, f, n, v, z):
        x = s.xattr.get((f.st_ino, s.cstr(n)))
        if x is None:
            s.bad(93)
        if v:
            s.uc.mem_write(v, x[:z])
        return len(x)

    def k_235(s, fd, n, v, z, p, o):
        "fgetxattr"
        return s.attr(os.fstat(s.fds[fd].fileno()), n, v, z)

    def k_234(s, p, n, v, z, q, o):
        "getxattr"
        return s.attr(os.stat(real(s.path(p))), n, v, z)

    def k_240(s, p, b, z, o):
        "listxattr"
        return 0

    def k_241(s, fd, b, z, o):
        "flistxattr"
        return 0

    def k_95(s, fd):
        "fsync"
        return 0

    def k_15(s, p, m):
        "chmod"
        os.chmod(real(s.path(p)), m & 0o777 | 0o600)

    def k_124(s, fd, m):
        "fchmod"
        return 0

    def k_201(s, fd, n):
        "ftruncate"
        s.fds[fd].truncate(n)

    def k_121(s, fd, v, n):
        "writev"
        t = 0
        for i in range(n):
            a, z = s.r(v + 16 * i), s.r(v + 16 * i + 8)
            t += s.k_4(fd, a, z) if z else 0
        return t

    k_412 = k_121

    def k_5(s, p, fl, mode):
        "open"
        p = s.path(p)
        if s.trace:
            print("   path", p)
        r = real(p)
        if fl & 3 and not r.startswith(HOME["at"]):
            s.bad(errno.EROFS)
        if fl & 0xA00 == 0xA00 and os.path.exists(r):
            s.bad(errno.EEXIST)
        if not fl & 0x200 and not os.path.exists(r):
            s.bad(errno.ENOENT)
        if os.path.isdir(r):
            return s.newfd(p)
        return s.newfd(os.fdopen(os.open(r, fl & 0xE0F, 0o600), "r+b" if fl & 3 else "rb", 0))

    k_398 = k_5

    def k_463(s, d, p, fl, mode):
        "openat"
        s.rel(d, p)
        return s.k_5(p, fl, mode)

    k_464 = k_463

    def k_6(s, fd):
        "close"
        s.fds.pop(fd & 0xFFFFFFFF, None)
        s.dirs.pop(fd, None)

    k_399 = k_6

    def k_199(s, fd, o, w):
        "lseek"
        return s.fds[fd].seek(o - (1 << 64) if o >> 63 else o, w)

    def k_33(s, p, m):
        "access"
        if not os.path.exists(real(s.path(p))):
            s.bad(errno.ENOENT)

    def st(s, x, b):
        t = 1500000000
        s.uc.mem_write(b, struct.pack("<iHHQII ii 8q qqiIIIqq", 1, x.st_mode, x.st_nlink, x.st_ino, 0, 0, 0, 0, t, 0, t, 0, t, 0, t, 0, x.st_size, (x.st_size + 511) // 512, 4096, 0, 0, 0, 0, 0))

    def k_338(s, p, b):
        "stat64"
        s.st(os.stat(real(s.path(p))), b)

    def k_340(s, p, b):
        "lstat64"
        s.st(os.lstat(real(s.path(p))), b)

    def k_339(s, fd, b):
        "fstat64"
        f = s.fds.get(fd & 0xFFFFFFFF)
        if not f:
            if fd < 3:
                s.uc.mem_write(b, struct.pack("<iHH", 1, 0o20666, 1) + bytes(136))
                return 0
            s.bad(errno.EBADF)
        s.st(os.fstat(f.fileno()) if not isinstance(f, str) else os.stat(real(f)), b)

    k_188, k_190, k_189 = k_338, k_340, k_339

    def k_58(s, p, b, n):
        "readlink"
        p = real(s.path(p))
        x = os.readlink(p).encode()[:n]
        s.uc.mem_write(b, x)
        return len(x)

    def k_197(s, a, n, prot, fl, fd, o):
        "mmap"
        x = s.alloc(n) if not fl & 0x10 else a
        if not fl & 0x1000:
            f = s.fds.get(fd & 0xFFFFFFFF) or s.bad(errno.EBADF)
            f.seek(o)
            s.uc.mem_write(x, f.read(n))
        return x

    def k_73(s, a, n):
        "munmap"

    def k_74(s, a, n, p):
        "mprotect"

    def k_75(s, a, n, p):
        "madvise"

    def k_20(s):
        "getpid"
        return 100

    def k_39(s):
        "getppid"
        return 1

    def k_24(s):
        "getuid"
        return 501

    k_25 = k_43 = k_47 = k_24

    def k_327(s):
        "issetugid"
        return 0

    def k_46(s, n, p, o):
        "sigaction"

    def k_48(s, h, p, o):
        "sigprocmask"

    k_329 = k_48

    def k_54(s, fd, r, p):
        "ioctl"
        s.bad(errno.ENOTTY)

    def k_92(s, fd, c, a):
        "fcntl"
        if c == 50:
            f = s.fds.get(fd)
            s.uc.mem_write(a, (f if isinstance(f, str) else (f.name[len(ROOT):] if f.name.startswith(ROOT) else "/Applications/Test.app" + f.name[len(B + "app"):])).encode() + b"\0")
        return 0

    k_406 = k_92

    def k_116(s, t, z, m):
        "gettimeofday"
        if t:
            us = s.tick // 24
            s.uc.mem_write(t, struct.pack("<qq", 1500000000 + us // 10**6, us % 10**6))
        if m:
            s.w(m, s.tick)
        return 0

    def k_169(s, pid, op, p, n):
        "csops"
        if op == 0:
            s.w(p, 0x22000001, 4)
            return 0
        s.bad(errno.EINVAL)

    k_170 = k_169

    def k_194(s, w, p):
        "getrlimit"
        s.uc.mem_write(p, struct.pack("<QQ", 256, 1 << 62))

    def k_202(s, m, n, o, ol, nw, nl):
        "sysctl"
        k = tuple(s.r(m + 4 * i, 4) for i in range(n))
        if k == (0, 3):
            x = s.uc.mem_read(nw, nl).decode()
            v = SYSNAME.get(x)
            if s.trace:
                print("   sysctl", x)
            if v is None:
                s.bad(errno.ENOENT)
            v = struct.pack("<2I", *v)
        else:
            v = SYSCTL.get(k)
            if v is None and k[:2] == (1, 14):
                v = bytes(648)
            if v is None:
                if s.trace:
                    print("   sysctl missing", k)
                s.bad(errno.ENOENT)
            if isinstance(v, int):
                v = struct.pack("<I", v) if v < 1 << 32 and k not in WIDE else struct.pack("<Q", v)
        if o:
            z = s.r(ol) if ol else len(v)
            if z < len(v):
                s.uc.mem_write(o, v[:z])
                s.bad(errno.ENOMEM)
            s.uc.mem_write(o, v)
        if ol:
            s.w(ol, len(v))
        return 0

    def k_274(s, nm, nl, o, ol):
        "sysctlbyname"
        x = s.cstr(nm).decode()
        if s.trace:
            print("   sysctl", x)
        if x not in SYSNAME:
            s.bad(errno.ENOENT)
        v = SYSCTL[SYSNAME[x]]
        if isinstance(v, int):
            v = struct.pack("<I", v) if SYSNAME[x] not in WIDE else struct.pack("<Q", v)
        if o:
            s.uc.mem_write(o, v)
        if ol:
            s.w(ol, len(v))

    def k_286(s, p, m):
        "pthread_getugid_np"
        return 0

    def k_294(s, p):
        "shared_region_check"
        s.w(p, 0x180000000 - DELTA)

    def k_336(s, c, pid, fl, arg, b, n):
        "proc_info"
        if c == 2 and fl == 17:
            s.uc.mem_write(b, bytes(range(16)) + struct.pack("<5Q", 1000, 1, 0, 0, 0))
            return 56
        s.bad(errno.EPERM)

    def k_345(s, p, b):
        "statfs64"
        if not os.path.exists(real(s.path(p))):
            s.bad(errno.ENOENT)
        return s.k_346(0, b)

    def k_346(s, fd, b):
        "fstatfs64"
        s.uc.mem_write(b, struct.pack("<Ii5Q2iIIII16s1024s1024s", 4096, 1 << 20, 1 << 20, 1 << 19, 1 << 19, 1 << 20, 1 << 19, 1, 26, 0, 26, 0x1001, 0, b"apfs", b"/", b"/dev/disk0s1s1") + bytes(32))
        return 0

    def k_344(s, fd, b, n, pos):
        "getdirentries64"
        p = s.fds[fd & 0xFFFFFFFF]
        at = s.dirs.get(fd, 0)
        l = [".", ".."] + sorted(os.listdir(real(p)))
        o = b""
        while at < len(l):
            x = l[at].encode()
            q = real(p) + "/" + l[at]
            z = 21 + len(x) + 1 + 7 & ~7
            if len(o) + z > n:
                break
            at += 1
            o += (struct.pack("<QQHHB", os.lstat(q).st_ino, at, z, len(x), 10 if os.path.islink(q) else 4 if os.path.isdir(q) else 8) + x).ljust(z, b"\0")
        s.dirs[fd] = at
        s.uc.mem_write(b, o)
        if pos:
            s.w(pos, at)
        return len(o)

    dirs = {}

    def k_461(s, a):
        "getattrlistbulk"
        s.bad(errno.ENOTSUP)

    k_228 = k_461

    def k_366(s, a, b, c, d, e, f):
        "bsdthread_register"
        s.tstart, s.wstart, s.psize = a, b, c & 0xFFFFFFFF
        s.w(d + 16, 0x2000)
        s.selfoff = s.r(d + 24, 4) + s.r(d + 32, 4)
        return 0x400000FF

    def k_367(s):
        "workq_open"
        return 0

    def k_368(s, o, e, a, p):
        "workq_kernreturn"
        o, a, p = o & 0xFFFFFFFF, a & 0xFFFFFFFF, p & 0xFFFFFFFF
        if o == 0x20:
            q = [k for k in range(6) if p >> 8 + k & 1]
            for _ in range(a):
                s.reqs.append(((0x05, 0x09, 0x11, 0x15, 0x19, 0x21)[q[-1]] if q else 0x15, 0x10000 if p >> 31 else 0))
            s.workers()
            return 0
        if o in (4, 0x40, 0x100):
            t = s.cur
            if o != 4 and a and a < 1 << 31:
                n = s.events(t.kq, e, a, e, a, 0, 0, 2)
                if n:
                    return n
            s.unbind(t)
            t.wait = "idle"
            s.idle.append(t)
            s.stop = True
            s.workers()
            s.kicks()
            return 0
        if o in (0x10, 0x80, 0x200):
            return 0
        s.die("workq", hex(o))

    def k_372(s):
        "thread_selfid"
        return 0x5001 + s.cur.no

    def k_381(s, p, c, a):
        "mac_syscall"
        s.bad(errno.ENOSYS)

    def k_515(s, o, a, v, w):
        "ulock_wait"
        if s.r(a, 4) != v & 0xFFFFFFFF:
            return 0
        o_ = o & 0x1000000
        w &= 0xFFFFFFFF
        s.cur.late = (-errno.ETIMEDOUT, 0) if o_ else (errno.ETIMEDOUT, 1)
        return s.block(("ulock", a), s.ns(w * 1000) if w else None)

    def k_516(s, o, a, w):
        "ulock_wake"
        if s.wake(("ulock", a), 1 << 30 if o & 0x100 else 1):
            return 0
        if o & 0x1000000:
            return -errno.ENOENT
        s.bad(errno.ENOENT)

    def mutex(s, m):
        return s.mutexes.setdefault(m, {"high": 0, "pre": 0, "seq": 0, "q": []})

    def k_301(s, m, g, u, t, f):
        "psynch_mutexwait"
        k, n = s.mutex(m), g & 0xFFFFFF00
        k["high"] = max(k["high"], n)
        first = f & 0x1C0 == 0x80
        if k["pre"] and (first or n == k["seq"]):
            k["pre"] = 0
            return (k["high"] if k["q"] else n) | 3
        k["q"].append((n, s.cur))
        return s.block(("mutex", m, n))

    def k_302(s, m, g, u, t, f):
        "psynch_mutexdrop"
        k, n, first = s.mutex(m), (u & 0xFFFFFF00) + 0x100 & 0xFFFFFFFF, f & 0x1C0 == 0x80
        k["q"].sort(key=lambda x: x[0])
        w = k["q"][:1] if first else [x for x in k["q"] if x[0] == n][:1]
        if w:
            k["q"].remove(w[0])
            s.wake(("mutex", m, w[0][0]), 1, k["high"] | 3)
            if not k["q"]:
                k["high"] = 0
            return 0
        k["pre"], k["seq"] = 1, g & 0xFFFFFF00 if first else n
        return g & 0xFFFFFFFF | 4 if first else 0

    def k_303(s, c, ls, ud, f, m, mu, t):
        "psynch_cvbroad"
        return s.wake(("cv", c), 1 << 30) << 8

    def k_304(s, c, ls, u, t, m, mu, x, f):
        "psynch_cvsignal"
        return s.wake(("cv", c)) << 8

    def k_305(s, c, ls, u, m, mu, f, sec, ns):
        "psynch_cvwait"
        if m:
            s.k_302(m, mu & 0xFFFFFFFF, mu >> 32, 0, f)
        s.cur.late = errno.ETIMEDOUT, 1
        return s.block(("cv", c), s.ns(sec * 10**9 + (ns & 0xFFFFFFFF)) if sec or ns else None)

    def k_312(s, a):
        return 0

    def k_360(s, f, a, st, t, fl):
        "bsdthread_create"
        st0 = st
        if not fl & 0x01000000:
            t = s.alloc(st + 0x4000 + (s.psize + 0x3FFF & ~0x3FFF)) + 0x4000 + st
            st = t
        n = s.spawn(s.tstart, (t, s.newport(), f, a, st0, fl), st - 64, "thread %d" % len(s.threads))
        n.tport = s.port
        if s.selfoff:
            s.w(t + s.selfoff, n.tport)
        return t

    def k_361(s, a, n, p, sem):
        "bsdthread_terminate"
        if sem:
            s.t_33(sem)
        s.threads.remove(s.cur)
        s.cur.wait = "dead"
        s.stop = True

    def k_328(s, sig):
        "pthread_kill"
        s.die("signal", sig)

    def k_331(s, a):
        "disable_threadsignal"
        return 0

    def k_332(s):
        "pthread_canceled"
        s.bad(errno.EINVAL)

    k_333 = k_332

    def k_334(s, sem, m, to, rel, sec, ns):
        "semwait_signal"
        if m & 0xFFFFFFFF:
            s.t_33(m & 0xFFFFFFFF)
        s.cur.late = errno.ETIMEDOUT, 1
        return s.t_36(sem & 0xFFFFFFFF, s.ns(sec * 10**9 + (ns & 0xFFFFFFFF)) if to & 0xFFFFFFFF else None)

    k_423 = k_334

    def k_478(s, c, a, b, d):
        "bsdthread_ctl"
        return 0

    def workers(s):
        while s.reqs:
            cl, fl = s.reqs.pop(0)
            t, fl = s.worker(fl | cl)
            t.start = s.wstart, (t.self_, t.tport, t.low, 0, fl, 0), t.self_ - 64

    def k_483(s, c, f, g, h, i, j):
        "csrctl"
        s.bad(errno.ENOSYS)

    def k_500(s, p, n):
        "getentropy"
        s.uc.mem_write(p, bytes((i * 37 + 11) & 255 for i in range(n)))

    def k_357(s, a, b):
        "getaudit_addr"
        s.bad(errno.EPERM)

    def k_374(s, kq, c, nc, e, ne, d, da, fl):
        "kevent_qos"
        return s.events(0, c, nc, e, ne, d, da, fl)

    def k_375(s, i, c, nc, e, ne, d, da, fl):
        "kevent_id"
        return s.events(i, c, nc, e, ne, d, da, fl)

    KEV = "<QhHiQIIq4Q"

    def events(s, kq, c, nc, e, ne, d, da, fl):
        nc, ne, fl, n = nc & 0xFFFFFFFF, ne & 0xFFFFFFFF, fl & 0xFFFFFFFF, 0
        for i in range(nc):
            k = list(struct.unpack(s.KEV, s.uc.mem_read(c + 72 * i, 72)))
            if s.trace:
                print("   change", hex(kq), "filter", k[1], "flags", hex(k[2]), "qos", hex(k[3] & 0xFFFFFFFF), "ident", hex(k[0]), "fflags", hex(k[5]), "data", hex(k[7] & M64), [hex(x) for x in k[8:]])
            r = s.change(kq, k)
            if s.stop:
                t = s.cur
                t.done = lambda v: 0
                return 0
            if (r or k[2] & 0x40) and n < ne:
                k[2] |= 0x4000
                k[7] = r
                s.uc.mem_write(e + 72 * n, struct.pack(s.KEV, *k))
                n += 1
        if not fl & 2 and ne > n:
            buf = [d, s.r(da) if da else 0]
            n += s.collect(kq, e + 72 * n, ne - n, buf, lambda k: True)
            if da:
                s.w(da, buf[1])
            if not n and not fl & 1:
                s.die("kevent wait")
        s.kicks()
        return n

    def change(s, kq, k):
        ident, filt, flags, qos, udata, ff, xf, data, *ext = k
        key = (kq, filt, ident, udata if flags & 0x100 else 0)
        n = s.kev.get(key)
        if filt == -17:
            return s.wlchange(kq, key, n, k)
        if flags & 2:
            if not n:
                return errno.ENOENT
            if not flags & 4 and n["flags"] & 0x180 == 0x180 and not n["on"]:
                n["late"] = True
                return errno.EINPROGRESS
            s.untimer(n)
            del s.kev[key]
            return 0
        if n and flags & 4 and n.get("late"):
            n["on"] = True
            return 0
        if not n:
            if not flags & 1:
                return errno.ENOENT
            if filt not in (-1, -2, -4, -5, -6, -7, -8, -10, -12, -14):
                s.die("event filter", filt)
            n = s.kev[key] = {"key": key, "active": False, "timer": None, "qos": qos}
        n["flags"] = flags & 0x1B0
        n["on"] = not flags & 8 if flags & 13 else n["on"]
        if filt == -10:
            op = ff & 0xC0000000
            v = n.get("ff", 0)
            n["ff"] = v & ff if op == 0x40000000 else v | ff & 0xFFFFFF if op == 0x80000000 else ff & 0xFFFFFF if op == 0xC0000000 or flags & 1 else v
            if ff & 0x01000000:
                n["active"] = True
        else:
            n["ff"] = ff
        n["udata"], n["data"], n["ext"] = udata, data, ext
        if qos:
            n["qos"] = qos
        if filt == -7:
            s.untimer(n)
            n["active"] = False
            u = {1: 10**9, 2: 1000, 4: 1}.get(ff & 7, 10**6)
            at = data if ff & 0x100 else data * u * 3 // 125
            if ff & 8 and not ff & 0x100:
                at -= 1500000000 * 24000000
            elif not ff & 8:
                at += s.tick

            def fire():
                n["active"], n["timer"] = True, None
                s.kicks()
            n["timer"] = Timer(max(at, s.tick), fire)
            s.timers.append(n["timer"])
        return 0

    def untimer(s, n):
        if n["timer"] in s.timers:
            s.timers.remove(n["timer"])

    def wlchange(s, kq, key, n, k):
        ident, filt, flags, qos, udata, ff, xf, data, *ext = k
        if not n and flags & 2:
            return 0 if flags & 1 else errno.ENOENT
        err, addr, val = 0, ext[1], 0
        if addr:
            val = s.r(addr)
            k[11] = val
            if (val ^ ext[3]) & ext[2]:
                err = errno.ESTALE
        if ff & 0x20 and s.owner.get(kq) == s.cur.tport:
            s.owner[kq] = 0
        if ff & 0x80:
            s.owner[kq] = val & 0xFFFFFFFC
        quiet = 0 if ff & 0x100 else err
        if err:
            return quiet
        cmd = ff & 15
        if flags & 2:
            if not n:
                return errno.ENOENT
            del s.kev[key]
            return 0
        if not n:
            if not flags & 1:
                return errno.ENOENT
            if cmd == 1 and any(x["key"][0] == kq and x["ff"] & 1 for x in s.kev.values() if x["key"][1] == -17):
                return errno.EALREADY
            n = s.kev[key] = {"key": key, "active": False, "timer": None, "qos": qos, "ff": 0, "on": True}
        n["flags"] = flags & 0x1B0
        if cmd == 8 and n["ff"] & 8:
            return errno.EALREADY
        n["ff"] |= ff & 15
        n["udata"], n["data"], n["ext"] = udata, data, k[8:]
        if ff & 0x10 or cmd == 1 and qos:
            n["qos"] = qos
        if cmd == 1:
            n["active"] = True
        elif cmd == 8:
            s.wake(("wl", key))
        elif cmd == 4 and not n["ff"] & 8:
            s.kicks()
            s.block(("wl", key))
        return 0

    def ready_(s, n):
        kq, filt, ident, _ = n["key"]
        if not n["on"]:
            return False
        if n.get("late"):
            return True
        if filt == -8:
            return any(s.mq.get(p) for p in [ident] + s.sets.get(ident, []))
        if filt == -17:
            return n["active"] and n["ff"] & 1 and not s.owner.get(kq)
        return n["active"]

    def collect(s, kq, e, ne, buf, want):
        c = 0
        for n in [x for x in s.kev.values() if x["key"][0] == kq]:
            if c == ne:
                break
            if not s.ready_(n) or not want(n):
                continue
            _, filt, ident, _ = n["key"]
            ff, data, ext = n["ff"], n["data"], list(n["ext"])
            if n.get("late"):
                s.uc.mem_write(e + 72 * c, struct.pack(s.KEV, ident, filt, 0x190, n["qos"], n["udata"], 0, 0, 0, 0, 0, 0, 0))
                s.untimer(n)
                del s.kev[n["key"]]
                c += 1
                continue
            if filt == -8:
                if ff & 2:
                    p, bits, reply, rest = s.fetch(ident)
                    z = 16 + len(rest) + 68
                    at = ext[0]
                    if not at:
                        buf[1] = buf[1] - z & ~15
                        at = buf[0] + buf[1]
                    opt = ff
                    z = 16 + len(rest) + {0: 8, 1: 12, 2: 20, 3: 52, 4: 60, 7: 68}[opt >> 24 & 15]
                    ff = s.deliver(at, opt, p, bits, reply, rest)
                    ext[0], ext[1], ext[2], data = at, z, 0, 0
                else:
                    data = next(p for p in [ident] + s.sets.get(ident, []) if s.mq.get(p))
            elif filt == -7:
                data = 1
            n["active"] = False
            if n["flags"] & 0x80:
                n["on"] = False
            s.uc.mem_write(e + 72 * c, struct.pack(s.KEV, ident, filt, n["flags"], n["qos"], n["udata"], ff, 0, data, *ext))
            if s.trace:
                print("   event", hex(kq), "filter", filt, "ident", hex(ident), "fflags", hex(ff), "data", hex(data & M64))
            c += 1
            if n["flags"] & 0x10:
                s.untimer(n)
                del s.kev[n["key"]]
        return c

    def kicks(s):
        while True:
            q = [n for n in s.kev.values() if s.ready_(n) and n["key"][0] not in s.bound]
            q = [n for n in q if n["key"][0] or not (n["qos"] & 0x02000000 and s.manager)]
            if not q:
                return
            n = q[0]
            kq = n["key"][0]
            mgr = not kq and bool(n["qos"] & 0x02000000)
            same = (lambda x: bool(x["qos"] & 0x02000000) == mgr) if not kq else lambda x: True
            i = [k for k in range(6) if n["qos"] >> 8 + k & 1]
            fl = (0x21 if mgr else (0x05, 0x09, 0x11, 0x15, 0x19, 0x21)[i[-1]] if i else 0x15) | 0x80000 | (0x400000 if kq else 0) | (0x100000 if mgr else 0)
            t, fl = s.worker(fl)
            el = t.self_ - 16 * 72
            top = el - 8
            s.w(top, kq)
            buf = [top - 0x8000, 0x8000]
            c = s.collect(kq, el, 16, buf, same)
            t.kq, t.mgr = kq, mgr
            if kq:
                s.bound[kq] = t
            if mgr:
                s.manager = t
            t.start = s.wstart, (t.self_, t.tport, t.low, el, fl, c), top - 0x8000 - 64

    def worker(s, fl):
        fl |= 0x40000
        if s.idle:
            t = s.idle.pop()
            t.wait = None
            s.ready.append(t)
            return t, fl | 0x20000
        low = s.alloc(0x90000)
        t = s.spawn(None, (), 0, "worker %d" % len(s.threads))
        t.self_, t.low, t.tport = low + 0x80000, low, s.newport()
        return t, fl

    def unbind(s, t):
        if t.kq:
            s.bound.pop(t.kq, None)
            s.owner[t.kq] = 0 if s.owner.get(t.kq) == t.tport else s.owner.get(t.kq, 0)
        if t.mgr:
            s.manager = None
        t.kq, t.mgr = 0, False

    def k_363(s, kq, c, nc, e, ne, t):
        "kevent"
        return 0

    k_369 = k_363

    def k_362(s):
        "kqueue"
        return 40

    def k_521(s, *a):
        s.bad(errno.ENOSYS)

    def k_180(s, a):
        "kdebug_trace"

    k_179 = k_178 = k_177 = k_180

    def k_266(s, p, fl, m):
        "shm_open"
        s.bad(errno.ENOENT)

    def k_220(s, p, al, b, n, o):
        "getattrlist"
        s.bad(errno.ENOTSUP)

    def d_NSVersionOfLinkTimeLibrary(s, p):
        return -1

    def d_dyld_image_count(s):
        return len(s.imgs)

    def d_dyld_get_image_header(s, i):
        return s.imgs[i][0] if i < len(s.imgs) else 0

    def d_dyld_get_image_name(s, i):
        return s.imgs[i][1] if i < len(s.imgs) else 0

    def d_dyld_get_image_vmaddr_slide(s, i):
        return (s.tb if i == 0 else -DELTA) & M64 if i < len(s.imgs) else 0

    def d_dyld_get_image_slide(s, h):
        return (s.tb if h == s.tb else -DELTA) & M64

    def d_dyld_get_sdk_version(s, h):
        return 0xB0000

    def d_dyld_get_program_sdk_version(s):
        return 0xB0000

    def d_dyld_get_image_uuid(s, h, p):
        return 0

    def d_NSGetExecutablePath(s, b, n):
        s.uc.mem_write(b, b"/Applications/Test.app/Test\0")
        return 0

    def d_dyld_register_func_for_add_image(s, f):
        s.seq([(f, h, (s.tb if h == s.tb else -DELTA) & M64) for h, _ in s.imgs])

    def d_dyld_register_func_for_remove_image(s, f):
        return 0

    def d_dyld_initializer(s):
        return 0

    def d_dlerror(s):
        return s.err if hasattr(s, "err") else 0

    def d_dlopen(s, p, m):
        if not p:
            return 0xFFFFFFFE
        x = s.cstr(p).decode()
        x = os.path.normpath(os.path.join(os.path.dirname(x), os.readlink(real(x)))) if os.path.islink(real(x)) else x
        for i, l in enumerate(s.libs):
            if l == x:
                return s.imgs[i + 1][0]
        s.logs.append("dlopen " + x)
        s.err = s.put(b"not loaded\0")
        return 0

    logs = []

    def d_dlopen_preflight(s, p):
        return s.cstr(p).decode() in s.libs

    def d_dlclose(s, h):
        return 0

    def d_dlsym(s, h, p):
        x = "_" + s.cstr(p).decode()
        v = s.n.get(x)
        v = s.host(v) if v else 0
        if not v:
            s.err = s.put(b"no symbol\0")
            s.logs.append("dlsym " + x)
        return v

    def d_dladdr(s, a, o):
        r = s.image(a)
        if not r:
            return 0
        s.uc.mem_write(o, struct.pack("<4Q", r[1], r[0], 0, 0))
        return 1

    def image(s, a):
        if s.tb <= a < s.tb + 0x100000:
            return s.imgs[0]
        if s.arm and CODE <= a < CODE + s.csz:
            i = np.searchsorted(s.syms[0], a & ~1, "right") - 1
            g = s.syms[1][i]
            if not g.startswith("g_"):
                return None
            a = int(g[2:], 16) - DELTA
        m = s.c.image_at(a + DELTA)
        return s.bypath.get(m[0].path) if m else None

    def d_dyld_image_path_containing_address(s, a):
        r = s.image(a)
        return r[1] if r else 0

    def d_dyld_image_header_containing_address(s, a):
        r = s.image(a)
        return r[0] if r else 0

    def d_dyld_get_shared_cache_uuid(s, p):
        return 0

    def d_dyld_get_shared_cache_range(s, p):
        s.w(p, 0x35898000)
        return 0x180000000 - DELTA

    def d_dyld_process_is_restricted(s):
        return 0

    def d_dyld_shared_cache_iterate_text(s, u, b):
        return -1

    def d_dyld_is_memory_immutable(s, a, n):
        return 0

    def d_tlv_atexit(s, f, a):
        return 0

    def d_dyld_find_unwind_sections(s, a, o):
        r = s.image(a)
        if not r:
            return 0
        e, u = s.sect(r[0], b"__TEXT", b"__eh_frame"), s.sect(r[0], b"__TEXT", b"__unwind_info")
        for i, v in enumerate((r[0], *e, *u)):
            s.w(o + 8 * i, v)
        return 1

    def d_dyld_objc_notify_register(s, a, b, c):
        s.notify = b
        n = len(s.imgs)
        p = s.put(struct.pack("<%dQ" % n, *[x[1] for x in s.imgs]))
        h = s.put(struct.pack("<%dQ" % n, *[x[0] for x in s.imgs]))
        s.seq([(a, n, p, h)])


SYSNAME = {"hw.ncpu": (6, 3), "hw.pagesize": (6, 7), "hw.memsize": (6, 24), "kern.osversion": (1, 65), "hw.machine": (6, 1), "hw.model": (6, 2), "kern.osrelease": (1, 2), "kern.ostype": (1, 1), "hw.activecpu": (6, 25), "hw.logicalcpu_max": (6, 103), "hw.physicalcpu_max": (6, 101), "hw.logicalcpu": (6, 102), "hw.physicalcpu": (6, 100), "kern.maxfilesperproc": (1, 29), "kern.hostname": (1, 10), "kern.bootargs": (1, 200), "kern.osproductversion": (1, 201)}
SYSCTL = {(6, 3): 2, (6, 7): 16384, (6, 24): 1 << 30, (1, 65): b"15A372\0", (6, 1): b"iPhone6,1\0", (6, 2): b"N51AP\0", (1, 2): b"17.0.0\0", (1, 1): b"Darwin\0", (6, 25): 2, (6, 103): 2, (6, 101): 2, (6, 102): 2, (6, 100): 2, (1, 29): 256, (1, 10): b"iPhone\0", (1, 59): 0x5E000000 if False else STK + SSZ, (1, 200): b"\0", (1, 201): b"11.0\0", (1, 21): b"\0" * 16, (6, 5): 1 << 30, (6, 15): 1 << 30}
WIDE = {(6, 24), (1, 59), (6, 7)}


def setup(srcs, tag):
    c = job.fixed(cache.Cache(B + "cache11"))
    c.path = B + "cache11"
    libs = job.closure(c, [FND, CSI], SKIP[:0])
    n = {}
    for p in libs:
        m = c.bypath[p]
        for k, v in c.exports(m).items():
            if v[0] != "re":
                n[k] = v[1]
    allsym = {}
    for p in libs:
        m = c.bypath[p]
        for a, k in c.symbols(m) + c.locals(m):
            if k != "<redacted>" or a not in allsym:
                allsym[a] = k
            n.setdefault(k, a)
    for p in libs:
        for k, v in c.exports(c.bypath[p]).items():
            if v[0] == "re" and (v[2] or k) in n:
                n.setdefault(k, n[v[2] or k])
    n = {k: c.thru.get(v, v) for k, v in n.items()}
    path = testimg.build(srcs, B + tag, ["-isysroot", subprocess.check_output(["xcrun", "--show-sdk-path"], text=True).strip(), "-fno-objc-convert-messages-to-runtime-calls"])
    im, ptrs, sym = testimg.write(path, B + tag + ".job", n, c, B + "fnd/job")
    fns = {int(l.split()[1], 16) for l in open(B + tag + ".job") if l.startswith("fn ")}
    return c, libs, n, allsym, im, ptrs, sym, fns


JMP = dict(job.JMP, _sigprocmask="G_sigprocmask")


def link(tag, n, fns):
    o = B + tag
    X = B + "translator/xlate"
    subprocess.check_call([X, o + ".job", "-elf", "-dir", B, "-live", B + "fnd/live", "-min", "%x" % BASE, "-o", o + ".o"], stderr=subprocess.DEVNULL)
    cc = [run.LL + "clang", "-target", "thumbv7s-none-eabihf", "-mfpu=neon-vfpv4", "-mcpu=swift", "-ffreestanding", "-Os", "-ffixed-r9", "-fno-builtin"]
    df = run.asmdefs(n) + ["-D%s=g_%x" % (v, n[k]) for k, v in JMP.items()]
    objs = [o + ".o"] + [B + "fnd/%s/%d.o" % ("d" if DEV else "o", i) for i in range(16)]
    if not DEV and os.path.exists(B + "fnd/o/fix.o"):
        objs.insert(1, B + "fnd/o/fix.o")
    for f in ("rt.c", "mem.c", "math.c", "crypto.c", "eh.c", "eh.S", "msgsend.S", "jmp.c", "jmp.S"):
        objs.append(o + "." + f + ".o")
        subprocess.check_call(cc + df + ["-c", B + "../runtime/" + f, "-o", objs[-1]])
    und, have = set(), set()
    for x in subprocess.check_output([run.LL + "llvm-nm"] + objs, text=True, stderr=subprocess.DEVNULL).splitlines():
        q = x.split()
        if len(q) >= 2:
            (und if q[-2] == "U" else have).add(q[-1])
    miss = sorted(und - have - {"__exidx_start", "__exidx_end"})
    uw = {"g_%x" % n[k]: v for k, v in run.UNWIND.items()}
    hooks = {x: HOOK + 4 * i for i, x in enumerate([m for m in miss if m not in uw])}
    subprocess.check_call(["/opt/homebrew/opt/lld/bin/ld.lld", "-static", "-z", "muldefs", "--no-warn-mismatch", "-Ttext=%#x" % CODE, "-e", "0", "-o", o + ".elf"] + objs + ["--target2=abs"] + ["--defsym=%s=%s" % x for x in uw.items() if x[0] in miss] + ["--defsym=%s=%#x" % (x, h | 1) for x, h in hooks.items()])
    return o + ".elf", hooks


def begin(vm, sym, ptrs):
    c = vm.c
    vm.imgs = [(vm.tb, vm.put(b"/Applications/Test.app/Test\0"))] + [(c.bypath[p].addr - DELTA, vm.put(p.encode() + b"\0")) for p in vm.libs]
    vm.bypath = {p: vm.imgs[i + 1] for i, p in enumerate(vm.libs)}
    strs = lambda l: vm.put(struct.pack("<%dQ" % (len(l) + 1), *[vm.put(x.encode() + b"\0") for x in l], 0))
    argv, envp = strs(["/Applications/Test.app/Test"]), strs(["HOME=/var/mobile", "MallocNanoZone=0", "TMPDIR=/tmp/", "USER=mobile"])
    apple = strs(["executable_path=/Applications/Test.app/Test", "stack_guard=0x1234567800", "malloc_entropy=0x1,0x2", "ptr_munge=", "main_stack=0x%x,0x%x,0x%x,0x%x" % (STK + SSZ, SSZ - 0x4000, STK, SSZ)])
    d = [vm.n[k] - DELTA for k in ("_NXArgc", "_NXArgv", "_environ", "___progname")]
    vm.w(d[0], 1, 4)
    vm.w(d[1], argv)
    vm.w(d[2], envp)
    vm.w(d[3], vm.put(b"Test\0"))
    tls = vm.put(struct.pack("<4Q", 0, 0, 0, 0x203) + bytes(2048))
    vm.uc.reg_write(A7.UC_ARM_REG_C13_C0_3 if vm.arm else A6.UC_ARM64_REG_TPIDRRO_EL0, tls)
    pv = vm.put(struct.pack("<5Q", vm.tb, *d))
    a = (1, argv, envp, apple, pv)
    vm.call(vm.host(0x18002BA94) & ~1, *a)
    seen, order = set(), []

    def visit(p):
        if p in seen or p not in c.bypath:
            return
        seen.add(p)
        for _, x in c.bypath[p].deps:
            visit(x)
        order.append(p)

    visit("/usr/lib/libSystem.B.dylib")
    visit(FND)
    visit(CSI)
    for p in order:
        m = c.bypath[p]
        if vm.notify:
            vm.call(vm.notify & ~1, vm.bypath[p][1], vm.bypath[p][0])
        if p in ("/usr/lib/libSystem.B.dylib",) + SKIP:
            continue
        for s in m.sects:
            if s[1] == "__mod_init_func":
                for k in range(s[2], s[2] + s[3], 8):
                    vm.call(vm.host(c.ptr(k)) & ~1, *a)
    vm.call(vm.notify & ~1, vm.imgs[0][1], vm.imgs[0][0])


def main():
    t0 = time.time()
    c, libs, n, names, im, ptrs, sym, fns = setup([os.path.dirname(os.path.abspath(__file__)) + "/fnd.m"], TAG)
    which = os.environ.get("ONLY", "both")
    elf, hooks = link(TAG, n, fns) if which != "orig" else (None, {})
    fl = sorted(names.items())
    fl = np.array([x[0] for x in fl], "u8"), [x[1] for x in fl]
    dy = c.bypath[SKIP[0]]
    loader = {v[1]: k for k, v in c.exports(dy).items() if v[0] == "fn" and any(x[1] == "__text" and x[2] <= v[1] < x[2] + x[3] for x in dy.sects)}
    print("built in %.0f s" % (time.time() - t0))
    res = []
    for arm in (False, True):
        if which != "both" and which != ("arm" if arm else "orig"):
            continue
        vm = Sys(c, n, im, libs, arm, hooks)
        vm.logs = []
        vm.fn = fl
        if arm:
            es = run.load_elf(vm, elf)
            vm.fnset = fns
            vm.csz = max(vm.syms[0]) + 0x1000 - CODE
            for x, h in hooks.items():
                vm.ids[h] = "rt_svc" if x == "rt_svc" else loader.get(int(x[2:], 16), x) if x.startswith("g_") else x
                vm.uc.mem_write(h, struct.pack("<2H", 0xDF00, 0x4770))
            host = {int(k[2:], 16): v | 1 for k, v in es.items() if k.startswith("g_")}
            host.update({int(x[2:], 16): h | 1 for x, h in hooks.items() if x.startswith("g_")})
            j = len(hooks)
            for x in loader:
                if x not in host:
                    host[x] = (HOOK + 4 * j) | 1
                    vm.ids[HOOK + 4 * j] = loader[x]
                    vm.uc.mem_write(HOOK + 4 * j, struct.pack("<2H", 0xDF00, 0x4770))
                    j += 1
            for a, v in c.thru.items():
                if v in host:
                    host[a] = host[v]
            r = np.load(B + "rebase11.npy")
            ks = np.array(sorted(host), "u8")
            hv = np.array([host[int(x)] for x in ks], "u8")
            i = np.minimum(np.searchsorted(ks, r[1]), len(ks) - 1)
            m = ks[i] == r[1]
            for at, v in zip(r[0][m].tolist(), hv[i[m]].tolist()):
                vm.w(at - DELTA, v)
            for at, v in ptrs.items():
                if v in host:
                    vm.w(vm.tb + at, host[v])
            vm.host = lambda v: host.get(v, v - DELTA)
        else:
            vm.host = lambda v: v - DELTA
            for x, k in loader.items():
                vm.ids[x - DELTA] = k
                vm.uc.mem_write(x - DELTA, struct.pack("<2I", 0xD4000001, 0xD65F03C0))
        for slot, v in c.over.items():
            vm.w(slot - DELTA, vm.host(v))
        if arm and "EH" in os.environ:
            def frame(uc, pc, z, _):
                x = uc.reg_read(A7.UC_ARM_REG_R0)
                i = np.searchsorted(vm.syms[0], x, "right") - 1
                g = vm.syms[1][i]
                print("frame %x" % x, vm.name(int(g[2:], 16)) if g.startswith("g_") else g)
            x = es["rt_eh_find"] & ~1
            vm.uc.hook_add(U.UC_HOOK_CODE, frame, None, x, x + 1)
        if "COVER" in os.environ and not arm:
            seen = set()
            vm.uc.hook_add(U.UC_HOOK_BLOCK, lambda uc, a, z, _: seen.add(a))
        t0 = time.time()
        try:
            vm.dirs = {}
            HOME["at"] = B + "home/%s%s" % ("arm" if arm else "orig", os.environ.get("PART", ""))
            shutil.rmtree(HOME["at"], ignore_errors=True)
            for d in ("tmp", "mobile/Documents", "mobile/Library/Caches", "mobile/Library/Preferences"):
                os.makedirs(HOME["at"] + "/" + d)
            begin(vm, sym, ptrs)
            print("translated" if arm else "original", "booted in %.1f s" % (time.time() - t0))
        except Err as e:
            print(e)
            res.append(None)
            continue
        got, k = [], 0
        for i in range(13):
            if "PART" in os.environ and str(i) != os.environ["PART"]:
                continue
            try:
                k = vm.call(vm.host(BASE + sym["_run_fnd"]) & ~1, LOG, i)
                got += bytes(vm.uc.mem_read(LOG, k)).decode("utf8", "replace").split("\n")
            except Err as e:
                b = bytes(vm.uc.mem_read(LOG, 0x40000))
                k = b.index(0)
                got += b[:k].decode("utf8", "replace").split("\n")
                print("part", i, e)
                if "GO" not in os.environ:
                    break
            vm.uc.mem_write(LOG, bytes(k))
        if True:
            res.append(got)
            print("ran in %.1f s" % (time.time() - t0))
        if "COVER" in os.environ and not arm:
            al = np.array(sorted(int(l.split()[1], 16) for l in open(B + "fnd/job") if l.startswith("fn ")), "u8")
            q = np.array(sorted(seen), "u8") + np.uint64(DELTA)
            i = np.unique(np.searchsorted(al, q[q < BASE], "right") - 1)
            with open(B + "fnd/cover.%s" % os.environ.get("PART", "all"), "w") as o:
                o.writelines("%x\n" % x for x in al[i[i >= 0]])
            print("reached", len(i), "functions")
        if vm.text:
            print("output:", vm.text.decode("utf8", "replace")[-1500:])
        if vm.logs:
            print("asked for:", sorted(set(vm.logs))[:20])
    if len(res) == 2 and all(res):
        d = [(x, y) for x, y in zip(*res) if x != y]
        print("lines", len(res[0]), len(res[1]), "same" if res[0] == res[1] else "DIFFERENT %d" % len(d))
        for x, y in d[:20]:
            print("  original  ", x[:200])
            print("  translated", y[:200])
        return res[0] != res[1]
    if res and res[0]:
        print("\n".join(res[0])[:20000])
    return 1


if __name__ == "__main__":
    sys.exit(main())
