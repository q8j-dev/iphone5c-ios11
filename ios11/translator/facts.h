#pragma once
#include "guest.h"
#include <llvm/IR/Module.h>

struct Facts {
  std::vector<std::pair<u64, u64>> rec;
  Guest &G;
  Facts(Guest &g) : G(g) {}
  void fn(llvm::Function &F);
  void taken(llvm::Value *v, int depth);
  bool save(const char *path);
};

int solve(const char *out, std::vector<const char *> in, const char *dir, std::vector<u64> keep);
