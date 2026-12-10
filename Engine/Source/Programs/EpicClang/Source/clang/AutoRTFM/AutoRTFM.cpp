// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM.h"
#include "AutoRTFM/Constants.h"
#include "ModeResolution.h"
#include "ModuleDefaults.h"
#include "clang/AST/ASTContext.h"
#include "clang/AST/ASTDiagnostic.h"
#include "clang/AST/Attr.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/DeclTemplate.h"
#include "clang/AST/Expr.h"
#include "clang/Basic/Diagnostic.h"
#include "clang/Basic/DiagnosticSema.h"
#include "clang/Basic/OperatorKinds.h"
#include "clang/Sema/ParsedAttr.h"
#include "clang/Sema/Sema.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/AutoRTFM/Utils.h"
#include "llvm/IR/Function.h"

#if AUTORTFM_DEBUG_UTILS_ENABLED
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#pragma clang optimize off
#endif

namespace clang::AutoRTFM {

namespace {

// Invokes F on D and on every enclosing declaration reachable via either
// semantic (getDeclContext) or lexical (getLexicalDeclContext) parent chains,
// in breadth-first order. F returns true to continue, false to stop early.
//
// AutoRTFM uses the union of lexical and semantic ancestry because the two
// diverge in programmer-meaningful ways:
//   - Hidden friend defined inline in a class template: the friend has
//     namespace scope per the C++ standard, so its semantic parent is the
//     namespace; but its lexical parent is the class. The user wrote the
//     body inside the class, so the class's mode should apply.
//   - Out-of-line member function definition (void Foo::Bar() {...}): the
//     definition's semantic parent is Foo (the method belongs to Foo); its
//     lexical parent is the namespace where the definition is written. The
//     class's mode should apply.
// Walking both ancestry chains catches both cases without breaking either.
//
// At each BFS level, lexical parents are visited before semantic parents.
// This affects tie-breaking only when both parents differ and both carry a
// relevant attribute (a rare, pathological setup): lexical wins because it
// matches what the user wrote textually.
template <typename Func>
void ForEachEnclosingDecl(const Decl* D, Func F) {
  if (!D) {
    return;
  }
  llvm::SmallPtrSet<const Decl*, 8> Visited;
  llvm::SmallVector<const Decl*, 8> Current;
  llvm::SmallVector<const Decl*, 8> Next;
  Current.push_back(D);
  Visited.insert(D);
  while (!Current.empty()) {
    for (const Decl* Cur : Current) {
      if (!F(Cur)) {
        return;
      }
    }
    auto Push = [&](const DeclContext* DC) {
      if (const Decl* P = dyn_cast_if_present<Decl>(DC)) {
        if (Visited.insert(P).second) {
          Next.push_back(P);
        }
      }
    };
    for (const Decl* Cur : Current) {
      if (const auto* DCDecl = dyn_cast<DeclContext>(Cur)) {
        Push(DCDecl->getLexicalParent());
        Push(DCDecl->getParent());
      }
    }
    Current.swap(Next);
    Next.clear();
  }
}

// Returns true if the function is a template instantiation or is defined inside
// a template context (class template member, local struct inside a template
// function, hidden friend defined inline in a class template, etc.). Such
// functions may depend on template arguments for their behavior and should
// default to infer mode.
//
// An explicit specialization ends the search without a template context, so
// the walk stops at the nearest enclosing one. This covers an explicitly
// specialized function, an explicitly specialized member of a class template,
// and an explicitly specialized class. Code written for one concrete set of
// template arguments has nothing to adapt to, so it takes its mode the way
// ordinary code does. It also need not have a body in every TU that uses it,
// since an explicit specialization is commonly declared in a header and defined
// in a single .cpp. An inferred mode would then differ between the TU that has
// the body and the TUs that do not, which is the same hazard
// IsExternTemplateOrDLLInterface guards against. The one explicit
// specialization that does not end the search is a class-scope one that was
// instantiated as part of its enclosing class template.
bool IsInTemplateContext(const FunctionDecl* FD) {
  bool Found = false;
  ForEachEnclosingDecl(FD, [&](const Decl* Cur) {
    if (const auto* Spec = dyn_cast<ClassTemplateSpecializationDecl>(Cur)) {
      Found = Spec->getSpecializationKind() != TSK_ExplicitSpecialization;
      return false;
    }
    if (const auto* EnclosingFD = dyn_cast<FunctionDecl>(Cur)) {
      if (EnclosingFD->getTemplateSpecializationKind() ==
          TSK_ExplicitSpecialization) {
        // A class-scope explicit specialization inside a class template is
        // instantiated along with the class, so its body can still depend on
        // the class's template arguments. Keep walking to reach that class.
        // Only the instantiated declaration records this, and mode resolution
        // may be asking about the canonical declaration instead, which for an
        // explicit specialization is the one template argument deduction
        // synthesized. So every redeclaration is checked.
        for (const FunctionDecl* Redecl : EnclosingFD->redecls()) {
          const MemberSpecializationInfo* MSI =
              Redecl->getMemberSpecializationInfo();
          if (MSI &&
              isTemplateInstantiation(MSI->getTemplateSpecializationKind())) {
            return true;
          }
        }
        return false;
      }
      if (EnclosingFD->isFunctionTemplateSpecialization()) {
        Found = true;
        return false;
      }
    }
    return true;
  });
  return Found;
}

// Returns true if FD is shared across translation units through a mechanism
// where the consuming TU sees only a declaration and cannot analyze the body.
// Two such mechanisms qualify, and each is matched on both of its sides. The
// first is an explicit template instantiation, where the consumer sees an
// `extern template` declaration (TSK_ExplicitInstantiationDeclaration) and the
// provider emits the definition (TSK_ExplicitInstantiationDefinition). The
// second is a dll interface, meaning a dllimport or dllexport function, or a
// member of a dllimport or dllexport class.
//
// The infer heuristic is dropped for these functions so that they default to
// enable. Otherwise the TU that has the body might infer some other mode such
// as disable, which emits no closed clone, while every consuming TU cannot see
// the body and defaults to enable. The consumer then emits a closed clone
// lookup that fails at runtime because no clone exists. Matching both sides of
// each mechanism and defaulting to enable keeps the resolved mode identical in
// every TU.
bool IsExternTemplateOrDLLInterface(const FunctionDecl* FD) {
  switch (FD->getTemplateSpecializationKind()) {
    case TSK_ExplicitInstantiationDeclaration:  // `extern template` (consumer)
    case TSK_ExplicitInstantiationDefinition:   // explicit instantiation (provider)
      return true;
    default:
      break;
  }
  if (FD->hasAttr<DLLImportAttr>() || FD->hasAttr<DLLExportAttr>()) {
    return true;
  }
  if (const auto* MD = dyn_cast<CXXMethodDecl>(FD)) {
    if (const auto* RD = MD->getParent()) {
      if (RD->hasAttr<DLLImportAttr>() || RD->hasAttr<DLLExportAttr>()) {
        return true;
      }
    }
  }
  return false;
}

// Which attributes an ancestry walk accepts.
enum class EAttrModeQuery {
  // Any attribute that applies, whether or not it carries a condition. A
  // condition that cannot be evaluated is diagnosed.
  Applicable,
  // Only an attribute with no condition at all. A satisfied condition stops the
  // walk without a mode, because a conditional attribute does not establish one
  // unconditionally, and nothing is diagnosed because the caller is asking a
  // secondary question about an already-diagnosed declaration.
  UnconditionalOnly,
};

// Searches for an explicit AutoRTFMAttr ([[clang::autortfm(mode)]]) on the
// declaration or any enclosing class declaration via ForEachEnclosingDecl.
// These attributes propagate to nested lambdas and local functions.
// Returns nullopt if no attribute is found. Sets the bool* to true if a
// diagnostic error was reported (exclusive attrs, invalid condition, etc.).
// If SourceDecl is non-null, it is set to the Decl that had the attribute.
std::optional<autortfm_mode> GetExplicitAutoRTFMAttrMode(const Decl* D,
                                                         EAttrModeQuery Query,
                                                         bool* OutError = nullptr,
                                                         const Decl** SourceDecl = nullptr) {
  if (!D) {
    return std::nullopt;
  }

  const bool bUnconditionalOnly = Query == EAttrModeQuery::UnconditionalOnly;

  ASTContext& Context = D->getASTContext();
  DiagnosticsEngine& Diags = Context.getDiagnostics();

  auto Fail = [&](const Decl* Cur, bool bDiagnose) {
    if (bUnconditionalOnly) {
      return;
    }
    if (bDiagnose) {
      Diags.Report(Cur->getLocation(), diag::err_autortfm_invalid_condition);
    }
    if (OutError) {
      *OutError = true;
    }
  };

  std::optional<autortfm_mode> Result;
  ForEachEnclosingDecl(D, [&](const Decl* Cur) {
    AutoRTFMAttr* Attr = Cur->getAttr<AutoRTFMAttr>();
    if (!Attr) {
      return true;
    }
    if (const Expr* Condition = Attr->getCondition()) {
      if (Condition->isValueDependent()) {
        Fail(Cur, /* bDiagnose */ true);
        return false;
      }

      bool CondResult = false;
      if (!Condition->EvaluateAsBooleanCondition(CondResult, Context)) {
        Fail(Cur, /* bDiagnose */ false);
        return false;
      }
      if (!CondResult) {
        // Attribute condition evaluated to false. Continue walking.
        return true;
      }
      if (bUnconditionalOnly) {
        // Applicable, but only conditionally so. Stop without a mode.
        return false;
      }
    }

    if (SourceDecl) {
      *SourceDecl = Cur;
    }
    Result = static_cast<autortfm_mode>(Attr->getMode());
    return false;
  });
  return Result;
}

// Searches for an AutoRTFMNoSanitizeAttr on the declaration or any enclosing
// declaration. Same propagation rules as GetExplicitAutoRTFMAttrMode.
const Decl* GetExplicitAutoRTFMNoSanitizeAttrDecl(const Decl* D) {
  const Decl* Result = nullptr;
  ForEachEnclosingDecl(D, [&](const Decl* Cur) {
    if (Cur->hasAttr<AutoRTFMNoSanitizeAttr>()) {
      Result = Cur;
      return false;
    }
    return true;
  });
  return Result;
}

} // anonymous namespace

// Returns true if the declaration is in the std:: namespace (or a nested
// namespace within std::, such as std::__1:: used by libc++).
bool IsInStdNamespace(const Decl* D) {
  bool Found = false;
  ForEachEnclosingDecl(D, [&](const Decl* Cur) {
    if (const auto* NS = dyn_cast<NamespaceDecl>(Cur)) {
      if (NS->isStdNamespace()) {
        Found = true;
        return false;
      }
    }
    return true;
  });
  return Found;
}

bool ModeRestsOnUndeclaredDefault(const Decl* D) {
  if (!D || !IsModuleDefaultUndeclared(D)) {
    return false;
  }
  // Any attribute counts, whatever its condition evaluates to. Treating a
  // conditionally-false one as an answer only means its errors stay reported.
  bool bHasAttr = false;
  ForEachEnclosingDecl(D, [&](const Decl* Cur) {
    bHasAttr = Cur->hasAttr<AutoRTFMAttr>();
    return !bHasAttr;
  });
  return !bHasAttr;
}

// Returns true if D is a non-call method of a lambda closure type.
// A closure type's implicit special members (copy/move constructor,
// destructor, copy/move assignment, conversion-to-function-pointer) are
// all compiler-generated plumbing whose behaviour is entirely determined
// by the captures' corresponding members - which is exactly what `infer`
// is for. They have no source location where the user could attach an
// AUTORTFM attribute, so if we let them inherit the enclosing class's
// mode via the ancestry walk they'd pick up disable from an enclosing
// AUTORTFM_DISABLE function even when the lambda value is then copied / moved /
// destroyed from an enable context (e.g. an AUTORTFM_IMPLICIT_ENABLE
// Transact functor). Defaulting them to infer lets the call-graph
// infer resolution decide based on what the synthesized body actually calls.
//
// The CALL operator is excluded: it's user-written code with an
// explicit source location, the user attaches AUTORTFM_ENABLE etc.
// there, and the normal mode-resolution rules apply.
bool IsNonCallMethodOfLambdaClosure(const Decl* D) {
  const auto* MD = dyn_cast<CXXMethodDecl>(D);
  if (!MD) {
    return false;
  }
  const CXXRecordDecl* Parent = MD->getParent();
  if (!Parent || !Parent->isLambda()) {
    return false;
  }
  return MD->getOverloadedOperator() != OO_Call;
}

// Determines the AutoRTFM mode for a declaration. The mode is resolved by
// checking (in priority order):
//
//   1. Lambda non-call methods (implicit copy/move/destructor/conversion):
//      default to infer - they're compiler-generated plumbing whose
//      behaviour depends entirely on the captures, and the user has no
//      way to annotate them.
//
//   2. An AutoRTFMAttr written directly on the function. If there is one, it
//      is the function's mode. This step ignores attributes on enclosing
//      declarations (a class, or an outer function). Those are used later as
//      the outer mode (steps 3 and 4), which is how an attribute on a class or
//      function also reaches the lambdas and local functions inside it.
//
//   3. Template/std heuristic: template instantiations and std:: functions
//      with available bodies infer their mode where the outer mode is enable,
//      so their mode adapts to the types they're instantiated with. Inference
//      could only move a function from there towards disable, so any other
//      outer mode is taken as it is. An explicit specialization is not a
//      template context, so it takes the outer mode (see IsInTemplateContext).
//      Exception: functions shared across TUs via `extern template` or a dll
//      interface default to enable, so the providing TU agrees with consuming
//      TUs that cannot see the body (see IsExternTemplateOrDLLInterface). If
//      the body has not yet been instantiated the mode cannot be determined,
//      so return nullopt and let the caller defer or be conservative.
//
//   4. The outer mode: the nearest enclosing AutoRTFMAttr, or failing that the
//      module default for the file the declaration was written in, which the
//      build system publishes through -autortfm-module-defaults.
//      See ModuleDefaults.h.
//
std::optional<autortfm_mode> GetDeclaredMode(const Decl* D, const Decl** ModeSourceDecl,
                                             bool bDiagnoseUndeclared) {
  if (ModeSourceDecl) {
    *ModeSourceDecl = nullptr;
  }

  // Clangd's hover hands us the template for a function template. The
  // attribute is written on the function the template declares, which is a
  // child rather than a parent, so the outward walk below would miss it.
  if (const auto* TemplatePattern = llvm::dyn_cast_or_null<TemplateDecl>(D)) {
    if (const Decl* Templated = TemplatePattern->getTemplatedDecl()) {
      D = Templated;
    }
  }

  // 1. Lambda implicit special members / conversion operators.
  if (IsNonCallMethodOfLambdaClosure(D)) {
    return autortfm_mode_infer;
  }

  // 2. An AutoRTFMAttr on the function itself decides its mode outright. One
  // on an enclosing declaration (class, function, etc.) gives the outer mode,
  // which also reaches nested lambdas and local functions.
  bool bError = false;
  const Decl* AttrSourceDecl = nullptr;
  const std::optional<autortfm_mode> AttrMode = GetExplicitAutoRTFMAttrMode(
      D, EAttrModeQuery::Applicable, &bError, &AttrSourceDecl);
  if (bError) {
    return std::nullopt;
  }
  if (AttrMode && AttrSourceDecl == D) {
    if (ModeSourceDecl) {
      *ModeSourceDecl = AttrSourceDecl;
    }
    return AttrMode;
  }

  // The outer mode is what the function takes when nothing on the function
  // itself decides: the nearest enclosing attribute, or failing that the
  // module default for the file the declaration was written in.
  auto OuterMode = [&](bool bDiagnose) {
    if (AttrMode) {
      if (ModeSourceDecl) {
        *ModeSourceDecl = AttrSourceDecl;
      }
      return *AttrMode;
    }
    return GetModuleDefaultMode(D, bDiagnose);
  };

  // 3. Template/std heuristic. An unannotated function in a template context
  // infers its mode where the outer mode is enable. Inference could only move
  // it from there towards disable, so any other outer mode is taken as it is.
  if (const auto* FD = dyn_cast<FunctionDecl>(D)) {
    if (IsInStdNamespace(FD) || IsInTemplateContext(FD)) {
      // The undeclared-mode diagnostic is left to declarations the module
      // default decides outright.
      const autortfm_mode Outer = OuterMode(/*bDiagnose=*/false);
      if (Outer != autortfm_mode_enable) {
        return Outer;
      }
      if (ModeSourceDecl) {
        *ModeSourceDecl = nullptr;
      }
      // Functions shared across TUs via `extern template` or a dll interface
      // default to enable, not infer: a consuming TU sees only a declaration
      // and defaults to enable, so the TU that provides the body must agree or
      // its (non-enable) inferred mode would emit no closed clone for the
      // consumer's closed lookup to resolve. See IsExternTemplateOrDLLInterface.
      if (IsExternTemplateOrDLLInterface(FD)) {
        return autortfm_mode_enable;
      }
      // The body may sit on any redeclaration, not just FD. Mode resolution
      // queries the canonical declaration, and for a class-scope explicit
      // specialization instantiated with its class that is a bodiless
      // declaration synthesized by template argument deduction.
      if (!FD->hasBody()) {
        // Template/std member without a body in this TU. The mode will
        // eventually default to infer (when the body is instantiated) or to
        // enable (if the body never lands here), but we can't say which yet.
        // Force callers to acknowledge.
        return std::nullopt;
      }
      return autortfm_mode_infer;
    }
  }

  // 4. Anything else takes the outer mode.
  return OuterMode(bDiagnoseUndeclared);
}

bool BodyIsNeededForModeResolution(const Decl* D) {
  // The parser can hand over a template rather than the function it declares.
  const FunctionDecl* FD = D ? D->getAsFunction() : nullptr;
  if (!FD) {
    return false;
  }
  if (!FD->getASTContext().getLangOpts().AutoRTFM) {
    return false;
  }
  if (FD->isTemplated()) {
    // GetDeclaredMode only infers a mode for the functions a template is
    // instantiated into, so asked about the template itself it reports a
    // decided mode. Skipping the body would leave those functions with nothing
    // to be instantiated from.
    return true;
  }
  if (FD->hasAttr<AutoRTFMInlinedQueryAttr>()) {
    // The guard recognizer reads a query wrapper's body to learn what it
    // queries, whatever mode the wrapper itself has. Skipping it would leave
    // every guard written through the wrapper unrecognized.
    return true;
  }
  return !IsFixedMode(GetDeclaredMode(FD, /*ModeSourceDecl=*/nullptr,
                                      /*bDiagnoseUndeclared=*/false));
}

std::optional<autortfm_mode> GetUnconditionallyDeclaredMode(const Decl* D) {
  return GetExplicitAutoRTFMAttrMode(D, EAttrModeQuery::UnconditionalOnly);
}

void handleAutoRTFMAttr(Sema &S, Decl *D, const ParsedAttr &AL) {
  if (!AL.checkAtLeastNumArgs(S, 1) || !AL.checkAtMostNumArgs(S, 2)) {
    return;
  }

  Expr* ModeExpr = AL.getArgAsExpr(0);
  Expr::EvalResult ModeEval;
  if (!ModeExpr->EvaluateAsInt(ModeEval, S.getASTContext())) {
    S.Diag(AL.getLoc(), diag::err_autortfm_mode_not_constant_expr) << AL;
    return;
  }
  int64_t ModeAsInt = ModeEval.Val.getInt().getExtValue();
  if (ModeAsInt < 0 || ModeAsInt > autortfm_last_mode) {
    S.Diag(AL.getLoc(), diag::err_autortfm_mode_invalid_value) << AL << ModeAsInt;
    return;
  }
  autortfm_mode Mode = static_cast<autortfm_mode>(ModeAsInt);

  Expr *Condition = nullptr;
  if (AL.getNumArgs() > 1) {
    Condition = AL.getArgAsExpr(1);
    if (!Condition->isValueDependent()) {
      QualType ConditionQT = Condition->getType();
      if (!(ConditionQT->isBooleanType() || ConditionQT->isIntegerType())) {
        S.Diag(AL.getLoc(), diag::err_autortfm_condition_not_bool_or_int)
            << AL << ConditionQT.getAsString();
        return;
      }
    }
  }

  // Error for repeated attributes.
  if (const auto *A = D->getAttr<AutoRTFMAttr>()) {
    if (A->getMode() != Mode) {
      S.Diag(AL.getRange().getBegin(), diag::err_autortfm_repeated_different_mode)
        << autortfm_mode_to_string(Mode)
        << autortfm_mode_to_string(static_cast<autortfm_mode>(A->getMode()));
    }
    if (A->getCondition() || Condition) {
      S.Diag(AL.getRange().getBegin(), diag::err_autortfm_repeated_with_condition)
        << autortfm_mode_to_string(Mode);
    }
    return;
  }

  D->addAttr(::new (S.Context) AutoRTFMAttr(S.Context, AL, Mode, Condition));
}

void handleAutoRTFMImplicitModeAttr(Sema &S, Decl *D, const ParsedAttr &AL) {
  if (!AL.checkAtLeastNumArgs(S, 1) || !AL.checkAtMostNumArgs(S, 1)) {
    return;
  }

  Expr* ModeExpr = AL.getArgAsExpr(0);
  Expr::EvalResult ModeEval;
  if (!ModeExpr->EvaluateAsInt(ModeEval, S.getASTContext())) {
    S.Diag(AL.getLoc(), diag::err_autortfm_mode_not_constant_expr) << AL;
    return;
  }
  int64_t ModeAsInt = ModeEval.Val.getInt().getExtValue();
  if (ModeAsInt < 0 || ModeAsInt > autortfm_last_mode) {
    S.Diag(AL.getLoc(), diag::err_autortfm_mode_invalid_value) << AL << ModeAsInt;
    return;
  }
  autortfm_mode Mode = static_cast<autortfm_mode>(ModeAsInt);

  D->addAttr(::new (S.Context) AutoRTFMImplicitModeAttr(S.Context, AL, Mode));
}

void handleAutoRTFMCallerMustBeEnabledAttr(Sema &S, Decl *D, const ParsedAttr &AL) {
  if (!AL.checkAtMostNumArgs(S, 1)) {
    return;
  }

  Expr *Condition = nullptr;
  if (AL.getNumArgs() > 0) {
    Condition = AL.getArgAsExpr(0);
    if (!Condition->isValueDependent()) {
      QualType ConditionQT = Condition->getType();
      if (!(ConditionQT->isBooleanType() || ConditionQT->isIntegerType())) {
        S.Diag(AL.getLoc(), diag::err_autortfm_condition_not_bool_or_int)
            << AL << ConditionQT.getAsString();
        return;
      }
    }
  }

  // Repeating the attribute is redundant; keep the first occurrence rather than
  // stacking conflicting conditions.
  if (D->hasAttr<AutoRTFMCallerMustBeEnabledAttr>()) {
    return;
  }

  D->addAttr(::new (S.Context) AutoRTFMCallerMustBeEnabledAttr(S.Context, AL, Condition));
}

void handleAutoRTFMArgMustBeEnabledAttr(Sema &S, Decl *D, const ParsedAttr &AL) {
  if (!AL.checkAtMostNumArgs(S, 1)) {
    return;
  }

  Expr *Condition = nullptr;
  if (AL.getNumArgs() > 0) {
    Condition = AL.getArgAsExpr(0);
    if (!Condition->isValueDependent()) {
      QualType ConditionQT = Condition->getType();
      if (!(ConditionQT->isBooleanType() || ConditionQT->isIntegerType())) {
        S.Diag(AL.getLoc(), diag::err_autortfm_condition_not_bool_or_int)
            << AL << ConditionQT.getAsString();
        return;
      }
    }
  }

  if (D->hasAttr<AutoRTFMArgMustBeEnabledAttr>()) {
    return;
  }

  D->addAttr(::new (S.Context) AutoRTFMArgMustBeEnabledAttr(S.Context, AL, Condition));
}

bool ArgMustBeEnabled(const ParmVarDecl* Param) {
  if (!Param) {
    return false;
  }
  for (const auto* Attr : Param->specific_attrs<AutoRTFMArgMustBeEnabledAttr>()) {
    const Expr* Condition = Attr->getCondition();
    if (!Condition) {
      return true;
    }
    if (Condition->isValueDependent() || Condition->isTypeDependent()) {
      continue;
    }
    bool Enabled = false;
    if (Condition->EvaluateAsBooleanCondition(Enabled, Param->getASTContext()) &&
        Enabled) {
      return true;
    }
  }
  return false;
}

const char* ModeAttributeName(autortfm_mode Mode) {
  switch (Mode) {
    case autortfm_mode_enable:              return "AUTORTFM_ENABLE";
    case autortfm_mode_disable:             return "AUTORTFM_DISABLE";
    case autortfm_mode_infer:               return "AUTORTFM_INFER";
    case autortfm_mode_open:                return "AUTORTFM_OPEN";
    case autortfm_mode_internal:            return "AUTORTFM_INTERNAL";
  }
  return "AUTORTFM_UNKNOWN";
}

// The mode CodeGen should stamp on the LLVM function, or nullopt when no mode is
// available.
//
// The ModeTracker is the authority for a function, because it owns two answers a
// declaration cannot express: an -autortfm-mappings `disable` entry, which
// outranks whatever the declaration says, and the derived mode of an `infer`
// function. Asking it keeps what is stamped here in agreement with the modes the
// frontend validators enforce and with what __autortfm_get_mode reports, and it
// never answers `infer`.
//
// The declaration is only consulted when there is no tracker (-fautortfm off, or
// a tooling client that bypasses Sema) or when D is a record rather than a
// function.
static std::optional<autortfm_mode> ResolveModeForCodeGen(const Decl* D) {
  if (const auto* FD = llvm::dyn_cast_or_null<FunctionDecl>(D)) {
    if (auto* Tracker = FD->getASTContext().AutoRTFMModeTracker) {
      return Tracker->ResolveMode(FD);
    }
  }
  return GetDeclaredMode(D);
}

// Stamps the resolved mode and the no-sanitize property onto the LLVM function.
//
// `enable` is not stamped because an unset attribute already reads as `enable`,
// and `infer` is never stamped because the LLVM passes must not see it. A
// declaration whose mode is not yet determinable is left for the definition hook,
// by which point a late-instantiated template body has been recorded.
static void StampAutoRTFMAttributes(const Decl* D, llvm::Function& F) {
  const std::optional<autortfm_mode> Mode = ResolveModeForCodeGen(D);
  if (IsFixedMode(Mode) && *Mode != autortfm_mode_enable) {
    llvm::AutoRTFM::SetMode(F, *Mode);
  }
  if (GetNoSanitize(D)) {
    llvm::AutoRTFM::SetNoSanitize(F, true);
  }
}

// Stamps the hot-patch padding of a [[gnu::patchable_function_entry]] function
// onto the LLVM function.
//
// Normally these attributes only exist on the function definition, but AutoRTFM
// needs to apply the same padding to any mode trampolines generated, and those
// trampolines can be generated from taking the address of a function declaration.
// To deal with this, we also apply these attributes to function declarations.
static void SetPatchableFunctionEntry(const Decl* D, llvm::Function* F) {
  const auto* Attr = D ? D->getAttr<PatchableFunctionEntryAttr>() : nullptr;
  if (!Attr) {
    return;
  }
  const unsigned Count = Attr->getCount();
  const unsigned Offset = Attr->getOffset();
  if (Count == 0 || Offset > Count) {
    return;
  }
  F->addFnAttr("patchable-function-entry", std::to_string(Count - Offset));
  if (Offset != 0) {
    F->addFnAttr("patchable-function-prefix", std::to_string(Offset));
  }
}

// Called for both declarations and definitions. For declarations of template
// functions, the body may not yet be available - the mode is re-evaluated when
// SetLLVMFunctionAttributesForDefinition is called with the definition.
void SetFunctionAttributes(const Decl* D, llvm::Function *F, const LangOptions &LangOpts) {
  SetPatchableFunctionEntry(D, F);
  StampAutoRTFMAttributes(D, *F);
}

void SetLLVMFunctionAttributesForDefinition(const Decl *D, llvm::Function *F) {
  // Re-resolve now that the definition is available - the body may have
  // been recorded since SetFunctionAttributes ran with only a declaration
  // (e.g. for a late-instantiated template specialization).
  StampAutoRTFMAttributes(D, *F);
}

// An outlined SEH helper has no declaration of its own, and it only ever runs as
// part of an activation of its parent, either called from the parent's body or,
// for a filter, called by the exception dispatcher on the parent's behalf. A
// helper of an enabled parent keeps the default enable mode, so the parent's
// closed body has a closed helper to call. A helper of a parent in any other mode
// is only reached from an uninstrumented body, so it needs no closed variant and
// is stamped disable. Copying an open or internal mode instead would give the
// helper a mode trampoline for its address-taken uses, and the exception tables
// name a filter by its address. The helper inherits the parent's no-sanitize
// property whatever the mode.
void SetOutlinedSEHHelperAttributes(const Decl* Parent, llvm::Function* F) {
  const std::optional<autortfm_mode> Mode = ResolveModeForCodeGen(Parent);
  if (IsFixedMode(Mode) && *Mode != autortfm_mode_enable) {
    llvm::AutoRTFM::SetMode(*F, autortfm_mode_disable);
  }
  if (GetNoSanitize(Parent)) {
    llvm::AutoRTFM::SetNoSanitize(*F, true);
  }
}

// Public version of GetExplicitAutoRTFMNoSanitizeAttrDecl as defined in the
// AutoRTFM.h header.
bool GetNoSanitize(const Decl* D, const Decl** NoSanitizeSourceDecl) {
  const Decl* SourceDecl = GetExplicitAutoRTFMNoSanitizeAttrDecl(D);
  if (NoSanitizeSourceDecl) {
    *NoSanitizeSourceDecl = SourceDecl;
  }
  return SourceDecl != nullptr;
}

// Searches for an AutoRTFMCallerMustBeEnabledAttr on the declaration or any
// enclosing declaration, using the same lexical+semantic ancestry walk as the
// mode and no-sanitize attributes. An attribute carrying a condition applies
// only when the condition evaluates to true; a false condition is skipped and
// the walk continues (an enclosing decl may still carry an applicable one). By
// end-of-TU validation any template-dependent condition has been re-instantiated
// to a concrete expression, so it evaluates here.
bool RequiresEnabledCaller(const Decl* D, const Decl** SourceDecl) {
  if (SourceDecl) {
    *SourceDecl = nullptr;
  }
  if (!D) {
    return false;
  }
  ASTContext& Context = D->getASTContext();
  const Decl* FoundOn = nullptr;
  ForEachEnclosingDecl(D, [&](const Decl* Cur) {
    const auto* Attr = Cur->getAttr<AutoRTFMCallerMustBeEnabledAttr>();
    if (!Attr) {
      return true;  // keep walking enclosing declarations
    }
    if (const Expr* Condition = Attr->getCondition()) {
      // A still-dependent condition means the enclosing template was never
      // instantiated; be conservative and treat the attribute as not applied.
      if (Condition->isValueDependent()) {
        return true;
      }
      bool CondResult = false;
      if (!Condition->EvaluateAsBooleanCondition(CondResult, Context)) {
        return true;
      }
      if (!CondResult) {
        return true;  // condition false: this attribute does not apply here
      }
    }
    FoundOn = Cur;
    return false;  // applicable attribute found; stop walking
  });
  if (SourceDecl) {
    *SourceDecl = FoundOn;
  }
  return FoundOn != nullptr;
}

bool EvaluateAutoRTFMGetMode(const ASTContext& Context, const UnaryExprOrTypeTraitExpr *E, autortfm_mode& Result) {
#define DEBUG_FAILURES 0
#if DEBUG_FAILURES
#define FAIL(THING) \
  do { \
      THING->dump(); \
      __builtin_debugtrap(); \
  } while(false)
#else
#define FAIL(THING) static_assert(true)
#endif
  const Decl* D = nullptr;
  if (E->isArgumentType()) {
    // __autortfm_get_mode(<type>)
    QualType Ty = E->getTypeOfArgument().getCanonicalType();
    if (const RecordDecl* Record = Ty->getAsRecordDecl()) {
      D = Record;
    }
    if (!D) {
      FAIL(Ty);
      return false;
    }
  } else {
    // __autortfm_get_mode(<expr>)
    const Expr* Arg = E->getArgumentExpr()->IgnoreUnlessSpelledInSource();
    if (auto* FD = dyn_cast_or_null<FunctionDecl>(Arg->getAsBuiltinConstantDeclRef(Context))) {
      // __autortfm_get_mode(<function>)
      D = FD;
    } else if (auto* U = dyn_cast<UnaryExprOrTypeTraitExpr>(Arg); U && U->getKind() == UETT_AutoRTFMDeclcall) {
      // __autortfm_get_mode(__autortfm_declcall(...))
      auto* DeclcallArg = U->getArgumentExpr()->IgnoreUnlessSpelledInSource();
      if (auto* Call = dyn_cast<CallExpr>(DeclcallArg)) {
        // __autortfm_get_mode(__autortfm_declcall(<function-call>))
        // Determine whether the resolved overload of <function-call> is AutoRTFM-disabled.
        D = Call->getCalleeDecl();
        while (!D) { // Chase through implicit function pointer casts
          const Expr* Callee = Call->getCallee();
          const Expr* CalleeNoCast = Callee->IgnoreImpCasts();
          if (isa<CXXPseudoDestructorExpr>(CalleeNoCast)) {
            // CXXPseudoDestructorExpr is a "pseudo-destructor is an expression that
            // looks like a member access to a destructor of a scalar type, except
            // that scalar types don't have destructors"
            Result = autortfm_mode_enable;
            return true;
          }
          if (Callee == CalleeNoCast) {
            break;
          }
          Call = dyn_cast<CallExpr>(CalleeNoCast);
          if (!Call) {
            break;
          }
          D = Call->getCalleeDecl();
        }
      } else if (const auto* New = dyn_cast<CXXNewExpr>(DeclcallArg)) {
        // __autortfm_get_mode(__autortfm_declcall(new <type>(<args>)))
        // Determine whether the resolved overload of <type>(<args>) is AutoRTFM-disabled.
        if (const CXXConstructExpr* Construct = New->getConstructExpr()) {
          D = Construct->getConstructor();
          if (!D) {
            FAIL(Construct);
            return false;
          }
        } else {
          D = New->getType()->getPointeeCXXRecordDecl();
          if (!D) {
            // Not a cxx record.
            Result = autortfm_mode_enable;
            return true;
          }
        }
      }

      if (!D) {
        FAIL(DeclcallArg);
        Context.getDiagnostics().Report(DeclcallArg->getExprLoc(), diag::err_autortfm_declcall_invalid_expr);
        return false;
      }
    }
  }

  if (!D) {
    FAIL(D);
    return false;
  }

  // Route function-mode queries through the frontend ModeTracker so the
  // result reflects the resolved mode of infer functions. The tracker
  // may not be registered (for example when -fautortfm is off, or for a
  // tooling client that bypasses Sema), in which case fall back to GetDeclaredMode
  // directly so behaviour for explicit, non-infer modes is unchanged.
  if (const auto* FD = dyn_cast<FunctionDecl>(D)) {
    if (ModeTracker* Tracker = Context.AutoRTFMModeTracker) {
      Result = Tracker->ResolveMode(FD);
      return true;
    }
  }

  if (auto Mode = GetDeclaredMode(D)) {
    Result = *Mode;
    return true;
  }
  return false;

#undef DEBUG_FAILURES
#undef FAIL
}

void ApplyImplicitAutoRTFMMode(Expr *Arg, ParmVarDecl *Param) {
  if (!Arg || !Param) {
    return;
  }

  if (AutoRTFMImplicitModeAttr* const Attr = Param->getAttr<AutoRTFMImplicitModeAttr>()) {
    if (LambdaExpr* const Lambda = dyn_cast<LambdaExpr>(Arg->IgnoreUnlessSpelledInSource())) {
      CXXMethodDecl* const LambdaFunction = Lambda->getCallOperator();
      if (!LambdaFunction->hasAttr<AutoRTFMAttr>()) {
        ASTContext& Context = LambdaFunction->getASTContext();
        LambdaFunction->addAttr(AutoRTFMAttr::CreateImplicit(Context, Attr->getMode(), /* Condition */ nullptr));
      }
    }
  }
}

#if AUTORTFM_DEBUG_UTILS_ENABLED
// Debug helper to wait for the debugger to attach
void WaitForDebugger() {
  if (!IsDebuggerPresent()) {
    printf("Waiting for debugger...");
    while(!IsDebuggerPresent()) { Sleep(1000); }
    DebugBreak();
  }
}

static int WaitForDebuggerOnStartup = []() {
  WaitForDebugger();
  return 0;
}();
#endif  // AUTORTFM_DEBUG_UTILS_ENABLED

} // clang::AutoRTFM
