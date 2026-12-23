#include "facts.h"
#include <algorithm>
#include <fcntl.h>
#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/Instructions.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace llvm;

enum { DEMAND, EDGE, SUPPLY, TAKEN, PASS, BODY };
static const u64 ORG = 0x180000000;

static u64 vaOf(Function *F) {
  StringRef n = F->getName();
  u64 v;
  if (!n.consume_front("g_") || n.getAsInteger(16, v))
    return 0;
  return v;
}

static u64 node(u64 va, unsigned i) { return (va - ORG) << 6 | i; }

struct Walk {
  Facts &X;
  Function &F;
  u64 src, self;
  bool dem = false;
  SmallPtrSet<Value *, 16> seen;
  std::set<u64> to;

  static bool low(Value *v) {
    auto *c = dyn_cast<ConstantInt>(v);
    return c && c->isZero();
  }

  void aggregate(Value *v, unsigned idx) {
    for (auto &U : v->uses()) {
      auto *u = U.getUser();
      if (isa<ReturnInst>(u))
        to.insert(node(self, 27 + idx));
      else if (auto *i = dyn_cast<InsertValueInst>(u)) {
        if (U.getOperandNo() == 0 && i->getIndices()[0] != idx && seen.insert(i).second)
          aggregate(i, idx);
      } else if (isa<PHINode>(u)) {
        if (seen.insert(u).second)
          aggregate(u, idx);
      } else if (auto *e = dyn_cast<ExtractValueInst>(u)) {
        if (e->getIndices()[0] == idx && seen.insert(e).second)
          go(e);
      } else
        dem = true;
    }
  }

  void go(Value *v) {
    for (auto &U : v->uses()) {
      if (dem)
        return;
      auto *u = U.getUser();
      if (isa<PHINode>(u) || isa<FreezeInst>(u) || (isa<SelectInst>(u) && U.getOperandNo())) {
        if (seen.insert(u).second)
          go(u);
      } else if (auto *e = dyn_cast<ExtractElementInst>(u)) {
        if (!low(e->getIndexOperand()) || !e->getType()->isIntegerTy(64))
          dem = true;
        else if (seen.insert(u).second)
          go(u);
      } else if (auto *i = dyn_cast<InsertElementInst>(u)) {
        if (!isa<UndefValue>(i->getOperand(0)) || U.getOperandNo() != 1 || !low(i->getOperand(2)))
          dem = true;
        else if (seen.insert(u).second)
          go(u);
      } else if (auto *i = dyn_cast<InsertValueInst>(u)) {
        if (seen.insert(u).second)
          aggregate(i, i->getIndices()[0]);
      } else if (auto *c = dyn_cast<CallBase>(u)) {
        auto *f = c->getCalledFunction();
        u64 t = f && c->isArgOperand(&U) ? vaOf(f) : 0;
        if (!t || X.G.msgs.count(t))
          dem = true;
        else
          to.insert(node(t, c->getArgOperandNo(&U)));
      } else
        dem = true;
    }
  }

  void done() {
    if (dem)
      X.rec.push_back({(u64)DEMAND << 60 | src, 0});
    else
      for (u64 t : to)
        X.rec.push_back({(u64)EDGE << 60 | src, t});
  }
};

static bool supplied(Value *v, Function &F, u64 to, Facts &X, SmallPtrSet<Value *, 16> &seen) {
  if (!seen.insert(v).second || isa<UndefValue>(v))
    return false;
  if (auto *a = dyn_cast<Argument>(v)) {
    X.rec.push_back({(u64)PASS << 60 | node(vaOf(&F), a->getArgNo()), to});
    return false;
  }
  if (auto *p = dyn_cast<PHINode>(v)) {
    for (auto &x : p->incoming_values())
      if (supplied(x, F, to, X, seen))
        return true;
    return false;
  }
  if (auto *s = dyn_cast<SelectInst>(v))
    return supplied(s->getTrueValue(), F, to, X, seen) || supplied(s->getFalseValue(), F, to, X, seen);
  if (auto *z = dyn_cast<FreezeInst>(v))
    return supplied(z->getOperand(0), F, to, X, seen);
  if (auto *i = dyn_cast<InsertElementInst>(v))
    if (isa<UndefValue>(i->getOperand(0)))
      if (auto *e = dyn_cast<ExtractElementInst>(i->getOperand(1)))
        return supplied(e->getVectorOperand(), F, to, X, seen);
  return true;
}

void Facts::fn(Function &F) {
  u64 va = vaOf(&F);
  rec.push_back({(u64)BODY << 60 | node(va, 0), 0});
  for (auto &A : F.args()) {
    Walk w{*this, F, node(va, A.getArgNo()), va};
    w.go(&A);
    w.done();
  }
  for (auto &B : F)
    for (auto &I : B) {
      auto *c = dyn_cast<CallBase>(&I);
      for (auto &U : I.operands())
        if (!c || !c->isCallee(&U))
          taken(U.get(), 0);
      auto *f = c ? c->getCalledFunction() : nullptr;
      u64 t = f ? vaOf(f) : 0;
      if (!t || G.msgs.count(t))
        continue;
      for (unsigned i = 0; i < 8; i++) {
        Walk w{*this, F, node(t, 27 + i), va};
        w.aggregate(c, i);
        w.done();
      }
      for (unsigned i = 0; i < 27; i++) {
        SmallPtrSet<Value *, 16> seen;
        if (supplied(c->getArgOperand(i), F, node(t, i), *this, seen))
          rec.push_back({(u64)SUPPLY << 60 | node(t, i), 0});
      }
    }
}

void Facts::taken(Value *v, int depth) {
  if (auto *f = dyn_cast<Function>(v)) {
    if (u64 t = vaOf(f))
      rec.push_back({(u64)TAKEN << 60 | node(t, 0), 0});
  } else if (isa<Constant>(v) && depth < 6)
    for (auto &o : cast<Constant>(v)->operands())
      taken(o, depth + 1);
}

bool Facts::save(const char *path) {
  std::sort(rec.begin(), rec.end());
  rec.erase(std::unique(rec.begin(), rec.end()), rec.end());
  FILE *f = fopen(path, "wb");
  if (!f)
    return false;
  fwrite(rec.data(), 16, rec.size(), f);
  fclose(f);
  return true;
}

template <class T> static std::vector<T> slurp(const std::string &p) {
  std::vector<T> v;
  FILE *f = fopen(p.c_str(), "rb");
  if (!f)
    return v;
  fseek(f, 0, SEEK_END);
  v.resize(ftell(f) / sizeof(T));
  rewind(f);
  fread(v.data(), sizeof(T), v.size(), f);
  fclose(f);
  return v;
}

int solve(const char *out, std::vector<const char *> in, const char *dir, std::vector<u64> keep) {
  std::vector<std::pair<u64, u64>> r;
  for (auto *p : in) {
    auto x = slurp<std::pair<u64, u64>>(p);
    r.insert(r.end(), x.begin(), x.end());
  }
  const u64 M = (1ull << 60) - 1;
  std::vector<u64> fns;
  for (auto &x : r) {
    fns.push_back((x.first & M) >> 6);
    if (x.first >> 60 == EDGE || x.first >> 60 == PASS)
      fns.push_back(x.second >> 6);
  }
  std::sort(fns.begin(), fns.end());
  fns.erase(std::unique(fns.begin(), fns.end()), fns.end());
  auto id = [&](u64 v) -> i64 {
    auto i = std::lower_bound(fns.begin(), fns.end(), v);
    return i != fns.end() && *i == v ? i - fns.begin() : -1;
  };
  auto dense = [&](u64 n) { return (u64)id(n >> 6) << 6 | (n & 63); };
  const u64 IN = (1ull << 27) - 1, RET = 255ull << 27;
  size_t N = fns.size();
  std::vector<u64> dem(N), sup(N), called(N), body(N);
  std::vector<std::pair<u64, u64>> back, fwd;
  for (auto &x : r) {
    u64 k = x.first >> 60, a = dense(x.first & M);
    if (k == DEMAND)
      dem[a >> 6] |= 1ull << (a & 63);
    else if (k == SUPPLY) {
      sup[a >> 6] |= 1ull << (a & 63);
      called[a >> 6] = 1;
    } else if (k == TAKEN) {
      sup[a >> 6] |= IN;
      dem[a >> 6] |= RET;
    } else if (k == BODY)
      body[a >> 6] = 1;
    else if (k == EDGE)
      back.push_back({dense(x.second), a});
    else {
      u64 b = dense(x.second);
      fwd.push_back({a, b});
      called[b >> 6] = 1;
    }
  }
  std::string d = dir;
  for (u64 v : slurp<u64>(d + "/dataptrs.bin")) {
    i64 i = v >= ORG ? id(v - ORG) : -1;
    if (i >= 0) {
      sup[i] |= IN;
      dem[i] |= RET;
    }
  }
  for (u64 v : slurp<u64>(d + "/exports.bin")) {
    i64 i = v >= ORG ? id(v - ORG) : -1;
    if (i >= 0)
      dem[i] |= RET;
  }
  for (auto *p : {"/imps.bin", "/testimps.bin"})
    for (auto &s : slurp<Sig>(d + p)) {
      i64 i = s.va >= ORG ? id(s.va - ORG) : -1;
      if (i >= 0) {
        sup[i] |= s.in;
        dem[i] |= (u64)s.ret << 27;
        called[i] = 1;
      }
    }
  for (u64 v : keep) {
    i64 i = id(v - ORG);
    if (i >= 0) {
      sup[i] |= IN;
      dem[i] |= RET;
    }
  }
  for (size_t i = 0; i < N; i++)
    if (!called[i]) {
      sup[i] |= IN;
      dem[i] |= RET;
    }
  for (size_t i = 0; i < N; i++)
    if (!body[i])
      dem[i] |= IN;
  auto flood = [&](std::vector<std::pair<u64, u64>> &e, std::vector<u64> &s) {
    std::sort(e.begin(), e.end());
    std::vector<u64> w;
    for (size_t i = 0; i < N; i++)
      for (u64 b = s[i]; b; b &= b - 1)
        w.push_back(i << 6 | __builtin_ctzll(b));
    while (!w.empty()) {
      u64 n = w.back();
      w.pop_back();
      for (auto i = std::lower_bound(e.begin(), e.end(), std::make_pair(n, 0ull)); i != e.end() && i->first == n; ++i) {
        u64 t = i->second, b = 1ull << (t & 63);
        if (!(s[t >> 6] & b)) {
          s[t >> 6] |= b;
          w.push_back(t);
        }
      }
    }
  };
  flood(back, dem);
  flood(fwd, sup);
  std::vector<Sig> o;
  u64 a = 0, b = 0;
  for (size_t i = 0; i < N; i++) {
    if (!body[i])
      continue;
    o.push_back({fns[i] + ORG, (u32)(dem[i] & sup[i] & IN), (u32)(dem[i] >> 27)});
    a += __builtin_popcountll(dem[i] & sup[i] & IN);
    b += __builtin_popcountll(dem[i] >> 27);
  }
  FILE *f = fopen(out, "wb");
  fwrite(o.data(), sizeof(Sig), o.size(), f);
  fclose(f);
  double n = o.size() ? o.size() : 1;
  printf("functions %zu arguments kept %.1f of 27, results kept %.1f of 8\n", o.size(), a / n, b / n);
  return 0;
}
