// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "clang/Diagnostics/SymbolExport.h"

#include "clang/Diagnostics/MinimalApi.h"
#include "clang/AST/Attr.h"
#include "clang/AST/DeclCXX.h"
#include "clang/Basic/DiagnosticSema.h"
#include "clang/Basic/SourceManager.h"
#include "clang/Lex/PPCallbacks.h"
#include "clang/Lex/Preprocessor.h"
#include "clang/Sema/Sema.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/SmallVector.h"

#include <mutex>

using namespace clang;

namespace {

// A declaration is out of scope for the symbol-export checks when it comes from
// a system header.
bool isOutOfScope(const SourceManager &SM, SourceLocation Loc) {
  return Loc.isInvalid() || SM.isInSystemHeader(Loc);
}

// Returns true when D carries an explicitly written annotation that exports it
// across a module boundary, as opposed to one propagated implicitly from an
// enclosing declaration. On Windows that annotation is __declspec(dllexport),
// and on other platforms it is non-hidden visibility (from the visibility or
// type_visibility attribute). Hidden visibility is the opposite of an export and
// is never flagged.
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

// Holds the members whose export annotation cannot be judged when their class
// completes, and reports them once the whole translation unit has been seen. The
// state hangs off the Preprocessor as a PPCallbacks so that it is destroyed with
// the translation unit that owns it, which is what keeps concurrent parses (for
// example in clangd) from sharing it. It overrides no callbacks; the base class
// is only how the Preprocessor takes ownership.
class SymbolExportTracker : public PPCallbacks {
public:
  explicit SymbolExportTracker(const Preprocessor &PP);
  ~SymbolExportTracker() override;

  void deferInlineMember(const CXXMethodDecl *MD) { Pending.push_back(MD); }
  void emitPending(Sema &S);

private:
  const Preprocessor &PP;
  llvm::SmallVector<const CXXMethodDecl *, 16> Pending;
};

// The trackers are owned by their Preprocessors, but the checks reach them by
// Sema, and this registry provides that lookup. Only the registry is shared
// across concurrent parses, so only it needs locking.
std::mutex &registryMutex() {
  static std::mutex M;
  return M;
}

llvm::DenseMap<const Preprocessor *, SymbolExportTracker *> &registry() {
  static llvm::DenseMap<const Preprocessor *, SymbolExportTracker *> R;
  return R;
}

SymbolExportTracker::SymbolExportTracker(const Preprocessor &PP) : PP(PP) {
  std::lock_guard<std::mutex> Lock(registryMutex());
  registry()[&PP] = this;
}

SymbolExportTracker::~SymbolExportTracker() {
  std::lock_guard<std::mutex> Lock(registryMutex());
  registry().erase(&PP);
}

SymbolExportTracker *getTracker(Sema &S) {
  std::lock_guard<std::mutex> Lock(registryMutex());
  auto It = registry().find(&S.getPreprocessor());
  return It == registry().end() ? nullptr : It->second;
}

// Returns true when a consumer that includes the file holding DeclLoc also gets
// the body at DefLoc, which is the case when the body's file is that same file or
// one it includes, directly or indirectly. Walking outwards from the body is what
// separates the two: a body in a source file is reached only through the file
// being compiled, which is nothing a consumer includes. Testing the chain rather
// than the file being compiled is what a unity build needs, because there the
// body's source file is itself included by a generated translation unit.
bool isVisibleFromDeclaringFile(const SourceManager &SM, SourceLocation DeclLoc,
                                SourceLocation DefLoc) {
  const FileID DeclFile = SM.getFileID(DeclLoc);
  SourceLocation Loc = DefLoc;
  while (Loc.isValid()) {
    const FileID File = SM.getFileID(Loc);
    if (File == DeclFile)
      return true;
    Loc = SM.getIncludeLoc(File);
  }
  return false;
}

void SymbolExportTracker::emitPending(Sema &S) {
  const SourceManager &SM = S.getSourceManager();
  for (const CXXMethodDecl *MD : Pending) {
    // No definition anywhere in this translation unit means the body is in some
    // other source file, which no consumer of the header sees. The export is
    // what lets them link, so it is needed.
    const FunctionDecl *Def = MD->getDefinition();
    if (!Def)
      continue;
    // A definition the declaring header does not carry is equally invisible: it
    // belongs to a source file, and the export is again the only thing a consumer
    // can link against.
    const SourceLocation DeclLoc = SM.getExpansionLoc(MD->getLocation());
    const SourceLocation DefLoc = SM.getExpansionLoc(Def->getLocation());
    if (!isVisibleFromDeclaringFile(SM, DeclLoc, DefLoc))
      continue;
    // The header carries the definition, so every consumer already has the body
    // and the export adds nothing.
    S.Diag(MD->getLocation(), diag::warn_export_unneeded_member) << MD << 0;
  }
  Pending.clear();
}

// Warns when a member function's export annotation has no benefit. Only an
// out-of-line, non-template member needs one. Inline, pure virtual, and template
// functions do not, and a defaulted or deleted body counts as inline.
void checkExportedMember(Sema &S, const CXXRecordDecl *RD,
                         const CXXMethodDecl *MD) {
  if (!hasExplicitExportAttr(MD))
    return;

  const SourceLocation Loc = MD->getLocation();
  if (isOutOfScope(S.getSourceManager(), Loc))
    return;
  if (S.getDiagnostics().isIgnored(diag::warn_export_unneeded_member, Loc))
    return;

  const bool IsInline = MD->isInlined() || MD->isDefaulted() ||
                        MD->isDeleted() || MD->isPureVirtual();
  const bool ClassIsTemplate = RD->getDescribedClassTemplate() != nullptr;
  const bool MethodIsTemplate = MD->getDescribedFunctionTemplate() != nullptr;
  const bool IsExplicitSpecialization =
      MD->getTemplateSpecializationKind() == TSK_ExplicitSpecialization;

  // An out-of-line, non-template member is the only kind that needs the export.
  if (!IsInline && !ClassIsTemplate &&
      (!MethodIsTemplate || IsExplicitSpecialization))
    return;

  // A pure virtual destructor is defined out of line, and a non-inline member of
  // a template is exported deliberately; leave both alone.
  if (MD->isPureVirtual() && isa<CXXDestructorDecl>(MD))
    return;
  if ((ClassIsTemplate || MethodIsTemplate) && !IsInline)
    return;

  const unsigned Reason = MD->isPureVirtual() ? 1
                          : (ClassIsTemplate || MethodIsTemplate) ? 2
                                                                  : 0;

  // A constructor or destructor of a class that has a vptr is the exception to
  // the whole idea that an inline body makes an export redundant. Such a body
  // stores the class's vptrs, so a consumer that inlines it needs the class's
  // vftable, and a class exported per member never exports one. The annotation is
  // what keeps the body from being inlined into a consumer at all, so removing it
  // does not remove a redundancy, it breaks the link. Measured with MSVC 19.51 on
  // a class with three vptrs: annotated, the consumer calls the imported
  // constructor and references no vftable; unannotated, the consumer is left with
  // one unresolved vftable reference per vptr.
  //
  // Where the body is written does not enter into it, so this is settled here
  // rather than deferred to the end of the translation unit: a body the header
  // carries is one a consumer can inline, and a body in a source file is one it
  // can only link against, and the annotation is needed either way.
  //
  // Templates are not affected: their vftables are emitted, as COMDATs, in every
  // translation unit that instantiates them, so nothing has to be imported.
  if (Reason == 0 &&
      (isa<CXXConstructorDecl>(MD) || isa<CXXDestructorDecl>(MD)) &&
      (RD->isPolymorphic() || RD->getNumVBases() > 0))
    return;

  // Reaching here on the strength of the inline specifier alone says nothing
  // about where the body is: the specifier is written on the declaration, and a
  // declaration with no body in the class may still be defined in a source file,
  // where the export is the only thing a consumer can link against. Hold it
  // until the end of the translation unit, which settles the question. A body
  // written in the class, including a defaulted or deleted one, needs no wait.
  if (Reason == 0 && !MD->isThisDeclarationADefinition()) {
    if (SymbolExportTracker *T = getTracker(S))
      T->deferInlineMember(MD);
    return;
  }

  S.Diag(Loc, diag::warn_export_unneeded_member) << MD << Reason;
}

} // namespace

namespace clang {
namespace unreal {

void registerSymbolExportTracker(Sema &S) {
  // A callback on the Preprocessor costs a virtual call on every preprocessor
  // event, so it is not installed for the overwhelmingly common case of a build
  // that leaves this off. A member deferred with no tracker present is dropped,
  // which errs towards silence rather than towards a warning we cannot justify.
  if (S.getDiagnostics().isIgnored(diag::warn_export_unneeded_member,
                                   SourceLocation()))
    return;
  S.getPreprocessor().addPPCallbacks(
      std::make_unique<SymbolExportTracker>(S.getPreprocessor()));
}

void finishSymbolExportChecks(Sema &S) {
  if (SymbolExportTracker *T = getTracker(S))
    T->emitPending(S);
}

void checkSymbolExport(Sema &S, const CXXRecordDecl *RD) {
  if (!RD || !RD->isThisDeclarationADefinition())
    return;

  const SourceLocation Loc = RD->getLocation();
  if (isOutOfScope(S.getSourceManager(), Loc))
    return;

  // A whole type should not be exported; export the individual members instead.
  // A reflected Unreal type is instead handled by the MinimalAPI check (-Wunreal-engine-minimal-api)
  // when that is enabled, so defer to it rather than report the same type twice.
  const bool MinimalApiActive = !S.getDiagnostics().isIgnored(
      diag::warn_reflected_type_needs_minimal_api, Loc);
  if (hasExplicitExportAttr(RD) &&
      !(MinimalApiActive && isReflectedType(S, RD)) &&
      !S.getDiagnostics().isIgnored(diag::warn_export_entire_type, Loc)) {
    unsigned TagKind = 0;
    if (RD->isUnion())
      TagKind = 2;
    else if (RD->isInterface())
      TagKind = 3;
    else if (RD->isStruct())
      TagKind = 1;
    S.Diag(Loc, diag::warn_export_entire_type) << RD << TagKind;
  }

  for (const CXXMethodDecl *MD : RD->methods())
    checkExportedMember(S, RD, MD);
}

} // namespace unreal
} // namespace clang
