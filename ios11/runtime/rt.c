typedef unsigned u32;
typedef unsigned long long u64;
typedef long long i64;

typedef union {
  u64 v;
  struct {
    u32 l, h;
  };
} U;

static u64 divmod(u64 a, u64 b, u64 *r) {
  U n, d;
  n.v = a;
  d.v = b;
  if (!n.h && !d.h) {
    u32 q = d.l ? n.l / d.l : 0;
    *r = n.l - q * d.l;
    return q;
  }
  if (!b || a < b) {
    *r = a;
    return 0;
  }
  int s = (d.h ? __builtin_clz(d.h) : 32 + __builtin_clz(d.l)) - (n.h ? __builtin_clz(n.h) : 32 + __builtin_clz(n.l));
  u64 q = 0;
  b <<= s;
  for (; s >= 0; s--) {
    q <<= 1;
    if (a >= b) {
      a -= b;
      q |= 1;
    }
    b >>= 1;
  }
  *r = a;
  return q;
}

u64 __udivdi3(u64 a, u64 b) {
  u64 r;
  return divmod(a, b, &r);
}

u64 __umoddi3(u64 a, u64 b) {
  u64 r;
  divmod(a, b, &r);
  return r;
}

i64 __divdi3(i64 a, i64 b) {
  u64 r, q = divmod(a < 0 ? -(u64)a : a, b < 0 ? -(u64)b : b, &r);
  return (a ^ b) < 0 ? -q : q;
}

i64 __moddi3(i64 a, i64 b) {
  u64 r;
  divmod(a < 0 ? -(u64)a : a, b < 0 ? -(u64)b : b, &r);
  return a < 0 ? -r : r;
}

static u64 round(u64 a, int keep, int *e) {
  int n = 64 - __builtin_clzll(a);
  *e = n;
  if (n <= keep)
    return a << (keep - n);
  int s = n - keep;
  u64 q = a >> s, m = a & ((1ull << s) - 1), h = 1ull << (s - 1);
  if (m > h || (m == h && (q & 1)))
    q++;
  if (q >> keep) {
    q >>= 1;
    ++*e;
  }
  return q;
}

double __floatundidf(u64 a) {
  union {
    u64 u;
    double d;
  } x;
  int e;
  if (!a)
    return 0;
  u64 m = round(a, 53, &e);
  x.u = (u64)(e + 1022) << 52 | (m & 0xFFFFFFFFFFFFFull);
  return x.d;
}

double __floatdidf(i64 a) { return a < 0 ? -__floatundidf(-(u64)a) : __floatundidf(a); }

float __floatundisf(u64 a) {
  union {
    u32 u;
    float f;
  } x;
  int e;
  if (!a)
    return 0;
  u64 m = round(a, 24, &e);
  x.u = (u32)(e + 126) << 23 | ((u32)m & 0x7FFFFF);
  return x.f;
}

float __floatdisf(i64 a) { return a < 0 ? -__floatundisf(-(u64)a) : __floatundisf(a); }

u64 __fixunsdfdi(double d) {
  union {
    double d;
    u64 u;
  } x = {d};
  int e = (int)(x.u >> 52 & 0x7FF) - 1023;
  if (x.u >> 63 || e < 0 || d != d)
    return 0;
  if (e > 63)
    return ~0ull;
  u64 m = (x.u & 0xFFFFFFFFFFFFFull) | 1ull << 52;
  return e > 52 ? m << (e - 52) : m >> (52 - e);
}

i64 __fixdfdi(double d) {
  if (d != d)
    return 0;
  if (d < 0) {
    u64 v = __fixunsdfdi(-d);
    return v > 1ull << 63 ? (i64)(1ull << 63) : -(i64)v;
  }
  u64 v = __fixunsdfdi(d);
  return v >> 63 ? ~(1ull << 63) : v;
}

u64 __fixunssfdi(float f) { return __fixunsdfdi(f); }
i64 __fixsfdi(float f) { return __fixdfdi(f); }

float ceilf(float f) {
  union {
    float f;
    u32 u;
  } x = {f};
  int e = (int)(x.u >> 23 & 255) - 127;
  if (e >= 23)
    return f;
  u32 s = x.u & 0x80000000;
  if (e < 0) {
    x.u = !(x.u & 0x7FFFFFFF) ? x.u : s ? s : 0x3F800000;
    return x.f;
  }
  float t = (float)(int)f;
  t = t < f ? t + 1 : t;
  x.f = t;
  x.u |= s;
  return x.f;
}

#ifdef TLS_BASE
u32 rt_tls(void) { return TLS_BASE; }
#else
u32 rt_tls(void) {
  u32 r;
  __asm__("mrc p15, 0, %0, c13, c0, 3" : "=r"(r));
  return r;
}
#endif
__attribute__((noreturn)) void rt_undefined(u32 w, u32 pc) {
  register u32 r0 __asm__("r0") = w, r1 __asm__("r1") = pc;
  __asm__ volatile("udf #1" : : "r"(r0), "r"(r1));
  __builtin_unreachable();
}
void rt_cache(u32 crm, u32 a) {}
u32 rt_fpcr_get(void) {
  u32 r;
  __asm__("vmrs %0, fpscr" : "=r"(r));
  return r & 0x07C00000;
}
u32 rt_fpsr_get(void) {
  u32 r;
  __asm__("vmrs %0, fpscr" : "=r"(r));
  return r & 0xF800009F;
}
void rt_fpcr_set(u32 v) {
  u32 r;
  __asm__("vmrs %0, fpscr" : "=r"(r));
  __asm__ volatile("vmsr fpscr, %0" : : "r"((r & ~0x07C00000) | (v & 0x07C00000)));
}
void rt_fpsr_set(u32 v) {
  u32 r;
  __asm__("vmrs %0, fpscr" : "=r"(r));
  __asm__ volatile("vmsr fpscr, %0" : : "r"((r & ~0x0800009F) | (v & 0x0800009F)));
}

typedef struct {
  u64 a, b;
} P;
static struct {
  P v;
  volatile P *p;
  u32 t;
} mon[64];
static u32 monl;

static void take(void) {
  while (__atomic_exchange_n(&monl, 1, __ATOMIC_ACQUIRE))
    ;
}

u32 rt_tls(void);

typedef __attribute__((neon_vector_type(2))) u64 Q;

Q rt_ldxp(volatile P *p) {
  u32 t = rt_tls(), i = (t >> 12 ^ t >> 18) & 63;
  take();
  u64 a = __atomic_load_n(&p->a, __ATOMIC_RELAXED), b = __atomic_load_n(&p->b, __ATOMIC_RELAXED);
  mon[i].v.a = a;
  mon[i].v.b = b;
  mon[i].p = p;
  mon[i].t = t;
  __atomic_store_n(&monl, 0, __ATOMIC_RELEASE);
  return (Q){a, b};
}

u32 rt_stxp(volatile P *p, Q q) {
  u32 t = rt_tls(), i = (t >> 12 ^ t >> 18) & 63, r = 1;
  take();
  if (mon[i].p == p && mon[i].t == t && __atomic_load_n(&p->b, __ATOMIC_RELAXED) == mon[i].v.b) {
    u64 a = mon[i].v.a;
    if (__atomic_compare_exchange_n(&p->a, &a, q[0], 0, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) {
      __atomic_store_n(&p->b, q[1], __ATOMIC_RELEASE);
      r = 0;
    }
  }
  mon[i].p = 0;
  __atomic_store_n(&monl, 0, __ATOMIC_RELEASE);
  return r;
}

static u32 crc(u32 c, u32 v, int n, u32 p) {
  c ^= v;
  for (int i = 0; i < n; i++)
    c = c >> 1 ^ (-(c & 1) & p);
  return c;
}
#define CRC(s, p) \
  u32 rt_crc32##s##b(u32 c, u32 l, u32 h) { return crc(c, l & 0xFF, 8, p); } \
  u32 rt_crc32##s##h(u32 c, u32 l, u32 h) { return crc(c, l & 0xFFFF, 16, p); } \
  u32 rt_crc32##s##w(u32 c, u32 l, u32 h) { return crc(c, l, 32, p); } \
  u32 rt_crc32##s##x(u32 c, u32 l, u32 h) { return crc(crc(c, l, 32, p), h, 32, p); }
CRC(, 0xEDB88320)
CRC(c, 0x82F63B78)
