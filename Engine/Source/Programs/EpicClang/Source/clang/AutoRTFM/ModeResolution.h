// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM/Constants.h"

#include <memory>

namespace clang {
class ASTContext;
class CallExpr;
class Decl;
class DeclRefExpr;
class Expr;
class FunctionDecl;
class ParmVarDecl;
class Sema;
class SourceLocation;
class Stmt;
}  // namespace clang

namespace clang::AutoRTFM {

// Per-translation-unit mode-resolution state. Owns the call graph used by
// AutoRTFM frontend analysis and resolves each `infer`-mode function to either
// `enable` or `disable` on demand, the first time its mode is queried, by
// driving its transitive callee closure and caching the result. Finalize sweeps
// the remainder of infer functions that were never queried and runs the
// end-of-Sema validators. The on-demand path answers __autortfm_get_mode
// queries made earlier in the pipeline and CodeGen queries made later.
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
    void RecordFunctionBody(const FunctionDecl* FD, Stmt* Body);

    // Returns the resolved AutoRTFM mode for `FD`. A non-`infer` function
    // returns its declared mode. An `infer` function's mode is computed from the
    // functions it transitively calls, cached on the first query, and not
    // recomputed afterwards.
    //
    // Computing it walks those transitive callees, forcing instantiation of any
    // not-yet-instantiated template specialisation among them so the recorded
    // call edges match the source. `disable` then propagates across the set, and
    // anything it does not reach becomes `enable`.
    //
    // Never returns autortfm_mode_infer. If `FD`'s body is unavailable and
    // cannot be instantiated, typically an `infer` declaration defined in
    // another TU, it resolves to `enable`.
    autortfm_mode ResolveMode(const FunctionDecl* FD);

    // Called from Sema argument-gathering hooks when an argument is passed to
    // a parameter. If `Param` carries [[clang::autortfm_arg_must_be_enabled]]
    // with a true/absent condition, records the argument check to be validated
    // at end-of-TU after infer resolution settles target modes.
    void RecordArgMustBeEnabledCheck(const Expr* Arg,
                                     const ParmVarDecl* Param,
                                     SourceLocation CallLoc);

    // Called from Sema::ActOnEndOfTranslationUnit after pending instantiations
    // have been processed. Resolves and freezes the global remainder as one
    // closure. The remainder is every recorded `infer` function that an
    // on-demand ResolveMode query has not already frozen. Finalize then runs the
    // end-of-TU validators for disabled calls, missing infer bodies, and
    // virtual-override mismatches. Because every queried function is already
    // frozen and the call graph is complete here, the remainder resolves on the
    // full graph.
    //
    // Safe to call more than once. Frozen entries are immutable, so the
    // validators run a single time and later calls are no-ops.
    void Finalize();

    // Forward-declared implementation state. Defined in ModeResolution.cpp.
    // Public so helpers in the same translation unit can read or mutate it
    // without going through the full ModeTracker public API; consumers of
    // this header still see only an opaque type.
    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

}  // namespace clang::AutoRTFM
