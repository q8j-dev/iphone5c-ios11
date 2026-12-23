#include "lift.h"
#include <llvm/IR/InlineAsm.h>

Value *Lifter::shiftReg(Value *v, int t, int n, bool x) {
  if (!n)
    return v;
  Value *k = ConstantInt::get(v->getType(), n);
  switch (t) {
  case 0: return B.CreateShl(v, k);
  case 1: return B.CreateLShr(v, k);
  case 2: return B.CreateAShr(v, k);
  }
  return I(Intrinsic::fshr, {v->getType()}, {v, v, k});
}

Value *Lifter::extReg(int n, int o, int sh) {
  Value *v;
  if ((o & 3) == 3)
    v = X(n);
  else {
    Value *l = W(n);
    int b = 8 << (o & 3);
    if (b < 32)
      l = B.CreateTrunc(l, IntegerType::get(C, b));
    v = o & 4 ? B.CreateSExt(l, i64t) : B.CreateZExt(l, i64t);
  }
  return sh ? B.CreateShl(v, sh) : v;
}

bool Lifter::ints(u32 w) {
  int rd = w & 31, rn = bits(w, 9, 5), rm = bits(w, 20, 16), ra = bits(w, 14, 10);
  bool x = bit(w, 31);
  int width = x ? 64 : 32;
  Type *T = x ? i64t : i32;
  auto k = [&](u64 v) { return ConstantInt::get(T, v); };
  AState nx = st;
  step(w, nx, pc);
  auto constLike = [&](int n, bool sp) {
    if (n == 31 && !sp)
      return true;
    AK a = nx.r[n == 31 ? 32 : n].k;
    return a == Con || a == Page || a == Addr || a == Stk;
  };
  if ((w & 0x1F000000) == 0x10000000)
    return true;
  if ((w & 0x1F000000) == 0x11000000) {
    u64 i = (u64)bits(w, 21, 10) << (bits(w, 23, 22) == 1 ? 12 : 0);
    bool sub = bit(w, 30), s = bit(w, 29);
    if (bit(w, 23))
      return false;
    if (!s && constLike(rd, true))
      return true;
    Value *a = R(rn, x, true), *b = k(i);
    if (s) {
      Flags f;
      f.k = sub ? FSub : FAdd;
      f.a = a;
      f.b = b;
      f.w = width;
      setFlags(f);
      if (rd == 31)
        return true;
    }
    if (!s && rd == 31 && st.r[32].k != Stk) {
      setR(rd, x, sub ? B.CreateSub(a, b) : B.CreateAdd(a, b), true);
      return true;
    }
    setR(rd, x, sub ? B.CreateSub(a, b) : B.CreateAdd(a, b), !s);
    return true;
  }
  if ((w & 0x1F800000) == 0x12000000) {
    u64 i;
    if (!logicalImm(x, bit(w, 22), bits(w, 21, 16), bits(w, 15, 10), i))
      return false;
    int op = bits(w, 30, 29);
    auto f = [&](Value *a, u32 c) -> Value * {
      if (op == 1)
        return B.CreateOr(a, c32(c));
      if (op == 2)
        return B.CreateXor(a, c32(c));
      return B.CreateAnd(a, c32(c));
    };
    Value *l = f(lo(rn), i), *h = x ? f(hi(rn), i >> 32) : (Value *)c32(0);
    if (op == 3) {
      Flags g;
      g.k = FLogic;
      g.w = width;
      g.a = x ? join(l, h) : l;
      setFlags(g);
    }
    if (op != 3 && rd == 31) {
      setP(31, l, h, true);
      return true;
    }
    setP(rd, l, h);
    return true;
  }
  if ((w & 0x1F800000) == 0x12800000) {
    if (constLike(rd, false))
      return true;
    int sh = 16 * bits(w, 22, 21);
    u32 i = bits(w, 20, 5);
    auto ins = [&](Value *v, int s) { return B.CreateOr(B.CreateAnd(v, c32(~(0xFFFFu << s))), c32(i << s)); };
    if (sh < 32)
      setP(rd, ins(lo(rd), sh), x ? hi(rd) : c32(0));
    else
      setP(rd, lo(rd), ins(hi(rd), sh - 32));
    return true;
  }
  if ((w & 0x1F800000) == 0x13000000) {
    int op = bits(w, 30, 29), r = bits(w, 21, 16), s = bits(w, 15, 10);
    Value *a = R(rn, x);
    if (op == 1) {
      u64 m;
      int n = s >= r ? s - r + 1 : s + 1, at = s >= r ? 0 : width - r;
      m = n == 64 ? ~0ull : ((1ull << n) - 1);
      Value *f = s >= r ? B.CreateLShr(a, k(r)) : a;
      f = B.CreateShl(B.CreateAnd(f, k(m)), k(at));
      Value *old = B.CreateAnd(R(rd, x), k(~(m << at)));
      setR(rd, x, B.CreateOr(f, old));
      return true;
    }
    Value *v;
    if (s >= r) {
      int n = s - r + 1;
      v = B.CreateShl(a, k(width - 1 - s));
      if (width - 1 - s == 0)
        v = a;
      v = op == 2 ? (Value *)B.CreateLShr(v, k(width - n)) : B.CreateAShr(v, k(width - n));
      if (op == 2 && r == 0 && n < width)
        v = B.CreateAnd(a, k((1ull << n) - 1));
    } else {
      int n = s + 1, at = width - r;
      v = B.CreateShl(a, k(width - n));
      v = op == 2 ? B.CreateLShr(v, k(width - n - at)) : B.CreateAShr(v, k(width - n - at));
    }
    setR(rd, x, v);
    return true;
  }
  if ((w & 0x7FA00000) == 0x13800000) {
    int s = bits(w, 15, 10);
    setR(rd, x, s ? I(Intrinsic::fshr, {T}, {R(rn, x), R(rm, x), k(s)}) : R(rm, x));
    return true;
  }
  if ((w & 0x1F000000) == 0x0A000000) {
    int op = bits(w, 30, 29), t = bits(w, 23, 22), n = bits(w, 15, 10);
    bool inv = bit(w, 21);
    if (constLike(rd, false) && rd != 31 && op == 1 && rn == 31 && !n && !inv && x)
      return true;
    Value *l, *h;
    if (n == 0) {
      l = lo(rm);
      h = x ? hi(rm) : c32(0);
    } else {
      Value *v = shiftReg(R(rm, x), t, n, x);
      l = x ? B.CreateTrunc(v, i32) : v;
      h = x ? B.CreateTrunc(B.CreateLShr(v, 32), i32, "xh") : c32(0);
    }
    if (inv) {
      l = B.CreateNot(l);
      h = x ? B.CreateNot(h) : c32(0);
    }
    auto f = [&](Value *a, Value *b) -> Value * {
      if (op == 1)
        return B.CreateOr(a, b);
      if (op == 2)
        return B.CreateXor(a, b);
      return B.CreateAnd(a, b);
    };
    l = f(lo(rn), l);
    h = x ? f(hi(rn), h) : c32(0);
    if (op == 3) {
      Flags g;
      g.k = FLogic;
      g.w = width;
      g.a = x ? join(l, h) : l;
      setFlags(g);
    }
    setP(rd, l, h);
    return true;
  }
  if ((w & 0x1F000000) == 0x0B000000) {
    bool e = bit(w, 21), sub = bit(w, 30), s = bit(w, 29);
    Value *a = R(rn, x, e), *b;
    if (e) {
      b = extReg(rm, bits(w, 15, 13), bits(w, 12, 10));
      if (!x)
        b = B.CreateTrunc(b, i32);
    } else
      b = shiftReg(R(rm, x), bits(w, 23, 22), bits(w, 15, 10), x);
    AV &base = st.r[rn == 31 && e ? 32 : rn & 31];
    if (dyn && sub && x && (rn != 31 || e) && base.k == Stk && base == st.r[32])
      a = B.CreateZExt(B.CreatePtrToInt(B.CreateStackSave(), i32), i64t);
    if (s) {
      Flags f;
      f.k = sub ? FSub : FAdd;
      f.a = a;
      f.b = b;
      f.w = width;
      setFlags(f);
      if (rd == 31)
        return true;
    }
    Value *r = sub ? B.CreateSub(a, b) : B.CreateAdd(a, b);
    if (e && !s && rd == 31) {
      S.dynsp++;
      setX(31, r, true);
      return true;
    }
    setR(rd, x, r);
    return true;
  }
  if ((w & 0x1FE0FC00) == 0x1A000000) {
    bool sub = bit(w, 30), s = bit(w, 29);
    Value *a = R(rn, x), *b = R(rm, x);
    if (sub)
      b = B.CreateNot(b);
    Value *c = B.CreateZExt(cond(2), T);
    Value *t = B.CreateAdd(a, b), *r = B.CreateAdd(t, c);
    if (s) {
      Flags f;
      f.k = FGen;
      f.n = B.CreateICmpSLT(r, k(0));
      f.z = B.CreateICmpEQ(r, k(0));
      f.c = B.CreateOr(B.CreateICmpULT(t, a), B.CreateICmpULT(r, t));
      f.v = B.CreateICmpSLT(B.CreateAnd(B.CreateXor(a, r), B.CreateXor(b, r)), k(0));
      setFlags(f);
    }
    setR(rd, x, r);
    return true;
  }
  if ((w & 0x3FE00410) == 0x3A400000) {
    Value *a = R(rn, x), *b = bit(w, 11) ? k(rm) : R(rm, x);
    Value *c = cond(bits(w, 15, 12));
    Flags f;
    f.k = bit(w, 30) ? FSub : FAdd;
    f.a = a;
    f.b = b;
    gen(f);
    int nz = w & 15;
    Flags g;
    g.k = FGen;
    g.n = B.CreateSelect(c, f.n, B.getInt1(nz >> 3 & 1));
    g.z = B.CreateSelect(c, f.z, B.getInt1(nz >> 2 & 1));
    g.c = B.CreateSelect(c, f.c, B.getInt1(nz >> 1 & 1));
    g.v = B.CreateSelect(c, f.v, B.getInt1(nz & 1));
    setFlags(g);
    return true;
  }
  if ((w & 0x3FE00800) == 0x1A800000) {
    Value *c = cond(bits(w, 15, 12));
    Value *a = R(rn, x), *b = R(rm, x);
    bool inv = bit(w, 30), inc = bit(w, 10);
    if (inv)
      b = B.CreateNot(b);
    if (inc)
      b = B.CreateAdd(b, k(1));
    if (!inv && !inc) {
      Value *h = x ? B.CreateSelect(c, hi(rn), hi(rm)) : c32(0);
      setP(rd, B.CreateSelect(c, lo(rn), lo(rm)), h);
      return true;
    }
    setR(rd, x, B.CreateSelect(c, a, b));
    return true;
  }
  if ((w & 0x7FE00000) == 0x1AC00000) {
    int op = bits(w, 15, 10);
    Value *a = R(rn, x), *b = R(rm, x);
    if (op == 2 || op == 3) {
      Value *z = B.CreateICmpEQ(b, k(0));
      Value *d = B.CreateSelect(z, k(1), b);
      Value *q;
      if (op == 2)
        q = B.CreateUDiv(a, d);
      else {
        Value *mn = B.CreateAnd(B.CreateICmpEQ(a, k(1ull << (width - 1))), B.CreateICmpEQ(b, k(~0ull)));
        q = B.CreateSelect(mn, a, B.CreateSDiv(a, B.CreateSelect(mn, k(1), d)));
      }
      setR(rd, x, B.CreateSelect(z, k(0), q));
      return true;
    }
    if (op >= 8 && op <= 11) {
      Value *n = B.CreateAnd(b, k(width - 1));
      Value *v = op == 8 ? B.CreateShl(a, n) : op == 9 ? B.CreateLShr(a, n) : op == 10 ? B.CreateAShr(a, n) : I(Intrinsic::fshr, {T}, {a, a, n});
      setR(rd, x, v);
      return true;
    }
    if (op >= 16 && op <= 23) {
      static const char *nm[] = {"rt_crc32b", "rt_crc32h", "rt_crc32w", "rt_crc32x", "rt_crc32cb", "rt_crc32ch", "rt_crc32cw", "rt_crc32cx"};
      setW(rd, rt(nm[op - 16], i32, {W(rn), lo(rm), hi(rm)}));
      return true;
    }
    return false;
  }
  if ((w & 0x7FFF0000) == 0x5AC00000) {
    int op = bits(w, 15, 10);
    Value *a = R(rn, x);
    if (op == 0)
      setR(rd, x, I(Intrinsic::bitreverse, {T}, {a}));
    else if (op == 1) {
      if (x) {
        auto f = [&](Value *v) { return B.CreateOr(B.CreateAnd(B.CreateLShr(v, 8), c32(0xFF00FF)), B.CreateAnd(B.CreateShl(v, 8), c32(0xFF00FF00))); };
        setP(rd, f(lo(rn)), f(hi(rn)));
      } else {
        Value *v = lo(rn);
        setW(rd, B.CreateOr(B.CreateAnd(B.CreateLShr(v, 8), c32(0xFF00FF)), B.CreateAnd(B.CreateShl(v, 8), c32(0xFF00FF00))));
      }
    } else if (op == 2) {
      if (x)
        setP(rd, I(Intrinsic::bswap, {i32}, {lo(rn)}), I(Intrinsic::bswap, {i32}, {hi(rn)}));
      else
        setW(rd, I(Intrinsic::bswap, {i32}, {a}));
    } else if (op == 3)
      setX(rd, I(Intrinsic::bswap, {i64t}, {a}));
    else if (op == 4)
      setR(rd, x, I(Intrinsic::ctlz, {T}, {a, B.getFalse()}));
    else if (op == 5) {
      Value *t = B.CreateXor(a, B.CreateAShr(a, k(width - 1)));
      setR(rd, x, B.CreateSub(I(Intrinsic::ctlz, {T}, {t, B.getFalse()}), k(1)));
    } else
      return false;
    return true;
  }
  if ((w & 0x7F000000) == 0x1B000000) {
    int op = bits(w, 23, 21);
    bool neg = bit(w, 15);
    if (op == 0) {
      Value *m = B.CreateMul(R(rn, x), R(rm, x)), *a = R(ra, x);
      setR(rd, x, neg ? B.CreateSub(a, m) : B.CreateAdd(a, m));
      return true;
    }
    if (op == 1 || op == 5) {
      auto e = [&](int n) { return op == 1 ? B.CreateSExt(W(n), i64t) : B.CreateZExt(W(n), i64t); };
      Value *m = B.CreateMul(e(rn), e(rm)), *a = X(ra);
      setX(rd, neg ? B.CreateSub(a, m) : B.CreateAdd(a, m));
      return true;
    }
    if (op == 2 || op == 6) {
      Type *q = IntegerType::get(C, 128);
      auto e = [&](int n) { return op == 2 ? B.CreateSExt(X(n), q) : B.CreateZExt(X(n), q); };
      if (op == 6) {
        Value *al = B.CreateZExt(lo(rn), i64t), *ah = B.CreateZExt(hi(rn), i64t), *bl = B.CreateZExt(lo(rm), i64t), *bh = B.CreateZExt(hi(rm), i64t);
        Value *ll = B.CreateMul(al, bl), *lh = B.CreateMul(al, bh), *hl = B.CreateMul(ah, bl), *hh = B.CreateMul(ah, bh);
        Value *m = B.CreateAdd(B.CreateLShr(ll, 32), B.CreateAnd(lh, c64(0xFFFFFFFF)));
        Value *n = B.CreateAdd(m, hl);
        Value *cr = B.CreateZExt(B.CreateICmpULT(n, m), i64t);
        setX(rd, B.CreateAdd(B.CreateAdd(hh, B.CreateLShr(lh, 32)), B.CreateAdd(B.CreateLShr(n, 32), B.CreateShl(cr, 32))));
        return true;
      }
      setX(rd, B.CreateTrunc(B.CreateLShr(B.CreateMul(e(rn), e(rm)), 64), i64t));
      return true;
    }
  }
  return false;
}

bool Lifter::loads(u32 w) {
  int rt0 = w & 31, rn = bits(w, 9, 5), rt2 = bits(w, 14, 10), rm = bits(w, 20, 16);
  u32 sz = bits(w, 31, 30);
  bool v = bit(w, 26);
  auto ldInt = [&](Value *p, int s, int opc, int t, bool al) {
    if (s == 3) {
      Value *l = B.CreateAlignedLoad(i32, p, Align(al ? 4 : 1));
      Value *h = B.CreateAlignedLoad(i32, B.CreateConstGEP1_32(i8, p, 4), Align(al ? 4 : 1), "xh");
      setP(t, l, h);
      return;
    }
    Value *x = B.CreateAlignedLoad(IntegerType::get(C, 8 << s), p, Align(1));
    if (opc == 1)
      setW(t, B.CreateZExt(x, i32));
    else if (opc == 3)
      setW(t, B.CreateSExt(x, i32));
    else {
      Value *l = B.CreateSExt(x, i32);
      setP(t, l, B.CreateAShr(l, 31, "xh"));
    }
  };
  auto stInt = [&](Value *p, int s, int t, bool al) {
    if (s == 3) {
      Value *l = lo(t), *h = hi(t);
      B.CreateAlignedStore(l, p, Align(al ? 4 : 1));
      B.CreateAlignedStore(h, B.CreateConstGEP1_32(i8, p, 4), Align(al ? 4 : 1));
      return;
    }
    B.CreateAlignedStore(B.CreateTrunc(lo(t), IntegerType::get(C, 8 << s)), p, Align(1));
  };
  Type *ft[] = {i8, i16, f32, f64, v2i64};
  auto ldF = [&](Value *p, int s, int t) { setV(t, B.CreateAlignedLoad(ft[s], p, Align(s == 3 || s == 2 ? 4 : 1))); };
  auto stF = [&](Value *p, int s, int t) { B.CreateAlignedStore(V(t, ft[s]), p, Align(s == 3 || s == 2 ? 4 : 1)); };
  if ((w & 0x3F000000) == 0x08000000) {
    bool l = bit(w, 22), o1 = bit(w, 21), o2 = bit(w, 23), o0 = bit(w, 15);
    Value *p = ea(rn, (i64)0);
    Type *T = IntegerType::get(C, 8 << sz);
    if (o2) {
      if (o1)
        return false;
      if (l) {
        auto *x = B.CreateAlignedLoad(T, p, Align(1 << sz));
        x->setAtomic(AtomicOrdering::Acquire);
        if (sz == 3)
          setX(rt0, x);
        else
          setW(rt0, B.CreateZExt(x, i32));
      } else {
        auto *x = B.CreateAlignedStore(sz == 3 ? X(rt0) : B.CreateTrunc(W(rt0), T), p, Align(1 << sz));
        x->setAtomic(AtomicOrdering::Release);
      }
      return true;
    }
    if (o1) {
      if (sz == 2) {
        if (l) {
          Value *r = I(o0 ? Intrinsic::arm_ldrexd : Intrinsic::arm_ldrexd, {}, {p});
          Value *a = B.CreateExtractValue(r, 0), *b = B.CreateExtractValue(r, 1);
          setW(rt0, a);
          setW(rt2, b);
          if (o0)
            atomicFence();
        } else {
          if (o0)
            atomicFence();
          setW(rm, I(Intrinsic::arm_strexd, {}, {W(rt0), W(rt2), p}));
        }
        return true;
      }
      if (l) {
        Value *q = B.CreateCall(M.getOrInsertFunction("rt_ldxp", v2i64, ptr), {p});
        cast<CallInst>(q)->setCallingConv(CallingConv::ARM_AAPCS_VFP);
        cast<Function>(M.getFunction("rt_ldxp"))->setCallingConv(CallingConv::ARM_AAPCS_VFP);
        setX(rt0, B.CreateExtractElement(q, (u64)0));
        setX(rt2, B.CreateExtractElement(q, (u64)1));
      } else {
        Value *q = B.CreateInsertElement(B.CreateInsertElement(UndefValue::get(v2i64), X(rt0), (u64)0), X(rt2), (u64)1);
        setW(rm, rt("rt_stxp", i32, {p, q}));
      }
      return true;
    }
    if (l) {
      if (sz == 3) {
        Value *r = I(Intrinsic::arm_ldrexd, {}, {p});
        setP(rt0, B.CreateExtractValue(r, 0), B.CreateExtractValue(r, 1));
      } else {
        auto *c = cast<CallInst>(I(Intrinsic::arm_ldrex, {ptr}, {p}));
        c->addParamAttr(0, Attribute::get(C, Attribute::ElementType, T));
        setW(rt0, c);
      }
      if (o0)
        atomicFence();
      return true;
    }
    if (o0)
      atomicFence();
    Value *r;
    if (sz == 3)
      r = I(Intrinsic::arm_strexd, {}, {lo(rt0), hi(rt0), p});
    else {
      Value *q = W(rt0);
      if (sz < 2)
        q = B.CreateAnd(q, c32((1u << (8 << sz)) - 1));
      auto *c = cast<CallInst>(I(Intrinsic::arm_strex, {ptr}, {q, p}));
      c->addParamAttr(1, Attribute::get(C, Attribute::ElementType, T));
      r = c;
    }
    setW(rm, r);
    return true;
  }
  if ((w & 0x3B000000) == 0x18000000) {
    u64 a = pc + (sx(bits(w, 23, 5), 19) << 2);
    if (!v && sz == 3)
      return true;
    int s = v ? 2 + sz : sz == 1 ? 3 : 2;
    auto p = G.at(a, 1 << s);
    if (!p)
      return false;
    u64 q[2] = {0, 0};
    memcpy(q, p, 1 << s);
    if (v) {
      if (s == 4)
        {
        Constant *k[] = {ConstantInt::get(cast<IntegerType>(i64t), q[0]), ConstantInt::get(cast<IntegerType>(i64t), q[1])};
        setV(rt0, ConstantVector::get(k));
      }
      else
        setV(rt0, ConstantInt::get(IntegerType::get(C, 8 << s), q[0]));
    } else {
      if (sz == 2)
        q[0] = sx(q[0], 32);
      setP(rt0, c32(q[0]), c32(q[0] >> 32));
    }
    return true;
  }
  if ((w & 0x3A000000) == 0x28000000) {
    int mode = bits(w, 24, 23);
    bool l = bit(w, 22);
    int s = v ? 2 + sz : 2 + (sz >> 1);
    if (!v && sz == 1 && !l)
      return false;
    i64 o = sx(bits(w, 21, 15), 7) << s;
    Value *b = ea(rn, mode == 1 ? 0 : o);
    Value *b2 = B.CreateConstGEP1_32(i8, b, 1 << s);
    Value *wb = nullptr;
    AK bk = st.r[rn == 31 ? 32 : rn].k;
    bool cl = bk == Stk || bk == Addr || bk == Con;
    if ((mode & 1) && !cl)
      wb = B.CreateAdd(X(rn, true), c64(o));
    if (l) {
      if (v) {
        Value *a = B.CreateAlignedLoad(ft[s], b, Align(s == 4 ? 1 : 4)), *c = B.CreateAlignedLoad(ft[s], b2, Align(s == 4 ? 1 : 4));
        setV(rt0, a);
        setV(rt2, c);
      } else if (s == 3) {
        Value *q[4];
        for (int i = 0; i < 4; i++)
          q[i] = B.CreateAlignedLoad(i32, B.CreateConstGEP1_32(i8, b, 4 * i), Align(4), i & 1 ? "xh" : "");
        setP(rt0, q[0], q[1]);
        setP(rt2, q[2], q[3]);
      } else {
        Value *a = B.CreateAlignedLoad(i32, b, Align(4)), *c = B.CreateAlignedLoad(i32, b2, Align(4));
        if (sz == 1) {
          setP(rt0, a, B.CreateAShr(a, 31, "xh"));
          setP(rt2, c, B.CreateAShr(c, 31, "xh"));
        } else {
          setW(rt0, a);
          setW(rt2, c);
        }
      }
    } else if (v) {
      B.CreateAlignedStore(V(rt0, ft[s]), b, Align(s == 4 ? 1 : 4));
      B.CreateAlignedStore(V(rt2, ft[s]), b2, Align(s == 4 ? 1 : 4));
    } else {
      stInt(b, s, rt0, true);
      stInt(b2, s, rt2, true);
    }
    if (wb)
      setX(rn, wb, true);
    return true;
  }
  if ((w & 0x3A000000) == 0x38000000) {
    int opc = bits(w, 23, 22);
    int s = sz;
    if (v) {
      if (opc & 2)
        s = 4;
      if (opc & 2 && sz)
        return false;
    }
    bool l = v ? opc & 1 : opc != 0;
    if (!v && sz == 3 && opc == 2)
      return true;
    Value *p, *wb = nullptr;
    bool al = true;
    if (bit(w, 24)) {
      i64 o = (i64)bits(w, 21, 10) << s;
      AState nx = st;
      step(w, nx, pc);
      if (l && !v && sz == 3 && rt0 != 31 && nx.r[rt0].k == Addr)
        return true;
      p = ea(rn, o);
    } else if (bit(w, 21)) {
      if (bits(w, 11, 10) != 2)
        return false;
      int o = bits(w, 15, 13), sh = bit(w, 12) ? s : 0;
      Value *x;
      if ((o & 3) == 3) {
        AV &a = st.r[rm];
        x = rm == 31 ? c32(0) : lo(rm);
        (void)a;
      } else
        x = lo(rm);
      if (sh)
        x = B.CreateShl(x, sh);
      al = bit(w, 12) || s == 0;
      if (jt.count(pc))
        B.CreateStore(lo(rm), jt[pc]);
      p = ea(rn, x);
    } else {
      i64 o = sx(bits(w, 20, 12), 9);
      int m = bits(w, 11, 10);
      al = !(o & ((1 << s) - 1));
      p = ea(rn, m == 1 ? 0 : o);
      AK bk = st.r[rn == 31 ? 32 : rn].k;
      if ((m & 1) && !(bk == Stk || bk == Addr || bk == Con))
        wb = B.CreateAdd(X(rn, true), c64(o));
    }
    if (v)
      l ? ldF(p, s, rt0) : stF(p, s, rt0);
    else if (l)
      ldInt(p, s, sz == 3 ? 1 : opc, rt0, al);
    else
      stInt(p, s, rt0, al);
    if (wb)
      setX(rn, wb, true);
    return true;
  }
  if ((w & 0xBE000000) == 0x0C000000) {
    bool q = bit(w, 30), l = bit(w, 22), single = bit(w, 24), post = bit(w, 23);
    int bytes = 0;
    Value *p = ea(rn, (i64)0);
    auto at = [&](int o) { return B.CreateConstGEP1_32(i8, p, o); };
    if (!single) {
      int op = bits(w, 15, 12), size = bits(w, 11, 10);
      int regs, sel;
      switch (op) {
      case 0: regs = 4; sel = 4; break;
      case 2: regs = 4; sel = 1; break;
      case 4: regs = 3; sel = 3; break;
      case 6: regs = 3; sel = 1; break;
      case 7: regs = 1; sel = 1; break;
      case 8: regs = 2; sel = 2; break;
      case 10: regs = 2; sel = 1; break;
      default: return false;
      }
      int vb = q ? 16 : 8;
      bytes = regs * vb;
      auto *T = cast<FixedVectorType>(vty(size, q));
      if (sel == 1) {
        for (int i = 0; i < regs; i++) {
          int r = (rt0 + i) & 31;
          if (l)
            setV(r, B.CreateAlignedLoad(T, at(i * vb), Align(1)));
          else
            B.CreateAlignedStore(V(r, T), at(i * vb), Align(1));
        }
      } else {
        int n = T->getNumElements();
        auto *W2 = FixedVectorType::get(T->getElementType(), n * sel);
        if (l) {
          Value *a = B.CreateAlignedLoad(W2, p, Align(1));
          for (int i = 0; i < sel; i++) {
            std::vector<int> m;
            for (int j = 0; j < n; j++)
              m.push_back(j * sel + i);
            setV((rt0 + i) & 31, B.CreateShuffleVector(a, m));
          }
        } else {
          Value *a = UndefValue::get(W2);
          std::vector<Value *> vs;
          for (int i = 0; i < sel; i++)
            vs.push_back(V((rt0 + i) & 31, T));
          auto cat = [&](Value *x, Value *y) {
            int nx = cast<FixedVectorType>(x->getType())->getNumElements(), ny = cast<FixedVectorType>(y->getType())->getNumElements();
            std::vector<int> pd, m;
            for (int j = 0; j < nx; j++)
              pd.push_back(j < ny ? j : -1);
            if (nx != ny)
              y = B.CreateShuffleVector(y, pd);
            for (int j = 0; j < nx + ny; j++)
              m.push_back(j < nx ? j : nx + j - nx);
            return B.CreateShuffleVector(x, y, m);
          };
          a = cat(vs[0], vs[1]);
          if (sel == 3)
            a = cat(a, vs[2]);
          if (sel == 4)
            a = cat(a, cat(vs[2], vs[3]));
          std::vector<int> m;
          for (int j = 0; j < n; j++)
            for (int i = 0; i < sel; i++)
              m.push_back(i * n + j);
          B.CreateAlignedStore(B.CreateShuffleVector(a, m), p, Align(1));
        }
      }
    } else {
      int op = bits(w, 15, 13), size = bits(w, 11, 10), sb = bit(w, 12);
      int regs = (op & 1) * 2 + bit(w, 21) + 1, scale = op >> 1;
      if (scale == 3) {
        if (!l)
          return false;
        auto *T = cast<FixedVectorType>(vty(size, q));
        bytes = regs << size;
        for (int i = 0; i < regs; i++)
          setV((rt0 + i) & 31, B.CreateVectorSplat(T->getNumElements(), B.CreateAlignedLoad(T->getElementType(), at(i << size), Align(1))));
      } else {
        int idx, es = scale;
        if (scale == 0)
          idx = q << 3 | sb << 2 | size;
        else if (scale == 1)
          idx = q << 2 | sb << 1 | size >> 1;
        else if (size & 1) {
          es = 3;
          idx = q;
        } else
          idx = q << 1 | sb;
        bytes = regs << es;
        for (int i = 0; i < regs; i++) {
          int r = (rt0 + i) & 31;
          Type *T = vty(es, 1);
          Value *a = V(r, T);
          if (l)
            setV(r, B.CreateInsertElement(a, B.CreateAlignedLoad(T->getScalarType(), at(i << es), Align(1)), (u64)idx));
          else
            B.CreateAlignedStore(B.CreateExtractElement(a, (u64)idx), at(i << es), Align(1));
        }
      }
    }
    if (post) {
      AK bk = st.r[rn == 31 ? 32 : rn].k;
      (void)bk;
      setX(rn, B.CreateAdd(X(rn, true), rm == 31 ? c64(bytes) : X(rm)), true);
    }
    return true;
  }
  return false;
}

bool Lifter::system(u32 w) {
  int rd = w & 31, rn = bits(w, 9, 5);
  if ((w & 0x7C000000) == 0x14000000) {
    u64 t = pc + (sx(w & 0x3FFFFFF, 26) << 2);
    if (!bit(w, 31)) {
      br(t);
      return true;
    }
    auto s = G.stubs.find(t);
    if (s != G.stubs.end())
      t = s->second;
    else if (!G.known.count(t)) {
      extra.insert(t);
      S.midcalls++;
      if (getenv("XV"))
        fprintf(stderr, "mid call %llx from %llx\n", t, pc);
    }
    Value *r = callFn(decl(t), false, t);
    AV u;
    u.k = Unk;
    Value *ud = UndefValue::get(i32);
    setP(0, B.CreateExtractValue(r, 0), B.CreateExtractValue(r, 1));
    setP(1, B.CreateExtractValue(r, 2), B.CreateExtractValue(r, 3));
    for (int i = 2; i < 18; i++)
      setP(i, ud, ud);
    setP(30, ud, ud);
    for (int i = 0; i < 32; i++)
      if (i < 4)
        setV(i, B.CreateExtractValue(r, 4 + i));
      else if (i < 8 || i > 15)
        setV(i, UndefValue::get(v2i64));
    return true;
  }
  if ((w & 0xFFFFFC1F) == 0xD63F0000) {
    AV &a = st.r[rn];
    Value *f;
    u64 t = 0;
    if (a.k == Addr && (G.known.count(a.v) || G.stubs.count(a.v)))
      f = decl(t = G.stubs.count(a.v) ? G.stubs[a.v] : a.v);
    else
      f = B.CreateIntToPtr(lo(rn), ptr);
    Value *r = callFn(f, false, t);
    Value *ud = UndefValue::get(i32);
    setP(0, B.CreateExtractValue(r, 0), B.CreateExtractValue(r, 1));
    setP(1, B.CreateExtractValue(r, 2), B.CreateExtractValue(r, 3));
    for (int i = 2; i < 18; i++)
      setP(i, ud, ud);
    setP(30, ud, ud);
    for (int i = 0; i < 32; i++)
      if (i < 4)
        setV(i, B.CreateExtractValue(r, 4 + i));
      else if (i < 8 || i > 15)
        setV(i, UndefValue::get(v2i64));
    return true;
  }
  if ((w & 0xFFFFFC1F) == 0xD61F0000) {
    auto t = tables.find(pc);
    if (t != tables.end()) {
      AV &a = st.r[rn];
      auto *df = BasicBlock::Create(C, "jtx", F);
      auto *sw = B.CreateSwitch(B.CreateLoad(i32, jt[a.pc]), df, t->second.size());
      for (size_t i = 0; i < t->second.size(); i++)
        sw->addCase(ConstantInt::get(cast<IntegerType>(i32), i), bbOf(t->second[i]));
      IRBuilder<>(df).CreateUnreachable();
      done = true;
      return true;
    }
    AV &a = st.r[rn];
    if (a.k == TTarget)
      S.unresolved++;
    u64 to = a.k == Addr && (G.known.count(a.v) || G.stubs.count(a.v)) ? G.stubs.count(a.v) ? G.stubs[a.v] : a.v : 0;
    Value *f = to ? (Value *)decl(to) : B.CreateIntToPtr(lo(rn), ptr);
    B.CreateRet(callFn(f, true, to));
    done = true;
    return true;
  }
  if ((w & 0xFFFFFC1F) == 0xD65F0000) {
    ret();
    return true;
  }
  if ((w & 0xFFE0001F) == 0xD4200000 || w == 0) {
    I(Intrinsic::trap, {}, {});
    B.CreateUnreachable();
    done = true;
    return true;
  }
  if ((w & 0xFF000010) == 0x54000000 || (w & 0x7E000000) == 0x34000000 || (w & 0x7E000000) == 0x36000000) {
    Value *c;
    u64 t;
    if ((w & 0xFF000010) == 0x54000000) {
      c = cond(w & 15);
      t = pc + (sx(bits(w, 23, 5), 19) << 2);
    } else if ((w & 0x7E000000) == 0x34000000) {
      Value *v = bit(w, 31) ? B.CreateOr(lo(rd), hi(rd)) : lo(rd);
      c = bit(w, 24) ? B.CreateICmpNE(v, c32(0)) : B.CreateICmpEQ(v, c32(0));
      t = pc + (sx(bits(w, 23, 5), 19) << 2);
    } else {
      int n = bits(w, 23, 19);
      Value *v = bit(w, 31) ? hi(rd) : lo(rd);
      if (n == 31)
        c = bit(w, 24) ? B.CreateICmpSLT(v, c32(0)) : B.CreateICmpSGE(v, c32(0));
      else {
        v = B.CreateAnd(v, c32(1u << n));
        c = bit(w, 24) ? B.CreateICmpNE(v, c32(0)) : B.CreateICmpEQ(v, c32(0));
      }
      t = pc + (sx(bits(w, 18, 5), 14) << 2);
    }
    BasicBlock *n = bbOf(pc + 4), *y = bbOf(t);
    if (!n) {
      n = BasicBlock::Create(C, "off", F);
      IRBuilder<>(n).CreateUnreachable();
    }
    BasicBlock *side = nullptr;
    if (!y)
      y = side = BasicBlock::Create(C, "out", F);
    B.CreateCondBr(c, y, n);
    if (side) {
      B.SetInsertPoint(side);
      br(t);
    }
    done = true;
    return true;
  }
  if ((w & 0xFFFFF01F) == 0xD503201F)
    return true;
  if ((w & 0xFFFFF000) == 0xD5033000) {
    int op = bits(w, 7, 5);
    if (op == 6)
      I(Intrinsic::arm_isb, {}, {c32(15)});
    else if (op == 4 || op == 5)
      I(op == 5 ? Intrinsic::arm_dmb : Intrinsic::arm_dsb, {}, {c32(bits(w, 11, 8) == 9 ? 11 : bits(w, 11, 8) == 10 ? 10 : 11)});
    else if (op == 2)
      I(Intrinsic::arm_clrex, {}, {});
    return true;
  }
  if ((w & 0xFFE0001F) == 0xD4000001) {
    Value *a[] = {ea(31, (i64)0)};
    (void)a;
    std::vector<Value *> v{lo(16)};
    for (int i = 0; i < 9; i++) {
      v.push_back(lo(i));
      v.push_back(hi(i));
    }
    Value *r = rt("rt_svc", StructType::get(C, {i32, i32, i32, i32}), v);
    Value *z = B.CreateExtractValue(r, 1);
    setP(0, B.CreateExtractValue(r, 0), z);
    setP(1, B.CreateExtractValue(r, 2), c32(0));
    Flags f;
    f.k = FGen;
    f.n = f.z = f.v = B.getFalse();
    f.c = B.CreateICmpNE(B.CreateExtractValue(r, 3), c32(0));
    setFlags(f);
    return true;
  }
  if ((w & 0xFFF00000) == 0xD5300000) {
    u32 r = bits(w, 19, 5);
    if (r == 0x5E83) {
      setW(rd, rt("rt_tls", i32, {}));
      return true;
    }
    if (r == 0x5F02 || r == 0x5F01) {
      Value *q = rt("rt_cntvct", StructType::get(C, {i32, i32}), {});
      setP(rd, B.CreateExtractValue(q, 0), B.CreateExtractValue(q, 1));
      return true;
    }
    if (r == 0x5F00) {
      setW(rd, c32(24000000));
      return true;
    }
    if (r == 0x5A20) {
      setW(rd, rt("rt_fpcr_get", i32, {}));
      return true;
    }
    if (r == 0x5A21) {
      setW(rd, rt("rt_fpsr_get", i32, {}));
      return true;
    }
    if (r == 0x5A10) {
      gen(fg);
      Value *q = B.CreateOr(B.CreateOr(B.CreateShl(B.CreateZExt(fg.n, i32), 31), B.CreateShl(B.CreateZExt(fg.z, i32), 30)), B.CreateOr(B.CreateShl(B.CreateZExt(fg.c, i32), 29), B.CreateShl(B.CreateZExt(fg.v, i32), 28)));
      setW(rd, q);
      return true;
    }
    return false;
  }
  if ((w & 0xFFF00000) == 0xD5100000) {
    u32 r = bits(w, 19, 5);
    if (r == 0x5A20 || r == 0x5A21) {
      rt(r == 0x5A20 ? "rt_fpcr_set" : "rt_fpsr_set", Type::getVoidTy(C), {W(rd)});
      return true;
    }
    return false;
  }
  if ((w & 0xFFF80000) == 0xD5080000) {
    u32 r = bits(w, 18, 5);
    if (bits(r, 13, 7) == (3 << 4 | 7) || (w & 0xFFFFF000) == 0xD50B7000) {
      int crm = bits(w, 11, 8);
      if (crm == 4) {
        Value *p = B.CreateIntToPtr(B.CreateAnd(lo(rd), c32(~63u)), ptr);
        B.CreateMemSet(p, B.getInt8(0), 64, Align(4));
        return true;
      }
      if (crm == 5 || crm == 10 || crm == 11 || crm == 14) {
        rt("rt_cache", Type::getVoidTy(C), {c32(crm), lo(rd)});
        return true;
      }
    }
    return false;
  }
  return false;
}

bool Lifter::lift(u32 w) {
  u32 op = bits(w, 28, 25);
  if (w == 0 || (op & 14) == 10)
    return system(w);
  if ((op & 14) == 8 || (op & 7) == 5)
    return ints(w);
  if ((op & 5) == 4)
    return loads(w);
  if ((op & 7) == 7)
    return simd(w);
  return false;
}
