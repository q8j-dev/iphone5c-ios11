import ctypes
import mmap
import os
import re
import struct
import subprocess
import sys

import testimg
from testimg import B, BASE, DELTA

import cache
import job
import numpy as np
import unicorn as U
from unicorn import arm64_const as A6
from unicorn import arm_const as A7

LL = "/opt/homebrew/opt/llvm/bin/"
CODE, HOOK, HEAP, TLS, STK, LOG = 0x70000000, 0x73000000, 0x64000000, 0x6E000000, 0x6F000000, 0x6D000000
HSZ = 0x2000000
STOP = HOOK + 0xFF000
OBJC = "/usr/lib/libobjc.A.dylib"


def filemap(path, off, size):
    f = open(path, "rb")
    m = mmap.mmap(f.fileno(), size, flags=mmap.MAP_PRIVATE, prot=mmap.PROT_READ | mmap.PROT_WRITE, offset=off)
    return m, ctypes.addressof(ctypes.c_char.from_buffer(m))


class VM:
    def __init__(s, c, n, im, ptrs, arm):
        s.arm, s.c, s.n = arm, c, n
        s.uc = U.Uc(U.UC_ARCH_ARM, U.UC_MODE_THUMB) if arm else U.Uc(U.UC_ARCH_ARM64, U.UC_MODE_ARM)
        if arm:
            s.uc.ctl_set_cpu_model(A7.UC_CPU_ARM_CORTEX_A15)
        s.keep = []
        t, d, l = c.maps
        for path, off, m in ((c.path, t[2], t), (B + "data11", 0, d)):
            k, p = filemap(path, off, m[1])
            s.keep.append(k)
            s.uc.mem_map_ptr(m[0] - DELTA, m[1], U.UC_PROT_READ | (U.UC_PROT_WRITE if m is d else 0 if arm else U.UC_PROT_EXEC), p)
        s.tb = BASE - DELTA
        s.uc.mem_map(s.tb, (len(im) + 0x3FFF) & ~0x3FFF)
        s.uc.mem_write(s.tb, bytes(im))
        s.uc.mem_map(HEAP, HSZ, 3)
        s.uc.mem_map(TLS, 0x10000, 3)
        s.uc.mem_map(STK, 0x100000, 3)
        s.uc.mem_map(LOG, 0x10000, 3)
        s.uc.mem_map(HOOK, 0x100000, 5)
        s.brk, s.sizes, s.freed = HEAP + 16, {}, {}
        s.time, s.map_images, s.logs, s.ins = 0, None, [], 0
        s.ids, s.once, s.keys = {}, set(), 300
        s.uc.hook_add(U.UC_HOOK_INTR, s.intr)
        s.uc.hook_add(U.UC_HOOK_MEM_INVALID, s.fault)
        s.faulted = None

    def fault(s, uc, ty, a, z, v, _):
        s.faulted = (ty, hex(a), z)
        return False

    def r(s, a, n=8):
        return int.from_bytes(s.uc.mem_read(a, n), "little")

    def w(s, a, v, n=8):
        s.uc.mem_write(a, (v & ((1 << 8 * n) - 1)).to_bytes(n, "little"))

    def cstr(s, a):
        b = b""
        while True:
            x = bytes(s.uc.mem_read(a, 16))
            if 0 in x:
                return b + x[:x.index(0)]
            b += x
            a += 16

    def pc(s):
        return s.uc.reg_read(A7.UC_ARM_REG_PC if s.arm else A6.UC_ARM64_REG_PC)

    def intr(s, uc, no, _):
        pc = s.pc()
        if s.arm:
            k = s.ids.get((pc - 2) & ~1)
        else:
            k = s.ids.get(pc - 4)
        if k is None:
            s.faulted = ("trap", no, hex(pc))
            uc.emu_stop()
            return
        if s.arm:
            q = struct.unpack("<4I", b"".join(uc.reg_read(x).to_bytes(4, "little") for x in (A7.UC_ARM_REG_R0, A7.UC_ARM_REG_R1, A7.UC_ARM_REG_R2, A7.UC_ARM_REG_R3)))
            q += struct.unpack("<12I", uc.mem_read(uc.reg_read(A7.UC_ARM_REG_SP), 48))
            a = [q[2 * i] | q[2 * i + 1] << 32 for i in range(8)]
        else:
            a = [uc.reg_read(A6.UC_ARM64_REG_X0 + i) for i in range(8)]
        f = getattr(s, "h_" + k.lstrip("_"), None)
        if not f:
            s.faulted = ("no hook", k, [hex(x) for x in a])
            uc.emu_stop()
            return
        s.tail = None
        if "HOOKS" in os.environ:
            print("translated" if s.arm else "original", k, [hex(x) for x in a[:3]])
        v = (f(*a[:f.__code__.co_argcount - 1]) or 0) & 0xFFFFFFFFFFFFFFFF
        if s.tail:
            uc.reg_write(A7.UC_ARM_REG_PC if s.arm else A6.UC_ARM64_REG_PC, s.tail)
            return
        if s.arm:
            for x, y in ((A7.UC_ARM_REG_R0, v & 0xFFFFFFFF), (A7.UC_ARM_REG_R1, v >> 32), (A7.UC_ARM_REG_R2, 0xDEAD0002), (A7.UC_ARM_REG_R3, 0xDEAD0003), (A7.UC_ARM_REG_R9, 0xDEAD0009), (A7.UC_ARM_REG_R12, 0xDEAD000C)):
                uc.reg_write(x, y)
        else:
            uc.reg_write(A6.UC_ARM64_REG_X0, v)

    def call(s, f, *a, count=False):
        uc = s.uc
        sp = STK + 0xF0000
        s.faulted = None
        if s.arm:
            q = []
            for x in list(a) + [0] * (9 - len(a)):
                q += [x & 0xFFFFFFFF, x >> 32]
            for i in range(4):
                uc.reg_write(A7.UC_ARM_REG_R0 + i, q[i])
            uc.mem_write(sp, struct.pack("<14I", *q[4:]) + struct.pack("<I", sp + 0x100) + bytes(64))
            uc.reg_write(A7.UC_ARM_REG_SP, sp)
            uc.reg_write(A7.UC_ARM_REG_LR, STOP | 1)
        else:
            for i in range(9):
                uc.reg_write(A6.UC_ARM64_REG_X0 + i, a[i] if i < len(a) else 0)
            uc.reg_write(A6.UC_ARM64_REG_SP, sp)
            uc.reg_write(A6.UC_ARM64_REG_LR, STOP)
        h = None
        if count:
            s.ins = 0

            def tick(uc, a, z, _):
                s.ins += 1
            h = uc.hook_add(U.UC_HOOK_CODE, tick)
            uc.ctl_flush_tb()
        try:
            uc.emu_start(f | (1 if s.arm else 0), STOP, timeout=10000000)
            if not s.faulted and s.pc() & ~1 != STOP:
                s.faulted = "stuck"
        except U.UcError as e:
            s.faulted = s.faulted or str(e)
        if h:
            uc.hook_del(h)
        if s.faulted:
            raise SystemExit("%s failed at %x: %s\n%s" % ("translated" if s.arm else "original", s.pc(), s.faulted, s.where()))
        if s.arm:
            return uc.reg_read(A7.UC_ARM_REG_R0) | uc.reg_read(A7.UC_ARM_REG_R1) << 32
        return uc.reg_read(A6.UC_ARM64_REG_X0)

    def where(s):
        pc = s.pc()
        if s.arm:
            r = [s.uc.reg_read(A7.UC_ARM_REG_R0 + i) for i in range(13)] + [s.uc.reg_read(A7.UC_ARM_REG_LR)]
            q = [pc, r[13]]
            sp = s.uc.reg_read(A7.UC_ARM_REG_SP)
            st = struct.unpack("<400I", s.uc.mem_read(sp, 1600))
            q += [x for x in st if CODE < x < CODE + 0x2000000 and x & 1]
            z = [s.near(x) for x in q[:24]]
        else:
            r = [s.uc.reg_read(A6.UC_ARM64_REG_X0 + i) for i in range(29)] + [s.uc.reg_read(A6.UC_ARM64_REG_LR)]
            z = [hex(pc + DELTA), hex(r[-1] + DELTA)]
        return " ".join("%x" % x for x in r) + "\n" + "\n".join(z)

    def near(s, a):
        i = np.searchsorted(s.syms[0], a, "right") - 1
        g = s.syms[1][i]
        nm = s.rn.get(int(g[2:], 16), "") if g.startswith("g_") else ""
        return "%x %s+%x %s" % (a, g, a - s.syms[0][i], nm)

    def h_malloc(s, n):
        n = max(16, n + 15 & ~15)
        f = s.freed.get(n)
        if f:
            a = f.pop()
        else:
            a = s.brk
            s.brk += n + 16
        s.sizes[a] = n
        s.uc.mem_write(a, b"\xAA" * n)
        return a

    def h_calloc(s, n, z):
        a = s.h_malloc(n * z)
        s.uc.mem_write(a, bytes(s.sizes[a]))
        return a

    def h_free(s, a):
        if a:
            n = s.sizes.pop(a)
            s.uc.mem_write(a, b"\x55" * n)
            s.freed.setdefault(n, []).append(a)

    def h_realloc(s, a, n):
        b = s.h_malloc(n)
        if a:
            s.uc.mem_write(b, bytes(s.uc.mem_read(a, min(n, s.sizes[a]))))
            s.h_free(a)
        return b

    def h_malloc_default_zone(s):
        return TLS + 0x8000

    def h_malloc_zone_malloc(s, z, n):
        return s.h_malloc(n)

    def h_malloc_zone_calloc(s, z, n, k):
        return s.h_calloc(n, k)

    def h_malloc_zone_memalign(s, z, al, n):
        s.brk = (s.brk + al - 1) & -al
        a = s.brk
        s.brk += (n + 15 & ~15) + 16
        s.sizes[a] = n + 15 & ~15
        return a

    def h_malloc_zone_from_ptr(s, a):
        return TLS + 0x8000

    def h_malloc_size(s, a):
        return s.sizes.get(a, 0)

    def h_strlen(s, a):
        return len(s.cstr(a))

    def h_strdup(s, a):
        x = s.cstr(a) + b"\0"
        b = s.h_malloc(len(x))
        s.uc.mem_write(b, x)
        return b

    def h_strstr(s, a, b):
        i = s.cstr(a).find(s.cstr(b))
        return a + i if i >= 0 else 0

    def h_platform_strcmp(s, a, b):
        x, y = s.cstr(a), s.cstr(b)
        return (x > y) - (x < y) & 0xFFFFFFFF

    def h_platform_strncmp(s, a, b, n):
        x, y = s.cstr(a)[:n], s.cstr(b)[:n]
        return (x > y) - (x < y) & 0xFFFFFFFF

    def h_platform_memcmp(s, a, b, n):
        x, y = bytes(s.uc.mem_read(a, n)), bytes(s.uc.mem_read(b, n))
        return (x > y) - (x < y) & 0xFFFFFFFF

    def h_platform_strchr(s, a, c):
        x = s.cstr(a) + b"\0"
        i = x.find(bytes([c & 255]))
        return a + i if i >= 0 else 0

    def h_platform_memmove(s, a, b, n):
        if n:
            s.uc.mem_write(a, bytes(s.uc.mem_read(b, n)))
        return a

    def h_bcopy(s, a, b, n):
        s.h_platform_memmove(b, a, n)

    def h_platform_memset(s, a, v, n):
        if n:
            s.uc.mem_write(a, bytes([v & 255]) * n)
        return a

    def h_platform_bzero(s, a, n):
        s.h_platform_memset(a, 0, n)

    h_bzero, h_memset, h_memmove, h_memcpy, h_strcmp, h_strncmp, h_memcmp, h_strchr = h_platform_bzero, h_platform_memset, h_platform_memmove, h_platform_memmove, h_platform_strcmp, h_platform_strncmp, h_platform_memcmp, h_platform_strchr

    def fmt(s, f, va):
        def one(m):
            nonlocal va
            v = s.r(va)
            va += 8
            k = m.group(3)
            if k == "s":
                return s.cstr(v).decode("latin1") if v else "(null)"
            if k == "p":
                return hex(v)
            if "l" not in m.group(2) and "z" not in m.group(2):
                v &= 0xFFFFFFFF
            return ("%" + m.group(1) + k.replace("u", "d")) % v
        return re.sub(r"%([-0-9.#]*)([lhz]*)([a-zA-Z])", one, s.cstr(f).decode("latin1")).encode("latin1")

    def h_vasprintf(s, o, f, va):
        x = s.fmt(f, va) + b"\0"
        b = s.h_malloc(len(x))
        s.uc.mem_write(b, x)
        s.w(o, b)
        s.logs.append(x)
        print("text:", x)
        return len(x) - 1

    def h_syslog(s, p, f):
        s.logs.append(s.cstr(f))

    def h_getenv(s, a):
        return 0

    def h_NSGetEnviron(s):
        s.w(TLS + 0x9000, TLS + 0x9100)
        return TLS + 0x9000

    def h_issetugid(s):
        return 0

    def h_getpid(s):
        return 100

    def h_pthread_key_init_np(s, k, d):
        return 0

    def h_pthread_getspecific(s, k):
        return s.r(TLS + 8 * k)

    def h_pthread_setspecific(s, k, v):
        s.w(TLS + 8 * k, v)

    def h_pthread_once(s, ctl, f):
        if ctl not in s.once:
            s.once.add(ctl)
            s.tail = f

    def h_pthread_key_create(s, k, d):
        s.keys += 1
        s.w(k, s.keys)

    def h_pthread_self(s):
        return TLS + 0xA000

    def h_pthread_equal(s, a, b):
        return a == b

    def h_pthread_is_threaded_np(s):
        return 0

    def h_pthread_mach_thread_np(s, a):
        return 0x103

    def h_pthread_qos_class_encode(s, q, r, f):
        return 1 << (q & 31) + 8

    def h_qos_class_main(s):
        return 0x21

    def h_stack_chk_fail(s):
        s.faulted = "stack check"
        s.uc.emu_stop()

    def h_abort_with_reason(s, ns, code, m, f):
        s.faulted = "abort: " + s.cstr(m).decode()
        s.uc.emu_stop()

    def nop(s, a):
        return 0

    h_pthread_mutex_lock = h_pthread_mutex_unlock = h_pthread_rwlock_rdlock = h_pthread_rwlock_wrlock = h_pthread_rwlock_unlock = nop
    h_pthread_cond_broadcast = h_pthread_override_qos_class_start_direct = h_pthread_override_qos_class_end_direct = h_ZSt13set_terminatePFvvE = nop

    def h_os_unfair_lock_lock_with_options(s, a, o):
        assert s.r(a, 4) == 0, "lock %x taken" % a
        s.w(a, 0x103, 4)

    def h_os_unfair_lock_unlock(s, a):
        assert s.r(a, 4) == 0x103, "lock %x free" % a
        s.w(a, 0, 4)

    def h_dyld_image_count(s):
        return 0

    def h_dyld_get_program_sdk_version(s):
        return 0xB0000

    def h_dyld_is_memory_immutable(s, a, n):
        return 0

    def h_dyld_objc_notify_register(s, a, b, c):
        s.map_images, s.load_images = a, b

    def h_dyld_find_unwind_sections(s, a, o):
        for m in [s.c.bypath[OBJC], s.c.bypath["/usr/lib/libc++abi.dylib"], s.c.bypath["/usr/lib/system/libunwind.dylib"], None]:
            mh = m.addr - DELTA if m else s.tb
            t, z = s.sect(mh, b"__TEXT", None)
            if t <= a < t + z:
                e, u = s.sect(mh, b"__TEXT", b"__eh_frame"), s.sect(mh, b"__TEXT", b"__unwind_info")
                for i, v in enumerate((mh, *e, *u)):
                    s.w(o + 8 * i, v)
                return 1
        return 0

    def h_simple_asl_log(s, l, a, m):
        s.logs.append(s.cstr(m).decode())
        print("log:", s.logs[-1])

    def h_mach_absolute_time(s):
        s.time += 1000
        return s.time

    def sect(s, mh, seg, sec):
        q, sl = mh + 32, None
        for _ in range(s.r(mh + 16, 4)):
            c, l = s.r(q, 4), s.r(q + 4, 4)
            if c == 0x19:
                va, vs = s.r(q + 24), s.r(q + 32)
                sn = bytes(s.uc.mem_read(q + 8, 16)).rstrip(b"\0")
                if sn == b"__TEXT":
                    sl = mh - va
                if sn == seg:
                    if sec is None:
                        return va + sl, vs
                    for i in range(s.r(q + 64, 4)):
                        x = q + 72 + 80 * i
                        if bytes(s.uc.mem_read(x, 16)).rstrip(b"\0") == sec:
                            return s.r(x + 32) + sl, s.r(x + 40)
            q += l
        return 0, 0

    def h_getsectiondata(s, mh, seg, sec, out):
        a, z = s.sect(mh, s.cstr(seg)[:16], s.cstr(sec)[:16])
        if a:
            s.w(out, z)
        return a if z else 0

    def h_getsegmentdata(s, mh, seg, out):
        a, z = s.sect(mh, s.cstr(seg)[:16], None)
        s.w(out, z)
        return a


UNWIND = {"__Unwind_" + k: "E_" + v for k, v in {
    "RaiseException": "RaiseException", "Resume": "Resume", "Resume_or_Rethrow": "RaiseException", "GetIP": "GetIP", "GetIPInfo": "GetIPInfo",
    "GetLanguageSpecificData": "GetLSDA", "GetRegionStart": "GetRegion", "GetCFA": "GetCFA", "GetGR": "GetGR", "SetGR": "SetGR", "SetIP": "SetIP",
    "GetTextRelBase": "Zero", "GetDataRelBase": "Zero", "Backtrace": "Backtrace", "DeleteException": "Delete"}.items()}


ASM = {"_objc_msgSend": "G_objc_msgSend", "_objc_msgSendSuper": "G_objc_msgSendSuper", "_objc_msgSendSuper2": "G_objc_msgSendSuper2", "_cache_getImp": "G_cache_getImp", "__objc_msgSend_uncached": "G_uncached"}


def asmdefs(n):
    d = ["-DG_lookup3=g_%x" % n["__class_lookupMethodAndLoadCache3"], "-DTAGGED=%#x" % (n["_objc_debug_taggedpointer_classes"] - DELTA), "-DTAGGED_EXT=%#x" % (n["_objc_debug_taggedpointer_ext_classes"] - DELTA)]
    return d + ["-D%s=g_%x" % (v, n[k]) for k, v in ASM.items()]


def compile(n, jobf, tag, flags):
    ex = [l.split() for l in open(jobf)]
    fns = {int(x[1], 16) for x in ex if x[0] == "fn"}
    sk, df = [], asmdefs(n)
    for k in ASM:
        sk += ["-skip", "%x" % n[k]]
    o = B + tag
    if "-live" in flags:
        k = flags.index("-live")
        keep = ["-keep", "%x" % n["__class_lookupMethodAndLoadCache3"]]
        subprocess.check_call([B + "translator/xlate", jobf, "-dir", B, "-facts", o + ".facts"])
        subprocess.check_call([B + "translator/xlate", "-dir", B, "-solve", o + ".live", o + ".facts"] + keep)
        flags = flags[:k] + ["-dir", B, "-live", o + ".live"] + flags[k + 1:]
    subprocess.check_call([B + "translator/xlate", jobf, "-elf", "-o", o + ".o"] + sk + flags)
    cc = [LL + "clang", "-target", "thumbv7s-none-eabihf", "-mfpu=neon-vfpv4", "-mcpu=swift", "-ffreestanding", "-Os"]
    subprocess.check_call(cc + ["-ffixed-r9", "-DTLS_BASE=%#x" % TLS, "-c", B + "../runtime/rt.c", "-o", B + "rt.o"])
    subprocess.check_call(cc + ["-ffixed-r9", "-c", B + "../runtime/eh.c", "-o", B + "eh.o"])
    subprocess.check_call(cc + ["-ffixed-r9", "-fno-builtin", "-c", B + "../runtime/mem.c", "-o", B + "mem.o"])
    subprocess.check_call(cc + ["-c", B + "../runtime/eh.S", "-o", B + "ehs.o"])
    subprocess.check_call(cc + df + ["-c", B + "../runtime/msgsend.S", "-o", B + "msgsend.o"])
    sz = [int(x.split()[1]) for x in subprocess.check_output([LL + "llvm-size", "-A", o + ".o"], text=True).splitlines() if x.startswith(".text")]
    print("code", sum(sz), "bytes")
    und = [x.split()[-1] for x in subprocess.check_output([LL + "llvm-nm", "-u", o + ".o"], text=True).splitlines()]
    ext = [int(x[2:], 16) for x in und if x.startswith("g_")]
    ext = [x for x in ext if x not in fns]
    uw = {n[k]: v for k, v in UNWIND.items()}
    hooks = {x: HOOK + 4 * i for i, x in enumerate(ext) if x not in uw}
    subprocess.check_call(["/opt/homebrew/opt/lld/bin/ld.lld", "-static", "--no-warn-mismatch", "-Ttext=%#x" % CODE, "-e", "0", "-o", o + ".elf", o + ".o", B + "rt.o", B + "msgsend.o", B + "eh.o", B + "ehs.o", B + "mem.o", "--target2=abs"] + ["--defsym=g_%x=%s" % x for x in uw.items() if x[0] in ext] + ["--defsym=g_%x=%#x" % (x, h | 1) for x, h in hooks.items()])
    return o + ".elf", fns, hooks


def load_elf(vm, path):
    d = open(path, "rb").read()
    po, so = struct.unpack_from("<II", d, 28)
    pn, _, sn, _ = struct.unpack_from("<4H", d, 44)
    for i in range(pn):
        t, o, va, _, fs, ms, fl, _ = struct.unpack_from("<8I", d, po + 32 * i)
        if t == 1 and ms:
            a = va & ~0xFFF
            vm.uc.mem_map(a, (va + ms + 0xFFF & ~0xFFF) - a, 5 | fl & 2)
            vm.uc.mem_write(va, d[o:o + fs])
    sym = {}
    for l in subprocess.check_output([LL + "llvm-nm", path], text=True).splitlines():
        if len(l.split()) != 3:
            continue
        a, t, k = l.split()
        if t in "Tt" and not k.startswith(("$", ".L")):
            sym[k] = int(a, 16)
    o = sorted((v & ~1, k) for k, v in sym.items())
    vm.syms = np.array([x[0] for x in o]), [x[1] for x in o]
    return sym


def boot(vm, fn):
    vm.call(fn(vm.n["__objc_init"]))
    paths, hdrs = LOG + 0x8000, LOG + 0x8100
    im = [vm.c.bypath[OBJC].addr - DELTA, vm.tb]
    for i, (h, p) in enumerate(zip(im, (b"/usr/lib/libobjc.A.dylib\0", b"/test.dylib\0"))):
        vm.uc.mem_write(LOG + 0x8200 + 64 * i, p)
        vm.w(paths + 8 * i, LOG + 0x8200 + 64 * i)
        vm.w(hdrs + 8 * i, h)
    vm.call(vm.map_images & ~1, 2, paths, hdrs)
    for i, h in enumerate(im):
        vm.call(vm.load_images & ~1, LOG + 0x8200 + 64 * i, h)


def main():
    trace = "-trace" in sys.argv
    flags = [x for x in sys.argv[1:] if x != "-trace"]
    c = cache.Cache(B + "cache11")
    c.path = B + "cache11"
    n = testimg.names(c)
    rn = {v: k for k, v in n.items()}
    jobf = B + "objctest.job"
    im, ptrs, sym = testimg.write(testimg.build([os.path.dirname(os.path.abspath(__file__)) + x for x in ("/objc.m", "/eh.mm")]), jobf, n, c)
    elf, fns, hooks = compile(n, jobf, "objctest", flags)

    a = VM(c, n, im, ptrs, False)
    a.rn = rn
    a.uc.reg_write(A6.UC_ARM64_REG_CPACR_EL1, 3 << 20)
    a.uc.reg_write(A6.UC_ARM64_REG_TPIDRRO_EL0, TLS)
    uw = {n[k] for k in UNWIND}
    lu = c.bypath["/usr/lib/system/libunwind.dylib"]
    _, t = job.functions(c.d, c.off(lu.addr), lu)
    stubs = [(x[2], x[3]) for x in lu.sects if x[1] == "__stubs"][0]
    more = {x for x in job.refs(c.d, c.off(t[0]), t) if not t[0] <= x < t[1] and not stubs[0] <= x < stubs[0] + stubs[1] and c.maps[0][0] <= x < c.maps[0][0] + c.maps[0][1]}
    for x in ({int(l.split()[1], 16) for l in open(jobf) if l.startswith("code")} | set(hooks) | more) - uw - fns:
        a.ids[x - DELTA] = rn.get(x, hex(x))
        a.uc.mem_write(x - DELTA, struct.pack("<2I", 0xD4000001, 0xD65F03C0))

    b = VM(c, n, im, ptrs, True)
    b.rn = rn
    es = load_elf(b, elf)
    b.uc.reg_write(A7.UC_ARM_REG_C1_C0_2, 0xF << 20)
    b.uc.reg_write(A7.UC_ARM_REG_FPEXC, 1 << 30)
    for x, h in hooks.items():
        b.ids[h] = rn.get(x, hex(x))
        b.uc.mem_write(h, struct.pack("<2H", 0xDF00, 0x4770))
    host = {x: es["g_%x" % x] | 1 for x in fns if "g_%x" % x in es}
    host.update({x: h | 1 for x, h in hooks.items()})
    r = np.load(B + "rebase11.npy")
    ks = np.array(sorted(host), "u8")
    i = np.minimum(np.searchsorted(ks, r[1]), len(ks) - 1)
    m = ks[i] == r[1]
    for at, v in zip(r[0][m].tolist(), r[1][m].tolist()):
        b.w(at - DELTA, host[v])
    for at, v in ptrs.items():
        if v in host:
            b.w(b.tb + at, host[v])

    fa = lambda x: x - DELTA
    fb = lambda x: host[x] & ~1
    for vm, f in ((a, fa), (b, fb)):
        boot(vm, f)
    res = []
    if trace:
        for vm, f in ((a, fa), (b, fb)):
            vm.tr = []
            vm.at = {f(x): x for x in host if x in hooks or 'msgSend' in rn.get(x, '')}
            vm.uc.hook_add(U.UC_HOOK_CODE, lambda uc, x, z, vm: vm.tr.append(vm.at[x]) if x in vm.at else None, vm)
    for vm, f in ((a, fa), (b, fb)):
        k = vm.call(f(BASE + sym["_run"]), LOG)
        res.append(list(struct.unpack("<%dQ" % k, vm.uc.mem_read(LOG, 8 * k))))
        k = vm.call(f(BASE + sym["_run_eh"]), LOG)
        res[-1] += struct.unpack("<%dQ" % k, vm.uc.mem_read(LOG, 8 * k))
    print("results", len(res[0]), len(res[1]), "same" if res[0] == res[1] else "DIFFERENT")
    if trace:
        i = next((i for i, (x, y) in enumerate(zip(a.tr, b.tr)) if x != y), None)
        if i is not None:
            print("calls split at", i, "of", len(a.tr))
            for vm in (a, b):
                print("  " + " ".join(rn.get(x, "%x" % x) for x in vm.tr[max(0, i - 12):i + 8]))
    if res[0] != res[1]:
        for i, (x, y) in enumerate(zip(*res)):
            if x != y:
                print(i, hex(x), hex(y))
        return 1
    print("heap", a.brk - HEAP, b.brk - HEAP, "live", len(a.sizes), len(b.sizes))
    cost = []
    for vm, f in ((a, fa), (b, fb)):
        vm.call(f(BASE + sym["_prep"]))
        t = []
        for l in ("_loop0", "_loop1", "_loop2"):
            x = []
            for k in (100, 200):
                vm.call(f(BASE + sym[l]), k, count=True)
                x.append(vm.ins)
            t.append((x[1] - x[0]) / 100)
        cost.append(t)
    for k, l in enumerate(("empty loop", "[b value]", "[b add:n]")):
        print("%-12s arm64 %5.1f  armv7s %5.1f instructions" % (l, cost[0][k], cost[1][k]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
