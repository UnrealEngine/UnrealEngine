// Copyright Epic Games, Inc. All Rights Reserved.

#include "clang/Diagnostics/SymbolExport.h"

#include "clang/Diagnostics/MinimalApi.h"
#include "clang/AST/Attr.h"
#include "clang/AST/DeclCXX.h"
#include "clang/Basic/DiagnosticSema.h"
#include "clang/Basic/SourceManager.h"
#include "clang/Sema/Sema.h"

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
  S.Diag(Loc, diag::warn_export_unneeded_member) << MD << Reason;
}

} // namespace

namespace clang {
namespace unreal {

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
