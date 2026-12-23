#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

typedef uint32_t u32;
typedef uint64_t u64;
typedef int64_t i64;

struct Seg {
  u64 va, size;
  const uint8_t *p;
};

struct Sig {
  u64 va;
  u32 in, ret;
};

struct Guest {
  std::vector<Seg> segs;
  std::map<u64, std::string> fns;
  std::map<u64, u64> fnEnd;
  std::set<u64> known;
  std::unordered_map<u64, u64> stubs;
  std::unordered_map<u64, u64> ptrs;
  std::unordered_map<u64, std::string> special;
  std::unordered_map<u64, u32> selref;
  std::set<u64> msgs;
  std::unordered_map<u64, std::pair<u64, u64>> eh;
  std::vector<Sig> sels, live;
  u64 delta = 0;
  static bool table(const std::string &path, std::vector<Sig> &v);
  static const Sig *find(const std::vector<Sig> &v, u64 va);
  u32 liveIn(u64 va) const {
    auto *s = find(live, va);
    return s ? s->in : ~0u;
  }
  u32 liveRet(u64 va) const {
    auto *s = find(live, va);
    return s ? s->ret : ~0u;
  }
  bool load(const char *job);
  const uint8_t *at(u64 va, u64 n) const {
    for (auto &s : segs)
      if (va >= s.va && va + n <= s.va + s.size)
        return s.p + (va - s.va);
    return nullptr;
  }
  bool word(u64 va, u32 &w) const {
    auto p = at(va, 4);
    if (!p)
      return false;
    memcpy(&w, p, 4);
    return true;
  }
};

inline u32 bits(u32 w, int hi, int lo) { return (w >> lo) & ((1ull << (hi - lo + 1)) - 1); }
inline u32 bit(u32 w, int n) { return (w >> n) & 1; }
inline i64 sx(u64 v, int n) { return (i64)(v << (64 - n)) >> (64 - n); }
bool logicalImm(bool is64, u32 n, u32 immr, u32 imms, u64 &out);
u64 simdImm(u32 op, u32 cmode, u32 imm8, bool &bad);
