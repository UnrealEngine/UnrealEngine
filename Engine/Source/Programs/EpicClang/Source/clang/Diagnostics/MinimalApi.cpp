// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "clang/Diagnostics/MinimalApi.h"

#include "clang/AST/Attr.h"
#include "clang/AST/DeclCXX.h"
#include "clang/Basic/DiagnosticSema.h"
#include "clang/Basic/SourceManager.h"
#include "clang/Lex/MacroArgs.h"
#include "clang/Lex/PPCallbacks.h"
#include "clang/Lex/Preprocessor.h"
#include "clang/Sema/Sema.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/SmallVector.h"

#include <mutex>

using namespace clang;

namespace {

// Records whether one record is a reflected type and whether it carries the
// MinimalAPI specifier.
struct ReflectionInfo {
  bool IsReflected = false;
  bool HasMinimalApi = false;
};

// Preprocessor callback that captures every UCLASS, USTRUCT, and UINTERFACE
// macro expansion, together with whether its argument list contains MinimalAPI,
// keyed by source location. A record is a reflected type when one of these
// captures sits immediately before its definition, and that capture also records
// whether the type is MinimalAPI. The specifier never survives macro expansion
// into the AST, which is why it must be gathered here.
class MinimalApiTracker : public PPCallbacks {
public:
  explicit MinimalApiTracker(const Preprocessor &PP);
  ~MinimalApiTracker() override;

  void MacroExpands(const Token &MacroNameTok, const MacroDefinition &,
                    SourceRange Range, const MacroArgs *Args) override;

  // Matches RD to the nearest preceding reflection macro in the same file,
  // consuming it so a later record cannot match the same macro. The result is
  // memoized, so repeated queries for the same record are stable and cheap.
  ReflectionInfo lookup(const CXXRecordDecl *RD, const SourceManager &SM);

private:
  struct Capture {
    unsigned Offset;
    bool HasMinimalApi;
    bool Consumed;
  };

  const Preprocessor &PP;
  llvm::DenseMap<FileID, llvm::SmallVector<Capture, 8>> CapturesByFile;
  llvm::DenseMap<const CXXRecordDecl *, ReflectionInfo> Memo;
};

// The trackers are owned by their Preprocessors (as PPCallbacks), but the Sema
// checks need to reach them by Preprocessor, and this registry provides that
// lookup. A translation unit's own captures are only touched from that unit's
// thread, so only the registry itself, which is shared across concurrent parses
// (for example in clangd), needs locking.
std::mutex &registryMutex() {
  static std::mutex M;
  return M;
}

llvm::DenseMap<const Preprocessor *, MinimalApiTracker *> &registry() {
  static llvm::DenseMap<const Preprocessor *, MinimalApiTracker *> R;
  return R;
}

MinimalApiTracker::MinimalApiTracker(const Preprocessor &PP) : PP(PP) {
  std::lock_guard<std::mutex> Lock(registryMutex());
  registry()[&PP] = this;
}

MinimalApiTracker::~MinimalApiTracker() {
  std::lock_guard<std::mutex> Lock(registryMutex());
  registry().erase(&PP);
}

MinimalApiTracker *getTracker(Sema &S) {
  std::lock_guard<std::mutex> Lock(registryMutex());
  auto It = registry().find(&S.getPreprocessor());
  return It == registry().end() ? nullptr : It->second;
}

bool isReflectionMacro(const IdentifierInfo *II) {
  if (!II)
    return false;
  StringRef Name = II->getName();
  return Name == "UCLASS" || Name == "USTRUCT" || Name == "UINTERFACE";
}

bool argsContainMinimalApi(const MacroArgs *Args) {
  if (!Args)
    return false;
  for (unsigned I = 0, N = Args->getNumMacroArguments(); I < N; ++I)
    for (const Token *T = Args->getUnexpArgument(I); T && T->isNot(tok::eof);
         ++T)
      if (T->is(tok::identifier) && T->getIdentifierInfo() &&
          T->getIdentifierInfo()->getName() == "MinimalAPI")
        return true;
  return false;
}

// Returns true when a record lexically enclosing RD also begins after Offset in
// FID. A reflection macro sits immediately before the record it decorates, so an
// enclosing record that also follows the macro is nearer to it than RD is, which
// makes that record the macro's subject rather than RD.
bool hasEnclosingRecordAfter(const CXXRecordDecl *RD, FileID FID,
                             unsigned Offset, const SourceManager &SM) {
  for (const DeclContext *DC = RD->getLexicalParent(); DC;
       DC = DC->getLexicalParent()) {
    const auto *Outer = dyn_cast<CXXRecordDecl>(DC);
    if (!Outer)
      continue;
    auto [OuterFID, OuterOffset] =
        SM.getDecomposedExpansionLoc(Outer->getBeginLoc());
    if (OuterFID == FID && OuterOffset > Offset)
      return true;
  }
  return false;
}

// Returns true when D carries an explicitly written annotation that exports it
// across a module boundary (__declspec(dllexport) on Windows, or non-hidden
// visibility on other platforms). This mirrors the helper in SymbolExport.cpp and
// is kept local so this check stays self-contained.
bool hasExplicitExportAttr(const Decl *D) {
  if (const auto *E = D->getAttr<DLLExportAttr>();
      E && !E->isImplicit() && !E->isInherited())
    return true;
  if (const auto *V = D->getAttr<VisibilityAttr>();
      V && !V->isImplicit() && !V->isInherited() &&
      V->getVisibility() != VisibilityAttr::Hidden)
    return true;
  if (const auto *T = D->getAttr<TypeVisibilityAttr>();
      T && !T->isImplicit() && !T->isInherited() &&
      T->getVisibility() != TypeVisibilityAttr::Hidden)
    return true;
  return false;
}

} // namespace

void MinimalApiTracker::MacroExpands(const Token &MacroNameTok,
                                     const MacroDefinition &, SourceRange Range,
                                     const MacroArgs *Args) {
  if (!isReflectionMacro(MacroNameTok.getIdentifierInfo()))
    return;

  const SourceManager &SM = PP.getSourceManager();
  auto [FID, Offset] = SM.getDecomposedExpansionLoc(Range.getBegin());
  if (FID.isInvalid())
    return;

  CapturesByFile[FID].push_back(
      {Offset, argsContainMinimalApi(Args), /*Consumed=*/false});
}

ReflectionInfo MinimalApiTracker::lookup(const CXXRecordDecl *RD,
                                         const SourceManager &SM) {
  if (auto It = Memo.find(RD); It != Memo.end())
    return It->second;

  ReflectionInfo Info;
  auto [FID, Offset] = SM.getDecomposedExpansionLoc(RD->getBeginLoc());
  if (auto It = CapturesByFile.find(FID); It != CapturesByFile.end()) {
    // Captures are appended in lex order, so the last unconsumed one before the
    // record is the reflection macro that decorates it.
    Capture *Best = nullptr;
    for (Capture &C : It->second)
      if (!C.Consumed && C.Offset < Offset)
        Best = &C;
    // Records are looked up as each one completes, and a nested record completes
    // before the record enclosing it. Without this guard the nested record would
    // claim, and consume, the macro belonging to its enclosing record, leaving
    // the enclosing record looking unreflected.
    if (Best && hasEnclosingRecordAfter(RD, FID, Best->Offset, SM))
      Best = nullptr;
    if (Best) {
      Best->Consumed = true;
      Info = {/*IsReflected=*/true, Best->HasMinimalApi};
    }
  }

  Memo[RD] = Info;
  return Info;
}

void clang::unreal::registerMinimalApiTracker(Sema &S) {
  if (S.getDiagnostics().isIgnored(diag::warn_reflected_type_needs_minimal_api,
                                   SourceLocation()))
    return;
  S.getPreprocessor().addPPCallbacks(
      std::make_unique<MinimalApiTracker>(S.getPreprocessor()));
}

bool clang::unreal::isReflectedType(Sema &S, const CXXRecordDecl *RD) {
  if (!RD || !RD->isThisDeclarationADefinition())
    return false;
  MinimalApiTracker *T = getTracker(S);
  return T && T->lookup(RD, S.getSourceManager()).IsReflected;
}

void clang::unreal::checkMinimalApi(Sema &S, const CXXRecordDecl *RD) {
  if (!RD || !RD->isThisDeclarationADefinition())
    return;

  const SourceLocation Loc = RD->getLocation();
  if (Loc.isInvalid() || S.getSourceManager().isInSystemHeader(Loc))
    return;
  if (S.getDiagnostics().isIgnored(diag::warn_reflected_type_needs_minimal_api,
                                   Loc))
    return;

  MinimalApiTracker *T = getTracker(S);
  if (!T)
    return;

  const ReflectionInfo Info = T->lookup(RD, S.getSourceManager());
  if (!Info.IsReflected || Info.HasMinimalApi)
    return;

  // Only an exported reflected type is over-exported; a private one is fine.
  if (!hasExplicitExportAttr(RD))
    return;

  S.Diag(Loc, diag::warn_reflected_type_needs_minimal_api) << RD;
}
