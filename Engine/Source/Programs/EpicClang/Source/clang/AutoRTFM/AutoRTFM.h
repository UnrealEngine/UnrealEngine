// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM/Constants.h"

#define AUTORTFM_DEBUG_UTILS_ENABLED 0

#if AUTORTFM_DEBUG_UTILS_ENABLED && !defined(_MSC_VER)
#error "AUTORTFM_DEBUG_UTILS_ENABLED is only currently supported on Windows"
#endif

namespace clang {
class ASTContext;
class Decl;
class DiagnosticsEngine;
class Expr;
class FunctionDecl;
class LangOptions;
class ParmVarDecl;
class ParsedAttr;
class Sema;
class UnaryExprOrTypeTraitExpr;
} // namespace clang
namespace llvm {
class AttrBuilder;
class Function;
} // namespace llvm

namespace clang::AutoRTFM {

// Evaluates the AutoRTFM mode used by the given function or class.
// Returns true on success, false on failure.
// Returns false (without setting ModeOut) when the mode cannot be determined
// yet - in particular for a template/std FunctionDecl whose body has not been
// instantiated in this TU. Callers must handle that case explicitly (defer
// the query, or be conservative) instead of relying on a default mode.
// If ModeSourceDecl is non-null, it is set to the Decl that provided the mode
// (e.g. a parent class with AUTORTFM_DISABLE), or nullptr if the mode is the
// default or inferred from template context.
[[nodiscard]] bool GetMode(const Decl* D, autortfm_mode& ModeOut, const Decl** ModeSourceDecl = nullptr);

// Returns the attribute spelling for the given mode, as it appears in
// source code (e.g. "AUTORTFM_DISABLE", "AUTORTFM_OPEN").
const char* ModeAttributeName(autortfm_mode Mode);

// Returns true and sets ModeOut when D's AutoRTFM mode is established
// *unconditionally* by an explicit [[clang::autortfm(mode)]] attribute (one with
// no condition) on D or an enclosing declaration, following the same
// lexical+semantic ancestry walk as GetMode. Returns false when no explicit
// attribute applies, or when the applicable attribute carries a condition
// (AUTORTFM_*_IF), in which case the mode is conditional rather than
// unconditional. The reported mode may be any value including enable or infer.
//
// This deliberately does not consult inference, the template/std default, or
// external mappings: those establish a mode only conditionally or indirectly.
// The caller-must-be-enabled validator uses this so that only unconditionally
// non-enabled callers are flagged.
[[nodiscard]] bool GetUnconditionalAutoRTFMMode(const Decl* D, autortfm_mode& ModeOut);

// Returns true if the declaration (or any enclosing declaration) carries the
// [[clang::autortfm_no_sanitize]] attribute. The no-sanitize property is
// orthogonal to the AutoRTFM mode and is propagated through enclosing classes
// the same way mode attributes are.
// If NoSanitizeSourceDecl is non-null, it is set to the Decl that carried the
// attribute, or nullptr if no attribute was found.
[[nodiscard]] bool GetNoSanitize(const Decl* D, const Decl** NoSanitizeSourceDecl = nullptr);

// Returns true if the declaration (or any enclosing declaration, or the primary
// template of a specialization) carries the
// [[clang::autortfm_caller_must_be_enabled]] attribute with a condition that is
// absent or evaluates to true. Such a function may only be called from an
// AutoRTFM-enabled function; the end-of-TU validator flags calls from disable,
// open, or internal callers. The requirement is orthogonal to the AutoRTFM mode
// and is propagated through enclosing classes the same way mode attributes are.
// If SourceDecl is non-null, it is set to the Decl that carried the applicable
// attribute, or nullptr if none applied.
[[nodiscard]] bool RequiresEnabledCaller(const Decl* D, const Decl** SourceDecl = nullptr);

// Called by ProcessDeclAttribute() to parse the [[clang::autortfm]] attribute
void handleAutoRTFMAttr(Sema &S, Decl *D, const ParsedAttr &AL);

// Called by ProcessDeclAttribute() to parse the [[clang::autortfm_implicit_mode]] attribute
void handleAutoRTFMImplicitModeAttr(Sema &S, Decl *D, const ParsedAttr &AL);

// Called by ProcessDeclAttribute() to parse the
// [[clang::autortfm_caller_must_be_enabled]] attribute
void handleAutoRTFMCallerMustBeEnabledAttr(Sema &S, Decl *D, const ParsedAttr &AL);

// Called by CodeGenModule::SetFunctionAttributes() to apply AutoRTFM function
// attributes to the declaration (prototype).
void SetFunctionAttributes(const Decl* D, llvm::Function *F, const LangOptions &LangOpts);

// Called by CodeGenModule::SetLLVMFunctionAttributesForDefinition() to apply
// AutoRTFM function attributes to the definition (implementation).
void SetLLVMFunctionAttributesForDefinition(const Decl *D, llvm::Function *F);

// Called by IntExprEvaluator::VisitUnaryExprOrTypeTraitExpr() to evaluate a
// __autortfm_get_mode() expression. The return value is assigned to Result.
// Returns true on success, false on failure.
[[nodiscard]] bool EvaluateAutoRTFMGetMode(const ASTContext& Context, const UnaryExprOrTypeTraitExpr *E, autortfm_mode& Result);

// Called by Sema::GatherArgumentsForCall(). Applies the implicit AutoRTFM mode
// to Arg, if the parameter has the [[clang::autortfm_implicit_mode]] attribute
// and Arg is an inline lambda declaration.
void ApplyImplicitAutoRTFMMode(Expr *Arg, ParmVarDecl *Param);

#if AUTORTFM_DEBUG_UTILS_ENABLED
// Debug helper to wait for the debugger to attach
void WaitForDebugger();
#endif

}
