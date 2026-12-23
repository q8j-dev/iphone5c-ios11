#include "lift.h"
#include <llvm/IR/InlineAsm.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Support/raw_ostream.h>

Lifter::Lifter(Guest &g, Module &m, Stats &s, std::set<u64> &e) : G(g), M(m), C(m.getContext()), B(m.getContext()), S(s), extra(e) {
  i1 = Type::getInt1Ty(C);
  i8 = Type::getInt8Ty(C);
  i16 = Type::getInt16Ty(C);
  i32 = Type::getInt32Ty(C);
  i64t = Type::getInt64Ty(C);
  f32 = Type::getFloatTy(C);
  f64 = Type::getDoubleTy(C);
  v2i64 = FixedVectorType::get(i64t, 2);
  ptr = PointerType::get(C, 0);
  std::vector<Type *> a(19, i32);
  for (int i = 0; i < 8; i++)
    a.push_back(v2i64);
  rty = StructType::get(C, {i32, i32, i32, i32, v2i64, v2i64, v2i64, v2i64});
  fty = FunctionType::get(rty, a, false);
}

Function *Lifter::decl(u64 va) {
  char n[32];
  snprintf(n, sizeof n, "g_%llx", (unsigned long long)va);
  if (auto *f = M.getFunction(n))
    return f;
  auto *f = Function::Create(fty, GlobalValue::ExternalLinkage, n, M);
  f->setCallingConv(CallingConv::ARM_AAPCS_VFP);
  f->addFnAttr("target-cpu", "swift");
  return f;
}

i64 gprDefs(u32 w) {
  int rd = w & 31, rn = bits(w, 9, 5), rt2 = bits(w, 14, 10);
  auto m = [](int r) { return r == 31 ? 0ll : 1ll << r; };
  auto ms = [](int r) { return 1ll << (r == 31 ? 32 : r); };
  u32 op0 = bits(w, 28, 25);
  if ((op0 & 14) == 8) {
    u32 k = bits(w, 28, 23);
    if ((k & 0x3E) == 0x22 || k == 0x24)
      return bits(w, 30, 29) == 3 || (k != 0x24 && bit(w, 29)) ? m(rd) : ms(rd);
    return m(rd);
  }
  if ((op0 & 7) == 5) {
    if ((w & 0x1FE00000) == 0x1A400000)
      return 0;
    if ((w & 0x1F200000) == 0x0B200000)
      return bit(w, 29) ? m(rd) : ms(rd);
    return m(rd);
  }
  if ((op0 & 14) == 10) {
    if ((w & 0xFC000000) == 0x94000000 || (w & 0xFFFFFC1F) == 0xD63F0000)
      return 0x4003FFFFll;
    if ((w & 0xFFF00000) == 0xD5300000)
      return m(rd);
    if ((w & 0xFFE0001F) == 0xD4000001)
      return 0x3;
    return 0;
  }
  if ((op0 & 5) == 4) {
    bool v = bit(w, 26);
    if ((w & 0x3F000000) == 0x08000000) {
      bool l = bit(w, 22), o1 = bit(w, 21), o2 = bit(w, 23);
      if (l)
        return m(rd) | (o1 ? m(rt2) : 0);
      return o2 ? 0 : m(bits(w, 20, 16));
    }
    if ((w & 0x3B000000) == 0x18000000)
      return v || bits(w, 31, 30) == 3 ? 0 : m(rd);
    if ((w & 0x3A000000) == 0x28000000) {
      i64 r = bit(w, 23) ? ms(rn) : 0;
      if (bit(w, 22) && !v)
        r |= m(rd) | m(rt2);
      return r;
    }
    if ((w & 0x3A000000) == 0x38000000) {
      i64 r = 0;
      if (!bit(w, 24) && !bit(w, 21) && bit(w, 10))
        r |= ms(rn);
      u32 opc = bits(w, 23, 22), sz = bits(w, 31, 30);
      if (!v && opc && !(sz == 3 && opc == 2))
        r |= m(rd);
      return r;
    }
    if ((w & 0xBF800000) == 0x0C800000 || (w & 0xBF800000) == 0x0D800000)
      return ms(rn);
    return 0;
  }
  if ((w & 0x7F20FC00) == 0x1E200000) {
    u32 o = bits(w, 18, 16);
    return o == 2 || o == 3 || o == 7 ? 0 : m(rd);
  }
  if ((w & 0x7F200000) == 0x1E000000)
    return bits(w, 20, 19) == 3 ? m(rd) : 0;
  if ((w & 0xBFE0FC00) == 0x0E003C00 || (w & 0xBFE0FC00) == 0x0E002C00)
    return m(rd);
  return 0;
}

bool setsFlags(u32 w) {
  if ((w & 0x3F000000) == 0x31000000 && !(w & 0x00800000))
    return true;
  if ((w & 0x7F800000) == 0x72000000 || (w & 0x7F000000) == 0x6A000000)
    return true;
  if ((w & 0x3F000000) == 0x2B000000 || (w & 0x3FE00000) == 0x3A000000 || (w & 0x3FE00000) == 0x3A400000)
    return true;
  if ((w & 0xFF20FC00) == 0x1E202000 || (w & 0xFF200C00) == 0x1E200400)
    return true;
  return (w & 0xFFF00000) == 0xD5100000 && bits(w, 19, 5) == 0x5A10;
}

bool usesFlags(u32 w) {
  return (w & 0xFF000010) == 0x54000000 || (w & 0x1FE00000) == 0x1A800000 || (w & 0x1FE00000) == 0x1A000000 || (w & 0x3FE00000) == 0x3A400000 || (w & 0xFF200C00) == 0x1E200400 || (w & 0xFF200C00) == 0x1E200C00 || ((w & 0xFFF00000) == 0xD5300000 && bits(w, 19, 5) == 0x5A10);
}

AV Lifter::meet(const AV &a, const AV &b) {
  if (a.k == Top)
    return b;
  if (b.k == Top || a == b)
    return a;
  AV u;
  u.k = Unk;
  return u;
}

void Lifter::step(u32 w, AState &s, u64 p) {
  AV u;
  u.k = Unk;
  int rd = w & 31, rn = bits(w, 9, 5), rm = bits(w, 20, 16);
  auto R0 = [&](int n, bool sp) -> AV {
    if (n == 31 && !sp) {
      AV z;
      z.k = Con;
      return z;
    }
    return s.r[n == 31 ? 32 : n];
  };
  auto wr = [&](int n, bool sp, AV a) {
    if (n == 31) {
      if (sp)
        s.r[32] = a;
      return;
    }
    s.r[n] = a;
  };
  auto addk = [&](AV a, i64 k) {
    if (a.k == Con || a.k == Stk)
      a.v += k;
    else if (a.k == Page || a.k == Addr) {
      a.v += k;
      a.k = Addr;
    } else
      a = u;
    return a;
  };
  if ((w & 0x9F000000) == 0x90000000) {
    AV a;
    a.k = Page;
    a.v = (p & ~0xFFFull) + (sx(bits(w, 23, 5) << 2 | bits(w, 30, 29), 21) << 12);
    return wr(rd, false, a);
  }
  if ((w & 0x9F000000) == 0x10000000) {
    AV a;
    a.k = Addr;
    a.v = p + sx(bits(w, 23, 5) << 2 | bits(w, 30, 29), 21);
    return wr(rd, false, a);
  }
  if ((w & 0x9F000000) == 0x91000000) {
    i64 k = (i64)bits(w, 21, 10) << (bits(w, 23, 22) == 1 ? 12 : 0);
    return wr(rd, !bit(w, 29), addk(R0(rn, true), bit(w, 30) ? -k : k));
  }
  if ((w & 0xFFE0FFE0) == 0xAA0003E0)
    return wr(rd, false, R0(rm, false));
  if ((w & 0xFF800000) == 0xD2800000 || (w & 0xFF800000) == 0x92800000 || (w & 0xFF800000) == 0x52800000 || (w & 0xFF800000) == 0x12800000) {
    AV a;
    a.k = Con;
    u64 v = (u64)bits(w, 20, 5) << (16 * bits(w, 22, 21));
    if (!bit(w, 30))
      v = ~v;
    if (!bit(w, 31))
      v &= 0xFFFFFFFF;
    a.v = v;
    return wr(rd, false, a);
  }
  if ((w & 0x7F8003E0) == 0x320003E0) {
    u64 v;
    AV a;
    if (!logicalImm(bit(w, 31), bit(w, 22), bits(w, 21, 16), bits(w, 15, 10), v) || rd == 31)
      return wr(rd, true, u);
    a.k = Con;
    a.v = bit(w, 31) ? v : (u32)v;
    return wr(rd, true, a);
  }
  if ((w & 0x7F800000) == 0x72800000) {
    AV a = R0(rd, false);
    if (a.k == Con) {
      int sh = 16 * bits(w, 22, 21);
      a.v = (a.v & ~(0xFFFFll << sh)) | (i64)bits(w, 20, 5) << sh;
      return wr(rd, false, a);
    }
    return wr(rd, false, u);
  }
  if ((w & 0xFFE0FC00) == 0x8B000000 || (w & 0xFFE00000) == 0x8B000000 || (w & 0xFFE00000) == 0x8B200000) {
    AV a = R0(rn, bit(w, 21)), b = R0(rm, false);
    int sh = bit(w, 21) ? bits(w, 12, 10) : bits(w, 15, 10);
    if (a.k == TLoad && (b.k == Addr || b.k == Page) && !sh)
      std::swap(a, b);
    if ((a.k == Addr || a.k == Page) && b.k == TLoad) {
      AV t = b;
      t.k = TTarget;
      t.base = a.v;
      t.sz = b.sz | sh << 4;
      return wr(rd, bit(w, 21), t);
    }
    return wr(rd, bit(w, 21), u);
  }
  if ((w & 0x3A000000) == 0x38000000 && !bit(w, 26)) {
    u32 sz = bits(w, 31, 30), opc = bits(w, 23, 22);
    if (bit(w, 24)) {
      if (sz == 3 && opc == 1) {
        AV b = R0(rn, true);
        if (b.k == Addr || b.k == Page) {
          auto it = G.ptrs.find(b.v + bits(w, 21, 10) * 8);
          if (it != G.ptrs.end()) {
            AV a;
            a.k = Addr;
            a.v = it->second;
            return wr(rd, false, a);
          }
          auto sl = G.selref.find(b.v + bits(w, 21, 10) * 8);
          if (sl != G.selref.end()) {
            AV a;
            a.k = Sel;
            a.v = sl->second;
            return wr(rd, false, a);
          }
        }
      }
    } else if (bit(w, 21) && bits(w, 11, 10) == 2 && opc) {
      AV b = R0(rn, true);
      if ((b.k == Addr || b.k == Page) && (bit(w, 12) || sz == 0) && ((sz == 2 && opc == 2) || (sz < 2))) {
        AV a;
        a.k = TLoad;
        a.v = b.v;
        a.pc = p;
        a.sz = sz | (opc >= 2 ? 8 : 0);
        return wr(rd, false, a);
      }
    } else if (!bit(w, 21)) {
      i64 o = sx(bits(w, 20, 12), 9);
      AV b = R0(rn, true);
      i64 d = gprDefs(w);
      for (int i = 0; i < 33; i++)
        if (d >> i & 1)
          s.r[i] = u;
      if (bit(w, 10))
        wr(rn, true, addk(b, o));
      return;
    }
  }
  if ((w & 0x3F200400) == 0x3C000400) {
    AV b = R0(rn, true);
    return wr(rn, true, addk(b, sx(bits(w, 20, 12), 9)));
  }
  if ((w & 0x3A000000) == 0x28000000) {
    int sc = bit(w, 26) ? 2 + bits(w, 31, 30) : 2 + bit(w, 31);
    i64 o = sx(bits(w, 21, 15), 7) << sc;
    AV b = R0(rn, true);
    i64 d = gprDefs(w);
    for (int i = 0; i < 33; i++)
      if (d >> i & 1)
        s.r[i] = u;
    if (bit(w, 23))
      wr(rn, true, addk(b, o));
    return;
  }
  i64 d = gprDefs(w);
  for (int i = 0; i < 33; i++)
    if (d >> i & 1)
      s.r[i] = u;
}

static int termKind(u32 w) {
  if ((w & 0xFC000000) == 0x14000000)
    return 1;
  if ((w & 0xFF000010) == 0x54000000 || (w & 0x7E000000) == 0x34000000 || (w & 0x7E000000) == 0x36000000)
    return 2;
  if ((w & 0xFFFFFC1F) == 0xD61F0000)
    return 3;
  if ((w & 0xFFFFFC1F) == 0xD65F0000)
    return 4;
  if ((w & 0xFFE0001F) == 0xD4200000 || w == 0)
    return 5;
  return 0;
}

static u64 target(u32 w, u64 p) {
  if ((w & 0x7C000000) == 0x14000000)
    return p + (sx(w & 0x3FFFFFF, 26) << 2);
  if ((w & 0x7E000000) == 0x36000000)
    return p + (sx(bits(w, 18, 5), 14) << 2);
  return p + (sx(bits(w, 23, 5), 19) << 2);
}

static bool isCall(u32 w) { return (w & 0xFC000000) == 0x94000000 || (w & 0xFFFFFC1F) == 0xD63F0000; }

void Lifter::readEH() {
  tries.clear();
  auto it = G.eh.find(start);
  if (it == G.eh.end())
    return;
  lsda = it->second.first;
  pers = it->second.second;
  const uint8_t *p = G.at(lsda, 8), *p0 = p;
  if (!p)
    return;
  auto ul = [&]() {
    u64 v = 0;
    int s = 0;
    while (true) {
      uint8_t x = *p++;
      v |= (u64)(x & 127) << s;
      s += 7;
      if (x < 128)
        return v;
    }
  };
  auto val = [&](int enc) -> u64 {
    u32 v = 0;
    switch (enc & 15) {
    case 1: return ul();
    case 2: v = p[0] | p[1] << 8; p += 2; return v;
    default: memcpy(&v, p, 4); p += 4; return v;
    }
  };
  u64 base = start;
  int e = *p++;
  if (e != 0xFF)
    base = lsda + 1 + val(e);
  if (*p++ != 0xFF)
    ul();
  e = *p++;
  u64 n = ul();
  auto *q = p + n;
  while (p < q) {
    u64 a = val(e), l = val(e), lp = val(e);
    ul();
    if (lp)
      tries.push_back({start + a, start + a + l, base + lp});
  }
}

void Lifter::discover() {
  std::set<u64> lead{start}, seen;
  std::vector<u64> wl{start};
  auto add = [&](u64 t) {
    if (t >= start && t < end && lead.insert(t).second)
      wl.push_back(t);
    else if (t >= start && t < end && !seen.count(t))
      wl.push_back(t);
  };
  while (!wl.empty()) {
    u64 p = wl.back();
    wl.pop_back();
    while (p < end && !seen.count(p)) {
      u32 w;
      if (!G.word(p, w))
        break;
      seen.insert(p);
      int k = termKind(w);
      if (k == 1)
        add(target(w, p));
      if (k == 2) {
        add(target(w, p));
        add(p + 4);
      }
      if (k == 3 && tables.count(p))
        for (u64 t : tables[p])
          add(t);
      if (k)
        break;
      if (u64 l = isCall(w) ? padOf(p) : 0) {
        add(p + 4);
        add(l);
        break;
      }
      p += 4;
    }
  }
  blk.clear();
  for (u64 l : lead) {
    if (!seen.count(l))
      continue;
    BB b;
    b.start = l;
    u64 p = l;
    while (true) {
      u32 w = 0;
      if (p >= end || !seen.count(p)) {
        b.end = p;
        break;
      }
      if (p != l && lead.count(p)) {
        b.end = p;
        b.succ.push_back(p);
        break;
      }
      G.word(p, w);
      int k = termKind(w);
      if (k) {
        b.end = p + 4;
        if (k <= 2) {
          u64 t = target(w, p);
          if (t >= start && t < end)
            b.succ.push_back(t);
        }
        if (k == 2 && p + 4 < end)
          b.succ.push_back(p + 4);
        if (k == 3 && tables.count(p)) {
          std::set<u64> u(tables[p].begin(), tables[p].end());
          b.succ.insert(b.succ.end(), u.begin(), u.end());
        }
        break;
      }
      if (u64 h = isCall(w) ? padOf(p) : 0) {
        b.end = p + 4;
        b.succ.push_back(p + 4);
        b.succ.push_back(h);
        break;
      }
      p += 4;
    }
    blk[l] = b;
  }
  for (auto &x : blk)
    for (u64 s : x.second.succ)
      if (blk.count(s))
        blk[s].pred.push_back(x.first);
}

void Lifter::analyse() {
  for (auto &x : blk) {
    x.second.in = AState();
    x.second.stout = AState();
  }
  AState e;
  for (auto &r : e.r)
    r.k = Unk;
  e.r[32].k = Stk;
  e.seen = true;
  blk[start].in = e;
  std::set<u64> wl{start};
  while (!wl.empty()) {
    u64 b = *wl.begin();
    wl.erase(wl.begin());
    BB &x = blk[b];
    AState s = x.in;
    for (u64 p = x.start; p < x.end; p += 4) {
      u32 w = 0;
      G.word(p, w);
      if (s.r[32].k == Stk)
        minsp = std::min(minsp, (i64)s.r[32].v);
      step(w, s, p);
      if (s.r[32].k == Stk)
        minsp = std::min(minsp, (i64)s.r[32].v);
    }
    x.stout = s;
    for (u64 t : x.succ) {
      if (!blk.count(t))
        continue;
      BB &y = blk[t];
      AState n = y.in;
      if (!n.seen) {
        n = s;
        n.seen = true;
      } else {
        for (int i = 0; i < 33; i++)
          n.r[i] = meet(n.r[i], s.r[i]);
      }
      bool ch = !y.in.seen;
      for (int i = 0; i < 33 && !ch; i++)
        ch = !(n.r[i] == y.in.r[i]);
      if (ch) {
        y.in = n;
        wl.insert(t);
      }
    }
  }
  bool ch = true;
  for (auto &x : blk) {
    BB &b = x.second;
    b.flagsUse = b.flagsDef = false;
    for (u64 p = b.start; p < b.end; p += 4) {
      u32 w = 0;
      G.word(p, w);
      if (usesFlags(w) && !b.flagsDef)
        b.flagsUse = true;
      if (setsFlags(w))
        b.flagsDef = true;
    }
    b.flagsIn = b.flagsUse;
  }
  while (ch) {
    ch = false;
    for (auto &x : blk) {
      BB &b = x.second;
      if (b.flagsIn || b.flagsDef)
        continue;
      for (u64 t : b.succ)
        if (blk.count(t) && blk[t].flagsIn) {
          b.flagsIn = ch = true;
          break;
        }
    }
  }
}

int Lifter::tableLimit(u64 at, bool any) {
  u32 w = 0;
  G.word(at, w);
  unsigned rm = bits(w, 20, 16);
  auto x = blk.upper_bound(at);
  if (x == blk.begin())
    return 0;
  u64 s = (--x)->first, to = 0, p = at;
  int c = -1;
  for (int hops = 0; hops < (any ? 3 : 12); hops++) {
    BB &b = blk[s];
    u32 br = 0;
    if (to)
      G.word(p = b.end - 4, br);
    if (to && (br & 0xFF000010) == 0x54000000 && target(br, p) != p + 4) {
      int k = (br & 15) ^ (to != target(br, p));
      if (k == 9 || k == 3 || (k == 1 && c < 0))
        c = k;
    }
    for (u64 q = p; q > b.start;) {
      q -= 4;
      G.word(q, w);
      if ((w & 0x7F80001F) == 0x7100001F && bits(w, 9, 5) == rm || (any && c > 0 && (w & 0x7F800000) == 0x71000000)) {
        int im = bits(w, 21, 10);
        return c == 9 ? im + 1 : c == 3 || c == 1 ? im : 0;
      }
      if (any && c == 9 && (w & 0x7FE00C1F) == 0x7A400802)
        return bits(w, 20, 16) + 1;
      if ((w & 0x7FE0FFE0) == 0x2A0003E0 && (w & 31) == rm)
        rm = bits(w, 20, 16);
      else if (!any && (w & 31) == rm && ((w & 0x1C000000) == 0x10000000 || (w & 0x0E000000) == 0x0A000000 || (w & 0x3E400000) == 0x38400000 || (w & 0x3E800000) == 0x38800000))
        return 0;
    }
    if (b.pred.size() != 1)
      return 0;
    to = s;
    s = b.pred[0];
  }
  return 0;
}

bool Lifter::readTable(u64 brpc, const AV &t, std::vector<u64> &out) {
  if (t.k != TTarget)
    return false;
  int sz = t.sz & 3, sh = t.sz >> 4;
  bool sg = t.sz & 8;
  int lim = tableLimit(t.pc, false);
  if (!lim)
    lim = tableLimit(t.pc, true);
  u64 b = lim ? start : brpc;
  if (lim)
    S.bounded++;
  else {
    lim = 4096;
    if (getenv("XT"))
      fprintf(stderr, "loose %llx load %llx in %llx\n", brpc, t.pc, start);
  }
  for (int i = 0; i < 40 && b > start; i++) {
    b -= 4;
    u32 w = 0;
    G.word(b, w);
    if ((w & 0x7F80001F) == 0x7100001F && b < t.pc) {
      for (u64 q = b + 4; q < b + 16; q += 4) {
        u32 c = 0;
        G.word(q, c);
        if ((c & 0xFF00001E) == 0x54000008) {
          lim = bits(w, 21, 10) + 1;
          break;
        }
        if ((c & 0xFF00001E) == 0x54000002) {
          lim = bits(w, 21, 10);
          break;
        }
      }
      if (lim != 4096)
        break;
    }
  }
  for (int i = 0; i < lim; i++) {
    u64 a = t.v + ((u64)i << sz);
    if (blk.count(a & ~3ull))
      break;
    auto p = G.at(a, 1 << sz);
    if (!p)
      break;
    i64 v = 0;
    memcpy(&v, p, 1 << sz);
    if (sg)
      v = sx(v, 8 << sz);
    u64 to = t.base + ((u64)v << sh);
    if (to < start || to >= end || (to & 3))
      break;
    if (a >= start && a < end && !out.empty()) {
      bool hit = false;
      for (u64 q : out)
        hit |= q <= a && a < q + 4;
      if (hit)
        break;
    }
    out.push_back(to);
  }
  return !out.empty();
}

BasicBlock *Lifter::bbOf(u64 t) { return blk.count(t) ? blk[t].bb : nullptr; }

Value *Lifter::stackPtr(i64 k) {
  if (k >= 0)
    return B.CreateIntToPtr(B.CreateAdd(F->getArg(18), c32(k)), ptr);
  return B.CreateConstInBoundsGEP1_32(i8, frame, (unsigned)(k - minsp));
}

static bool commpage(const AV &a) { return a.k == Con && (u64)a.v >= 0xFFFFFFF0001FC000 && (u64)a.v < 0xFFFFFFF000200000; }

Value *Lifter::avLo(const AV &a) {
  if (commpage(a))
    return c32(((u32)a.v & 0x3FFF) + G.segs[0].va - G.delta - 0x4000);
  if (a.k == Con)
    return c32(a.v);
  if (a.k == Page)
    return c32(a.v - G.delta);
  if (a.k == Addr) {
    if (G.known.count(a.v))
      return ConstantExpr::getPtrToInt(decl(a.v), i32);
    auto s = G.stubs.find(a.v);
    if (s != G.stubs.end())
      return ConstantExpr::getPtrToInt(decl(s->second), i32);
    return c32(a.v - G.delta);
  }
  if (a.k == Stk) {
    if (a.v >= 0)
      return B.CreateAdd(F->getArg(18), c32(a.v));
    return B.CreatePtrToInt(stackPtr(a.v), i32);
  }
  return nullptr;
}

Value *Lifter::lo(int n, bool sp) {
  if (n == 31 && !sp)
    return c32(0);
  int i = n == 31 ? 32 : n;
  if (Value *v = avLo(st.r[i]))
    return v;
  return B.CreateLoad(i32, xr[i][0]);
}

Value *Lifter::hi(int n, bool sp) {
  if (n == 31 && !sp)
    return c32(0);
  int i = n == 31 ? 32 : n;
  AK k = st.r[i].k;
  if (k == Con)
    return c32(commpage(st.r[i]) ? 0 : (u64)st.r[i].v >> 32);
  if (k == Page || k == Addr || k == Stk)
    return c32(0);
  return B.CreateLoad(i32, xr[i][1]);
}

Value *Lifter::join(Value *l, Value *h) {
  if (auto *c = dyn_cast<ConstantInt>(h))
    if (c->isZero())
      return B.CreateZExt(l, i64t);
  return B.CreateOr(B.CreateZExt(l, i64t), B.CreateShl(B.CreateZExt(h, i64t), 32));
}

Value *Lifter::X(int n, bool sp) { return join(lo(n, sp), hi(n, sp)); }

void Lifter::setP(int n, Value *l, Value *h, bool sp) {
  if (n == 31 && !sp)
    return;
  int i = n == 31 ? 32 : n;
  AV u;
  u.k = Unk;
  st.r[i] = u;
  B.CreateStore(l, xr[i][0]);
  B.CreateStore(h, xr[i][1]);
  if (i == 32 && dyn)
    B.CreateStackRestore(B.CreateIntToPtr(l, ptr));
}

void Lifter::setX(int n, Value *v, bool sp) {
  if (n == 31 && !sp)
    return;
  Value *h = B.CreateTrunc(B.CreateLShr(v, 32), i32, "xh");
  setP(n, B.CreateTrunc(v, i32), h, sp);
}

void Lifter::setW(int n, Value *v, bool sp) { setP(n, v, c32(0), sp); }

Value *Lifter::ea(int n, i64 off) {
  AV &a = st.r[n == 31 ? 32 : n];
  if (commpage(a))
    return ConstantExpr::getIntToPtr(cast<Constant>(c32(((u32)a.v & 0x3FFF) + off + G.segs[0].va - G.delta - 0x4000)), ptr);
  if (a.k == Stk)
    return stackPtr(a.v + off);
  if (a.k == Addr || a.k == Page)
    return ConstantExpr::getIntToPtr(cast<Constant>(c32(a.v + off - G.delta)), ptr);
  Value *b = lo(n, true);
  if (off)
    b = B.CreateAdd(b, c32(off));
  return B.CreateIntToPtr(b, ptr);
}

Value *Lifter::ea(int n, Value *off) {
  AV &a = st.r[n == 31 ? 32 : n];
  if (a.k == Stk && a.v < 0)
    return B.CreateGEP(i8, stackPtr(a.v), off);
  Value *b = a.k == Addr ? c32(a.v - G.delta) : commpage(a) ? c32(((u32)a.v & 0x3FFF) + G.segs[0].va - G.delta - 0x4000) : lo(n, true);
  return B.CreateIntToPtr(B.CreateAdd(b, off), ptr);
}

Type *Lifter::vty(int size, int q) { return FixedVectorType::get(IntegerType::get(C, 8 << size), (q ? 16 : 8) >> size); }
Type *Lifter::fvty(int d, int q) { return FixedVectorType::get(d ? f64 : f32, (q ? 4 : 2) >> d); }

Value *Lifter::V(int n, Type *t) {
  Value *v = B.CreateLoad(v2i64, vr[n]);
  unsigned b = t->getPrimitiveSizeInBits();
  if (b == 128)
    return B.CreateBitCast(v, t);
  if (b == 64)
    return B.CreateBitCast(B.CreateExtractElement(v, (u64)0), t);
  Value *x = B.CreateBitCast(v, FixedVectorType::get(IntegerType::get(C, b), 128 / b));
  return B.CreateBitCast(B.CreateExtractElement(x, (u64)0), t);
}

Value *Lifter::elem(int n, int size, int idx) {
  Value *v = B.CreateBitCast(B.CreateLoad(v2i64, vr[n]), vty(size, 1));
  return B.CreateExtractElement(v, (u64)idx);
}

void Lifter::setV(int n, Value *v) {
  unsigned b = v->getType()->getPrimitiveSizeInBits();
  if (b == 128) {
    scalar &= ~(1u << n);
    B.CreateStore(B.CreateBitCast(v, v2i64), vr[n]);
    return;
  }
  scalar |= 1u << n;
  Type *e = IntegerType::get(C, b);
  v = B.CreateBitCast(v, e);
  auto *t = FixedVectorType::get(e, 128 / b);
  B.CreateStore(B.CreateBitCast(B.CreateInsertElement(ConstantAggregateZero::get(t), v, (u64)0), v2i64), vr[n]);
}

void Lifter::gen(Flags &f) {
  if (f.n)
    return;
  Value *Z = f.a ? Constant::getNullValue(f.a->getType()) : nullptr;
  switch (f.k) {
  case FSub: {
    Value *r = B.CreateSub(f.a, f.b);
    f.n = B.CreateICmpSLT(r, Z);
    f.z = B.CreateICmpEQ(f.a, f.b);
    f.c = B.CreateICmpUGE(f.a, f.b);
    f.v = B.CreateExtractValue(I(Intrinsic::ssub_with_overflow, {f.a->getType()}, {f.a, f.b}), 1);
    break;
  }
  case FAdd: {
    Value *r = B.CreateAdd(f.a, f.b);
    f.n = B.CreateICmpSLT(r, Z);
    f.z = B.CreateICmpEQ(r, Z);
    f.c = B.CreateICmpULT(r, f.a);
    f.v = B.CreateExtractValue(I(Intrinsic::sadd_with_overflow, {f.a->getType()}, {f.a, f.b}), 1);
    break;
  }
  case FLogic:
    f.n = B.CreateICmpSLT(f.a, Z);
    f.z = B.CreateICmpEQ(f.a, Z);
    f.c = f.v = B.getFalse();
    break;
  case FCmp:
    f.n = B.CreateFCmpOLT(f.a, f.b);
    f.z = B.CreateFCmpOEQ(f.a, f.b);
    f.c = B.CreateFCmpUGE(f.a, f.b);
    f.v = B.CreateFCmpUNO(f.a, f.b);
    break;
  case FMem:
    f.n = B.CreateLoad(i1, fl[0]);
    f.z = B.CreateLoad(i1, fl[1]);
    f.c = B.CreateLoad(i1, fl[2]);
    f.v = B.CreateLoad(i1, fl[3]);
    break;
  default:
    f.n = f.z = f.c = f.v = UndefValue::get(i1);
  }
}

Value *Lifter::cond(int c) {
  if (c >= 14)
    return B.getTrue();
  Value *Z = fg.a ? Constant::getNullValue(fg.a->getType()) : nullptr;
  Value *r = nullptr;
  int b = c & 14;
  if (fg.k == FAdd)
    if (auto *k = dyn_cast<ConstantInt>(fg.b))
      if (!k->isZero() && !k->isMinValue(true)) {
        fg.k = FSub;
        fg.b = B.CreateNeg(fg.b);
        fg.n = nullptr;
      }
  if (fg.k == FSub) {
    ICmpInst::Predicate p[] = {ICmpInst::ICMP_EQ, ICmpInst::ICMP_UGE, ICmpInst::BAD_ICMP_PREDICATE, ICmpInst::BAD_ICMP_PREDICATE, ICmpInst::ICMP_UGT, ICmpInst::ICMP_SGE, ICmpInst::ICMP_SGT};
    if (b == 4)
      r = B.CreateICmpSLT(B.CreateSub(fg.a, fg.b), Z);
    else if (b != 6)
      r = B.CreateICmp(p[b / 2], fg.a, fg.b);
  } else if (fg.k == FLogic) {
    switch (b) {
    case 0: r = B.CreateICmpEQ(fg.a, Z); break;
    case 2: case 6: case 8: r = B.getFalse(); break;
    case 4: r = B.CreateICmpSLT(fg.a, Z); break;
    case 10: r = B.CreateICmpSGE(fg.a, Z); break;
    case 12: r = B.CreateICmpSGT(fg.a, Z); break;
    }
  } else if (fg.k == FCmp) {
    FCmpInst::Predicate p[] = {FCmpInst::FCMP_OEQ, FCmpInst::FCMP_UGE, FCmpInst::FCMP_OLT, FCmpInst::FCMP_UNO, FCmpInst::FCMP_UGT, FCmpInst::FCMP_OGE, FCmpInst::FCMP_OGT};
    r = B.CreateFCmp(p[b / 2], fg.a, fg.b);
  } else if (fg.k == FAdd && b == 0) {
    r = B.CreateICmpEQ(B.CreateAdd(fg.a, fg.b), Z);
  } else if (fg.k == FAdd && b == 4) {
    r = B.CreateICmpSLT(B.CreateAdd(fg.a, fg.b), Z);
  }
  if (!r) {
    gen(fg);
    switch (b) {
    case 0: r = fg.z; break;
    case 2: r = fg.c; break;
    case 4: r = fg.n; break;
    case 6: r = fg.v; break;
    case 8: r = B.CreateAnd(fg.c, B.CreateNot(fg.z)); break;
    case 10: r = B.CreateICmpEQ(fg.n, fg.v); break;
    case 12: r = B.CreateAnd(B.CreateNot(fg.z), B.CreateICmpEQ(fg.n, fg.v)); break;
    }
  }
  return c & 1 ? B.CreateNot(r) : r;
}

void Lifter::flushFlags(BB &b) {
  bool need = false;
  for (u64 t : b.succ)
    need |= blk.count(t) && blk[t].flagsIn && blk[t].pred.size() > 1;
  if (!need || fg.k == FMem || fg.k == FNone)
    return;
  gen(fg);
  Value *v[] = {fg.n, fg.z, fg.c, fg.v};
  for (int i = 0; i < 4; i++)
    B.CreateStore(v[i], fl[i]);
}

Value *Lifter::rt(const char *name, Type *r, ArrayRef<Value *> a) {
  std::vector<Type *> t;
  for (auto *v : a)
    t.push_back(v->getType());
  auto c = M.getOrInsertFunction(name, FunctionType::get(r, t, false));
  auto *f = cast<Function>(c.getCallee());
  f->setCallingConv(CallingConv::ARM_AAPCS_VFP);
  f->addFnAttr(Attribute::NoUnwind);
  auto *x = B.CreateCall(c, a);
  x->setCallingConv(CallingConv::ARM_AAPCS_VFP);
  return x;
}

void Lifter::bad(u32 w, const char *why) {
  S.bad++;
  S.badin[pc] = w;
  S.miss[why]++;
  S.missw[w & 0xFFE0FC00]++;
  rt("rt_undefined", Type::getVoidTy(C), {c32(w), c32(pc - G.delta)});
  B.CreateUnreachable();
  done = true;
}

bool Lifter::twice(u64 va) {
  auto i = G.special.find(va);
  return i != G.special.end() && i->second == "twice";
}

Value *Lifter::callFn(Value *callee, bool tail, u64 va) {
  std::vector<Value *> a;
  u32 live = ~0u;
  if (prune && va) {
    if (!G.msgs.count(va))
      live = G.liveIn(va);
    else if (st.r[1].k == Sel)
      live = st.r[1].v;
    else if (st.r[1].k == Addr)
      if (auto *s = Guest::find(G.sels, st.r[1].v))
        live = s->in;
  }
  for (int i = 0; i < 9; i++) {
    a.push_back(lo(i));
    a.push_back(hi(i));
  }
  AV &sp = st.r[32];
  if (sp.k == Stk && sp.v >= 0)
    a.push_back(B.CreateAdd(F->getArg(18), c32(sp.v)));
  else if (sp.k == Stk)
    a.push_back(B.CreatePtrToInt(stackPtr(sp.v), i32));
  else
    a.push_back(lo(31, true));
  for (int i = 0; i < 8; i++) {
    Value *v = B.CreateLoad(v2i64, vr[i]);
    if (scalar >> i & 1)
      v = B.CreateInsertElement(UndefValue::get(v2i64), B.CreateExtractElement(v, (u64)0), (u64)0);
    a.push_back(v);
  }
  for (int i = 0; i < 27; i++)
    if (!(live >> i & 1))
      a[i] = PoisonValue::get(a[i]->getType());
  if (BasicBlock *h = tail ? nullptr : bbOf(padOf(pc))) {
    auto *pt = FunctionType::get(i32, true);
    if (!F->hasPersonalityFn())
      F->setPersonalityFn(cast<Function>(M.getOrInsertFunction("rt_personality", pt).getCallee()));
    F->addFnAttr(Attribute::NoInline);
    Constant *rec[] = {cast<Constant>(c32(pc + 4 - G.delta)), cast<Constant>(c32(start - G.delta)), cast<Constant>(c32(lsda - G.delta)), decl(pers)};
    auto *rs = ConstantStruct::getAnon(rec);
    auto *g = new GlobalVariable(M, rs->getType(), true, GlobalValue::PrivateLinkage, rs, "ehs");
    auto *n = BasicBlock::Create(C, "ok", F), *u = BasicBlock::Create(C, "pad", F);
    auto *c = B.CreateInvoke(fty, callee, n, u, a);
    c->setCallingConv(CallingConv::ARM_AAPCS_VFP);
    IRBuilder<> P(u);
    auto *l = P.CreateLandingPad(StructType::get(C, {ptr, i32}), 1);
    l->addClause(g);
    Value *x = P.CreatePtrToInt(P.CreateExtractValue(l, 0), i32), *s = P.CreateExtractValue(l, 1);
    Value *ud = UndefValue::get(i32);
    for (int i = 2; i < 18; i++)
      for (int j = 0; j < 2; j++)
        P.CreateStore(ud, xr[i][j]);
    P.CreateStore(x, xr[0][0]);
    P.CreateStore(c32(0), xr[0][1]);
    P.CreateStore(s, xr[1][0]);
    P.CreateStore(P.CreateAShr(s, 31), xr[1][1]);
    for (int i = 0; i < 32; i++)
      if (i < 8 || i > 15)
        P.CreateStore(UndefValue::get(v2i64), vr[i]);
    P.CreateBr(h);
    B.SetInsertPoint(n);
    return c;
  }
  auto *c = B.CreateCall(fty, callee, a);
  c->setCallingConv(CallingConv::ARM_AAPCS_VFP);
  if (twice(va))
    c->addFnAttr(Attribute::ReturnsTwice);
  if (tail)
    c->setTailCallKind(CallInst::TCK_Tail);
  return c;
}

void Lifter::ret() {
  Value *r = UndefValue::get(rty);
  Value *v[] = {lo(0), hi(0), lo(1), hi(1)};
  u32 live = prune ? G.liveRet(start) : ~0u;
  for (unsigned i = 0; i < 4; i++)
    if (live >> i & 1)
      r = B.CreateInsertValue(r, v[i], i);
  for (unsigned i = 0; i < 4; i++) {
    if (!(live >> (i + 4) & 1))
      continue;
    Value *x = B.CreateLoad(v2i64, vr[i]);
    if (scalar >> i & 1)
      x = B.CreateInsertElement(UndefValue::get(v2i64), B.CreateExtractElement(x, (u64)0), (u64)0);
    r = B.CreateInsertValue(r, x, i + 4);
  }
  B.CreateRet(r);
  done = true;
}

void Lifter::br(u64 t) {
  done = true;
  if (auto *b = bbOf(t)) {
    B.CreateBr(b);
    return;
  }
  auto s = G.stubs.find(t);
  if (s != G.stubs.end())
    t = s->second;
  else if (!G.known.count(t)) {
    extra.insert(t);
    S.midcalls++;
    if (getenv("XV"))
      fprintf(stderr, "mid jump %llx from %llx\n", t, pc);
  }
  B.CreateRet(callFn(decl(t), true, t));
}

void Lifter::run(u64 va, u64 e) {
  start = va;
  end = e;
  F = decl(va);
  if (!F->empty())
    return;
  tables.clear();
  readEH();
  minsp = 0;
  std::set<u64> tried;
  for (int it = 0; it < 64; it++) {
    discover();
    analyse();
    bool more = false;
    for (auto &x : blk) {
      u32 w = 0;
      u64 p = x.second.end - 4;
      if (!G.word(p, w) || (w & 0xFFFFFC1F) != 0xD61F0000 || !x.second.in.seen || tables.count(p) || tried.count(p))
        continue;
      AState s = x.second.in;
      for (u64 q = x.second.start; q < p; q += 4) {
        u32 y = 0;
        G.word(q, y);
        step(y, s, q);
      }
      std::vector<u64> t;
      tried.insert(p);
      if (readTable(p, s.r[bits(w, 9, 5)], t)) {
        tables[p] = t;
        S.tables++;
        more = true;
      }
    }
    if (!more)
      break;
  }
  if (wantData)
    for (auto &x : blk) {
      AState s = x.second.in;
      for (u64 p = x.second.start; p < x.second.end; p += 4) {
        u32 w = 0;
        G.word(p, w);
        u64 at = 0;
        AV &b = s.r[bits(w, 9, 5) == 31 ? 32 : bits(w, 9, 5)];
        if ((w & 0x3B000000) == 0x18000000)
          at = p + (sx(bits(w, 23, 5), 19) << 2);
        else if ((w & 0x0A000000) == 0x08000000 && (b.k == Addr || b.k == Page))
          at = b.v;
        if (at && G.known.count(at))
          S.data[at] = va;
        step(w, s, p);
      }
    }
  S.fns++;
  minsp = (minsp - 128 - 15) & ~15ll;
  auto *en = BasicBlock::Create(C, "entry", F);
  B.SetInsertPoint(en);
  for (int i = 0; i < 33; i++)
    for (int h = 0; h < 2; h++)
      xr[i][h] = B.CreateAlloca(i32);
  for (auto &v : vr)
    v = B.CreateAlloca(v2i64);
  for (auto &f : fl)
    f = B.CreateAlloca(i1);
  frame = B.CreateAlloca(ArrayType::get(i8, -minsp), nullptr, "frame");
  frame->setAlignment(Align(16));
  jt.clear();
  for (auto &t : tables) {
    BB *b = nullptr;
    for (auto &x : blk)
      if (x.second.end - 4 == t.first)
        b = &x.second;
    AState s = b->in;
    for (u64 q = b->start; q < t.first; q += 4) {
      u32 y = 0;
      G.word(q, y);
      step(y, s, q);
    }
    u32 w = 0;
    G.word(t.first, w);
    jt[s.r[bits(w, 9, 5)].pc] = B.CreateAlloca(i32);
  }
  u32 live = prune ? G.liveIn(va) : ~0u;
  for (int i = 0; i < 9; i++)
    for (int h = 0; h < 2; h++)
      if (live >> (2 * i + h) & 1)
        B.CreateStore(F->getArg(2 * i + h), xr[i][h]);
  for (int i = 0; i < 8; i++)
    if (live >> (19 + i) & 1)
      B.CreateStore(F->getArg(19 + i), vr[i]);
  dyn = false;
  for (auto &x : blk) {
    bool some = false;
    for (u64 p = x.second.start; p < x.second.end; p += 4) {
      u32 w = 0;
      G.word(p, w);
      some |= ((w & 0xFF00001F) == 0x9100001F && bits(w, 9, 5) != 31) || (w & 0xBFE0001F) == 0x8B20001F || (w & 0xFF80001F) == 0x9200001F;
    }
    if (!some)
      continue;
    AState s = x.second.in;
    for (u64 p = x.second.start; p < x.second.end; p += 4) {
      u32 w = 0;
      G.word(p, w);
      step(w, s, p);
      dyn |= s.r[32].k == Unk;
    }
  }
  if (dyn) {
    auto *zero = B.CreateCall(InlineAsm::get(FunctionType::get(i32, {i32}, false), "", "=r,0", false), {c32(0)});
    auto *a = B.CreateAlloca(i8, zero);
    B.CreateCall(InlineAsm::get(FunctionType::get(Type::getVoidTy(C), {ptr}, false), "", "r", true), {a});
    sp0 = B.CreateStackSave();
  }
  bool jumps = false;
  for (auto &x : blk)
    for (u64 p = x.second.start; p < x.second.end; p += 4) {
      u32 w = 0;
      G.word(p, w);
      if ((w & 0x7C000000) != 0x14000000)
        continue;
      u64 t = target(w, p);
      auto i = G.stubs.find(t);
      jumps |= twice(i == G.stubs.end() ? t : i->second);
    }
  if (jumps)
    B.CreateCall(InlineAsm::get(FunctionType::get(Type::getVoidTy(C), {ptr}, false), "", "r", true), {frame});
  lrRead = false;
  for (auto &x : blk)
    for (u64 p = x.second.start; p < x.second.end; p += 4) {
      u32 w = 0;
      G.word(p, w);
      bool save = (w & 0x3A007C00) == 0x28007800, branch = (w & 0x1C000000) == 0x14000000;
      if (!save && !branch && (bits(w, 9, 5) == 30 || bits(w, 20, 16) == 30 || (w & 31) == 30))
        lrRead = true;
    }
  if (lrRead) {
    B.CreateStore(c32(G.segs[0].va - G.delta), xr[30][0]);
    B.CreateStore(c32(0), xr[30][1]);
  }
  for (auto &x : blk)
    x.second.bb = BasicBlock::Create(C, "b", F);
  B.CreateBr(blk[start].bb);
  std::map<u64, Flags> out;
  std::map<u64, uint32_t> outS;
  std::vector<u64> order;
  std::set<u64> vis;
  std::vector<std::pair<u64, size_t>> stk{{start, 0}};
  vis.insert(start);
  while (!stk.empty()) {
    auto &t = stk.back();
    BB &b = blk[t.first];
    if (t.second < b.succ.size()) {
      u64 n = b.succ[t.second++];
      if (blk.count(n) && vis.insert(n).second)
        stk.push_back({n, 0});
    } else {
      order.push_back(t.first);
      stk.pop_back();
    }
  }
  std::reverse(order.begin(), order.end());
  for (u64 a : order) {
    BB &b = blk[a];
    S.blocks++;
    B.SetInsertPoint(b.bb);
    st = b.in;
    fg = Flags();
    scalar = 0;
    if (b.flagsIn) {
      if (b.pred.size() == 1 && out.count(b.pred[0])) {
        fg = out[b.pred[0]];
        fg.n = nullptr;
        if (fg.k == FGen)
          fg = out[b.pred[0]];
      } else
        fg.k = FMem;
    }
    if (b.pred.size() == 1 && outS.count(b.pred[0]))
      scalar = outS[b.pred[0]];
    done = false;
    for (pc = b.start; pc < b.end && !done; pc += 4) {
      u32 w = 0;
      G.word(pc, w);
      S.insns++;
      AState nx = st;
      step(w, nx, pc);
      bool term = pc + 4 == b.end;
      if (dyn && st.r[32].k == Unk && nx.r[32].k == Stk)
        B.CreateStackRestore(sp0);
      if (term) {
        auto sync = [&]() {
          for (int i = 0; i < 33; i++) {
            AK k = st.r[i].k;
            if (k != Con && k != Page && k != Addr && k != Stk)
              continue;
            bool need = false;
            for (u64 t : b.succ)
              need |= blk.count(t) && !(blk[t].in.r[i] == st.r[i]);
            if (!need)
              continue;
            Value *l = avLo(st.r[i]);
            B.CreateStore(l, xr[i][0]);
            B.CreateStore(k == Con && !commpage(st.r[i]) ? c32((u64)st.r[i].v >> 32) : c32(0), xr[i][1]);
          }
        };
        if (termKind(w) || (isCall(w) && padOf(pc))) {
          sync();
          if (termKind(w) && termKind(w) <= 2)
            flushFlags(b);
          if (!lift(w) && !done)
            bad(w, "terminator");
        } else {
          if (!lift(w) && !done)
            bad(w, "op");
          if (!done) {
            for (int i = 0; i < 33; i++) {
              AK k = nx.r[i].k;
              if (k == Con || k == Page || k == Addr || k == Stk)
                st.r[i] = nx.r[i];
            }
            sync();
            flushFlags(b);
          }
        }
      } else {
        if (!lift(w) && !done)
          bad(w, "op");
        if (!done) {
          for (int i = 0; i < 33; i++)
            st.r[i] = nx.r[i];
        }
      }
    }
    out[a] = fg;
    outS[a] = scalar;
    if (!done) {
      if (b.succ.size() && bbOf(b.succ[0]))
        B.CreateBr(bbOf(b.succ[0]));
      else
        B.CreateUnreachable();
    }
  }
  for (auto &x : blk)
    if (!vis.count(x.first))
      x.second.bb->eraseFromParent();
  std::string err;
  raw_string_ostream os(err);
  if (verifyFunction(*F, &os)) {
    fprintf(stderr, "verify %llx %s\n", (unsigned long long)va, err.substr(0, 400).c_str());
    S.badfns++;
  }
}
