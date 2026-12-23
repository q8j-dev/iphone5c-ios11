#include "facts.h"
#include "lift.h"
#include <fstream>
#include <llvm/Analysis/CGSCCPassManager.h>
#include <llvm/IR/LegacyPassManager.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/Signals.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetMachine.h>
#include <llvm/Target/TargetOptions.h>
#include <llvm/Transforms/Scalar/ADCE.h>
#include <llvm/Transforms/Scalar/SROA.h>
#include <llvm/Transforms/Utils/Local.h>
#include <llvm/Transforms/Scalar/SimplifyCFG.h>
#include <llvm/Transforms/InstCombine/InstCombine.h>

static u64 countHi(Module &M) {
  u64 n = 0;
  for (auto &F : M)
    for (auto &B : F)
      for (auto &I : B)
        n += I.getName().starts_with("xh");
  return n;
}

static u64 killDeadArgs(Module &M) {
  u64 n = 0;
  bool ch = true;
  while (ch) {
    ch = false;
    SmallVector<WeakTrackingVH, 16> dead0;
    for (auto &F : M) {
      if (F.empty() || F.arg_size() != 27)
        continue;
      for (auto &A : F.args()) {
        bool dead = true;
        for (auto &U : A.uses()) {
          auto *c = dyn_cast<CallBase>(U.getUser());
          if (!c || c->getCalledFunction() != &F || !c->isArgOperand(&U) || c->getArgOperandNo(&U) != A.getArgNo()) {
            dead = false;
            break;
          }
        }
        if (!dead)
          continue;
        for (auto *U : F.users()) {
          auto *c = dyn_cast<CallBase>(U);
          if (!c || c->getCalledFunction() != &F)
            continue;
          Value *v = c->getArgOperand(A.getArgNo());
          if (isa<UndefValue>(v))
            continue;
          c->setArgOperand(A.getArgNo(), PoisonValue::get(v->getType()));
          n++;
          ch = true;
          if (auto *I = dyn_cast<Instruction>(v))
            dead0.push_back(I);
        }
      }
    }
    RecursivelyDeleteTriviallyDeadInstructionsPermissive(dead0);
  }
  return n;
}

int main(int argc, char **argv) {
  sys::PrintStackTraceOnErrorSignal(argv[0]);
  const char *job = nullptr, *out = nullptr, *ll = nullptr;
  int lvl = 2, part = 0, parts = 1;
  bool dry = false;
  std::set<u64> only, skip;
  bool elf = false;
  const char *facts = nullptr, *solveTo = nullptr, *live = nullptr, *dir = "../build";
  std::vector<const char *> in;
  std::vector<u64> keep;
  u64 least = 0;
  const char *hash = nullptr, *data = nullptr;
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    if (a == "-o")
      out = argv[++i];
    else if (a == "-ll")
      ll = argv[++i];
    else if (a == "-dry")
      dry = true;
    else if (a == "-data")
      data = argv[++i];
    else if (a == "-facts")
      facts = argv[++i];
    else if (a == "-solve")
      solveTo = argv[++i];
    else if (a == "-live")
      live = argv[++i];
    else if (a == "-dir")
      dir = argv[++i];
    else if (a == "-min")
      least = strtoull(argv[++i], nullptr, 16);
    else if (a == "-keep")
      keep.push_back(strtoull(argv[++i], nullptr, 16));
    else if (a == "-elf")
      elf = true;
    else if (a == "-skip")
      skip.insert(strtoull(argv[++i], nullptr, 16));
    else if (a == "-Os")
      lvl = 1;
    else if (a == "-part") {
      part = atoi(argv[++i]);
      parts = atoi(argv[++i]);
    } else if (a == "-hash")
      hash = argv[++i];
    else if (a == "-list") {
      std::ifstream f(argv[++i]);
      std::string x;
      while (f >> x)
        only.insert(strtoull(x.c_str(), nullptr, 16));
    } else if (a == "-only")
      only.insert(strtoull(argv[++i], nullptr, 16));
    else
      in.push_back(job = argv[i]);
  }
  if (solveTo)
    return solve(solveTo, in, dir, keep);
  Guest G;
  if (!job || !G.load(job)) {
    fprintf(stderr, "bad job\n");
    return 1;
  }
  if (facts || live)
    Guest::table(std::string(dir) + "/sels.bin", G.sels);
  if (live && !Guest::table(live, G.live)) {
    fprintf(stderr, "no live table\n");
    return 1;
  }
  LLVMInitializeARMTargetInfo();
  LLVMInitializeARMTarget();
  LLVMInitializeARMTargetMC();
  LLVMInitializeARMAsmPrinter();
  LLVMInitializeARMAsmParser();
  std::string err;
  Triple tr(elf ? "thumbv7s-apple-ios10.3.0-eabihfelf" : "thumbv7s-apple-ios10.3.0");
  auto *T = TargetRegistry::lookupTarget(tr, err);
  TargetOptions to;
  to.FloatABIType = FloatABI::Hard;
  if (elf)
    to.ExceptionModel = ExceptionHandling::ARM;
  to.AllowFPOpFusion = FPOpFusion::Standard;
  auto *TM = T->createTargetMachine(tr, "swift", "", to, Reloc::Static, std::nullopt, CodeGenOptLevel::Default);
  LLVMContext C;
  Module M("x", C);
  M.setTargetTriple(tr);
  M.setDataLayout(TM->createDataLayout());
  Stats S;
  std::set<u64> extra;
  Lifter L(G, M, S, extra);
  L.prune = facts || live;
  L.wantData = data;
  Facts X(G);
  PassBuilder FB(TM);
  FunctionAnalysisManager FA;
  LoopAnalysisManager FL;
  CGSCCAnalysisManager FC;
  ModuleAnalysisManager FM;
  FB.registerFunctionAnalyses(FA);
  FB.registerModuleAnalyses(FM);
  FB.registerCGSCCAnalyses(FC);
  FB.registerLoopAnalyses(FL);
  FB.crossRegisterProxies(FL, FA, FC, FM);
  auto harvest = [&](u64 va) {
    Function *F = L.decl(va);
    if (F->empty())
      return;
    SROAPass(SROAOptions::PreserveCFG).run(*F, FA);
    FA.invalidate(*F, PreservedAnalyses::none());
    ADCEPass().run(*F, FA);
    FA.clear(*F, F->getName());
    X.fn(*F);
    F->deleteBody();
  };
  size_t n = 0;
  for (auto &f : G.fns) {
    if ((only.size() && !only.count(f.first)) || (int)(n++ % parts) != part || skip.count(f.first) || f.first < least || (!facts && G.special.count(f.first)))
      continue;
    L.run(f.first, G.fnEnd[f.first]);
    if (data)
      L.decl(f.first)->deleteBody();
    if (facts)
      harvest(f.first);
  }
  if (data) {
    std::ofstream o(data);
    o << std::hex;
    for (auto &x : S.data)
      o << "data " << x.first << " " << x.second << "\n";
    for (auto &x : S.badin)
      o << "bad " << x.first << " " << x.second << "\n";
    return 0;
  }
  std::set<u64> doneX;
  while (extra.size() > doneX.size()) {
    std::set<u64> now = extra;
    for (u64 x : now) {
      if (!doneX.insert(x).second)
        continue;
      auto it = G.fnEnd.upper_bound(x);
      if (it == G.fnEnd.begin())
        continue;
      --it;
      if (x < it->second)
        L.run(x, it->second);
      if (!facts && (parts > 1 || only.size()))
        L.decl(x)->setLinkage(GlobalValue::InternalLinkage);
      if (facts)
        harvest(x);
    }
  }
  if (facts) {
    if (S.badfns || !X.save(facts))
      return 1;
    fprintf(stderr, "facts %zu from %llu functions\n", X.rec.size(), S.fns);
    return 0;
  }
  fprintf(stderr, "functions %llu blocks %llu instructions %llu unhandled %llu bad functions %llu tables %llu bounded %llu unresolved %llu mid-function calls %llu dynamic sp %llu\n", S.fns, S.blocks, S.insns, S.bad, S.badfns, S.tables, S.bounded, S.unresolved, S.midcalls, S.dynsp);
  std::vector<std::pair<u64, u32>> mw;
  for (auto &x : S.missw)
    mw.push_back({x.second, x.first});
  std::sort(mw.rbegin(), mw.rend());
  for (size_t i = 0; i < mw.size() && i < 60; i++)
    fprintf(stderr, "miss %08x %llu\n", mw[i].second, mw[i].first);
  if (hash) {
    std::ofstream o(hash);
    for (auto &F : M) {
      if (F.empty() || !F.getName().starts_with("g_"))
        continue;
      std::string t, u;
      raw_string_ostream r(t);
      F.print(r);
      r.flush();
      for (size_t i = 0; i < t.size(); i++) {
        if (t[i] == '#' || !t.compare(i, 4, "@ehs"))
          while (i < t.size() && !isspace(t[i]) && t[i] != ',')
            i++;
        if (i < t.size())
          u += t[i];
      }
      o << F.getName().str() << " " << std::hash<std::string>()(u) << "\n";
    }
  }
  if (dry)
    return 0;
  if (S.badfns)
    return 1;
  LoopAnalysisManager LAM;
  FunctionAnalysisManager FAM;
  CGSCCAnalysisManager CAM;
  ModuleAnalysisManager MAM;
  PipelineTuningOptions pt;
  pt.LoopUnrolling = false;
  pt.LoopVectorization = false;
  pt.SLPVectorization = false;
  pt.LoopInterleaving = false;
  PassBuilder PB(TM, pt);
  PB.registerModuleAnalyses(MAM);
  PB.registerCGSCCAnalyses(CAM);
  PB.registerFunctionAnalyses(FAM);
  PB.registerLoopAnalyses(LAM);
  PB.crossRegisterProxies(LAM, FAM, CAM, MAM);
  u64 hi0 = countHi(M);
  {
    ModulePassManager P;
    FunctionPassManager F;
    F.addPass(SROAPass(SROAOptions::ModifyCFG));
    F.addPass(ADCEPass());
    F.addPass(SROAPass(SROAOptions::ModifyCFG));
    F.addPass(ADCEPass());
    P.addPass(createModuleToFunctionPassAdaptor(std::move(F)));
    P.run(M, MAM);
    MAM.clear();
    FAM.clear();
  }
  u64 k = killDeadArgs(M);
  {
    ModulePassManager P;
    FunctionPassManager F;
    F.addPass(ADCEPass());
    P.addPass(createModuleToFunctionPassAdaptor(std::move(F)));
    P.run(M, MAM);
  }
  u64 hi1 = countHi(M);
  fprintf(stderr, "high halves made %llu kept %llu narrowed %.1f%% dead arguments %llu\n", hi0, hi1, hi0 ? 100.0 * (hi0 - hi1) / hi0 : 0.0, k);
  auto P = PB.buildPerModuleDefaultPipeline(lvl == 1 ? OptimizationLevel::O2 : OptimizationLevel::O2);
  if (lvl == 1)
    for (auto &F : M)
      if (!F.empty())
        F.addFnAttr(Attribute::OptimizeForSize);
  P.run(M, MAM);
  if (ll) {
    std::error_code ec;
    raw_fd_ostream o(ll, ec);
    M.print(o, nullptr);
  }
  if (out) {
    std::error_code ec;
    raw_fd_ostream o(out, ec);
    legacy::PassManager pm;
    TM->addPassesToEmitFile(pm, o, nullptr, CodeGenFileType::ObjectFile);
    pm.run(M);
  }
  return 0;
}
