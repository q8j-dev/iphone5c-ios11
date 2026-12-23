#include "guest.h"
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

bool Guest::table(const std::string &path, std::vector<Sig> &v) {
  FILE *f = fopen(path.c_str(), "rb");
  if (!f)
    return false;
  fseek(f, 0, SEEK_END);
  v.resize(ftell(f) / sizeof(Sig));
  rewind(f);
  fread(v.data(), sizeof(Sig), v.size(), f);
  fclose(f);
  return true;
}

const Sig *Guest::find(const std::vector<Sig> &v, u64 va) {
  size_t a = 0, b = v.size();
  while (a < b) {
    size_t m = (a + b) / 2;
    if (v[m].va < va)
      a = m + 1;
    else
      b = m;
  }
  return a < v.size() && v[a].va == va ? &v[a] : nullptr;
}

bool Guest::load(const char *job) {
  std::ifstream f(job);
  std::string line;
  std::map<std::string, const uint8_t *> maps;
  while (std::getline(f, line)) {
    std::istringstream s(line);
    std::string k;
    s >> k;
    if (k == "delta") {
      s >> std::hex >> delta;
    } else if (k == "seg") {
      u64 va, n, o;
      std::string p;
      s >> std::hex >> va >> n >> o >> p;
      if (!maps.count(p)) {
        int fd = open(p.c_str(), O_RDONLY);
        struct stat st;
        if (fd < 0 || fstat(fd, &st))
          return false;
        maps[p] = (const uint8_t *)mmap(nullptr, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
        close(fd);
      }
      segs.push_back({va, n, maps[p] + o});
    } else if (k == "fn") {
      u64 a, e;
      std::string n;
      s >> std::hex >> a >> e >> n;
      fns[a] = n;
      fnEnd[a] = e;
      known.insert(a);
    } else if (k == "code") {
      u64 a;
      s >> std::hex >> a;
      known.insert(a);
    } else if (k == "stub") {
      u64 a, t;
      s >> std::hex >> a >> t;
      stubs[a] = t;
    } else if (k == "ptr") {
      u64 a, t;
      s >> std::hex >> a >> t;
      ptrs[a] = t;
    } else if (k == "selref") {
      u64 a, m;
      s >> std::hex >> a >> m;
      selref[a] = m;
    } else if (k == "eh") {
      u64 a, l, q;
      s >> std::hex >> a >> l >> q;
      eh[a] = {l, q};
    } else if (k == "msg") {
      u64 a;
      s >> std::hex >> a;
      msgs.insert(a);
    } else if (k == "special") {
      u64 a;
      std::string n;
      s >> std::hex >> a >> n;
      special[a] = n;
    }
  }
  return !fns.empty();
}

bool logicalImm(bool is64, u32 n, u32 immr, u32 imms, u64 &out) {
  int len = -1;
  u32 v = n << 6 | (~imms & 0x3F);
  for (int i = 6; i >= 0; i--)
    if (v >> i & 1) {
      len = i;
      break;
    }
  if (len < 1)
    return false;
  u32 size = 1u << len;
  if (!is64 && size == 64)
    return false;
  u32 S = imms & (size - 1), R = immr & (size - 1);
  if (S == size - 1)
    return false;
  u64 m = S == 63 ? ~0ull : (1ull << (S + 1)) - 1;
  u64 mask = size == 64 ? ~0ull : (1ull << size) - 1;
  if (R)
    m = ((m >> R) | (m << (size - R))) & mask;
  for (u32 i = size; i < 64; i *= 2)
    m |= m << i;
  out = is64 ? m : m & 0xFFFFFFFF;
  return true;
}

u64 simdImm(u32 op, u32 cmode, u32 b, bool &bad) {
  bad = false;
  u64 v = b;
  auto rep32 = [](u64 x) { return x | x << 32; };
  auto rep16 = [](u64 x) { return x | x << 16 | x << 32 | x << 48; };
  switch (cmode >> 1) {
  case 0: case 1: case 2: case 3:
    return rep32(v << (8 * (cmode >> 1)));
  case 4: return rep16(v);
  case 5: return rep16(v << 8);
  case 6: return rep32(cmode & 1 ? v << 16 | 0xFFFF : v << 8 | 0xFF);
  }
  if (cmode == 14) {
    if (!op)
      return v * 0x0101010101010101ull;
    u64 r = 0;
    for (int i = 0; i < 8; i++)
      if (b >> i & 1)
        r |= 0xFFull << (8 * i);
    return r;
  }
  u64 a = b >> 7 & 1, bb = b >> 6 & 1, cd = b & 0x3F;
  if (!op)
    return rep32(a << 31 | (bb ^ 1) << 30 | (bb ? 0x1Full : 0) << 25 | cd << 19);
  return a << 63 | (bb ^ 1) << 62 | (bb ? 0xFFull : 0) << 54 | cd << 48;
}
