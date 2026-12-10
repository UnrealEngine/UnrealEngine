// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM/Constants.h"

#include <optional>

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

// Evaluates the AutoRTFM mode that the *declaration* of the given function or
// class establishes, from its attributes, the template/std heuristic, and
// failing both of those the default mode the build system published for the
// module the declaration was written in (see ModuleDefaults.h).
//
// This is not the mode a function ends up with, and it is not what the LLVM
// passes read. It knows nothing of `infer` resolution or of an
// -autortfm-mappings `disable` entry, and both of those outrank a declaration.
// ModeTracker::ResolveMode answers that question, so anything deciding how a
// function behaves, or stamping a mode for the passes to read, wants it instead.
//
// Returns nullopt when the mode cannot be determined yet, in particular for a
// template/std FunctionDecl whose body has not been instantiated in this TU.
// That is not the same answer as `enable`: callers must handle it explicitly,
// by deferring the query or by being conservative.
// If ModeSourceDecl is non-null, it is set to the Decl that provided the mode
// (e.g. a parent class with AUTORTFM_DISABLE), or nullptr if the mode is the
// default or inferred from template context.
//
// Falling through to a module default reports a file the build system did not
// describe. Pass false for bDiagnoseUndeclared when the query is decorating a
// diagnostic rather than deciding a mode, so that a broken build is not
// reported from inside the note explaining another error.
[[nodiscard]] std::optional<autortfm_mode> GetDeclaredMode(
    const Decl* D, const Decl** ModeSourceDecl = nullptr,
    bool bDiagnoseUndeclared = true);

// True when a declaration fixes the mode on its own, meaning a mode is
// available and it is not `infer`.
[[nodiscard]] inline bool IsFixedMode(std::optional<autortfm_mode> Mode) {
  return Mode.has_value() && *Mode != autortfm_mode_infer;
}

// True when mode resolution needs to read this function's body, so a parser
// told to skip bodies has to parse this one anyway.
//
// A declaration that decides its own mode needs no body. Otherwise the body
// matters, since an inferred mode comes from the functions it calls, and a
// template or std member has no mode until its body is instantiated. Skipping
// such a body leaves the resolver settling the closure as `enable`.
//
// An autortfm_inlined_query wrapper needs its body whatever its mode, because
// the guard recognizer reads that body to learn which query the wrapper makes.
//
// The mode query is silent about an undeclared module default, which belongs to
// the compilation that decides a mode rather than to this one.
[[nodiscard]] bool BodyIsNeededForModeResolution(const Decl* D);

// Returns the attribute spelling for the given mode, as it appears in
// source code (e.g. "AUTORTFM_DISABLE", "AUTORTFM_OPEN").
const char* ModeAttributeName(autortfm_mode Mode);

// Returns true if the declaration is in the std:: namespace, or in a namespace
// nested within it such as libc++'s std::__1::.
[[nodiscard]] bool IsInStdNamespace(const Decl* D);

// Returns true when D's mode comes from a module default that the build system
// did not publish, because no AutoRTFM attribute is written on D or on anything
// enclosing it and D's file falls under the undeclared-mode diagnostic. Such a
// mode is the overall default standing in for a real answer. The validators skip
// the errors that rest on it when LangOptions::AutoRTFMSkipUndeclaredDefaultModeErrors
// is set.
[[nodiscard]] bool ModeRestsOnUndeclaredDefault(const Decl* D);

// Returns the mode that an explicit [[clang::autortfm(mode)]] attribute with no
// condition establishes on D or an enclosing declaration, following the same
// lexical+semantic ancestry walk as GetDeclaredMode. Returns nullopt when no
// explicit attribute applies, or when the applicable attribute carries a
// condition (AUTORTFM_*_IF), in which case the mode is conditional rather than
// unconditional. The reported mode may be any value including enable or infer.
//
// This deliberately does not consult inference, the template/std default, the
// module default, or external mappings: those establish a mode only
// conditionally or indirectly. The caller-must-be-enabled validator uses this so
// that only unconditionally non-enabled callers are flagged.
[[nodiscard]] std::optional<autortfm_mode> GetUnconditionallyDeclaredMode(const Decl* D);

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

// Called by ProcessDeclAttribute() to parse the
// [[clang::autortfm_arg_must_be_enabled]] attribute
void handleAutoRTFMArgMustBeEnabledAttr(Sema &S, Decl *D, const ParsedAttr &AL);

// Returns true if the parameter `Param` carries
// [[clang::autortfm_arg_must_be_enabled]] with a condition that is absent or
// evaluates to true.
[[nodiscard]] bool ArgMustBeEnabled(const ParmVarDecl* Param);

// Called by CodeGenModule::SetFunctionAttributes() to apply AutoRTFM function
// attributes to the declaration (prototype).
void SetFunctionAttributes(const Decl* D, llvm::Function *F, const LangOptions &LangOpts);

// Called by CodeGenModule::SetLLVMFunctionAttributesForDefinition() to apply
// AutoRTFM function attributes to the definition (implementation).
void SetLLVMFunctionAttributesForDefinition(const Decl *D, llvm::Function *F);

// Called by CodeGenFunction::startOutlinedSEHHelper() to apply AutoRTFM function
// attributes to an outlined SEH __except filter or __finally block, which has no
// declaration of its own. Parent is the function containing the __try.
void SetOutlinedSEHHelperAttributes(const Decl* Parent, llvm::Function* F);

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
