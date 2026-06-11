// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM/Constants.h"

#include <memory>

namespace clang {
class ASTContext;
class CallExpr;
class Decl;
class DeclRefExpr;
class FunctionDecl;
class Sema;
class Stmt;
}  // namespace clang

namespace clang::AutoRTFM {

// Per-translation-unit mode-resolution state. Owns the call graph used by
// AutoRTFM frontend analysis, resolves `infer`-mode functions to either
// `enable` or `disable` via a whole-translation-unit infer-resolution pass
// at end of Sema, and provides an on-demand resolver for __autortfm_get_mode
// queries made earlier in the pipeline.
//
// Owned by clang::Sema (Sema::AutoRTFMModeTracker). ASTContext keeps a raw
// alias (ASTContext::AutoRTFMModeTracker) so non-Sema callers (CodeGen,
// constant-expression evaluation) can reach the tracker.
class ModeTracker {
public:
    explicit ModeTracker(Sema& S);
    ~ModeTracker();

    ModeTracker(const ModeTracker&) = delete;
    ModeTracker& operator=(const ModeTracker&) = delete;

    // Called from Sema::ActOnFinishFunctionBody when a function body has
    // been parsed (or a template specialization instantiated). Walks the
    // body once with an AST visitor and records:
    //   * Every direct call edge from FD to another FunctionDecl.
    //   * Whether each call edge is guarded inside an AutoRTFM
    //     open-only control-flow region (e.g. the false arm of an
    //     `if (AutoRTFM::IsClosed())`).
    //
    // Bodies are recorded for every function (not just `infer` ones)
    // because the disabled-call validator walks every AutoRTFM-enabled
    // function's outgoing edges to check for unguarded `enable -> disable`
    // calls, and needs the same edges + open-only-block information that
    // inference collects from the body.
    //
    // At body-record time the function's resolved mode may still be
    // `infer`, and there is no second AST walk later - so the simplest
    // correct rule is "record every body once at parse / instantiation
    // time". (Inference alone needs only `infer` bodies; the cost of
    // also walking enable / open / internal bodies is what buys us the
    // validator without a second pass.)
    void RecordFunctionBody(Sema& S, const FunctionDecl* FD, Stmt* Body);

    // Returns the resolved AutoRTFM mode for `FD`. For non-`infer` functions
    // the declared mode is returned directly. For `infer` functions:
    //   * If already resolved, returns the cached resolved mode.
    //   * Otherwise re-runs the whole-translation-unit infer-resolution
    //     pass over the currently-recorded call graph (idempotent; cheap
    //     when nothing has changed since the last run) and returns the
    //     resulting mode.
    //
    // Never returns autortfm_mode_infer. If `FD`'s body has not been recorded
    // (typically an unreferenced template specialisation or an `infer`
    // declaration whose definition lives in another TU) the function is
    // treated as `enable`.
    //
    // Sema-independent so this can be invoked from constant-expression
    // evaluation contexts (which have only an ASTContext).
    autortfm_mode ResolveMode(const FunctionDecl* FD);

    // Called from Sema::ActOnEndOfTranslationUnit after pending instantiations
    // have been processed. Runs the full whole-translation-unit infer-resolution
    // pass over all recorded `infer` functions, applies external mappings
    // from -autortfm-mappings, emits enabled->disabled-call diagnostics with
    // the InferredDisableReason chain, and writes resolved modes back into
    // the side table so subsequent CodeGen queries are O(1).
    //
    // Safe to call multiple times: idempotent for already-resolved entries.
    // New `infer` functions appearing after a prior Finalize (for instance
    // via late template instantiation triggered from CodeGen) are resolved
    // on-demand via ResolveMode.
    void Finalize(Sema& S);

    // Forward-declared implementation state. Defined in ModeResolution.cpp.
    // Public so helpers in the same translation unit can read or mutate it
    // without going through the full ModeTracker public API; consumers of
    // this header still see only an opaque type.
    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

}  // namespace clang::AutoRTFM
