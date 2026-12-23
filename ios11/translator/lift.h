#pragma once
#include "guest.h"
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/Intrinsics.h>
#include <llvm/IR/IntrinsicsARM.h>
#include <llvm/IR/Module.h>

using namespace llvm;

enum AK : uint8_t { Top, Unk, Con, Page, Addr, Stk, TLoad, TTarget, Sel };

struct AV {
  AK k = Top;
  uint8_t sz = 0;
  i64 v = 0;
  u64 pc = 0;
  i64 base = 0;
  bool operator==(const AV &o) const { return k == o.k && v == o.v && pc == o.pc && base == o.base && sz == o.sz; }
};

struct AState {
  AV r[33];
  bool seen = false;
};

struct BB {
  u64 start, end;
  std::vector<u64> succ, pred;
  AState in, stout;
  BasicBlock *bb = nullptr;
  bool flagsIn = false, flagsDef = false, flagsUse = false;
};

enum FK : uint8_t { FNone, FMem, FSub, FAdd, FLogic, FCmp, FGen };

struct Flags {
  FK k = FNone;
  int w = 64;
  Value *a = nullptr, *b = nullptr;
  Value *n = nullptr, *z = nullptr, *c = nullptr, *v = nullptr;
};

struct Stats {
  u64 fns = 0, insns = 0, bad = 0, blocks = 0, badfns = 0, dynsp = 0, midcalls = 0, tables = 0, bounded = 0, unresolved = 0;
  std::map<std::string, u64> miss;
  std::map<u32, u64> missw;
  std::map<u64, u64> data, badin;
};

struct Lifter {
  Guest &G;
  Module &M;
  LLVMContext &C;
  IRBuilder<> B;
  Stats &S;
  std::set<u64> &extra;
  Type *i1, *i8, *i16, *i32, *i64t, *f32, *f64, *v2i64;
  PointerType *ptr;
  FunctionType *fty;
  StructType *rty;
  u64 start, end;
  Function *F = nullptr;
  std::map<u64, BB> blk;
  std::map<u64, std::vector<u64>> tables;
  AllocaInst *xr[33][2], *vr[32], *fl[4], *frame = nullptr;
  std::map<u64, AllocaInst *> jt;
  i64 minsp = 0;
  AState st;
  Flags fg;
  uint32_t scalar = 0;
  u64 pc = 0;
  bool dyn = false;
  Value *sp0 = nullptr;
  bool lrRead = false, done = false;

  Lifter(Guest &g, Module &m, Stats &s, std::set<u64> &e);
  Function *decl(u64 va);
  void run(u64 va, u64 e);
  bool lift(u32 w);
  bool simd(u32 w);
  bool loads(u32 w);
  bool ints(u32 w);
  bool system(u32 w);

  void discover();
  void analyse();
  void step(u32 w, AState &s, u64 pc);
  AV meet(const AV &a, const AV &b);
  bool twice(u64 va);
  bool wantData = false;
  int tableLimit(u64 at, bool any);
  bool readTable(u64 brpc, const AV &t, std::vector<u64> &out);

  Value *c32(u32 v) { return ConstantInt::get(i32, v); }
  Value *c64(u64 v) { return ConstantInt::get(i64t, v); }
  Value *lo(int n, bool sp = false);
  Value *hi(int n, bool sp = false);
  Value *W(int n, bool sp = false) { return lo(n, sp); }
  Value *X(int n, bool sp = false);
  void setX(int n, Value *v, bool sp = false);
  void setW(int n, Value *v, bool sp = false);
  void setP(int n, Value *l, Value *h, bool sp = false);
  Value *R(int n, bool x, bool sp = false) { return x ? X(n, sp) : W(n, sp); }
  void setR(int n, bool x, Value *v, bool sp = false) { x ? setX(n, v, sp) : setW(n, v, sp); }
  Value *join(Value *l, Value *h);
  Value *avLo(const AV &a);
  void setAV(int n, AV a) { st.r[n] = a; }
  Value *stackPtr(i64 k);
  Value *ea(int n, i64 off);
  Value *ea(int n, Value *off);
  Value *V(int n, Type *t);
  void setV(int n, Value *v);
  Value *D(int n) { return V(n, f64); }
  Value *Sg(int n) { return V(n, f32); }
  Value *elem(int n, int size, int idx);
  Type *vty(int size, int q);
  Type *fvty(int dbl, int q);
  Value *cond(int c);
  void gen(Flags &f);
  void setFlags(Flags f) { fg = f; }
  Value *callFn(Value *callee, bool tail, u64 va = 0);
  bool prune = false;
  struct Try {
    u64 a, b, lp;
  };
  std::vector<Try> tries;
  u64 lsda = 0, pers = 0;
  void readEH();
  u64 padOf(u64 p) const {
    for (auto &t : tries)
      if (p >= t.a && p < t.b)
        return t.lp;
    return 0;
  }
  void ret();
  void bad(u32 w, const char *why);
  void br(u64 t);
  BasicBlock *bbOf(u64 t);
  void flushFlags(BB &b);
  Value *I(Intrinsic::ID id, ArrayRef<Type *> t, ArrayRef<Value *> a) { return B.CreateIntrinsic(id, t, a); }
  Value *rt(const char *name, Type *r, ArrayRef<Value *> a);
  Value *shiftReg(Value *v, int type, int amt, bool x);
  Value *extReg(int n, int opt, int sh);
  void atomicFence() { B.CreateFence(AtomicOrdering::SequentiallyConsistent); }
};

i64 gprDefs(u32 w);
bool setsFlags(u32 w);
bool usesFlags(u32 w);
