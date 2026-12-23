#include "lift.h"
#include <cmath>

static FixedVectorType *VT(Type *t) { return cast<FixedVectorType>(t); }

bool Lifter::simd(u32 w) {
  int rd = w & 31, rn = bits(w, 9, 5), rm = bits(w, 20, 16);
  int q = bit(w, 30), U = bit(w, 29), size = bits(w, 23, 22);
  auto splat = [&](Type *t, Value *v) { return B.CreateVectorSplat(VT(t)->getNumElements(), v); };
  auto kv = [&](Type *t, u64 v) { return ConstantInt::get(t, v); };
  auto wide = [&](Type *t) { return FixedVectorType::get(IntegerType::get(C, t->getScalarSizeInBits() * 2), VT(t)->getNumElements()); };
  auto half = [&](int n, int sz, int hiHalf) -> Value * {
    if (!hiHalf)
      return V(n, vty(sz, 0));
    return B.CreateBitCast(B.CreateExtractElement(B.CreateLoad(v2i64, vr[n]), (u64)1), vty(sz, 0));
  };
  auto putHalf = [&](Value *v, int hiHalf) {
    if (!hiHalf) {
      setV(rd, v);
      return;
    }
    Value *o = B.CreateLoad(v2i64, vr[rd]);
    setV(rd, B.CreateInsertElement(o, B.CreateBitCast(v, i64t), (u64)1));
  };
  auto ex = [&](Value *v, bool s) { return s ? B.CreateSExt(v, wide(v->getType())) : B.CreateZExt(v, wide(v->getType())); };
  auto mask = [&](Value *c, Type *t) { return B.CreateSExt(c, t); };
  auto f2i = [&](Value *v, Type *t, bool s) { return I(s ? Intrinsic::fptosi_sat : Intrinsic::fptoui_sat, {t, v->getType()}, {v}); };
  auto rnd = [&](Value *v, int m) -> Value * {
    static const Intrinsic::ID id[] = {Intrinsic::roundeven, Intrinsic::ceil, Intrinsic::floor, Intrinsic::trunc, Intrinsic::round, Intrinsic::rint, Intrinsic::nearbyint};
    return I(id[m], {v->getType()}, {v});
  };
  auto rshr = [&](Value *v, int n, bool s) -> Value * {
    Type *t = v->getType();
    int b = t->getScalarSizeInBits();
    Value *r = B.CreateAnd(B.CreateLShr(v, kv(t, n - 1)), kv(t, 1));
    Value *x = n == b ? (s ? B.CreateAShr(v, kv(t, b - 1)) : (Value *)Constant::getNullValue(t)) : s ? B.CreateAShr(v, kv(t, n)) : B.CreateLShr(v, kv(t, n));
    return B.CreateAdd(x, r);
  };
  auto satN = [&](Value *v, bool sIn, bool sOut) -> Value * {
    Type *t = v->getType();
    int b = t->getScalarSizeInBits() / 2;
    auto *nt = VectorType::getTruncatedElementVectorType(VT(t));
    if (sIn && sOut) {
      v = I(Intrinsic::smin, {t}, {v, kv(t, (1ull << (b - 1)) - 1)});
      v = I(Intrinsic::smax, {t}, {v, ConstantInt::getSigned(t, -(i64)(1ull << (b - 1)))});
    } else if (sIn) {
      v = I(Intrinsic::smax, {t}, {v, kv(t, 0)});
      v = I(Intrinsic::umin, {t}, {v, kv(t, b == 64 ? ~0ull : (1ull << b) - 1)});
    } else
      v = I(Intrinsic::umin, {t}, {v, kv(t, (1ull << b) - 1)});
    return B.CreateTrunc(v, nt);
  };
  auto vshl = [&](Value *a, Value *n, bool s) -> Value * {
    Type *t = a->getType();
    int b = t->getScalarSizeInBits();
    if (b == 64 && t->isVectorTy() && VT(t)->getNumElements() == 1) {
    }
    Value *c = B.CreateAShr(B.CreateShl(n, kv(t, b - 8)), kv(t, b - 8));
    Value *ng = B.CreateNeg(c);
    Value *isn = B.CreateICmpSLT(c, kv(t, 0));
    Value *big = B.CreateICmpSGE(c, kv(t, b)), *nb = B.CreateICmpSGE(ng, kv(t, b));
    Value *l = B.CreateSelect(big, kv(t, 0), B.CreateShl(a, B.CreateSelect(big, kv(t, 0), B.CreateSelect(isn, kv(t, 0), c))));
    Value *m = B.CreateSelect(nb, kv(t, b - 1), B.CreateSelect(isn, ng, kv(t, 0)));
    Value *r = s ? B.CreateAShr(a, m) : B.CreateSelect(nb, kv(t, 0), B.CreateLShr(a, m));
    return B.CreateSelect(isn, r, l);
  };
  auto pair = [&](Value *a, Value *b, bool odd) {
    int n = VT(a->getType())->getNumElements();
    std::vector<int> m;
    for (int i = 0; i < n; i++)
      m.push_back(2 * i + odd);
    return B.CreateShuffleVector(a, b, m);
  };
  auto red = [&](Intrinsic::ID id, Value *v) { return I(id, {v->getType()}, {v}); };
  auto three = [&](int op, int U, int size, Value *a, Value *b, bool scalarForm) -> Value * {
    Type *t = a->getType();
    switch (op) {
    case 0: return U ? B.CreateTrunc(B.CreateLShr(B.CreateAdd(ex(a, false), ex(b, false)), 1), t) : B.CreateTrunc(B.CreateAShr(B.CreateAdd(ex(a, true), ex(b, true)), 1), t);
    case 1: return I(U ? Intrinsic::uadd_sat : Intrinsic::sadd_sat, {t}, {a, b});
    case 2: {
      Value *s = B.CreateAdd(B.CreateAdd(ex(a, !U), ex(b, !U)), ConstantInt::get(wide(t), 1));
      return B.CreateTrunc(B.CreateLShr(s, 1), t);
    }
    case 4: return B.CreateTrunc(B.CreateAShr(B.CreateSub(ex(a, !U), ex(b, !U)), 1), t);
    case 5: return I(U ? Intrinsic::usub_sat : Intrinsic::ssub_sat, {t}, {a, b});
    case 6: return mask(U ? B.CreateICmpUGT(a, b) : B.CreateICmpSGT(a, b), t);
    case 7: return mask(U ? B.CreateICmpUGE(a, b) : B.CreateICmpSGE(a, b), t);
    case 8: return vshl(a, b, !U);
    case 12: return I(U ? Intrinsic::umax : Intrinsic::smax, {t}, {a, b});
    case 13: return I(U ? Intrinsic::umin : Intrinsic::smin, {t}, {a, b});
    case 14:
    case 15: {
      Value *x = B.CreateSub(I(U ? Intrinsic::umax : Intrinsic::smax, {t}, {a, b}), I(U ? Intrinsic::umin : Intrinsic::smin, {t}, {a, b}));
      return op == 14 ? x : B.CreateAdd(V(rd, t), x);
    }
    case 16: return U ? B.CreateSub(a, b) : B.CreateAdd(a, b);
    case 17: return mask(U ? B.CreateICmpEQ(a, b) : B.CreateICmpNE(B.CreateAnd(a, b), kv(t, 0)), t);
    case 18: return U ? B.CreateSub(V(rd, t), B.CreateMul(a, b)) : B.CreateAdd(V(rd, t), B.CreateMul(a, b));
    case 19: return U ? nullptr : B.CreateMul(a, b);
    case 20:
    case 21: {
      if (scalarForm)
        return nullptr;
      Value *x = pair(a, b, false), *y = pair(a, b, true);
      return I(op == 20 ? (U ? Intrinsic::umax : Intrinsic::smax) : (U ? Intrinsic::umin : Intrinsic::smin), {t}, {x, y});
    }
    case 22: {
      Type *wt = wide(t);
      int bb = t->getScalarSizeInBits();
      Value *p = B.CreateShl(B.CreateMul(ex(a, true), ex(b, true)), 1);
      if (U)
        p = B.CreateAdd(p, kv(wt, 1ull << (bb - 1)));
      Value *r = B.CreateTrunc(B.CreateAShr(p, bb), t);
      Value *mn = kv(t, 1ull << (bb - 1));
      return B.CreateSelect(B.CreateAnd(B.CreateICmpEQ(a, mn), B.CreateICmpEQ(b, mn)), kv(t, (1ull << (bb - 1)) - 1), r);
    }
    case 23: return U || scalarForm ? nullptr : B.CreateAdd(pair(a, b, false), pair(a, b, true));
    }
    return nullptr;
  };
  auto fthree = [&](int op, int U, int hiS, Value *a, Value *b, Type *t) -> Value * {
    Type *it = VectorType::getInteger(isa<VectorType>(t) ? VT(t) : FixedVectorType::get(t, 1));
    if (!isa<VectorType>(t))
      it = IntegerType::get(C, t->getPrimitiveSizeInBits());
    auto cm = [&](Value *c) { return B.CreateSExt(c, it); };
    int k = U << 1 | hiS;
    auto ab = [&](Value *v) { return I(Intrinsic::fabs, {t}, {v}); };
    switch (op) {
    case 0x18:
      if (isa<VectorType>(t) && U)
        return I(hiS ? Intrinsic::minnum : Intrinsic::maxnum, {t}, {pair(a, b, false), pair(a, b, true)});
      return I(hiS ? Intrinsic::minnum : Intrinsic::maxnum, {t}, {a, b});
    case 0x19:
      if (U)
        return nullptr;
      return I(Intrinsic::fma, {t}, {hiS ? B.CreateFNeg(a) : a, b, V(rd, t)});
    case 0x1A:
      if (k == 0)
        return B.CreateFAdd(a, b);
      if (k == 1)
        return B.CreateFSub(a, b);
      if (k == 2)
        return B.CreateFAdd(pair(a, b, false), pair(a, b, true));
      return ab(B.CreateFSub(a, b));
    case 0x1B: return B.CreateFMul(a, b);
    case 0x1C:
      if (k == 0)
        return cm(B.CreateFCmpOEQ(a, b));
      if (k == 2)
        return cm(B.CreateFCmpOGE(a, b));
      if (k == 3)
        return cm(B.CreateFCmpOGT(a, b));
      return nullptr;
    case 0x1D:
      if (k == 2)
        return cm(B.CreateFCmpOGE(ab(a), ab(b)));
      if (k == 3)
        return cm(B.CreateFCmpOGT(ab(a), ab(b)));
      return nullptr;
    case 0x1E:
      if (U)
        return I(hiS ? Intrinsic::minimum : Intrinsic::maximum, {t}, {pair(a, b, false), pair(a, b, true)});
      return I(hiS ? Intrinsic::minimum : Intrinsic::maximum, {t}, {a, b});
    case 0x1F:
      if (k == 0)
        return B.CreateFSub(ConstantFP::get(t, 2.0), B.CreateFMul(a, b));
      if (k == 1)
        return B.CreateFMul(B.CreateFSub(ConstantFP::get(t, 3.0), B.CreateFMul(a, b)), ConstantFP::get(t, 0.5));
      if (k == 2)
        return B.CreateFDiv(a, b);
      return nullptr;
    }
    return nullptr;
  };
  auto misc = [&](int op, int U, int size, Value *a) -> Value * {
    Type *t = a->getType();
    Value *z = Constant::getNullValue(t);
    switch (op) {
    case 3: return nullptr;
    case 4: {
      if (U)
        return I(Intrinsic::ctlz, {t}, {a, B.getFalse()});
      Value *x = B.CreateXor(a, B.CreateAShr(a, kv(t, t->getScalarSizeInBits() - 1)));
      return B.CreateSub(I(Intrinsic::ctlz, {t}, {x, B.getFalse()}), kv(t, 1));
    }
    case 7: return U ? I(Intrinsic::ssub_sat, {t}, {z, a}) : I(Intrinsic::smax, {t}, {a, I(Intrinsic::ssub_sat, {t}, {z, a})});
    case 8: return mask(U ? B.CreateICmpSGE(a, z) : B.CreateICmpSGT(a, z), t);
    case 9: return mask(U ? B.CreateICmpSLE(a, z) : B.CreateICmpEQ(a, z), t);
    case 10: return U ? nullptr : mask(B.CreateICmpSLT(a, z), t);
    case 11: return U ? B.CreateNeg(a) : B.CreateSelect(B.CreateICmpSLT(a, z), B.CreateNeg(a), a);
    }
    return nullptr;
  };
  auto fmisc = [&](int op, int U, int hiS, Value *a, Type *t) -> Value * {
    Type *it = isa<VectorType>(t) ? (Type *)VectorType::getInteger(VT(t)) : IntegerType::get(C, t->getPrimitiveSizeInBits());
    auto cm = [&](Value *c) { return B.CreateSExt(c, it); };
    Value *z = Constant::getNullValue(t);
    auto ai = [&]() { return B.CreateBitCast(a, it); };
    switch (op) {
    case 0x0C: return hiS ? (U ? cm(B.CreateFCmpOGE(a, z)) : cm(B.CreateFCmpOGT(a, z))) : nullptr;
    case 0x0D: return hiS ? (U ? cm(B.CreateFCmpOLE(a, z)) : cm(B.CreateFCmpOEQ(a, z))) : nullptr;
    case 0x0E: return hiS && !U ? cm(B.CreateFCmpOLT(a, z)) : nullptr;
    case 0x0F: return hiS ? (U ? B.CreateFNeg(a) : I(Intrinsic::fabs, {t}, {a})) : nullptr;
    case 0x18: return U ? (hiS ? nullptr : rnd(a, 4)) : rnd(a, hiS ? 1 : 0);
    case 0x19: return U ? rnd(a, hiS ? 6 : 5) : rnd(a, hiS ? 3 : 2);
    case 0x1A: return f2i(rnd(a, hiS ? 1 : 0), it, !U);
    case 0x1B: return f2i(rnd(a, hiS ? 3 : 2), it, !U);
    case 0x1C: return hiS ? nullptr : f2i(rnd(a, 4), it, !U);
    case 0x1D:
      if (hiS)
        return U ? B.CreateFDiv(ConstantFP::get(t, 1.0), I(Intrinsic::sqrt, {t}, {a})) : B.CreateFDiv(ConstantFP::get(t, 1.0), a);
      return U ? B.CreateUIToFP(ai(), t) : B.CreateSIToFP(ai(), t);
    case 0x1F: return U && hiS ? I(Intrinsic::sqrt, {t}, {a}) : nullptr;
    }
    return nullptr;
  };
  if ((w & 0x5F200000) == 0x1E200000 && !bit(w, 31)) {
    int ft = size;
    Type *t = ft == 1 ? f64 : f32;
    if (ft == 2 && (w & 0xFFFFFC00) != 0x1EAE0000 && (w & 0xFFFFFC00) != 0x1EAF0000)
      return false;
    if (U)
      return false;
    if (bits(w, 15, 10) == 0) {
    } else if (ft == 3) {
      int op = bits(w, 20, 15);
      if (bits(w, 14, 10) == 0x10 && (op == 4 || op == 5)) {
        Value *h = V(rn, i16);
        Value *f = B.CreateFPExt(B.CreateBitCast(h, Type::getHalfTy(C)), f32);
        setV(rd, op == 5 ? B.CreateFPExt(f, f64) : f);
        return true;
      }
      return false;
    }
    int o = bits(w, 11, 10);
    if (o == 1 || o == 3) {
      Value *c = cond(bits(w, 15, 12));
      if (o == 3) {
        setV(rd, B.CreateSelect(c, V(rn, t), V(rm, t)));
        return true;
      }
      Flags f;
      f.k = FCmp;
      f.a = V(rn, t);
      f.b = V(rm, t);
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
    if (o == 2) {
      Value *a = V(rn, t), *b = V(rm, t), *r;
      switch (bits(w, 15, 12)) {
      case 0: r = B.CreateFMul(a, b); break;
      case 1: r = B.CreateFDiv(a, b); break;
      case 2: r = B.CreateFAdd(a, b); break;
      case 3: r = B.CreateFSub(a, b); break;
      case 4: r = I(Intrinsic::maximum, {t}, {a, b}); break;
      case 5: r = I(Intrinsic::minimum, {t}, {a, b}); break;
      case 6: r = I(Intrinsic::maxnum, {t}, {a, b}); break;
      case 7: r = I(Intrinsic::minnum, {t}, {a, b}); break;
      case 8: r = B.CreateFNeg(B.CreateFMul(a, b)); break;
      default: return false;
      }
      setV(rd, r);
      return true;
    }
    if (bit(w, 12)) {
      bool bd;
      u64 v = simdImm(ft == 1, 15, bits(w, 20, 13), bd);
      setV(rd, ConstantInt::get(IntegerType::get(C, ft == 1 ? 64 : 32), v));
      return true;
    }
    if (bit(w, 13)) {
      Flags f;
      f.k = FCmp;
      f.a = V(rn, t);
      f.b = bit(w, 3) ? Constant::getNullValue(t) : V(rm, t);
      setFlags(f);
      return true;
    }
    if (bit(w, 14)) {
      Value *a = V(rn, t), *r;
      switch (bits(w, 20, 15)) {
      case 0: r = a; break;
      case 1: r = I(Intrinsic::fabs, {t}, {a}); break;
      case 2: r = B.CreateFNeg(a); break;
      case 3: r = I(Intrinsic::sqrt, {t}, {a}); break;
      case 4: r = ft == 1 ? B.CreateFPTrunc(a, f32) : nullptr; break;
      case 5: r = ft == 0 ? B.CreateFPExt(a, f64) : nullptr; break;
      case 7: r = B.CreateBitCast(B.CreateFPTrunc(a, Type::getHalfTy(C)), i16); break;
      case 8: r = rnd(a, 0); break;
      case 9: r = rnd(a, 1); break;
      case 10: r = rnd(a, 2); break;
      case 11: r = rnd(a, 3); break;
      case 12: r = rnd(a, 4); break;
      case 14: r = rnd(a, 5); break;
      case 15: r = rnd(a, 6); break;
      default: r = nullptr;
      }
      if (!r)
        return false;
      setV(rd, r);
      return true;
    }
  }
  if ((w & 0x7F20FC00) == 0x1E200000) {
    bool x = bit(w, 31);
    int ft = size, rmode = bits(w, 20, 19), op = bits(w, 18, 16);
    Type *T = x ? i64t : i32;
    if (op == 6 || op == 7) {
      if (ft == 2 && rmode == 1 && x) {
        if (op == 6)
          setX(rd, elem(rn, 3, 1));
        else
          setV(rd, B.CreateInsertElement(B.CreateLoad(v2i64, vr[rd]), X(rn), (u64)1));
        return true;
      }
      if (rmode)
        return false;
      if (op == 6) {
        if (x) {
          setP(rd, elem(rn, 2, 0), elem(rn, 2, 1));
        } else
          setW(rd, V(rn, i32));
      } else {
        if (x) {
          Value *v = ConstantAggregateZero::get(vty(2, 1));
          v = B.CreateInsertElement(v, lo(rn), (u64)0);
          v = B.CreateInsertElement(v, hi(rn), (u64)1);
          setV(rd, v);
          scalar |= 1u << rd;
        } else
          setV(rd, W(rn));
      }
      return true;
    }
    Type *t = ft == 1 ? f64 : ft == 0 ? f32 : nullptr;
    if (!t)
      return false;
    if (op == 2 || op == 3) {
      if (rmode)
        return false;
      Value *a = R(rn, x);
      setV(rd, op == 3 ? B.CreateUIToFP(a, t) : B.CreateSIToFP(a, t));
      return true;
    }
    Value *a = V(rn, t);
    if (op == 4 || op == 5) {
      if (rmode)
        return false;
      a = rnd(a, 4);
    } else if (rmode != 3)
      a = rnd(a, rmode);
    setR(rd, x, f2i(a, T, !(op & 1)));
    return true;
  }
  if ((w & 0x7F200000) == 0x1E000000) {
    bool x = bit(w, 31);
    Type *t = size == 1 ? f64 : f32;
    int fb = 64 - bits(w, 15, 10), op = bits(w, 18, 16);
    Value *sc = ConstantFP::get(t, ldexp(1.0, fb));
    if (op == 2 || op == 3) {
      Value *a = R(rn, x);
      setV(rd, B.CreateFDiv(op == 3 ? B.CreateUIToFP(a, t) : B.CreateSIToFP(a, t), sc));
      return true;
    }
    if (op < 2) {
      setR(rd, x, f2i(B.CreateFMul(V(rn, t), sc), x ? i64t : i32, !op));
      return true;
    }
    return false;
  }
  if ((w & 0xFF000000) == 0x1F000000) {
    Type *t = size == 1 ? f64 : f32;
    bool o1 = bit(w, 21), o0 = bit(w, 15);
    Value *a = V(rn, t), *b = V(rm, t), *c = V(bits(w, 14, 10), t);
    if (o0 != o1)
      a = B.CreateFNeg(a);
    if (o1)
      c = B.CreateFNeg(c);
    setV(rd, I(Intrinsic::fma, {t}, {a, b, c}));
    return true;
  }
  if ((w & 0xFF3E0C00) == 0x4E280800) {
    static const char *nm[] = {"rt_aese", "rt_aesd", "rt_aesmc", "rt_aesimc"};
    int op = bits(w, 16, 12) - 4;
    if (op < 0 || op > 3)
      return false;
    Value *a = B.CreateLoad(v2i64, vr[rn]);
    setV(rd, op < 2 ? rt(nm[op], v2i64, {B.CreateLoad(v2i64, vr[rd]), a}) : rt(nm[op], v2i64, {a}));
    return true;
  }
  if ((w & 0xFF208C00) == 0x5E000000 || (w & 0xFF3E0C00) == 0x5E280800) {
    bool two = bit(w, 11);
    static const char *n3[] = {"rt_sha1c", "rt_sha1p", "rt_sha1m", "rt_sha1su0", "rt_sha256h", "rt_sha256h2", "rt_sha256su1"};
    static const char *n2[] = {"rt_sha1h", "rt_sha1su1", "rt_sha256su0"};
    int op = two ? bits(w, 16, 12) : bits(w, 14, 12);
    if (op > (two ? 2 : 6))
      return false;
    Value *d = B.CreateLoad(v2i64, vr[rd]), *n = B.CreateLoad(v2i64, vr[rn]), *m = B.CreateLoad(v2i64, vr[rm]);
    setV(rd, two ? rt(n2[op], v2i64, {d, n}) : rt(n3[op], v2i64, {d, n, m}));
    return true;
  }
  if ((w & 0x9FE08400) == 0x0E000400) {
    int im5 = rm, im4 = bits(w, 14, 11);
    if (!(im5 & 15))
      return false;
    int es = __builtin_ctz(im5), idx = im5 >> (es + 1);
    if (U) {
      Value *e = elem(rn, es, im4 >> es);
      setV(rd, B.CreateInsertElement(V(rd, vty(es, 1)), e, (u64)idx));
      return true;
    }
    if (im4 == 0) {
      setV(rd, splat(vty(es, q), elem(rn, es, idx)));
      return true;
    }
    if (im4 == 1) {
      Value *v = es == 3 ? X(rn) : B.CreateTrunc(W(rn), IntegerType::get(C, 8 << es));
      setV(rd, splat(vty(es, q), v));
      return true;
    }
    if (im4 == 3) {
      Value *v = es == 3 ? X(rn) : B.CreateTrunc(W(rn), IntegerType::get(C, 8 << es));
      setV(rd, B.CreateInsertElement(V(rd, vty(es, 1)), v, (u64)idx));
      return true;
    }
    if (im4 == 7) {
      if (es == 3)
        setX(rd, elem(rn, 3, idx));
      else
        setW(rd, B.CreateZExt(elem(rn, es, idx), i32));
      return true;
    }
    if (im4 == 5) {
      setR(rd, q, B.CreateSExt(elem(rn, es, idx), q ? i64t : i32));
      return true;
    }
    return false;
  }
  if ((w & 0xFFE0FC00) == 0x5E000400) {
    int es = __builtin_ctz(rm | 16);
    setV(rd, elem(rn, es, rm >> (es + 1)));
    return true;
  }
  if ((w & 0xBFE08400) == 0x2E000000) {
    int k = bits(w, 14, 11), n = q ? 16 : 8;
    std::vector<int> m;
    for (int i = 0; i < n; i++)
      m.push_back(i + k);
    setV(rd, B.CreateShuffleVector(V(rn, vty(0, q)), V(rm, vty(0, q)), m));
    return true;
  }
  if ((w & 0xBFE08C00) == 0x0E000000) {
    int len = bits(w, 14, 13), tbx = bit(w, 12);
    std::vector<Value *> a;
    for (int i = 0; i < 4; i++)
      a.push_back(i <= len ? B.CreateLoad(v2i64, vr[(rn + i) & 31]) : (Value *)UndefValue::get(v2i64));
    Value *ix = V(rm, vty(0, 1)), *r = nullptr;
    for (int h = 0; h <= q; h++) {
      Value *idx = B.CreateBitCast(B.CreateExtractElement(B.CreateBitCast(ix, v2i64), (u64)h), vty(0, 0));
      Value *old = B.CreateBitCast(B.CreateExtractElement(B.CreateLoad(v2i64, vr[rd]), (u64)h), vty(0, 0));
      Value *acc = tbx ? old : Constant::getNullValue(vty(0, 0));
      for (int i = 0; i <= len; i += 2) {
        std::vector<Value *> p;
        int regs = std::min(2, len + 1 - i);
        for (int j = 0; j < regs; j++)
          for (int k = 0; k < 2; k++)
            p.push_back(B.CreateBitCast(B.CreateExtractElement(a[i + j], (u64)k), vty(0, 0)));
        Value *ii = i ? B.CreateSub(idx, kv(vty(0, 0), 16 * i)) : idx;
        bool x = tbx || i;
        std::vector<Value *> args;
        if (x)
          args.push_back(acc);
        for (auto *v : p)
          args.push_back(v);
        args.push_back(ii);
        acc = I(regs == 1 ? (x ? Intrinsic::arm_neon_vtbx2 : Intrinsic::arm_neon_vtbl2) : (x ? Intrinsic::arm_neon_vtbx4 : Intrinsic::arm_neon_vtbl4), {}, args);
      }
      if (!q)
        r = acc;
      else
        r = B.CreateInsertElement(h ? r : (Value *)UndefValue::get(v2i64), B.CreateBitCast(acc, i64t), (u64)h);
    }
    setV(rd, r);
    return true;
  }
  if ((w & 0xBF208C00) == 0x0E000800) {
    int op = bits(w, 14, 12);
    Type *t = vty(size, q);
    int n = VT(t)->getNumElements();
    std::vector<int> m;
    int odd = op >> 2;
    for (int i = 0; i < n; i++) {
      if ((op & 3) == 1)
        m.push_back(2 * i + odd);
      else if ((op & 3) == 2)
        m.push_back((i & ~1) + odd + (i & 1 ? n : 0));
      else if ((op & 3) == 3)
        m.push_back(i / 2 + (odd ? n / 2 : 0) + (i & 1 ? n : 0));
      else
        return false;
    }
    setV(rd, B.CreateShuffleVector(V(rn, t), V(rm, t), m));
    return true;
  }
  if ((w & 0x9F200400) == 0x0E200400) {
    int op = bits(w, 15, 11);
    if (op == 3) {
      Type *t = vty(3, 1);
      auto g = [&](int n) { return q ? B.CreateLoad(v2i64, vr[n]) : (Value *)V(n, i64t); };
      (void)t;
      Value *a = g(rn), *b = g(rm), *r;
      if (!U)
        r = size == 0 ? B.CreateAnd(a, b) : size == 1 ? B.CreateAnd(a, B.CreateNot(b)) : size == 2 ? B.CreateOr(a, b) : B.CreateOr(a, B.CreateNot(b));
      else {
        if (size == 0)
          r = B.CreateXor(a, b);
        else {
          Value *d = g(rd);
          if (size == 1)
            r = B.CreateOr(B.CreateAnd(a, d), B.CreateAnd(b, B.CreateNot(d)));
          else if (size == 2)
            r = B.CreateOr(B.CreateAnd(a, b), B.CreateAnd(d, B.CreateNot(b)));
          else
            r = B.CreateOr(B.CreateAnd(d, b), B.CreateAnd(a, B.CreateNot(b)));
        }
      }
      setV(rd, r);
      return true;
    }
    if (op >= 0x18) {
      Type *t = fvty(size & 1, q);
      Value *r = fthree(op, U, size >> 1, V(rn, t), V(rm, t), t);
      if (!r)
        return false;
      setV(rd, r);
      return true;
    }
    if (op == 19 && U && size == 0) {
      setV(rd, q ? rt("rt_pmulq", v2i64, {B.CreateLoad(v2i64, vr[rn]), B.CreateLoad(v2i64, vr[rm])}) : I(Intrinsic::arm_neon_vmulp, {vty(0, 0)}, {V(rn, vty(0, 0)), V(rm, vty(0, 0))}));
      return true;
    }
    Type *t = vty(size, q);
    if (op == 9 || op == 10 || op == 11) {
      Type *vt = t;
      Value *r = nullptr;
      auto id = op == 9 ? (U ? Intrinsic::arm_neon_vqshiftu : Intrinsic::arm_neon_vqshifts) : op == 10 ? (U ? Intrinsic::arm_neon_vrshiftu : Intrinsic::arm_neon_vrshifts) : (U ? Intrinsic::arm_neon_vqrshiftu : Intrinsic::arm_neon_vqrshifts);
      r = I(id, {vt}, {V(rn, t), V(rm, t)});
      setV(rd, r);
      return true;
    }
    Value *r = three(op, U, size, V(rn, t), V(rm, t), false);
    if (!r)
      return false;
    setV(rd, r);
    return true;
  }
  if ((w & 0x9F200C00) == 0x0E200000) {
    int op = bits(w, 15, 12);
    if (op == 14) {
      if (size == 0) {
        Type *t = vty(0, 0);
        setV(rd, I(Intrinsic::arm_neon_vmullp, {vty(1, 1)}, {half(rn, 0, q), half(rm, 0, q)}));
        (void)t;
        return true;
      }
      auto g = [&](int n) { return B.CreateExtractElement(B.CreateLoad(v2i64, vr[n]), (u64)q); };
      Value *a = g(rn), *b = g(rm);
      setV(rd, rt("rt_pmull", v2i64, {a, b}));
      return true;
    }
    if (size == 3)
      return false;
    Type *t = vty(size, 0), *wt = wide(t);
    bool s = !U;
    if (op == 4 || op == 6) {
      Value *a = V(rn, wt), *b = V(rm, wt);
      Value *r = op == 4 ? B.CreateAdd(a, b) : B.CreateSub(a, b);
      int bb = 8 << size;
      if (U)
        r = B.CreateAdd(r, kv(wt, 1ull << (bb - 1)));
      putHalf(B.CreateTrunc(B.CreateLShr(r, kv(wt, bb)), t), q);
      return true;
    }
    Value *b = half(rm, size, q), *r;
    if (op == 1 || op == 3) {
      Value *a = V(rn, wt);
      r = op == 1 ? B.CreateAdd(a, ex(b, s)) : B.CreateSub(a, ex(b, s));
      setV(rd, r);
      return true;
    }
    Value *a = half(rn, size, q);
    switch (op) {
    case 0: r = B.CreateAdd(ex(a, s), ex(b, s)); break;
    case 2: r = B.CreateSub(ex(a, s), ex(b, s)); break;
    case 5:
    case 7: {
      Value *d = B.CreateSub(I(s ? Intrinsic::smax : Intrinsic::umax, {t}, {a, b}), I(s ? Intrinsic::smin : Intrinsic::umin, {t}, {a, b}));
      r = ex(d, false);
      if (op == 5)
        r = B.CreateAdd(V(rd, wt), r);
      break;
    }
    case 8: r = B.CreateAdd(V(rd, wt), B.CreateMul(ex(a, s), ex(b, s))); break;
    case 10: r = B.CreateSub(V(rd, wt), B.CreateMul(ex(a, s), ex(b, s))); break;
    case 12: r = B.CreateMul(ex(a, s), ex(b, s)); break;
    case 9:
    case 11:
    case 13: {
      if (U || !size)
        return false;
      Value *m = I(Intrinsic::sadd_sat, {wt}, {B.CreateMul(ex(a, true), ex(b, true)), B.CreateMul(ex(a, true), ex(b, true))});
      r = op == 13 ? m : I(op == 9 ? Intrinsic::sadd_sat : Intrinsic::ssub_sat, {wt}, {V(rd, wt), m});
      break;
    }
    default: return false;
    }
    setV(rd, r);
    return true;
  }
  if ((w & 0x9F3E0C00) == 0x0E200800) {
    int op = bits(w, 16, 12);
    if (op == 0 || op == 1) {
      int gs = op == 1 ? 1 : U ? 2 : 3;
      if (size >= gs)
        return false;
      Type *t = vty(size, q);
      int n = VT(t)->getNumElements(), g = 1 << (gs - size);
      std::vector<int> m;
      for (int i = 0; i < n; i++)
        m.push_back(i / g * g + g - 1 - i % g);
      Value *a = V(rn, t);
      setV(rd, B.CreateShuffleVector(a, m));
      return true;
    }
    if (op == 2 || op == 6) {
      Type *t = vty(size, q);
      Value *a = V(rn, t), *e = pair(a, a, false), *o = pair(a, a, true);
      int n = VT(t)->getNumElements() / 2;
      std::vector<int> m;
      for (int i = 0; i < n; i++)
        m.push_back(i);
      e = B.CreateShuffleVector(e, m);
      o = B.CreateShuffleVector(o, m);
      Value *r = B.CreateAdd(ex(e, !U), ex(o, !U));
      if (op == 6)
        r = B.CreateAdd(V(rd, r->getType()), r);
      setV(rd, r);
      return true;
    }
    if (op == 5) {
      Type *t = vty(0, q);
      Value *a = V(rn, t);
      if (!U)
        setV(rd, I(Intrinsic::ctpop, {t}, {a}));
      else
        setV(rd, size ? I(Intrinsic::bitreverse, {t}, {a}) : B.CreateNot(a));
      return true;
    }
    if (op == 0x12 || op == 0x14) {
      if (size == 3)
        return false;
      Type *wt = wide(vty(size, 0));
      Value *a = V(rn, wt), *r;
      if (op == 0x12)
        r = U ? satN(a, true, false) : B.CreateTrunc(a, vty(size, 0));
      else
        r = satN(a, !U, !U);
      putHalf(r, q);
      return true;
    }
    if (op == 0x13 && U) {
      Value *a = ex(half(rn, size, q), false);
      setV(rd, B.CreateShl(a, kv(a->getType(), 8 << size)));
      return true;
    }
    if (op == 0x16 && !(size & 2)) {
      if (size == 1)
        putHalf(B.CreateFPTrunc(V(rn, fvty(1, 1)), fvty(0, 0)), q);
      else
        putHalf(B.CreateBitCast(B.CreateFPTrunc(V(rn, fvty(0, 1)), FixedVectorType::get(Type::getHalfTy(C), 4)), vty(1, 0)), q);
      return true;
    }
    if (op == 0x17 && !(size & 2) && !U) {
      if (size == 1)
        setV(rd, B.CreateFPExt(B.CreateBitCast(half(rn, 2, q), fvty(0, 0)), fvty(1, 1)));
      else
        setV(rd, B.CreateFPExt(B.CreateBitCast(half(rn, 1, q), FixedVectorType::get(Type::getHalfTy(C), 4)), fvty(0, 1)));
      return true;
    }
    if (op == 0x1C && size & 2) {
      Value *a = V(rn, vty(2, q));
      setV(rd, I(U ? Intrinsic::arm_neon_vrsqrte : Intrinsic::arm_neon_vrecpe, {a->getType()}, {a}));
      return true;
    }
    if (op >= 0x18 || (op >= 0xC && op <= 0xF)) {
      Type *t = fvty(size & 1, q);
      Value *r = fmisc(op, U, size >> 1, V(rn, t), t);
      if (!r)
        return false;
      setV(rd, r);
      return true;
    }
    Value *r = misc(op, U, size, V(rn, vty(size, q)));
    if (!r)
      return false;
    setV(rd, r);
    return true;
  }
  if ((w & 0x9F3E0C00) == 0x0E300800) {
    int op = bits(w, 16, 12);
    if (op == 0xC || op == 0xF) {
      Value *a = V(rn, fvty(0, 1));
      auto id = op == 0xC ? (size & 2 ? Intrinsic::vector_reduce_fmin : Intrinsic::vector_reduce_fmax) : (size & 2 ? Intrinsic::vector_reduce_fminimum : Intrinsic::vector_reduce_fmaximum);
      setV(rd, red(id, a));
      return true;
    }
    Value *a = V(rn, vty(size, q));
    if (op == 3) {
      setV(rd, red(Intrinsic::vector_reduce_add, ex(a, !U)));
      return true;
    }
    if (op == 0xA) {
      setV(rd, red(U ? Intrinsic::vector_reduce_umax : Intrinsic::vector_reduce_smax, a));
      return true;
    }
    if (op == 0x1A) {
      setV(rd, red(U ? Intrinsic::vector_reduce_umin : Intrinsic::vector_reduce_smin, a));
      return true;
    }
    if (op == 0x1B) {
      setV(rd, red(Intrinsic::vector_reduce_add, a));
      return true;
    }
    return false;
  }
  if ((w & 0x9FF80400) == 0x0F000400) {
    int cm = bits(w, 15, 12), op = U;
    if (bit(w, 11))
      return false;
    u32 b = bits(w, 18, 16) << 5 | bits(w, 9, 5);
    bool bd;
    u64 v = simdImm(op, cm, b, bd);
    Value *k = q ? (Value *)ConstantVector::getSplat(ElementCount::getFixed(2), cast<Constant>(c64(v))) : c64(v);
    if (cm == 14 && op && !q) {
      setV(rd, c64(v));
      return true;
    }
    bool shiftForm = cm < 12;
    if (shiftForm && (cm & 1)) {
      Value *d = V(rd, k->getType());
      setV(rd, op ? B.CreateAnd(d, B.CreateNot(k)) : B.CreateOr(d, k));
      return true;
    }
    if (op && cm < 14)
      k = B.CreateNot(k);
    setV(rd, k);
    return true;
  }
  bool sc = (w & 0xDF800400) == 0x5F000400;
  if ((w & 0x9F800400) == 0x0F000400 || sc) {
    int im = bits(w, 22, 16), op = bits(w, 15, 11);
    int hb = 31 - __builtin_clz(im | 1);
    if (hb < 3)
      return false;
    int es = hb - 3, esz = 8 << es, rs = 2 * esz - im, ls = im - esz;
    Type *t = sc ? (Type *)FixedVectorType::get(IntegerType::get(C, esz), 1) : vty(es, q);
    auto gv = [&](int n) { return sc ? B.CreateBitCast(V(n, t->getScalarType()), t) : V(n, t); };
    auto sh = [&](Value *a, bool s) -> Value * {
      if (rs == esz)
        return s ? B.CreateAShr(a, kv(t, esz - 1)) : (Value *)Constant::getNullValue(t);
      return s ? B.CreateAShr(a, kv(t, rs)) : B.CreateLShr(a, kv(t, rs));
    };
    switch (op) {
    case 0: setV(rd, sh(gv(rn), !U)); return true;
    case 2: setV(rd, B.CreateAdd(gv(rd), sh(gv(rn), !U))); return true;
    case 4: setV(rd, rshr(gv(rn), rs, !U)); return true;
    case 6: setV(rd, B.CreateAdd(gv(rd), rshr(gv(rn), rs, !U))); return true;
    case 8: {
      if (!U)
        return false;
      if (rs == esz) {
        setV(rd, gv(rd));
        return true;
      }
      u64 m = (esz == 64 ? ~0ull : (1ull << esz) - 1) >> rs;
      setV(rd, B.CreateOr(B.CreateAnd(gv(rd), kv(t, ~m)), B.CreateLShr(gv(rn), kv(t, rs))));
      return true;
    }
    case 10: {
      Value *a = B.CreateShl(gv(rn), kv(t, ls));
      if (U)
        a = B.CreateOr(B.CreateAnd(gv(rd), kv(t, (1ull << ls) - 1)), a);
      setV(rd, a);
      return true;
    }
    case 14: {
      Value *a = gv(rn);
      setV(rd, U ? I(Intrinsic::ushl_sat, {t}, {a, kv(t, ls)}) : I(Intrinsic::sshl_sat, {t}, {a, kv(t, ls)}));
      return true;
    }
    case 12: {
      Value *a = I(Intrinsic::smax, {t}, {gv(rn), Constant::getNullValue(t)});
      setV(rd, I(Intrinsic::ushl_sat, {t}, {a, kv(t, ls)}));
      return true;
    }
    case 16: case 17: case 18: case 19: {
      if (es == 3 || sc)
        return false;
      Type *wt = wide(vty(es, 0));
      Value *a = V(rn, wt), *r;
      bool rd2 = op & 1;
      bool sIn = op < 18 ? true : !U;
      Value *x = rd2 ? rshr(a, rs, sIn) : sIn ? B.CreateAShr(a, kv(wt, rs)) : B.CreateLShr(a, kv(wt, rs));
      if (op < 18)
        r = U ? satN(x, true, false) : B.CreateTrunc(x, vty(es, 0));
      else
        r = satN(x, !U, !U);
      putHalf(r, q);
      return true;
    }
    case 20: {
      if (es == 3 || sc)
        return false;
      Value *a = ex(half(rn, es, q), !U);
      setV(rd, B.CreateShl(a, kv(a->getType(), ls)));
      return true;
    }
    case 28:
    case 31: {
      if (es < 2)
        return false;
      Type *f = sc ? (es == 3 ? f64 : f32) : fvty(es == 3, q);
      Type *it = sc ? (Type *)IntegerType::get(C, esz) : t;
      Value *k = ConstantFP::get(f, ldexp(1.0, rs));
      if (op == 28) {
        Value *a = V(rn, it);
        setV(rd, B.CreateFDiv(U ? B.CreateUIToFP(a, f) : B.CreateSIToFP(a, f), k));
      } else
        setV(rd, f2i(B.CreateFMul(V(rn, f), k), it, !U));
      return true;
    }
    }
    return false;
  }
  bool se = (w & 0xDF000400) == 0x5F000000;
  if ((w & 0x9F000400) == 0x0F000000 || se) {
    int op = bits(w, 15, 12), H = bit(w, 11), L = bit(w, 21), Mb = bit(w, 20);
    if (size >= 2 && (op == 1 || op == 5 || op == 9)) {
      bool d = size & 1;
      Type *t = se ? (d ? f64 : f32) : fvty(d, q);
      int idx = d ? H : H << 1 | L;
      Value *e = B.CreateBitCast(elem(Mb << 4 | bits(w, 19, 16), d ? 3 : 2, idx), d ? f64 : f32);
      Value *b = se ? e : splat(t, e), *a = V(rn, t);
      if (op == 9)
        setV(rd, B.CreateFMul(a, b));
      else
        setV(rd, I(Intrinsic::fma, {t}, {op == 5 ? B.CreateFNeg(a) : a, b, V(rd, t)}));
      return true;
    }
    if (size != 1 && size != 2)
      return false;
    int idx = size == 1 ? H << 2 | L << 1 | Mb : H << 1 | L, m = size == 1 ? bits(w, 19, 16) : Mb << 4 | bits(w, 19, 16);
    Value *e = elem(m, size, idx);
    if (se)
      return false;
    if (op == 0 || op == 4 || op == 8 || op == 12 || op == 13) {
      Type *t = vty(size, q);
      Value *b = splat(t, e), *a = V(rn, t);
      if (op == 12 || op == 13)
        setV(rd, three(22, op == 13, size, a, b, false));
      else if (op == 8)
        setV(rd, B.CreateMul(a, b));
      else
        setV(rd, op == 0 ? B.CreateAdd(V(rd, t), B.CreateMul(a, b)) : B.CreateSub(V(rd, t), B.CreateMul(a, b)));
      return true;
    }
    Type *t = vty(size, 0), *wt = wide(t);
    Value *a = half(rn, size, q), *b = splat(t, e);
    bool s = !U;
    Value *p = B.CreateMul(ex(a, s), ex(b, s));
    if (op == 10)
      setV(rd, p);
    else if (op == 2)
      setV(rd, B.CreateAdd(V(rd, wt), p));
    else if (op == 6)
      setV(rd, B.CreateSub(V(rd, wt), p));
    else if ((op == 11 || op == 3 || op == 7) && s) {
      Value *d = I(Intrinsic::sadd_sat, {wt}, {p, p});
      setV(rd, op == 11 ? d : I(op == 3 ? Intrinsic::sadd_sat : Intrinsic::ssub_sat, {wt}, {V(rd, wt), d}));
    } else
      return false;
    return true;
  }
  if ((w & 0xDF200400) == 0x5E200400) {
    int op = bits(w, 15, 11);
    if (op >= 0x18) {
      Type *t = size & 1 ? f64 : f32;
      if (op == 0x1A && U && !(size & 2))
        return false;
      Value *r = fthree(op, U, size >> 1, V(rn, t), V(rm, t), t);
      if (!r)
        return false;
      setV(rd, r);
      return true;
    }
    Type *t = IntegerType::get(C, 8 << size);
    if (op == 0 || op == 2 || op == 4 || op == 12 || op == 13 || op == 14 || op == 15 || op == 18 || op == 19)
      return false;
    if (op == 9 || op == 10 || op == 11)
      return false;
    Value *r = three(op, U, size, V(rn, t), V(rm, t), true);
    if (!r)
      return false;
    setV(rd, r);
    return true;
  }
  if ((w & 0xDF3E0C00) == 0x5E200800) {
    int op = bits(w, 16, 12);
    if (op >= 0x18 || (op >= 0xC && op <= 0xF)) {
      Type *t = size & 1 ? f64 : f32;
      if (op == 0x1F && !U) {
        Value *a = V(rn, t);
        setV(rd, B.CreateFDiv(ConstantFP::get(t, 1.0), a));
        return true;
      }
      Value *r = fmisc(op, U, size >> 1, V(rn, t), t);
      if (!r)
        return false;
      setV(rd, r);
      return true;
    }
    if (op == 0x12 || op == 0x14) {
      Type *wt = FixedVectorType::get(IntegerType::get(C, 16 << size), 1);
      if (size == 3)
        return false;
      Value *a = B.CreateBitCast(V(rn, wt->getScalarType()), wt);
      if (op == 0x12 && !U)
        return false;
      setV(rd, op == 0x12 ? satN(a, true, false) : satN(a, !U, !U));
      return true;
    }
    Value *r = misc(op, U, size, V(rn, IntegerType::get(C, 8 << size)));
    if (!r)
      return false;
    setV(rd, r);
    return true;
  }
  if ((w & 0xDF3E0C00) == 0x5E300800) {
    int op = bits(w, 16, 12);
    if (op == 0x1B && !U) {
      setV(rd, B.CreateAdd(elem(rn, 3, 0), elem(rn, 3, 1)));
      return true;
    }
    if (U && (op == 0xD || op == 0xC || op == 0xF)) {
      bool d = size & 1;
      Type *t = d ? f64 : f32;
      Value *a = B.CreateBitCast(elem(rn, d ? 3 : 2, 0), t), *b = B.CreateBitCast(elem(rn, d ? 3 : 2, 1), t);
      if (op == 0xD)
        setV(rd, B.CreateFAdd(a, b));
      else {
        bool mn = size & 2;
        setV(rd, I(op == 0xC ? (mn ? Intrinsic::minnum : Intrinsic::maxnum) : (mn ? Intrinsic::minimum : Intrinsic::maximum), {t}, {a, b}));
      }
      return true;
    }
    return false;
  }
  return false;
}
