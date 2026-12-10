// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// AutoRTFM CodeGen helpers. Lets the in-source-tree clang/lib/CodeGen
// files keep a near-zero diff against upstream: each AutoRTFM-aware
// emission point in CGCall.cpp / CGDeclCXX.cpp is reduced to a
// `#include "clang/AutoRTFM/CodeGen.h"` and a few function calls into
// this module, which lives next to ModeResolution.cpp.
//
// All real work (runtime-function declaration, EH cleanup classes,
// caller/callee matrix resolution, static-init bracketing) is in
// CodeGen.cpp.

#include "AutoRTFM/Constants.h"

#include "llvm/IR/InstrTypes.h"  // for llvm::OperandBundleDef (a typedef)

#include <optional>

namespace clang {
class Decl;
class VarDecl;

namespace CodeGen {
class CodeGenFunction;
}  // namespace CodeGen
}  // namespace clang

namespace llvm {
class BasicBlock;
class CallBase;
class Value;
template <typename T> class SmallVectorImpl;
}  // namespace llvm

namespace clang::AutoRTFM::CodeGen {

// Opaque-ish state for an in-progress call-site mode-marker wrap. POD
// so callers can hold it on the stack without a destructor. All other
// fields are meaningful only when `Mode` holds a value.
struct CallSiteMarker {
    // The mode the wrap was emitted with, or nullopt when no wrap was
    // needed (matrix skip cell, virtual call, indirect call, status
    // query, missing tracker, AutoRTFM disabled).
    std::optional<autortfm_mode> Mode;

    // The handle returned by autortfm_begin_mode. Used to populate the
    // autortfm.end_modes operand bundle on musttail calls.
    llvm::Value* Handle = nullptr;

    // Alloca holding the begin_mode handle. Loaded by the normal-path
    // end_mode and by the EH cleanup. Null for musttail (no cleanup).
    llvm::Value* HandleSlot = nullptr;

    // True iff an EH cleanup was pushed (i.e. wrap is active AND this
    // is not a musttail call). The cleanup will fire on unwind paths;
    // EndCallSiteMarker pops it after emitting the normal-path end_mode.
    bool HasCleanup = false;

    // True iff the pushed EHCleanup will be silently demoted by Clang
    // because the innermost EH scope at push time was Terminate (i.e.
    // the caller is noexcept). In that case Clang skips the cleanup
    // body in the EH path - it routes invokes straight to the noexcept
    // terminate landing pad - so EndCallSiteMarker must manually
    // splice an end_mode block onto the invoke's unwind edge.
    bool NeedsManualEHCleanup = false;
};

// Resolves the (caller, callee) mode matrix and, if a wrap is required,
// emits the autortfm_begin_mode call + handle alloca + EH cleanup push.
// Returns a state value to thread through to AddMustTailBundle and
// EndCallSiteMarker. Safe to call when AutoRTFM is disabled or the
// target is virtual/indirect: returns a no-op state.
CallSiteMarker BeginCallSiteMarker(
    clang::CodeGen::CodeGenFunction& CGF,
    const clang::Decl* TargetDecl,
    bool IsMustTail);

// For musttail calls, appends the autortfm.end_modes operand bundle so
// `ConvertModeMarkers` can later emit an explicit end_mode if the
// musttail decays. No-op if no wrap was emitted or this is not a
// musttail call.
void AddMustTailBundle(
    clang::CodeGen::CodeGenFunction& CGF,
    const CallSiteMarker& Marker,
    bool IsMustTail,
    llvm::SmallVectorImpl<llvm::OperandBundleDef>& Bundles);

// Emits the normal-path autortfm_end_mode call and pops the EH cleanup.
// No-op if no wrap was emitted, or if the wrap was emitted with no
// cleanup (musttail).
//
// `CallOrInvoke` is the call instruction just produced by EmitCall.
// When the caller is noexcept (Marker.NeedsManualEHCleanup is true)
// and the call was promoted to an invoke, this function additionally
// splices a manual end_mode block onto the invoke's unwind edge to
// compensate for Clang's terminate-scope EH-cleanup demotion (see
// CGCleanup.cpp's EHScopeStack::pushCleanup terminate-bypass). May be
// null if the call hasn't been emitted yet (in which case no manual
// EH splicing is performed) - but callers should pass it whenever
// possible so the noexcept fix-up can run.
void EndCallSiteMarker(
    clang::CodeGen::CodeGenFunction& CGF,
    const CallSiteMarker& Marker,
    llvm::CallBase* CallOrInvoke);

// State for an in-progress static-local-init wrap.
struct StaticInitMarker {
    // Alloca holding the begin_mode handle. Null when this marker only owns
    // the static-initializer runtime hooks.
    llvm::Value* HandleSlot = nullptr;
    // True iff this marker emitted a begin_mode/end_mode bracket.
    bool HasModeBracket = false;
    // True iff this Marker represents an active wrap.
    bool Active = false;
    // True iff the pushed EHCleanup will be silently demoted by Clang
    // because the innermost EH scope at push time was Terminate (e.g.
    // a noexcept destructor body). When true, EndStaticInitMarker walks
    // the blocks added by the init body and manually splices end_mode
    // cleanup blocks onto any invokes that would otherwise unwind
    // straight to the noexcept terminate landing pad without running
    // end_mode. See the matching CallSiteMarker::NeedsManualEHCleanup
    // flag.
    bool NeedsManualEHCleanup = false;
    // First block of the init body. Used by EndStaticInitMarker to
    // bound the walk when scanning for invokes that need EH patch-up.
    // Null when no wrap is active or no fix-up is needed.
    llvm::BasicBlock* StartBlock = nullptr;
};

// Brackets a static-local initializer with the static-initializer hooks and
// an open-mode region. For a dynamic TLS initializer, only emits the hooks:
// its ABI dispatch function owns the surrounding open-mode region. Both forms
// are suppressed for internal-mode declarations. Returns an inactive marker
// for other declarations or when AutoRTFM is disabled.
StaticInitMarker BeginStaticInitMarker(
    clang::CodeGen::CodeGenFunction& CGF,
    const clang::VarDecl& D);

// Brackets a TLS ABI initialization path and its guard handling in an open-mode
// region. `D` identifies a guarded variable and is used to reject ordinary
// statics and internal-mode callers; a null D identifies the TLS dispatcher.
// This deliberately has no static-init hooks; TLS variable initializer bodies
// emit those individually.
StaticInitMarker BeginGlobalInitMarker(
    clang::CodeGen::CodeGenFunction& CGF, const clang::VarDecl* D = nullptr);
void EndGlobalInitMarker(
    clang::CodeGen::CodeGenFunction& CGF,
    const StaticInitMarker& Marker);

// Emits the normal-path epilogue for a wrap started by
// BeginStaticInitMarker: post-static-initializer hook, then end_mode when
// the marker owns a mode bracket, then pops its EH cleanup. No-op if `Marker`
// is inactive.
void EndStaticInitMarker(
    clang::CodeGen::CodeGenFunction& CGF,
    const StaticInitMarker& Marker);

}  // namespace clang::AutoRTFM::CodeGen
