typedef unsigned u32;
typedef unsigned long long u64;
typedef unsigned char u8;

typedef struct {
  u32 r[16];
  u64 d[8];
  u32 gr[2], ip, fn, lsda, region;
} Ctx;

typedef struct {
  u32 ip, region, lsda, pers;
} Rec;

typedef struct {
  u32 w[32];
} Rest;

typedef u64 (*Pers)(u32, u32, u32, u32, Rest);

typedef struct {
  u64 cls, cleanup, p1, p2;
} Exc;

extern const u32 __exidx_start[], __exidx_end[];
__attribute__((noreturn)) void rt_eh_jump(Ctx *c, u32 pc);
void rt_personality(void) {}

static u32 prel(const u32 *p) { return (u32)p + ((int)(*p << 1) >> 1); }

typedef struct {
  const u8 *lsda;
  u32 start;
  u8 ops[24];
  int n;
} Frame;

static void add(Frame *f, u32 w, int k) {
  while (k--)
    if (f->n < 24)
      f->ops[f->n++] = w >> 8 * k;
}

__attribute__((noinline)) int rt_eh_find(u32 pc, Frame *f) {
  const u32 *a = __exidx_start, *b = __exidx_end;
  if (a == b || pc < prel(a))
    return 0;
  while (b - a > 2) {
    const u32 *m = a + ((b - a) / 4) * 2;
    if (prel(m) <= pc)
      a = m;
    else
      b = m;
  }
  f->start = prel(a);
  f->lsda = 0;
  f->n = 0;
  if (a[1] == 1)
    return 0;
  const u32 *t = a + 1;
  u32 w = *t;
  if (w >> 31) {
    add(f, w, 3);
    return 1;
  }
  t = (const u32 *)prel(t);
  int k;
  if (*t >> 31) {
    w = *t++;
    if (w >> 24 & 15) {
      k = w >> 16 & 255;
      add(f, w, 2);
    } else {
      k = 0;
      add(f, w, 3);
    }
  } else {
    if (prel(t) != ((u32)rt_personality | 1) && prel(t) != (u32)rt_personality)
      return 0;
    w = t[1];
    t += 2;
    k = w >> 24;
    add(f, w, 3);
  }
  for (; k--; t++)
    add(f, *t, 4);
  if (!(((const u32 *)prel(a + 1))[0] >> 31))
    f->lsda = (const u8 *)t;
  return 1;
}

static void step(Ctx *c, Frame *f) {
  u32 sp = c->r[13];
  int i = 0, pc = 0;
#define OP() (f->ops[i])
#define POP(x) (x = *(u32 *)sp, sp += 4)
  while (i < f->n) {
    u32 o = OP();
    i++;
    if (o == 0xB0)
      break;
    if (!(o & 0x80))
      sp += (o & 0x40 ? -1 : 1) * (int)(((o & 63) << 2) + 4);
    else if ((o & 0xF0) == 0x80) {
      u32 m = (o & 15) << 8 | OP();
      i++;
      u32 nsp = 0;
      for (int k = 0; k < 12; k++)
        if (m >> k & 1) {
          POP(c->r[4 + k]);
          if (k == 9)
            nsp = 1;
          if (k == 11)
            pc = 1;
        }
      if (nsp)
        sp = c->r[13];
    } else if ((o & 0xF0) == 0x90)
      sp = c->r[o & 15];
    else if ((o & 0xF0) == 0xA0) {
      for (u32 k = 0; k <= (o & 7); k++)
        POP(c->r[4 + k]);
      if (o & 8)
        POP(c->r[14]);
    } else if (o == 0xB1) {
      u32 m = OP();
      i++;
      for (int k = 0; k < 4; k++)
        if (m >> k & 1)
          POP(c->r[k]);
    } else if (o == 0xB2) {
      u32 v = 0, s = 0, x;
      do {
        x = OP();
        i++;
        v |= (x & 127) << s;
        s += 7;
      } while (x & 128);
      sp += 0x204 + (v << 2);
    } else if (o == 0xC9 || o == 0xC8 || (o & 0xF8) == 0xD0) {
      u32 a = 8, n = (o & 7) + 1;
      if (o < 0xD0) {
        u32 x = OP();
        i++;
        a = (x >> 4) + (o == 0xC8 ? 16 : 0);
        n = (x & 15) + 1;
      }
      for (u32 k = 0; k < n; k++, sp += 8)
        if (a + k >= 8 && a + k < 16)
          c->d[a + k - 8] = *(u64 *)sp;
    } else
      __builtin_trap();
  }
  c->r[13] = sp;
  c->r[15] = pc ? c->r[15] : c->r[14];
}

static u32 uleb(const u8 **p) {
  u32 v = 0, s = 0, x;
  do {
    x = *(*p)++;
    v |= (x & 127) << s;
    s += 7;
  } while (x & 128);
  return v;
}

static const Rec *site(Frame *f, u32 pc, u32 *pad) {
  const u8 *p = f->lsda;
  if (!p)
    return 0;
  u32 base = f->start & ~1;
  if (*p++ != 0xFF)
    __builtin_trap();
  u8 te = *p++;
  const u8 *types = 0;
  if (te != 0xFF) {
    u32 o = uleb(&p);
    types = p + o;
  }
  u8 ce = *p++;
  u32 n = uleb(&p);
  const u8 *act = p + n;
  while (p < act) {
    u32 v[3];
    for (int i = 0; i < 3; i++)
      if ((ce & 15) == 1)
        v[i] = uleb(&p);
      else {
        __builtin_memcpy(&v[i], p, 4);
        p += 4;
      }
    u32 a = uleb(&p);
    if (pc < base + v[0])
      break;
    if (pc >= base + v[0] + v[1])
      continue;
    if (!v[2] || !a)
      return 0;
    *pad = base + v[2];
    const u8 *q = act + a - 1;
    u32 t = uleb(&q);
    const Rec *r;
    __builtin_memcpy(&r, types - 4 * t, 4);
    return r;
  }
  return 0;
}

static u32 ask(const Rec *r, u32 action, Exc *e, Ctx *c) {
  Rest s = {{0}};
  c->ip = r->ip;
  c->lsda = r->lsda;
  c->region = r->region;
  s.w[0] = (u32)e->cls;
  s.w[1] = e->cls >> 32;
  s.w[2] = (u32)e;
  s.w[4] = (u32)c;
  return (u32)((Pers)r->pers)(1, 0, action, 0, s);
}

static u32 walk(Ctx *c, Exc *e, int phase, u32 stop) {
  for (;;) {
    Frame f;
    u32 pc = (c->r[15] & ~1) - 1, pad = 0;
    if (!c->r[15] || !rt_eh_find(pc, &f))
      return 0;
    const Rec *r = site(&f, pc, &pad);
    if (r) {
      u32 sp = c->r[13];
      if (phase == 1) {
        if (ask(r, 1, e, c) == 6)
          return sp;
      } else if (ask(r, sp == stop ? 6 : 2, e, c) == 7)
        rt_eh_jump(c, pad);
    }
    if (phase == 2 && c->r[13] == stop)
      __builtin_trap();
    pc = c->r[13];
    step(c, &f);
    if (c->r[13] <= pc)
      return 0;
  }
}

u64 rt_eh_raise(Ctx *c, Exc *e) {
  Ctx s = *c;
  u32 stop = walk(&s, e, 1, 0);
  if (!stop)
    return 5;
  e->p1 = 0;
  e->p2 = stop;
  walk(c, e, 2, stop);
  return 2;
}

u64 rt_eh_resume(Ctx *c, Exc *e) {
  walk(c, e, 2, (u32)e->p2);
  __builtin_trap();
}

u64 E_GetIP(Ctx *c) { return c->ip; }
u64 E_GetIPInfo(Ctx *c, u32 h, u32 *before) {
  *before = 0;
  return c->ip;
}
u64 E_GetLSDA(Ctx *c) { return c->lsda; }
u64 E_GetRegion(Ctx *c) { return c->region; }
u64 E_GetCFA(Ctx *c) { return c->r[13]; }
u64 E_GetGR(Ctx *c, u32 h, u32 n) { return n < 2 ? c->gr[n] : 0; }
void E_SetGR(Ctx *c, u32 h, u32 n, u32 nh, u32 v) {
  if (n < 2)
    c->gr[n] = v;
}
void E_SetIP(Ctx *c, u32 h, u32 v) {}
u64 E_Zero(void) { return 0; }
u64 E_Backtrace(void) { return 5; }
void E_Delete(Exc *e) {
  if (e->cleanup)
    ((u64(*)(u32, u32, u32, u32, Rest))(u32)e->cleanup)(1, 0, (u32)e, 0, (Rest){{0}});
}
