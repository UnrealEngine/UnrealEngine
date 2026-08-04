// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModeResolution.h"
#include "AutoRTFM.h"
#include "AutoRTFM/Constants.h"
#include "clang/AST/ASTContext.h"
#include "clang/AST/Attr.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclBase.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/AST/Mangle.h"
#include "clang/AST/RecursiveASTVisitor.h"
#include "clang/AST/Stmt.h"
#include "clang/Basic/OperatorKinds.h"
#include "clang/Analysis/CFG.h"
#include "clang/Basic/FileManager.h"
#include "clang/Basic/LangOptions.h"
#include "clang/Basic/SourceManager.h"
#include "clang/Frontend/FrontendDiagnostic.h"
#include "clang/Sema/Sema.h"
#include "llvm/ADT/BitVector.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/SetVector.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/AutoRTFM/ImportedFunctions.h"
#include "llvm/AutoRTFM/ParseExternalMappings.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/raw_ostream.h"

namespace clang::AutoRTFM {

// Per-function call-graph entry. The Callees vector holds every direct call
// edge from this function to another FunctionDecl. Each edge records whether
// the call is guaranteed open (see Edge::GuaranteedOpen) and the source
// location of the originating CallExpr, which lets the disabled-call validator
// point at the call site. Populated by RecordFunctionBody.
struct CallGraphEntry {
    struct Edge {
        const FunctionDecl* Callee = nullptr;

        // True when every control-flow path from the function's entry to this
        // call site is proven to run only while the AutoRTFM context is open,
        // that is, not inside a closed transaction. This holds when the call is
        // downstream of an AutoRTFM::UnreachableIfClosed() or
        // UnreachableIfTransactional(), or when it sits in the open-only arm
        // of an `if (autortfm_is_closed())` or `autortfm_is_context_status(...)`
        // guard. The value comes from the CFG guard fixpoint in
        // RecordFunctionBody, where ComputeBlockGuards populates OpenOnlyAtStart
        // and in-block closed-sense traps flip it. It defaults to false when the
        // guard analysis is skipped.
        //
        // A guaranteed-open call cannot execute in closed code, so it is exempt
        // from the closed-context contract. The disabled-call validator does not
        // flag a guaranteed-open enable-to-disable edge, and infer resolution
        // does not propagate disable across one.
        bool GuaranteedOpen = false;

        // True iff at least one CFG path from function entry to this call
        // site passes through a guard-shaped condition the recognizer
        // could not classify. The validator uses this to attach
        // note_autortfm_unrecognized_guard notes to the error so users
        // can see why their intended guard didn't take effect.
        bool HasUnrecognizedGuardOnPath = false;

        SourceLocation Loc;
    };

    llvm::SmallVector<Edge, 4> Callees;

    // Source locations of conditions (`if`/`while`/`?:`/...) whose
    // expression mentioned an AutoRTFM closed-context query but whose
    // shape didn't match a recognized guard pattern. Surfaced as
    // diagnostic notes when an unguarded enable->disable call is flagged
    // in this function. Deduplicated by raw source location.
    llvm::SmallVector<SourceLocation, 2> UnrecognizedGuardLocs;
};

// Identifies what shape of AutoRTFM closed-context query a call represents.
// The C-API has three queries; everything else is built on top of those.
enum class QueryShape {
    None,
    // Direct call to `autortfm_is_closed()`. True iff in closed context.
    IsClosed,
    // Direct call to `autortfm_get_context_status()`. Returns the status enum.
    GetContextStatus,
    // Direct call to `autortfm_is_context_status(s)`. True iff status == `s`.
    IsContextStatus,
};

// Result of classifying a call as an AutoRTFM closed-context query. For
// IsContextStatus, StatusArg is the enum constant the call passed (e.g.
// `autortfm_status_on_track`); null if the argument wasn't a compile-time
// enum constant.
struct QueryInfo {
    QueryShape Shape = QueryShape::None;
    const EnumConstantDecl* StatusArg = nullptr;
};

// Wrapper-pattern recognized on the body of a function annotated with
// [[clang::autortfm_inlined_query]]. Two shapes are supported:
//   * Direct: `return <C-API-call>(args);` (the wrapper acts as the C-API
//     call itself, so a call site to the wrapper is treated as a call to
//     the underlying C-API query).
//   * UnreachableIfTrue: `if (<C-API-call>(args)) <noreturn-call>;` (the
//     wrapper terminates execution when the inner C-API returns true, so
//     code after a call to the wrapper executes only on the false branch).
enum class WrapperPattern {
    Unrecognized,
    Direct,
    UnreachableIfTrue,
};

struct WrapperInfo {
    WrapperPattern Pattern = WrapperPattern::Unrecognized;
    // For Direct and UnreachableIfTrue, the underlying C-API query the
    // wrapper makes.
    QueryInfo Inner;
};

struct ModeTracker::Impl {
    // Resolved AutoRTFM mode for each FunctionDecl whose mode is settled, that
    // is, no longer infer. This resolved-mode table is the tracker's cache of
    // final modes, keyed by canonical FunctionDecl and kept beside the AST
    // rather than stored on the FunctionDecl itself. An entry is written when
    // infer resolution freezes a mode, when an external -autortfm-mappings file
    // disables a function, or when a previously queried non-infer declared mode
    // is cached to avoid re-work. An absent entry means no mode is recorded
    // here, so the declared mode from GetMode() is authoritative. Other comments
    // refer to this as the resolved-mode table.
    llvm::DenseMap<const FunctionDecl*, autortfm_mode> ResolvedModes;

    // Call-graph entry per function whose body has been seen. Populated
    // by RecordFunctionBody.
    llvm::DenseMap<const FunctionDecl*, CallGraphEntry> CallGraph;

    // For diagnostics: maps each function inferred-to-disable to the
    // callee edge that caused it. Walked from caller to root explicitly-
    // disabled function to produce the chain of notes attached to the
    // enabled->disabled-call diagnostic.
    llvm::DenseMap<const FunctionDecl*, const FunctionDecl*> InferredDisableReason;

    // Cache of [[clang::autortfm_inlined_query]] annotated wrapper
    // analyses. Populated on first lookup per wrapper. Unrecognized
    // entries are cached so misuse diagnostics are only emitted once.
    llvm::DenseMap<const FunctionDecl*, WrapperInfo> WrapperCache;

    // Sema pointer set when the tracker is constructed via
    // GetModeTracker. Used by the on-demand resolver to force-instantiate
    // function template specializations whose bodies have not yet been
    // materialized.
    Sema* OwningSema = nullptr;

    // Set to true once Finalize has run at least once. Subsequent
    // RecordFunctionBody calls (for instance from late template
    // instantiation) trigger lazy resolution via ResolveMode rather than
    // queueing for a future infer-mode resolution pass.
    bool Finalized = false;

    // Set to true whenever the call graph is mutated, and cleared by Finalize.
    // Only Finalize consumes it, to sweep the global remainder of infer
    // functions that were never queried on demand.
    bool CallGraphDirty = false;

    // Functions whose closure resolution is currently in progress. ResolveMode
    // marks them across its DriveClosure and ResolveInferModes critical
    // section. Driving forces template instantiations, and instantiating can
    // re-enter constant-expression evaluation for an NSDMI or a default
    // argument body, which calls back into ResolveMode. A re-entrant query that
    // lands on a function already in progress returns the safe enable default
    // rather than recursing, and a nested DriveClosure that reaches one marks
    // its closure incomplete instead of re-driving it. The outer pass freezes
    // the real answer once its closure is complete.
    llvm::DenseSet<const FunctionDecl*> InProgress;

    // Parsed -autortfm-mappings, populated once in the ModeTracker
    // constructor. Consulted per-FD via ResolveMode / CurrentMode.
    llvm::AutoRTFM::FExternalMappings ExternalMappings;

    // MangleContext used to map FunctionDecls to mangled names when
    // consulting ExternalMappings. Lazily created on first need to
    // avoid the cost when no -autortfm-mappings files were supplied.
    std::unique_ptr<MangleContext> Mangler;
};

namespace {

// If `E` (after looking through `IgnoreParenCasts`) refers to an
// EnumConstantDecl, returns it. Used to detect an `autortfm_status_*`
// constant - or its mirror `AutoRTFM::EContextStatus::OnTrack`, which by
// AutoRTFM/Constants.h shares the same integer values - on the literal
// side of a comparison against a `GetContextStatus()` query.
const EnumConstantDecl* AsStatusEnumConstantRef(const Expr* E) {
    if (!E) {
        return nullptr;
    }
    if (const auto* DRE = dyn_cast<DeclRefExpr>(E->IgnoreParenCasts())) {
        return dyn_cast<EnumConstantDecl>(DRE->getDecl());
    }
    return nullptr;
}

// True iff `ECD` is an enumerator whose integer value equals
// `autortfm_status_on_track` (the "we're in closed transactional
// context" status). Matched by value so both the C-API enum
// `autortfm_status_*` and the C++ mirror `AutoRTFM::EContextStatus`
// (pinned to the C-API values by AutoRTFM/Constants.h) are accepted.
bool IsOnTrackStatusEnumConstant(const EnumConstantDecl* ECD) {
    return ECD && ECD->getInitVal() == autortfm_status_on_track;
}

// True iff `ECD` is an enumerator whose integer value is anything other
// than `autortfm_status_on_track`. Closed code only runs when the status
// is on_track, so any other status proves we are not in closed code.
// Symmetric with IsOnTrackStatusEnumConstant: both are value-based so
// the C-API enum and the C++ mirror `AutoRTFM::EContextStatus` are
// treated identically. The IsContextStatus C-API name match in
// ClassifyDirectQueryCall is the safety net that keeps unrelated
// enumerators from reaching this matcher.
bool IsNonOnTrackStatusEnumConstant(const EnumConstantDecl* ECD) {
    return ECD && ECD->getInitVal() != autortfm_status_on_track;
}

// True iff the query, when it evaluates to true, places execution in
// the closed transactional context. Drives whether an UnreachableIfTrue
// wrapper or a conditional guards subsequent code into the open arm.
bool IsClosedSenseQuery(const QueryInfo& Q) {
    if (Q.Shape == QueryShape::IsClosed) {
        return true;
    }
    if (Q.Shape == QueryShape::IsContextStatus &&
        IsOnTrackStatusEnumConstant(Q.StatusArg)) {
        return true;
    }
    return false;
}

// True iff the query, when it evaluates to true, proves execution is
// NOT in the closed transactional context. The false result of such a
// query is uninformative: the status is some value other than the one
// queried, which could still be on_track (closed) or any other
// non-on_track status. Used to recognize patterns like
//   if (!autortfm_is_context_status(autortfm_status_idle)) return;
// where the post-if code runs only when the query returned true and is
// therefore guaranteed open.
bool IsNotClosedSenseQuery(const QueryInfo& Q) {
    return Q.Shape == QueryShape::IsContextStatus &&
           IsNonOnTrackStatusEnumConstant(Q.StatusArg);
}

// Recognizes a CallExpr whose callee is one of the three AutoRTFM C-API
// query functions (matched by name - the C-API has C linkage and isn't
// mangled). Returns QueryShape::None for anything else.
QueryInfo ClassifyDirectQueryCall(const CallExpr* Call) {
    if (!Call) {
        return {};
    }
    const auto* Callee = dyn_cast_if_present<FunctionDecl>(Call->getCalleeDecl());
    if (!Callee) {
        return {};
    }
    const IdentifierInfo* II = Callee->getIdentifier();
    if (!II) {
        return {};
    }
    using RuntimeNames = llvm::AutoRTFM::ImportedFunctions::Names;
    llvm::StringRef Name = II->getName();
    if (Name == RuntimeNames::IsClosed) {
        return {QueryShape::IsClosed, nullptr};
    }
    if (Name == RuntimeNames::GetContextStatus) {
        return {QueryShape::GetContextStatus, nullptr};
    }
    if (Name == RuntimeNames::IsContextStatus) {
        QueryInfo Info{QueryShape::IsContextStatus, nullptr};
        if (Call->getNumArgs() >= 1) {
            if (const auto* Arg = Call->getArg(0)) {
                if (const auto* DRE = dyn_cast<DeclRefExpr>(
                        Arg->IgnoreParenImpCasts())) {
                    Info.StatusArg = dyn_cast<EnumConstantDecl>(DRE->getDecl());
                }
            }
        }
        return Info;
    }
    return {};
}

// Forward decl so ClassifyQueryCall can call into AnalyzeWrapperBody,
// which is defined below (and itself calls back into ClassifyQueryCall).
WrapperInfo AnalyzeWrapperBody(const FunctionDecl* FD);

// Classifies a CallExpr as either a direct C-API query or a call to a
// [[clang::autortfm_inlined_query]] wrapper with Direct pattern (in which
// case we report the wrapper's inner C-API query).
QueryInfo ClassifyQueryCall(const CallExpr* Call) {
    QueryInfo Direct = ClassifyDirectQueryCall(Call);
    if (Direct.Shape != QueryShape::None) {
        return Direct;
    }
    if (!Call) {
        return {};
    }
    const auto* Callee = dyn_cast_if_present<FunctionDecl>(Call->getCalleeDecl());
    if (!Callee || !Callee->hasAttr<AutoRTFMInlinedQueryAttr>()) {
        return {};
    }
    WrapperInfo Inner = AnalyzeWrapperBody(Callee);
    if (Inner.Pattern == WrapperPattern::Direct) {
        return Inner.Inner;
    }
    return {};
}

// Inspects the body of a [[clang::autortfm_inlined_query]] annotated
// function to determine which wrapper pattern it implements. Recognizes:
//
//   Direct (returns the C-API call):
//       return autortfm_is_closed();
//       return static_cast<EContextStatus>(autortfm_get_context_status());
//
//   UnreachableIfTrue (calls a [[noreturn]] helper on the true branch):
//       if (autortfm_is_closed()) { AutoRTFM::Unreachable(...); }
//
// The condition / returned call may itself be a call to another
// [[clang::autortfm_inlined_query]] wrapper; the recursion bottoms out at
// the direct C-API call.
//
// Returns WrapperInfo::Pattern == Unrecognized for anything else.
WrapperInfo AnalyzeWrapperBody(const FunctionDecl* FD) {
    WrapperInfo Info;
    if (!FD || !FD->hasBody()) {
        return Info;
    }
    const auto* Body = dyn_cast<CompoundStmt>(FD->getBody());
    if (!Body) {
        return Info;
    }

    for (const Stmt* S : Body->body()) {
        if (!S) {
            continue;
        }
        if (const auto* Ret = dyn_cast<ReturnStmt>(S)) {
            const auto* Inner = dyn_cast_if_present<CallExpr>(
                Ret->getRetValue() ? Ret->getRetValue()->IgnoreParenCasts()
                                   : nullptr);
            QueryInfo Q = ClassifyQueryCall(Inner);
            if (Q.Shape != QueryShape::None) {
                Info.Pattern = WrapperPattern::Direct;
                Info.Inner = Q;
            }
            return Info;
        }
        if (const auto* If = dyn_cast<IfStmt>(S)) {
            if (If->getElse()) {
                continue;
            }
            const auto* CondE = dyn_cast_if_present<Expr>(If->getCond());
            const auto* Cond = dyn_cast_if_present<CallExpr>(
                CondE ? CondE->IgnoreParenImpCasts() : nullptr);
            QueryInfo Q = ClassifyQueryCall(Cond);
            if (Q.Shape == QueryShape::None) {
                continue;
            }
            // Walk the then-branch looking for a [[noreturn]] call. The
            // common shape is `{ AutoRTFM::Unreachable(...); }`. Accept
            // any then-branch that contains at least one noreturn call.
            bool FoundNoReturn = false;
            llvm::SmallVector<const Stmt*, 4> Worklist{If->getThen()};
            while (!Worklist.empty()) {
                const Stmt* T = Worklist.pop_back_val();
                if (!T) {
                    continue;
                }
                if (const auto* Compound = dyn_cast<CompoundStmt>(T)) {
                    for (const Stmt* Sub : Compound->body()) {
                        Worklist.push_back(Sub);
                    }
                    continue;
                }
                if (const auto* Call = dyn_cast<CallExpr>(T->IgnoreContainers())) {
                    if (const auto* CalleeFD = dyn_cast_if_present<FunctionDecl>(
                            Call->getCalleeDecl())) {
                        if (CalleeFD->isNoReturn()) {
                            FoundNoReturn = true;
                            break;
                        }
                    }
                }
            }
            if (FoundNoReturn) {
                Info.Pattern = WrapperPattern::UnreachableIfTrue;
                Info.Inner = Q;
            }
            return Info;
        }
    }
    return Info;
}

// Read-through accessor for the per-tracker WrapperCache. On a miss
// runs AnalyzeWrapperBody and caches the result (including Unrecognized
// entries). The returned reference is invalidated by a later insertion
// into the cache that triggers a rehash.
const WrapperInfo& GetWrapperInfo(
    llvm::DenseMap<const FunctionDecl*, WrapperInfo>& Cache,
    const FunctionDecl* FD) {
    auto It = Cache.find(FD);
    if (It == Cache.end()) {
        It = Cache.try_emplace(FD, AnalyzeWrapperBody(FD)).first;
    }
    return It->second;
}

}  // namespace

ModeTracker::ModeTracker(Sema& S) : impl_(std::make_unique<Impl>()) {
    impl_->OwningSema = &S;

    // Parse -autortfm-mappings up front so per-FD mode resolution can
    // consult the result directly via ExternalMappings.IsDisabled(...).
    // Parsing once here also gives us a deterministic point to surface
    // any parse errors as a Clang diagnostic, rather than relying on the
    // LLVM-side reader in BackendUtil to be the only error path.
    ASTContext& Ctx = S.getASTContext();
    const auto& Paths = Ctx.getLangOpts().AutoRTFMFunctionMappingFiles;
    if (!Paths.empty()) {
        FileManager& FM = Ctx.getSourceManager().getFileManager();
        auto Parsed = llvm::AutoRTFM::ParseExternalMappings(
            FM.getVirtualFileSystem(), Paths);
        if (Parsed) {
            impl_->ExternalMappings = std::move(*Parsed);
        } else {
            S.getDiagnostics().Report(
                diag::err_autortfm_error_reading_mapping_files)
                << llvm::toString(Parsed.takeError());
        }
    }
}
ModeTracker::~ModeTracker() = default;

namespace {

// Single AST walk over a function body that collects everything the rest
// of RecordFunctionBody needs from the AST:
//
//   * StaticInitNodes - every Stmt under any static-local VarDecl's
//     initializer. Those bodies run in open mode at runtime (wrapped at
//     CodeGen time), not in the enclosing function's transactional flow,
//     so the call-edge collector skips them by pointer-set lookup.
//   * HasClosedSenseQuery, HasPotentialDisabledCallee - signals that gate
//     the guard analysis: with neither, no consumer reads the per-edge
//     GuaranteedOpen flag, so the CFG-side work is skipped.
//     HasPotentialDisabledCallee fires for any direct call edge whose callee
//     might resolve to disable - declared `disable`, declared `infer`
//     (infer resolution may turn it into disable), or a template/std
//     callee whose body is not yet available (GetMode returns false
//     to signal the mode is not yet determinable). Also fires for
//     implicit edges from CXXConstructExpr / CXXNewExpr /
//     CXXDeleteExpr where either the operator or the type's destructor
//     is in that set.
//   * WrittenVars - set of local VarDecls that are assigned, address-
//     taken, ++/--, or passed as a non-const reference/pointer somewhere
//     in the body. Used by the local-var polarity map to exclude
//     variables that aren't effectively immutable after init.
//   * BoolVarDecls - local bool VarDecls with an initializer, recorded
//     in source order. Combined with WrittenVars to populate
//     LocalVarPolarityMap after the walk.
//
// Lambda call operators are skipped here - they're separate
// FunctionDecls with their own RecordFunctionBody call.
class BodyPreScan : public RecursiveASTVisitor<BodyPreScan> {
public:
    llvm::DenseSet<const Stmt*> StaticInitNodes;
    bool HasClosedSenseQuery = false;
    bool HasPotentialDisabledCallee = false;
    llvm::DenseSet<const VarDecl*> WrittenVars;
    llvm::SmallVector<const VarDecl*, 4> BoolVarDecls;

    bool TraverseStmt(Stmt* S) {
        if (S && StaticInitDepth_ > 0) {
            StaticInitNodes.insert(S);
        }
        return RecursiveASTVisitor::TraverseStmt(S);
    }

    bool TraverseVarDecl(VarDecl* VD) {
        if (VD && VD->isStaticLocal() && VD->hasInit()) {
            ++StaticInitDepth_;
            const bool R = RecursiveASTVisitor::TraverseVarDecl(VD);
            --StaticInitDepth_;
            return R;
        }
        return RecursiveASTVisitor::TraverseVarDecl(VD);
    }

    bool TraverseLambdaExpr(LambdaExpr*) { return true; }

    // Compile-time AUTORTFM_MODE_OF / AUTORTFM_MODE_OF_CALL queries
    // don't execute their argument: they read its resolved mode at
    // Sema time. Skip their subtree so a call to a disabled function
    // appearing only inside an AUTORTFM_MODE_OF_CALL doesn't get
    // counted as a real disabled callee or as a closed-sense query.
    bool TraverseUnaryExprOrTypeTraitExpr(UnaryExprOrTypeTraitExpr* E) {
        if (E && E->getKind() == UETT_AutoRTFMGetMode) {
            return true;
        }
        return RecursiveASTVisitor::TraverseUnaryExprOrTypeTraitExpr(E);
    }

    bool VisitVarDecl(VarDecl* VD) {
        if (VD && VD->isLocalVarDecl() && VD->hasInit() &&
            VD->getType()->isBooleanType()) {
            BoolVarDecls.push_back(VD->getCanonicalDecl());
        }
        return true;
    }

    bool VisitCallExpr(CallExpr* Call) {
        const auto* Callee =
            dyn_cast_if_present<FunctionDecl>(Call->getCalleeDecl());
        if (Callee) {
            // Any [[clang::autortfm_inlined_query]] wrapper *could* be a
            // closed-sense query. Over-approximate without consulting
            // the WrapperCache; the cost of a false positive is one
            // extra (cheap) analysis run.
            if (Callee->hasAttr<AutoRTFMInlinedQueryAttr>() ||
                ClassifyDirectQueryCall(Call).Shape != QueryShape::None) {
                HasClosedSenseQuery = true;
            } else {
                RecordPotentialDisabledCallee(Callee);
            }

            // Record vars passed by non-const reference / pointer as
            // potentially written.
            const unsigned N = std::min<unsigned>(Call->getNumArgs(),
                                                  Callee->getNumParams());
            for (unsigned I = 0; I < N; ++I) {
                QualType PT = Callee->getParamDecl(I)->getType();
                if (PT->isReferenceType() || PT->isPointerType()) {
                    if (!PT->getPointeeType().isConstQualified()) {
                        MarkWritten(Call->getArg(I));
                    }
                }
            }
        } else {
            // Indirect / virtual call: any pointer/reference argument
            // could be mutated.
            for (unsigned I = 0; I < Call->getNumArgs(); ++I) {
                MarkWritten(Call->getArg(I));
            }
        }
        return true;
    }

    // Constructor calls live outside CallExpr in the AST. Catching
    // them here lets HasPotentialDisabledCallee fire on the constructor
    // itself and on the constructed type's destructor, which will run
    // implicitly at scope exit / temporary teardown / container unwind
    // even though PreScan can't see that destructor edge directly from
    // the AST.
    bool VisitCXXConstructExpr(CXXConstructExpr* Ctor) {
        const CXXConstructorDecl* CtorDecl = Ctor->getConstructor();
        if (!CtorDecl) {
            return true;
        }
        RecordPotentialDisabledCallee(CtorDecl);
        if (const CXXRecordDecl* RD = CtorDecl->getParent()) {
            RecordPotentialDisabledCallee(RD->getDestructor());
        }
        return true;
    }

    // `new T(args)` calls operator new before invoking the constructor.
    // The constructor itself is a child CXXConstructExpr handled above;
    // record only the allocation function here.
    bool VisitCXXNewExpr(CXXNewExpr* New) {
        RecordPotentialDisabledCallee(New->getOperatorNew());
        return true;
    }

    // `delete p;` calls the destructor (implicit edge captured here via
    // the pointee type) and then operator delete.
    bool VisitCXXDeleteExpr(CXXDeleteExpr* Del) {
        RecordPotentialDisabledCallee(Del->getOperatorDelete());
        // getDestroyedType() returns a null QualType when the operand
        // is a dependent non-pointer expression (e.g. a RecoveryExpr
        // from error recovery on `delete <undeclared>`).
        const QualType DestroyedType = Del->getDestroyedType();
        if (!DestroyedType.isNull()) {
            if (const CXXRecordDecl* RD = DestroyedType->getAsCXXRecordDecl()) {
                RecordPotentialDisabledCallee(RD->getDestructor());
            }
        }
        return true;
    }

    bool VisitBinaryOperator(BinaryOperator* BO) {
        if (BO->isAssignmentOp()) {
            MarkWritten(BO->getLHS());
        }
        return true;
    }

    bool VisitUnaryOperator(UnaryOperator* UO) {
        switch (UO->getOpcode()) {
            case UO_PreInc: case UO_PostInc:
            case UO_PreDec: case UO_PostDec:
            case UO_AddrOf:
                MarkWritten(UO->getSubExpr());
                break;
            default:
                break;
        }
        return true;
    }

private:
    void MarkWritten(const Expr* E) {
        if (!E) {
            return;
        }
        if (const auto* DRE = dyn_cast<DeclRefExpr>(E->IgnoreParenImpCasts())) {
            if (const auto* VD = dyn_cast<VarDecl>(DRE->getDecl())) {
                WrittenVars.insert(VD->getCanonicalDecl());
            }
        }
    }

    // Sets HasPotentialDisabledCallee when `FD`'s mode might resolve to
    // disable: declared `disable`, declared `infer` (infer resolution
    // may propagate it to disable), or GetMode unable to give an answer
    // because the callee is a template/std member whose body has not
    // yet been instantiated in this TU. The last case eventually
    // resolves to infer once the body lands; conservatively treat it
    // as if it already had.
    void RecordPotentialDisabledCallee(const FunctionDecl* FD) {
        if (!FD) {
            return;
        }
        autortfm_mode Mode = autortfm_mode_enable;
        if (!GetMode(FD, Mode) || Mode == autortfm_mode_disable || Mode == autortfm_mode_infer) {
            HasPotentialDisabledCallee = true;
        }
    }

    unsigned StaticInitDepth_ = 0;
};

// Visitor that walks a Stmt and collects every direct call edge into the
// supplied CallGraphEntry, marking each with the given `GuaranteedOpen` flag.
//
// Skips lambda bodies (which become their own FunctionDecls and get
// their own RecordFunctionBody call) so we don't double-count edges.
//
// Edges originating inside a static-local's init expression are skipped
// entirely (not just tagged) by consulting the pre-computed
// NodesInStaticInit set. The static-init body is its own open-mode
// scope at runtime, not part of F's transactional call graph.
//
// We deliberately only collect direct edges (CallExpr with a resolvable
// FunctionDecl callee). Indirect calls through function pointers and
// virtual calls don't participate in `infer`-mode resolution at the
// frontend; they show up to the InstrumentationPass as lookup sites.
class CallEdgeCollector
    : public RecursiveASTVisitor<CallEdgeCollector> {
public:
    CallEdgeCollector(CallGraphEntry& Entry, bool GuaranteedOpen, bool HasUnrec,
                      const llvm::DenseSet<const Stmt*>& NodesInStaticInit,
                      llvm::DenseSet<const Expr*>& VisitedCalls)
        : Entry_(Entry), GuaranteedOpen_(GuaranteedOpen), HasUnrec_(HasUnrec),
          NodesInStaticInit_(NodesInStaticInit),
          VisitedCalls_(VisitedCalls) {}

    // BodyPreScan populates NodesInStaticInit_ with the root and every
    // descendant of each static-local initializer expression, so an
    // early-return here on the root cuts off the whole subtree without
    // requiring per-Visit filtering. Static-init bodies run in open mode
    // at runtime and aren't part of the enclosing function's transactional
    // call graph.
    bool TraverseStmt(Stmt* S) {
        if (S && NodesInStaticInit_.contains(S)) {
            return true;
        }
        return RecursiveASTVisitor::TraverseStmt(S);
    }

    // The CFG can present the same expression in more than one CFGStmt
    // (typically the standalone evaluation node and again as part of a
    // containing DeclStmt or ExprWithCleanups). Deduplicate by pointer so
    // each AST node contributes exactly one edge. Canonicalize the callee
    // FunctionDecl pointer: a function can have multiple decls (forward
    // decl, definition, redeclarations) and ResolveMode lookups are keyed
    // by the canonical pointer.
    template <typename T>
    bool RecordEdge(const T* Node, const FunctionDecl* Callee) {
        if (!VisitedCalls_.insert(Node).second) {
            return true;
        }
        if (Callee) {
            Entry_.Callees.push_back({Callee->getCanonicalDecl(), GuaranteedOpen_,
                                      HasUnrec_, Node->getBeginLoc()});
        }
        return true;
    }

    bool VisitCallExpr(const CallExpr* Call) {
        return RecordEdge(Call, dyn_cast_if_present<FunctionDecl>(
                                    Call->getCalleeDecl()));
    }

    // Implicit constructor calls show up as CXXConstructExpr, not CallExpr.
    // Capture them so the disabled-call validator can flag implicit
    // copy/move/default constructions of types whose constructors are
    // AutoRTFM-disabled.
    bool VisitCXXConstructExpr(const CXXConstructExpr* Ctor) {
        return RecordEdge(Ctor, Ctor->getConstructor());
    }

    // `new T(args)` invokes operator new (the allocation function) before
    // running the constructor. The operator-new call has no representation
    // as a CallExpr in the AST - it's implicit inside the CXXNewExpr - so
    // we capture it directly here. The CXXConstructExpr child for the
    // constructor is captured by VisitCXXConstructExpr in the same walk.
    bool VisitCXXNewExpr(const CXXNewExpr* New) {
        return RecordEdge(New, New->getOperatorNew());
    }

    // `delete p;` invokes the destructor (captured by the CFGDeleteDtor
    // element in RecordFunctionBody) and then operator delete. The
    // operator-delete call is implicit inside the CXXDeleteExpr; capture
    // it directly.
    bool VisitCXXDeleteExpr(const CXXDeleteExpr* Del) {
        return RecordEdge(Del, Del->getOperatorDelete());
    }

    bool TraverseLambdaExpr(LambdaExpr*) { return true; }

    // AUTORTFM_MODE_OF / AUTORTFM_MODE_OF_CALL are compile-time queries
    // that expand to __autortfm_get_mode(...) (optionally wrapping a
    // __autortfm_declcall(...)). Their argument expression is inspected
    // by Sema for constant folding but is never actually evaluated or
    // lowered to a call. Treat them like sizeof and don't synthesise
    // call-graph edges for the expressions they contain - otherwise an
    // AUTORTFM_MODE_OF_CALL on a disabled callable inside an enabled
    // template wrongly triggers err_autortfm_call_disabled_from_enabled.
    bool TraverseUnaryExprOrTypeTraitExpr(UnaryExprOrTypeTraitExpr* E) {
        if (E && E->getKind() == UETT_AutoRTFMGetMode) {
            return true;
        }
        return RecursiveASTVisitor::TraverseUnaryExprOrTypeTraitExpr(E);
    }

private:
    CallGraphEntry& Entry_;
    bool GuaranteedOpen_ = false;
    bool HasUnrec_ = false;
    const llvm::DenseSet<const Stmt*>& NodesInStaticInit_;
    llvm::DenseSet<const Expr*>& VisitedCalls_;
};

// Recognizes a CallExpr whose ultimate target is an AutoRTFM closed-sense
// query, looking through a single layer of `[[clang::autortfm_inlined_query]]`
// Direct wrapper if necessary. Returns the underlying QueryInfo, or {} if the
// callee is not a recognized query. Lazily populates `WrapperCache` for any
// inlined-query wrapper encountered for the first time.
QueryInfo QueryOfCall(
    const CallExpr* Call,
    llvm::DenseMap<const FunctionDecl*, WrapperInfo>& WrapperCache) {
    if (!Call) {
        return {};
    }
    QueryInfo Direct = ClassifyDirectQueryCall(Call);
    if (Direct.Shape != QueryShape::None) {
        return Direct;
    }
    const auto* Callee = dyn_cast_if_present<FunctionDecl>(Call->getCalleeDecl());
    if (!Callee || !Callee->hasAttr<AutoRTFMInlinedQueryAttr>()) {
        return {};
    }
    const WrapperInfo& Info = GetWrapperInfo(WrapperCache, Callee);
    if (Info.Pattern == WrapperPattern::Direct) {
        return Info.Inner;
    }
    return {};
}

// Conclusion drawn about AutoRTFM closed-context state when a condition
// branch is taken. Used as a per-branch (true / false) annotation in
// CondClassification.
enum class CondPolarity {
    // The branch doesn't tell us anything about Closed/!Closed state.
    None,
    // Taking this branch implies we are in closed (transactional)
    // context.
    Closed,
    // Taking this branch implies we are NOT in closed context.
    NotClosed,
    // The expression mentions a closed-sense query but the recognizer
    // could not classify the polarity. Surfaced as a diagnostic note so
    // users can see why their intended guard didn't suppress an error.
    Unrecognized,
    // Vacuous: the branch is unreachable from this expression (e.g. a
    // `false` literal's true-branch). Acts as identity in logical
    // combinators - the operand contributes no constraint because the
    // case it represents never fires.
    Vacuous,
};

// Per-branch classification of a condition expression.
//
//   TruePolarity:  what we know when the cond is true.
//   FalsePolarity: what we know when the cond is false.
//
// For an IfStmt-like terminator, succ 0 (true-branch) carries
// TruePolarity's conclusion; succ 1 (false-branch) carries FalsePolarity's.
// An edge to a successor is open-only-asserting iff the relevant polarity
// is NotClosed.
struct CondClassification {
    CondPolarity TruePolarity = CondPolarity::None;
    CondPolarity FalsePolarity = CondPolarity::None;
};

// Per-function map of local bool variables that hold a closed-sense value
// for their entire lifetime, so a DeclRefExpr to such a variable can be
// classified by its initializer's polarity.
//
// Populated by `BuildLocalVarPolarityMap`, which:
//   1. finds local VarDecls of bool type whose initializer classifies
//      with a non-None polarity, and
//   2. excludes any variable that is written to after init (assigned,
//      address-taken, passed as a non-const reference, ++/--).
//
// Limited to the simple `bool x = AutoRTFM::IsClosed(); if (!x) {...}`
// pattern users sometimes write instead of inlining the query.
using LocalVarPolarityMap = llvm::DenseMap<const VarDecl*, CondClassification>;

// True iff `Call` is a call to an inline-query UnreachableIfTrue wrapper
// whose inner query is a closed-sense query (e.g. AutoRTFM::
// UnreachableIfClosed). Such a call traps when closed; in-block code
// after it is guaranteed to be open.
bool IsClosedSenseTrap(
    const CallExpr* Call,
    llvm::DenseMap<const FunctionDecl*, WrapperInfo>& Cache) {
    if (!Call) {
        return false;
    }
    const auto* Callee =
        dyn_cast_if_present<FunctionDecl>(Call->getCalleeDecl());
    if (!Callee || !Callee->hasAttr<AutoRTFMInlinedQueryAttr>()) {
        return false;
    }
    const WrapperInfo& Info = GetWrapperInfo(Cache, Callee);
    return Info.Pattern == WrapperPattern::UnreachableIfTrue &&
           IsClosedSenseQuery(Info.Inner);
}

// True iff the AST subtree rooted at `E` contains any direct call to an
// AutoRTFM closed-sense query (C-API call or autortfm_inlined_query
// wrapper). Used by ClassifyCondition to disambiguate "irrelevant
// condition" from "intended as a guard but unrecognized".
bool ContainsClosedSenseQuery(const Expr* E) {
    if (!E) {
        return false;
    }
    struct Visitor : RecursiveASTVisitor<Visitor> {
        bool Found = false;
        bool VisitCallExpr(CallExpr* Call) {
            const auto* Callee =
                dyn_cast_if_present<FunctionDecl>(Call->getCalleeDecl());
            if (!Callee) {
                return true;
            }
            if (Callee->hasAttr<AutoRTFMInlinedQueryAttr>()) {
                Found = true;
                return false;
            }
            if (ClassifyDirectQueryCall(Call).Shape != QueryShape::None) {
                Found = true;
                return false;
            }
            return true;
        }
        // The argument of AUTORTFM_MODE_OF / AUTORTFM_MODE_OF_CALL is
        // never evaluated at runtime - it's a compile-time mode query.
        // A condition like `if (AUTORTFM_MODE_OF_CALL(IsClosed()) == ...)`
        // therefore isn't a closed-sense guard; treat the subtree as
        // opaque rather than recursing into the synthetic call.
        bool TraverseUnaryExprOrTypeTraitExpr(UnaryExprOrTypeTraitExpr* E) {
            if (E && E->getKind() == UETT_AutoRTFMGetMode) {
                return true;
            }
            return RecursiveASTVisitor::TraverseUnaryExprOrTypeTraitExpr(E);
        }
    } V;
    V.TraverseStmt(const_cast<Expr*>(E));
    return V.Found;
}

// Combines two operand polarities under a logical AND (both operands
// must be true). Used for the *true* branch of `A && B` (both true) and
// the *false* branch of `A || B` (both false, via DeMorgan).
//
// Semantics: when both operands are known true, each operand's
// "true-implies" conclusion holds. Vacuous operands contribute nothing
// (act as identity). Conflicting conclusions (Closed vs NotClosed)
// indicate the case is unreachable; we surface that as Unrecognized so
// it can't accidentally be misread as a guard.
CondPolarity ConjunctPolarity(CondPolarity A, CondPolarity B) {
    if (A == CondPolarity::Vacuous) return B;
    if (B == CondPolarity::Vacuous) return A;
    if (A == CondPolarity::Unrecognized || B == CondPolarity::Unrecognized) {
        return CondPolarity::Unrecognized;
    }
    if (A == CondPolarity::None) return B;
    if (B == CondPolarity::None) return A;
    if (A == B) return A;
    // Conflict (Closed vs NotClosed) - either side claims something the
    // other contradicts. The case is unreachable in practice (closed-sense
    // queries are correlated), but surfacing Unrecognized is safer than
    // silently picking a side.
    return CondPolarity::Unrecognized;
}

// Combines two operand polarities under a logical OR (at least one
// operand true). Used for the *true* branch of `A || B` and the *false*
// branch of `A && B` (at least one false). The only conclusion we can
// draw is the one that holds across all disjuncts.
CondPolarity DisjunctPolarity(CondPolarity A, CondPolarity B) {
    if (A == CondPolarity::Vacuous) return B;
    if (B == CondPolarity::Vacuous) return A;
    if (A == CondPolarity::Unrecognized || B == CondPolarity::Unrecognized) {
        return CondPolarity::Unrecognized;
    }
    if (A == CondPolarity::None || B == CondPolarity::None) {
        return CondPolarity::None;
    }
    if (A == B) return A;
    // Disagreeing operands - common conclusion is "we don't know".
    return CondPolarity::None;
}

// Classifies a branch-condition expression for AutoRTFM guard purposes
// as a {TruePolarity, FalsePolarity} pair. The recursion mirrors the
// structure of boolean expressions so combinators compose properly:
//
//   leaf closed-sense query:        {Closed, NotClosed}
//   bool literal `true`:            {None, Vacuous}      (false-case impossible)
//   bool literal `false`:           {Vacuous, None}      (true-case impossible)
//   !E:                             {E.False, E.True}    (swap branches)
//   A && B  (true-branch):          Conjunct(A.T, B.T)   (both true)
//   A && B  (false-branch):         Disjunct(A.F, B.F)   (at least one false)
//   A || B  (true-branch):          Disjunct(A.T, B.T)   (at least one true)
//   A || B  (false-branch):         Conjunct(A.F, B.F)   (both false)
//   c ? a : b                       (both arms must agree per branch)
//   E == bool-lit / E != bool-lit:  combine via polarity-swap on lit value
//   GetContextStatus() == on_track: {Closed, NotClosed}
//   GetContextStatus() != on_track: {NotClosed, Closed}
//
// Anything else that mentions a closed-sense query somewhere returns
// {Unrecognized, Unrecognized} so the user sees the diagnostic note.
// Anything that doesn't mention a query returns {None, None}.
CondClassification ClassifyCondition(
    const Expr* E,
    llvm::DenseMap<const FunctionDecl*, WrapperInfo>& Cache,
    const LocalVarPolarityMap* LocalVars = nullptr) {
    if (!E) {
        return {};
    }
    E = E->IgnoreParenImpCasts();

    // Look up immutable local bool vars whose init was a closed-sense
    // expression. Lets us recognize the
    //   bool x = AutoRTFM::IsClosed(); if (!x) {...}
    // pattern as a guard.
    if (LocalVars) {
        if (const auto* DRE = dyn_cast<DeclRefExpr>(E)) {
            if (const auto* VD = dyn_cast<VarDecl>(DRE->getDecl())) {
                auto It = LocalVars->find(VD->getCanonicalDecl());
                if (It != LocalVars->end()) {
                    return It->second;
                }
            }
        }
    }

    if (const auto* BL = dyn_cast<CXXBoolLiteralExpr>(E)) {
        return BL->getValue()
            ? CondClassification{CondPolarity::None, CondPolarity::Vacuous}
            : CondClassification{CondPolarity::Vacuous, CondPolarity::None};
    }
    if (const auto* IL = dyn_cast<IntegerLiteral>(E)) {
        const uint64_t V = IL->getValue().getZExtValue();
        if (V == 0) {
            return {CondPolarity::Vacuous, CondPolarity::None};
        }
        if (V == 1) {
            return {CondPolarity::None, CondPolarity::Vacuous};
        }
    }

    if (const auto* UO = dyn_cast<UnaryOperator>(E)) {
        if (UO->getOpcode() == UO_LNot) {
            CondClassification Inner = ClassifyCondition(UO->getSubExpr(), Cache, LocalVars);
            return {Inner.FalsePolarity, Inner.TruePolarity};
        }
    }

    if (const auto* BO = dyn_cast<BinaryOperator>(E)) {
        if (BO->getOpcode() == BO_LAnd) {
            CondClassification A = ClassifyCondition(BO->getLHS(), Cache, LocalVars);
            CondClassification B = ClassifyCondition(BO->getRHS(), Cache, LocalVars);
            return {
                ConjunctPolarity(A.TruePolarity, B.TruePolarity),
                DisjunctPolarity(A.FalsePolarity, B.FalsePolarity),
            };
        }
        if (BO->getOpcode() == BO_LOr) {
            CondClassification A = ClassifyCondition(BO->getLHS(), Cache, LocalVars);
            CondClassification B = ClassifyCondition(BO->getRHS(), Cache, LocalVars);
            return {
                DisjunctPolarity(A.TruePolarity, B.TruePolarity),
                ConjunctPolarity(A.FalsePolarity, B.FalsePolarity),
            };
        }
        if (BO->isEqualityOp()) {
            const bool IsEq = BO->getOpcode() == BO_EQ;
            const Expr* LHS = BO->getLHS()->IgnoreParenImpCasts();
            const Expr* RHS = BO->getRHS()->IgnoreParenImpCasts();

            auto AsBoolLiteralValue = [](const Expr* X) -> std::optional<bool> {
                if (const auto* BL = dyn_cast<CXXBoolLiteralExpr>(X)) {
                    return BL->getValue();
                }
                if (const auto* IL = dyn_cast<IntegerLiteral>(X)) {
                    const uint64_t V = IL->getValue().getZExtValue();
                    if (V == 0) return false;
                    if (V == 1) return true;
                }
                return std::nullopt;
            };

            // <expr> == bool-lit (in either order). If Lit==true and IsEq:
            // the cond mirrors <expr>'s polarity. Other combinations are
            // negations.
            auto TryBoolLit = [&](const Expr* Side, const Expr* LitSide)
                -> std::optional<CondClassification> {
                std::optional<bool> Lit = AsBoolLiteralValue(LitSide);
                if (!Lit) return std::nullopt;
                CondClassification Inner = ClassifyCondition(Side, Cache, LocalVars);
                if (Inner.TruePolarity == CondPolarity::None &&
                    Inner.FalsePolarity == CondPolarity::None) {
                    return std::nullopt;  // unrelated equality; defer
                }
                const bool Mirror = IsEq ? *Lit : !*Lit;
                if (Mirror) return Inner;
                return CondClassification{Inner.FalsePolarity, Inner.TruePolarity};
            };
            if (auto R = TryBoolLit(LHS, RHS)) return *R;
            if (auto R = TryBoolLit(RHS, LHS)) return *R;

            // GetContextStatus() == status (or with sides swapped):
            // cond is true iff status equals the queried value. on_track
            // is the only closed status, so a true comparison against it
            // means Closed; a true comparison against any other status
            // proves !Closed (and the false branch is ambiguous).
            auto TryStatus = [&](const Expr* CallSide, const Expr* EnumSide)
                -> std::optional<CondClassification> {
                const auto* Call = dyn_cast<CallExpr>(CallSide);
                if (!Call) return std::nullopt;
                if (QueryOfCall(Call, Cache).Shape != QueryShape::GetContextStatus) {
                    return std::nullopt;
                }
                const EnumConstantDecl* ECD = AsStatusEnumConstantRef(EnumSide);
                if (IsOnTrackStatusEnumConstant(ECD)) {
                    return IsEq
                        ? CondClassification{CondPolarity::Closed, CondPolarity::NotClosed}
                        : CondClassification{CondPolarity::NotClosed, CondPolarity::Closed};
                }
                if (IsNonOnTrackStatusEnumConstant(ECD)) {
                    return IsEq
                        ? CondClassification{CondPolarity::NotClosed, CondPolarity::None}
                        : CondClassification{CondPolarity::None, CondPolarity::NotClosed};
                }
                return std::nullopt;
            };
            if (auto R = TryStatus(LHS, RHS)) return *R;
            if (auto R = TryStatus(RHS, LHS)) return *R;

            // Equality involving a closed-sense query that doesn't match
            // a known shape - flag as Unrecognized so the user sees it.
            if (ContainsClosedSenseQuery(E)) {
                return {CondPolarity::Unrecognized, CondPolarity::Unrecognized};
            }
            return {};
        }
    }

    if (const auto* CO = dyn_cast<ConditionalOperator>(E)) {
        // c ? a : b. The IfStmt-cond block is reached after the ternary
        // evaluates to one of its arms; we don't know which arm
        // statically, so the conclusion must hold across both.
        CondClassification A = ClassifyCondition(CO->getTrueExpr(), Cache, LocalVars);
        CondClassification B = ClassifyCondition(CO->getFalseExpr(), Cache, LocalVars);
        return {
            DisjunctPolarity(A.TruePolarity, B.TruePolarity),
            DisjunctPolarity(A.FalsePolarity, B.FalsePolarity),
        };
    }

    if (const auto* Call = dyn_cast<CallExpr>(E)) {
        const QueryInfo Q = QueryOfCall(Call, Cache);
        if (IsClosedSenseQuery(Q)) {
            return {CondPolarity::Closed, CondPolarity::NotClosed};
        }
        if (IsNotClosedSenseQuery(Q)) {
            // True implies status equals the (non-on_track) value asked
            // about, which is enough to prove !Closed. False leaves us
            // ambiguous (could still be on_track) so the false branch
            // contributes no constraint.
            return {CondPolarity::NotClosed, CondPolarity::None};
        }
        if (ContainsClosedSenseQuery(E)) {
            return {CondPolarity::Unrecognized, CondPolarity::Unrecognized};
        }
        return {};
    }

    if (ContainsClosedSenseQuery(E)) {
        return {CondPolarity::Unrecognized, CondPolarity::Unrecognized};
    }
    return {};
}

// Builds a LocalVarPolarityMap from the BodyPreScan output: for every
// local bool VarDecl whose initializer classifies with a non-None
// polarity and whose value is not written after init, record the
// initializer's polarity. The variable can then stand in for its init
// expression at any DeclRefExpr in a condition.
LocalVarPolarityMap BuildLocalVarPolarityMap(
    const BodyPreScan& PreScan,
    llvm::DenseMap<const FunctionDecl*, WrapperInfo>& WrapperCache) {
    LocalVarPolarityMap Map;
    for (const VarDecl* VD : PreScan.BoolVarDecls) {
        if (PreScan.WrittenVars.contains(VD)) {
            continue;
        }
        // Classify without a LocalVars map: chained references in a
        // bool var's initializer (`bool a = ...; bool b = a && c;`) are
        // not tracked through a. Easy to extend if it ever matters.
        CondClassification C = ClassifyCondition(VD->getInit(), WrapperCache);
        if (C.TruePolarity == CondPolarity::None &&
            C.FalsePolarity == CondPolarity::None) {
            continue;
        }
        Map[VD] = C;
    }
    return Map;
}

// Per-block guard info, populated for every reachable CFG block.
struct BlockGuardInfo {
    CondClassification TerminatorClass;
    // True iff the block contains a call to a closed-sense
    // UnreachableIfTrue wrapper (AutoRTFM::UnreachableIfClosed-style).
    // Elements after the trap in the same block are guaranteed open.
    bool HasInBlockTrap = false;
};

// Block-entry state computed by the fixpoint.
struct BlockState {
    // True iff every path from function entry to this block's first
    // element runs through an open-only-asserting branch edge or an
    // in-block trap upstream.
    bool OpenOnlyAtStart = true;
    // True iff at least one path from function entry to this block
    // passes through a condition that mentioned a closed-sense query
    // but whose shape the recognizer couldn't classify.
    bool HasUnrecAtStart = false;
};

// Bundle of per-CFG state produced by ComputeBlockGuards and consumed
// by the element-walk in RecordFunctionBody.
struct CFGGuardState {
    llvm::DenseMap<const CFGBlock*, BlockGuardInfo> Blocks;
    llvm::DenseMap<const CFGBlock*, BlockState> States;
};

// Returns true iff the CFG edge from a block with terminator-class `C`
// to its successor at slot index `Idx` (0 = true-successor,
// 1 = false-successor by Clang convention) is open-only-asserting:
// the successor is reachable only on a path where we have proven
// !Closed.
bool EdgeAssertsOpenOnly(const CondClassification& C, unsigned Idx) {
    CondPolarity P = (Idx == 0) ? C.TruePolarity : C.FalsePolarity;
    return P == CondPolarity::NotClosed;
}

// True iff either polarity is Unrecognized.
bool ClassIsUnrecognized(const CondClassification& C) {
    return C.TruePolarity == CondPolarity::Unrecognized ||
           C.FalsePolarity == CondPolarity::Unrecognized;
}

// Computes the set of CFG blocks reachable from the function's entry
// block. Returns a BitVector indexed by CFGBlock::getBlockID().
llvm::BitVector ComputeReachableBlocks(const CFG& Cfg) {
    llvm::BitVector Reachable(Cfg.getNumBlockIDs(), false);
    llvm::SmallVector<const CFGBlock*, 32> Worklist;
    Worklist.push_back(&Cfg.getEntry());
    while (!Worklist.empty()) {
        const CFGBlock* B = Worklist.pop_back_val();
        if (!B || Reachable[B->getBlockID()]) {
            continue;
        }
        Reachable[B->getBlockID()] = true;
        for (const CFGBlock* S : B->succs()) {
            if (S) {
                Worklist.push_back(S);
            }
        }
    }
    return Reachable;
}

// Forward one-bit reachability over the CFG. Produces per-block:
//   * OpenOnlyAtStart - AND over reachable preds of
//                       (pred's OpenOnly at end || pred edge asserts !Closed)
//   * HasUnrecAtStart - OR  over reachable preds of
//                       (pred's HasUnrec at end || pred terminator unrecognized)
// Both lattices are one bit per block; convergence is linear in CFG
// edges. The caller drives the per-element walk afterwards.
//
// Source locations of unrecognized guard-shaped conditions are appended
// to `UnrecognizedGuardLocs` in source order, deduplicated by raw
// encoding so the validator emits one note per location.
//
// Conditions the recognizer doesn't understand are conservatively *not*
// treated as guards: an unguarded enable->disable call past such a
// condition still produces a strict error (the user-visible diagnostic
// includes a note pointing at the unrecognized condition).
CFGGuardState ComputeBlockGuards(
    const CFG& Cfg,
    const llvm::BitVector& BlockReachable,
    llvm::DenseMap<const FunctionDecl*, WrapperInfo>& WrapperCache,
    const LocalVarPolarityMap& LocalVars,
    llvm::SmallVectorImpl<SourceLocation>& UnrecognizedGuardLocs) {
    auto IsReachable = [&](const CFGBlock& B) {
        const unsigned ID = B.getBlockID();
        return ID < BlockReachable.size() && BlockReachable[ID];
    };

    CFGGuardState Out;
    auto& Blocks = Out.Blocks;
    auto& States = Out.States;

    // Per-block terminator classification + trap detection.
    for (const CFGBlock* B : Cfg) {
        if (!B || !IsReachable(*B)) {
            continue;
        }
        BlockGuardInfo& Info = Blocks[B];
        // getTerminatorCondition() returns Stmt*. For branching
        // terminators it is always an Expr in practice; dyn_cast_if_present
        // is the safe form.
        if (const auto* Cond =
                dyn_cast_if_present<Expr>(B->getTerminatorCondition())) {
            Info.TerminatorClass = ClassifyCondition(Cond, WrapperCache, &LocalVars);
            if (ClassIsUnrecognized(Info.TerminatorClass)) {
                UnrecognizedGuardLocs.push_back(Cond->getBeginLoc());
            }
        }
        for (const CFGElement& Elt : *B) {
            if (auto MS = Elt.getAs<CFGStmt>()) {
                if (const auto* Call = dyn_cast<CallExpr>(MS->getStmt())) {
                    if (IsClosedSenseTrap(Call, WrapperCache)) {
                        Info.HasInBlockTrap = true;
                        break;
                    }
                }
            }
        }
    }

    // Deduplicate unrecognized-guard locations by raw encoding.
    {
        llvm::SmallDenseSet<unsigned, 4> Seen;
        UnrecognizedGuardLocs.erase(
            std::remove_if(UnrecognizedGuardLocs.begin(),
                           UnrecognizedGuardLocs.end(),
                           [&](SourceLocation L) {
                               return !Seen.insert(L.getRawEncoding()).second;
                           }),
            UnrecognizedGuardLocs.end());
    }

    // Forward worklist over the CFG. Default-constructed BlockState is
    // {OpenOnly=true, HasUnrec=false} - i.e. the optimistic initial
    // value for both monotone lattices. The entry block alone starts
    // {false, false} since it has no incoming open-only assertions.
    const CFGBlock* Entry = &Cfg.getEntry();
    States[Entry] = {false, false};

    auto GetState = [&](const CFGBlock* B) -> BlockState {
        auto It = States.find(B);
        return It == States.end() ? BlockState{} : It->second;
    };

    llvm::SetVector<const CFGBlock*> Worklist;
    Worklist.insert(Entry);
    while (!Worklist.empty()) {
        const CFGBlock* B = Worklist.pop_back_val();
        auto BInfoIt = Blocks.find(B);
        if (BInfoIt == Blocks.end()) {
            continue;
        }
        const BlockGuardInfo& BInfo = BInfoIt->second;
        BlockState BEnd = GetState(B);
        BEnd.OpenOnlyAtStart = BEnd.OpenOnlyAtStart || BInfo.HasInBlockTrap;
        const bool EdgeUnrec = ClassIsUnrecognized(BInfo.TerminatorClass);

        unsigned Idx = 0;
        for (const CFGBlock::AdjacentBlock& A : B->succs()) {
            const unsigned ThisIdx = Idx++;
            const CFGBlock* S = A.getReachableBlock();
            if (!S || !IsReachable(*S)) {
                continue;
            }
            const bool EdgeOO =
                EdgeAssertsOpenOnly(BInfo.TerminatorClass, ThisIdx);
            const bool ContribOO = BEnd.OpenOnlyAtStart || EdgeOO;
            const bool ContribUnrec = BEnd.HasUnrecAtStart || EdgeUnrec;

            BlockState SSt = GetState(S);
            bool Changed = false;
            if (!ContribOO && SSt.OpenOnlyAtStart) {
                SSt.OpenOnlyAtStart = false;  // AND-over-preds
                Changed = true;
            }
            if (ContribUnrec && !SSt.HasUnrecAtStart) {
                SSt.HasUnrecAtStart = true;   // OR-over-preds
                Changed = true;
            }
            if (Changed) {
                States[S] = SSt;
                Worklist.insert(S);
            }
        }
    }

    return Out;
}

}  // namespace

namespace {

// One implicit call edge discovered from a CFGElement that has no source-level
// CallExpr, such as a local or temporary destructor scope-exit, a
// delete-expression destructor, or a cleanup-attribute trampoline. Returns
// {nullptr, {}} for elements we do not harvest.
//
// Base-class and member subobject destructors (CFGBaseDtor and CFGMemberDtor)
// are deliberately not harvested here. The CFG builder drops those elements, or
// resolves a null destructor decl, when a subobject's destructor is a template
// specialization that is not yet available. One such case is a CRTP base whose
// destructor down-calls the most-derived class, because that mutual
// instantiation leaves the base destructor unavailable when the CFG is built.
// The result was an empty callee set for the derived destructor, which hid its
// transitive callees from infer resolution, including any disabled callee that
// should have propagated disable to the destructor. Subobject destructor edges
// are instead enumerated straight from the class declaration by
// EnumerateSubobjectDtors, which is complete by construction and independent
// of CFG state and instantiation order.
struct ImplicitEdge {
    const FunctionDecl* Callee = nullptr;
    SourceLocation Loc;
};

ImplicitEdge ExtractImplicitEdge(const CFGElement& Elt, ASTContext& Ctx) {
    if (auto E = Elt.getAs<CFGAutomaticObjDtor>()) {
        if (const auto* D = E->getDestructorDecl(Ctx)) {
            SourceLocation Loc = E->getTriggerStmt()
                ? E->getTriggerStmt()->getEndLoc()
                : E->getVarDecl()->getLocation();
            return {D, Loc};
        }
    } else if (auto E = Elt.getAs<CFGTemporaryDtor>()) {
        if (const auto* D = E->getDestructorDecl(Ctx)) {
            SourceLocation Loc = E->getBindTemporaryExpr()
                ? E->getBindTemporaryExpr()->getBeginLoc()
                : SourceLocation();
            return {D, Loc};
        }
    } else if (auto E = Elt.getAs<CFGDeleteDtor>()) {
        if (const auto* D = E->getDestructorDecl(Ctx)) {
            SourceLocation Loc = E->getDeleteExpr()
                ? E->getDeleteExpr()->getBeginLoc()
                : SourceLocation();
            return {D, Loc};
        }
    } else if (auto E = Elt.getAs<CFGCleanupFunction>()) {
        if (const auto* D = E->getFunctionDecl()) {
            SourceLocation Loc = E->getVarDecl()
                ? E->getVarDecl()->getLocation()
                : SourceLocation();
            return {D, Loc};
        }
    }
    return {};
}

// Enumerates every base-class and member subobject destructor that a destructor
// body implicitly runs at exit, appending {destructor, location} to `Out`. These
// calls have no source-level CallExpr, and the CFG synthesis of CFGBaseDtor and
// CFGMemberDtor elements is unreliable for them (see ExtractImplicitEdge), so we
// enumerate them straight from the class declaration. A subobject with a trivial
// destructor is skipped, because destroying it is a no-op and it has no
// destructor body to reason about. Virtual bases are included because the
// complete-object destructor destroys them.
//
// Whether these calls run in guaranteed-open context is decided by the caller
// from the guard analysis, not fixed here. A subobject destructor does run
// unconditionally at destructor exit, but the exit itself is open-only when a
// whole-body AutoRTFM::UnreachableIfClosed() (or UnreachableIfTransactional())
// dominates it, exactly as for a local or temporary object destroyed downstream
// of the trap. The caller stamps GuaranteedOpen from the guard state at the
// function's exit.
void EnumerateSubobjectDtors(
    const CXXDestructorDecl* DD, ASTContext& Ctx,
    llvm::SmallVectorImpl<std::pair<const FunctionDecl*, SourceLocation>>& Out) {
    const CXXRecordDecl* RD = DD->getParent();
    if (!RD || !RD->isCompleteDefinition()) {
        return;
    }
    auto AddDtor = [&](QualType T, SourceLocation Loc) {
        const CXXRecordDecl* SubRD =
            Ctx.getBaseElementType(T)->getAsCXXRecordDecl();
        if (!SubRD || !SubRD->isCompleteDefinition() ||
            SubRD->hasTrivialDestructor()) {
            return;
        }
        if (const CXXDestructorDecl* SubDtor = SubRD->getDestructor()) {
            Out.push_back({SubDtor->getCanonicalDecl(), Loc});
        }
    };
    // Non-virtual direct bases come from bases(); all virtual bases (direct or
    // inherited) from vbases(). A direct virtual base appears in both, so skip
    // virtual entries in the bases() pass to destroy each subobject once.
    for (const CXXBaseSpecifier& Base : RD->bases()) {
        if (!Base.isVirtual()) {
            AddDtor(Base.getType(), Base.getBeginLoc());
        }
    }
    for (const CXXBaseSpecifier& VBase : RD->vbases()) {
        AddDtor(VBase.getType(), VBase.getBeginLoc());
    }
    for (const FieldDecl* Field : RD->fields()) {
        AddDtor(Field->getType(), Field->getLocation());
    }
}

}  // namespace

void ModeTracker::RecordFunctionBody(Sema& S, const FunctionDecl* FD,
                                     Stmt* Body) {
    if (!FD || !Body) {
        return;
    }

    // Skip uninstantiated template patterns (function templates, class
    // template members, lambdas inside either). Their specializations
    // are recorded separately when instantiated. Walking the pattern
    // produces false positives because call-site argument processing
    // (where the implicit-mode attribute on lambda parameters is
    // applied) only runs on the non-dependent specialization.
    if (FD->isDependentContext()) {
        return;
    }

    // Allocate (or reset) the entry. A function body may be re-recorded
    // when a template specialization is instantiated late; the second
    // recording is authoritative. Key by the canonical FunctionDecl
    // pointer so the entry is reachable from any redeclaration of FD.
    const FunctionDecl* Canonical = FD->getCanonicalDecl();
    CallGraphEntry& Entry = impl_->CallGraph[Canonical];
    Entry.Callees.clear();

    // Single AST walk: static-init scope tracking, signal flags, local
    // var writes, and local bool VarDecls.
    BodyPreScan PreScan;
    PreScan.TraverseStmt(Body);

    // Enumerate the implicit base-class and member subobject destructor edges
    // straight from the class declaration. Doing this independently of the CFG
    // below keeps the edge set complete even when CFG construction fails or its
    // CFGBaseDtor and CFGMemberDtor synthesis drops a subobject whose destructor
    // is a template specialization that is not yet available. The edges are
    // pushed only after the guard analysis, which decides whether they run in
    // guaranteed-open context. See EnumerateSubobjectDtors and ExtractImplicitEdge.
    llvm::SmallVector<std::pair<const FunctionDecl*, SourceLocation>, 8>
        SubobjectDtors;
    if (const auto* Dtor = dyn_cast<CXXDestructorDecl>(FD)) {
        EnumerateSubobjectDtors(Dtor, S.getASTContext(), SubobjectDtors);
    }
    // A disabled subobject destructor is a potential disabled callee that
    // PreScan cannot see from the body AST, because the call is implicit and has
    // no source-level CallExpr. Fold it into the signal that gates the guard
    // analysis, otherwise the analysis would be skipped and these edges would
    // default to not-guaranteed-open, wrongly flagging them even under a
    // whole-body UnreachableIfClosed().
    bool HasDisabledSubobjectDtor = false;
    for (const auto& [SubDtor, Loc] : SubobjectDtors) {
        autortfm_mode SubMode = autortfm_mode_enable;
        if (!GetMode(SubDtor, SubMode) || SubMode == autortfm_mode_disable ||
            SubMode == autortfm_mode_infer) {
            HasDisabledSubobjectDtor = true;
            break;
        }
    }

    // Shared per-function visited set so a call expression appearing in
    // more than one CFGStmt contributes one edge total.
    llvm::DenseSet<const Expr*> VisitedCalls;

    // Recording a new body invalidates any prior infer-resolution result.
    impl_->CallGraphDirty = true;

    // Build the CFG. PruneTriviallyFalseEdges drops statically-dead
    // arms; the Add* flags surface implicit-dtor / initializer /
    // temporary-dtor / cleanup-function elements that we harvest edges
    // from. `setAllAlwaysAdd()` puts every sub-expression in its own
    // CFGStmt so ClassifyCondition sees them.
    //
    // CFG construction failure is rare for well-formed bodies; fall
    // back to a source-level AST walk that misses implicit dtors but
    // captures explicit calls.
    CFG::BuildOptions BuildOptions;
    BuildOptions.PruneTriviallyFalseEdges = true;
    BuildOptions.AddImplicitDtors = true;
    BuildOptions.AddTemporaryDtors = true;
    BuildOptions.AddInitializers = true;
    BuildOptions.AddCXXDefaultInitExprInCtors = true;
    BuildOptions.AddLifetime = true;
    BuildOptions.setAllAlwaysAdd();
    std::unique_ptr<CFG> CfgPtr =
        CFG::buildCFG(FD, Body, &S.getASTContext(), BuildOptions);
    if (!CfgPtr) {
        // No CFG means no guard analysis, so subobject destructors take the
        // conservative not-guaranteed-open default.
        for (const auto& [SubDtor, Loc] : SubobjectDtors) {
            Entry.Callees.push_back({SubDtor, /*GuaranteedOpen=*/false,
                                     /*HasUnrecognizedGuardOnPath=*/false, Loc});
        }
        CallEdgeCollector Collector(Entry, /*GuaranteedOpen=*/false, /*HasUnrec=*/false,
                                    PreScan.StaticInitNodes, VisitedCalls);
        Collector.TraverseStmt(Body);
        return;
    }
    const CFG& Cfg = *CfgPtr;
    const llvm::BitVector BlockReachable = ComputeReachableBlocks(Cfg);
    auto IsReachable = [&](const CFGBlock& B) {
        const unsigned ID = B.getBlockID();
        return ID < BlockReachable.size() && BlockReachable[ID];
    };

    // The per-edge GuaranteedOpen flag is consumed by the disabled-call
    // validator and infer resolution. For non-enable / non-infer
    // callers, or for callers whose body contains no closed-sense
    // query, or for enable callers with no callee that could resolve
    // to disable, the flag goes unread. Skip the guard analysis when
    // no consumer will see the result; the conservative default is
    // `GuaranteedOpen=false`. A disabled subobject destructor counts as a
    // potential disabled callee here even though PreScan cannot see it, so the
    // analysis still runs and can prove the destructor's exit open-only.
    autortfm_mode CallerDeclaredMode = autortfm_mode_enable;
    const bool HaveMode = GetMode(FD, CallerDeclaredMode);
    bool RunAnalysis = true;
    if (HaveMode &&
        CallerDeclaredMode != autortfm_mode_enable &&
        CallerDeclaredMode != autortfm_mode_infer) {
        RunAnalysis = false;
    } else if (!PreScan.HasClosedSenseQuery) {
        RunAnalysis = false;
    } else if (HaveMode && CallerDeclaredMode == autortfm_mode_enable &&
               !PreScan.HasPotentialDisabledCallee && !HasDisabledSubobjectDtor) {
        RunAnalysis = false;
    }

    CFGGuardState GuardState;
    if (RunAnalysis) {
        // Local bool vars whose value is an immutable copy of a
        // closed-sense expression - lets ClassifyCondition recognize
        // `bool x = AutoRTFM::IsClosed(); if (!x) {...}` as a guard.
        LocalVarPolarityMap LocalVars =
            BuildLocalVarPolarityMap(PreScan, impl_->WrapperCache);
        GuardState = ComputeBlockGuards(Cfg, BlockReachable,
                                        impl_->WrapperCache, LocalVars,
                                        Entry.UnrecognizedGuardLocs);
    }

    // Walk the CFG once, deriving per-element guard state from the
    // block fixpoint and harvesting edges. Within each block, start
    // with the block's AtStart state and flip to true at any in-block
    // trap call.
    //
    // CFGStmt elements get a CallEdgeCollector traversal of the Stmt;
    // implicit destructor / cleanup elements have no source-level
    // CallExpr and are extracted via ExtractImplicitEdge. CXXConstructExpr,
    // CXXNewExpr, and CXXDeleteExpr are caught inside the
    // CallEdgeCollector traversal; CFGInitializer entries are skipped
    // because the CFG builder emits a CFGStmt for the same expression
    // immediately before, so it's already captured.
    for (const CFGBlock* BB : Cfg) {
        if (!BB || !IsReachable(*BB)) {
            continue;
        }
        // When RunAnalysis is false, GuardState is empty and every
        // element gets the conservative (GuaranteedOpen=false, HasUnrec=false)
        // default. When RunAnalysis is true and a reachable block is
        // absent from GuardState.States, that means the fixpoint never
        // forced it off the optimistic {OpenOnly=true, HasUnrec=false}
        // seed - i.e. every path from entry asserts open-only.
        bool CurGuaranteedOpen = false;
        bool BlockHasUnrec = false;
        if (RunAnalysis) {
            auto SIt = GuardState.States.find(BB);
            const BlockState BlockSt =
                (SIt == GuardState.States.end()) ? BlockState{} : SIt->second;
            CurGuaranteedOpen = BlockSt.OpenOnlyAtStart;
            BlockHasUnrec = BlockSt.HasUnrecAtStart;
        }

        for (const CFGElement& Elt : *BB) {
            if (auto MS = Elt.getAs<CFGStmt>()) {
                if (const Stmt* BlockStmt = MS->getStmt()) {
                    CallEdgeCollector Collector(Entry, CurGuaranteedOpen,
                                                BlockHasUnrec,
                                                PreScan.StaticInitNodes,
                                                VisitedCalls);
                    Collector.TraverseStmt(const_cast<Stmt*>(BlockStmt));
                    if (const auto* Call = dyn_cast<CallExpr>(BlockStmt)) {
                        if (IsClosedSenseTrap(Call, impl_->WrapperCache)) {
                            CurGuaranteedOpen = true;
                        }
                    }
                }
                continue;
            }
            ImplicitEdge IE = ExtractImplicitEdge(Elt, S.getASTContext());
            if (IE.Callee) {
                Entry.Callees.push_back({IE.Callee->getCanonicalDecl(),
                                         CurGuaranteedOpen, BlockHasUnrec, IE.Loc});
            }
        }
    }

    // Push the base and member subobject destructor edges. They run at the
    // function's exit, so they are guaranteed open exactly when every path to
    // the exit is open-only, which the guard fixpoint records as the exit
    // block's OpenOnlyAtStart. An absent exit-block state means the fixpoint
    // never forced it off the optimistic open-only seed, i.e. every path
    // asserts open-only. When the analysis was skipped there is no open-only
    // guard to honor, so the edges stay not-guaranteed-open.
    bool SubobjectDtorGuaranteedOpen = false;
    bool SubobjectDtorHasUnrec = false;
    if (RunAnalysis) {
        const CFGBlock& ExitBlock = Cfg.getExit();
        if (IsReachable(ExitBlock)) {
            auto SIt = GuardState.States.find(&ExitBlock);
            const BlockState ExitSt =
                (SIt == GuardState.States.end()) ? BlockState{} : SIt->second;
            SubobjectDtorGuaranteedOpen = ExitSt.OpenOnlyAtStart;
            SubobjectDtorHasUnrec = ExitSt.HasUnrecAtStart;
        }
    }
    for (const auto& [SubDtor, Loc] : SubobjectDtors) {
        Entry.Callees.push_back({SubDtor, SubobjectDtorGuaranteedOpen,
                                 SubobjectDtorHasUnrec, Loc});
    }
}

namespace {

// Returns true if `FD` is something the C++ mangler can name without
// emitting a diagnostic. Function-template patterns, dependent-context
// decls and the constructor / destructor flavours of CXXMethodDecl all
// need special handling that the bare MangleContext::mangleName overload
// cannot provide; external mappings target concrete C-linkage symbols
// anyway, so skipping these does not affect the disable lookup.
bool IsManglableFunctionDecl(const FunctionDecl* FD) {
    if (!FD) {
        return false;
    }
    if (FD->getDescribedFunctionTemplate()) {
        return false;
    }
    if (FD->isDependentContext()) {
        return false;
    }
    if (isa<CXXConstructorDecl>(FD) || isa<CXXDestructorDecl>(FD)) {
        return false;
    }
    // C++20 concepts: a function with a trailing requires-clause carries
    // that expression in its Itanium mangled name. Clang's expression
    // mangler hard-errors on a number of expression kinds (notably
    // __autortfm_get_mode, which would otherwise show up here via
    // AUTORTFM_MODE_OF in a constraint), so refuse to mangle these.
    // External disable mappings target stable named symbols rather than
    // constrained template specializations, so the filter costs us
    // nothing in practice.
    if (FD->getTrailingRequiresClause()) {
        return false;
    }
    return true;
}

// Returns the mangled name a FunctionDecl would emit into LLVM IR.
// For C-linkage functions the un-mangled name is used (matching what
// llvm::Module would see). Returns an empty string for decls that cannot
// be cheaply mangled (see IsManglableFunctionDecl).
std::string GetMangledName(MangleContext& Mangler, const FunctionDecl* FD) {
    if (!IsManglableFunctionDecl(FD)) {
        return {};
    }
    if (!Mangler.shouldMangleDeclName(FD)) {
        if (const IdentifierInfo* II = FD->getIdentifier()) {
            return II->getName().str();
        }
        return {};
    }
    std::string Out;
    llvm::raw_string_ostream OS(Out);
    Mangler.mangleName(FD, OS);
    return Out;
}

// Returns whatever mode is currently attributed to `FD`, consulting the
// resolved-mode table (ResolvedModes, which caches infer-resolution results,
// external-mapping disable overrides, and previously-queried non-infer declared
// modes) and falling back to GetMode. Canonicalizes FD so callers can pass any
// redeclaration.
//
// MAY RETURN autortfm_mode_infer for a function declared infer whose
// mode hasn't been resolved yet. Callers that need a final answer
// should use ModeTracker::ResolveMode, which is built on top of this
// function and adds the infer-resolution tail (template instantiation
// + infer resolution).
//
// This shallow form exists for two callers where ResolveMode's side
// effects would be wrong:
//   - ResolveInferModes itself, which would otherwise re-enter infer
//     resolution and force-instantiate templates mid-iteration over
//     the call graph;
//   - end-of-TU validators (e.g. ValidateDisabledCalls) that have
//     already triggered infer resolution via Finalize and just want
//     to read the resolved state without further AST mutation.
//
// Takes a mutable Impl& because the first lookup of an FD may stamp the
// resolved-mode table, either to record an external-mapping disable override or
// to cache the declared mode so a subsequent query does not have to re-mangle
// FD against the disable index.
autortfm_mode CurrentMode(ModeTracker::Impl& Impl, const FunctionDecl* FD) {
    if (!FD) {
        return autortfm_mode_enable;
    }
    FD = FD->getCanonicalDecl();
    if (auto It = Impl.ResolvedModes.find(FD); It != Impl.ResolvedModes.end()) {
        return It->second;
    }
    // Per-FD lookup in -autortfm-mappings. IsManglableFunctionDecl
    // (consulted via GetMangledName) filters out FDs whose mangling
    // would trip a clang mangler diagnostic, so an empty Name here just
    // means "not eligible for external disable" and we fall through.
    if (!Impl.Mangler) {
        Impl.Mangler.reset(FD->getASTContext().createMangleContext());
    }
    std::string Name = GetMangledName(*Impl.Mangler, FD);
    if (!Name.empty() && Impl.ExternalMappings.IsDisabled(Name)) {
        Impl.ResolvedModes[FD] = autortfm_mode_disable;
        return autortfm_mode_disable;
    }
    autortfm_mode Declared = autortfm_mode_enable;
    if (!GetMode(FD, Declared)) {
        return autortfm_mode_enable;
    }
    // Cache non-infer results so a later query skips the disable
    // lookup. Infer entries are owned by ResolveInferModes, which
    // expects them not to be pre-stamped here.
    if (Declared != autortfm_mode_infer) {
        Impl.ResolvedModes[FD] = Declared;
    }
    return Declared;
}

// Drives `Root`'s transitive callee closure to a recorded, settled state and
// returns the unfrozen `infer` functions it contains, which is the set that
// must be resolved together. Two kinds of not-yet-recorded callee are pulled in
// so the recorded edge set matches what the source defines. A function-template
// specialization whose body has not been instantiated has its instantiation
// forced. A function whose body already exists but was never routed through
// RecordFunctionBody, of which an implicit special member synthesized on demand
// is the common case, has that body recorded here. In both cases the walk then
// recurses into the newly recorded callees.
//
// `Complete` is set to false when a reached `infer` callee has no body available
// in this translation unit, so its transitive callees are unknown and the
// closure cannot yet be resolved to its final answer. That happens for an
// `infer` function forward-declared before this query and defined later in the
// TU, or one whose definition lives in another TU. The caller uses this to avoid
// freezing a provisional result that a later query, or Finalize once the call
// graph is whole, would resolve differently.
//
// The walk treats two kinds of callee as fixed inputs and does not drive them.
// The first is a callee that is already frozen and has a final ResolvedModes
// entry. The second is a callee with a settled non-`infer` declared mode.
//
// Two kinds of callee instead clear `Complete`, because the closure cannot be
// resolved to its final answer while they are outstanding. The first is a
// reached `infer` callee whose body is unavailable in this TU. The second is a
// callee whose mode is not yet determinable, a template or std member whose
// body has not been instantiated in this declaration: it may turn out to be
// `infer` and resolve to `disable`, so it must not be mistaken for the settled
// `enable` that CurrentMode reports for it, and its body is deliberately not
// forced (that would resolve modes out of order and can emit diagnostics that
// ordinary compilation does not). When `Complete` is cleared the caller returns
// a provisional answer without freezing it, and Finalize resolves the function
// on the whole graph.
//
// A visited set bounds cycles such as mutually recursive infer functions. Every
// returned member is guaranteed to have a CallGraph entry, so the scoped
// resolver below can read its edges directly.
llvm::SetVector<const FunctionDecl*>
DriveClosure(ModeTracker& Tracker, ModeTracker::Impl& Impl, Sema* OwningSema,
             const FunctionDecl* Root, bool& Complete) {
    Complete = true;
    llvm::SetVector<const FunctionDecl*> Result;
    llvm::DenseSet<const FunctionDecl*> Visited;
    llvm::SmallVector<const FunctionDecl*, 16> Work;
    Work.push_back(Root->getCanonicalDecl());

    while (!Work.empty()) {
        const FunctionDecl* F = Work.pop_back_val()->getCanonicalDecl();
        if (!Visited.insert(F).second) {
            continue;  // already processed (cycle / shared callee)
        }
        // Frozen entries are immutable fixed inputs; do not re-drive them.
        if (Impl.ResolvedModes.contains(F)) {
            continue;
        }
        // F is already being driven by an outer, still-active DriveClosure,
        // reached here through re-entrant constant-expression evaluation during a
        // forced instantiation. Its final mode is not known yet, and this nested
        // walk must not re-drive it, freeze it, or release the outer's in-progress
        // claim. Mark the closure incomplete and leave F to the outer pass, a
        // later query, or Finalize. This mirrors the InProgress short-circuit in
        // ResolveMode; without it the fixed input would be read as the provisional
        // enable that CurrentMode reports for an unresolved infer function.
        if (Impl.InProgress.contains(F)) {
            Complete = false;
            continue;
        }
        // A callee with a settled non-`infer` declared mode (enable, disable,
        // open, or internal) is a fixed input that CurrentMode reads directly,
        // so it does not need driving. Skip it.
        autortfm_mode Declared = autortfm_mode_enable;
        const bool HaveMode = GetMode(F, Declared);
        if (HaveMode && Declared != autortfm_mode_infer) {
            continue;
        }
        // GetMode could not decide F's mode: F is a template or std member whose
        // body has not been instantiated in this declaration. Its mode is
        // genuinely unknown, and once the body exists it may be `infer` and
        // resolve to `disable`, so it is NOT the settled `enable` that
        // CurrentMode reports for it. Freezing the querying function against that
        // fallback is the bug this guards against: an implicit derived
        // destructor reaching `disable` only through such a base was wrongly
        // frozen `enable`.
        //
        // Do not force F's body to learn its mode. Forcing instantiation here
        // resolves modes in a different order from ordinary compilation, and can
        // materialize a body that is ill-formed in the current context, for
        // instance a TUniquePtr deleter that deletes a still-incomplete type,
        // emitting diagnostics the ordinary build never would. Instead mark the
        // closure incomplete, exactly as for a reached `infer` callee with no
        // body: the caller returns a sound provisional answer without freezing
        // it, and Finalize (or a later query once the body has been recorded)
        // resolves it on the whole graph, where every dependency is available.
        if (!HaveMode) {
            Complete = false;
            continue;
        }
        // Claim F as in-progress before forcing its body so a constant-
        // expression query that re-enters ResolveMode while F is being
        // instantiated (for instance via an NSDMI or default argument) reads
        // the safe default instead of recursively re-instantiating F. Cleared
        // by the caller (ResolveMode) once the closure is frozen.
        Impl.InProgress.insert(F);

        // For a function-template specialization whose body has not been
        // instantiated yet, force it so its call edges are recorded.
        if (OwningSema && !Impl.CallGraph.contains(F) &&
            F->isTemplateInstantiation() && !F->hasBody()) {
            SourceLocation Loc = F->getLocation();
            OwningSema->InstantiateFunctionDefinition(
                Loc, const_cast<FunctionDecl*>(F),
                /*Recursive=*/true, /*DefinitionRequired=*/false,
                /*AtEndOfTU=*/false);
        }

        // For a function whose body exists but was never routed through
        // RecordFunctionBody, record it now so its call edges join the closure.
        // An implicit special member synthesized on demand is the common case:
        // Sema does not route its synthesized body through the recording hook,
        // so without this its edge set would be empty and a disabled subobject
        // callee could not propagate disable to F. This mirrors what
        // RecordImplicitBodies does at end of TU, brought forward so an on-demand
        // query resolves on the same complete closure.
        if (OwningSema && !Impl.CallGraph.contains(F) && F->hasBody()) {
            if (Stmt* Body = F->getBody()) {
                Tracker.RecordFunctionBody(*OwningSema, F, Body);
            }
        }

        auto It = Impl.CallGraph.find(F);
        if (It == Impl.CallGraph.end()) {
            // F is `infer` but its body is not available in this TU and could
            // not be forced or recorded, so its transitive callees are unknown
            // and the closure is not resolvable to a final answer yet. Release
            // the in-progress claim and mark the closure incomplete.
            Complete = false;
            Impl.InProgress.erase(F);
            continue;
        }
        Result.insert(F);

        // Snapshot callee pointers before recursing: a later forced
        // instantiation or body recording can rehash Impl.CallGraph and
        // invalidate `It`.
        llvm::SmallVector<const FunctionDecl*, 8> Callees;
        for (const CallGraphEntry::Edge& Edge : It->second.Callees) {
            if (Edge.Callee) {
                Callees.push_back(Edge.Callee->getCanonicalDecl());
            }
        }
        for (const FunctionDecl* Callee : Callees) {
            Work.push_back(Callee);
        }
    }
    return Result;
}

// Resolves the functions in `Closure` to either `enable` or `disable`. The
// closure is the set of unfrozen `infer` functions from a single query's
// transitive callee closure, and every member has a CallGraph entry (see
// DriveClosure). Frozen and non-infer callees outside the closure are read
// through CurrentMode as fixed inputs.
//
// A member with an unguarded edge to a non-infer disabled callee is marked
// disabled, and that status propagates backward through the called-by graph
// among the closure members. Every remaining member becomes enable. On return
// each member is frozen into ResolvedModes. Existing entries are never erased,
// because a mode is immutable once frozen.
void ResolveInferModes(ModeTracker::Impl& Impl,
                       const llvm::SetVector<const FunctionDecl*>& Closure) {
    const llvm::SetVector<const FunctionDecl*>& InferFunctions = Closure;

    // Drop any stale disable reason for the members we are about to re-decide.
    // Reasons for functions outside this closure (frozen by an earlier query)
    // describe their own diagnostic chains and must survive.
    for (const FunctionDecl* FD : InferFunctions) {
        Impl.InferredDisableReason.erase(FD);
    }

    // Build the reverse graph (called-by) among the closure's infer functions,
    // and seed the worklist with members that directly call a non-infer
    // disabled callee via an unguarded edge.
    llvm::DenseMap<const FunctionDecl*,
                   llvm::SmallVector<const FunctionDecl*, 4>>
        CalledBy;
    llvm::SetVector<const FunctionDecl*> ToDisable;

    for (const FunctionDecl* F : InferFunctions) {
        for (const auto& Edge : Impl.CallGraph[F].Callees) {
            if (Edge.GuaranteedOpen || !Edge.Callee) {
                continue;
            }
            autortfm_mode CalleeMode = CurrentMode(Impl, Edge.Callee);
            if (CalleeMode == autortfm_mode_infer) {
                CalledBy[Edge.Callee].push_back(F);
            } else if (CalleeMode == autortfm_mode_disable) {
                if (!Impl.InferredDisableReason.contains(F)) {
                    Impl.InferredDisableReason[F] = Edge.Callee;
                    ToDisable.insert(F);
                }
            }
        }
    }

    // Propagate disabled status through the called-by graph.
    while (!ToDisable.empty()) {
        const FunctionDecl* F = ToDisable.back();
        ToDisable.pop_back();

        auto Existing = Impl.ResolvedModes.find(F);
        if (Existing != Impl.ResolvedModes.end() &&
            Existing->second == autortfm_mode_disable) {
            continue;
        }
        Impl.ResolvedModes[F] = autortfm_mode_disable;

        auto It = CalledBy.find(F);
        if (It == CalledBy.end()) {
            continue;
        }
        for (const FunctionDecl* Caller : It->second) {
            auto CallerExisting = Impl.ResolvedModes.find(Caller);
            if (CallerExisting != Impl.ResolvedModes.end() &&
                CallerExisting->second == autortfm_mode_disable) {
                continue;
            }
            Impl.InferredDisableReason.try_emplace(Caller, F);
            ToDisable.insert(Caller);
        }
    }

    // Remaining infer functions become enable.
    for (const FunctionDecl* F : InferFunctions) {
        if (!Impl.ResolvedModes.contains(F)) {
            Impl.ResolvedModes[F] = autortfm_mode_enable;
        }
    }
}

// Resolves and freezes the global remainder as a single closure. The remainder
// is every recorded `infer` function that an on-demand ResolveMode query has
// not already frozen. Finalize uses this once pending instantiations are
// complete, so the call graph is already whole and no driving is needed.
void ResolveInferModes(ModeTracker::Impl& Impl) {
    llvm::SetVector<const FunctionDecl*> Remainder;
    for (auto& [FD, _] : Impl.CallGraph) {
        const FunctionDecl* Canonical = FD->getCanonicalDecl();
        if (Impl.ResolvedModes.contains(Canonical)) {
            continue;  // already frozen
        }
        autortfm_mode Declared = autortfm_mode_enable;
        if (GetMode(Canonical, Declared) && Declared == autortfm_mode_infer) {
            Remainder.insert(Canonical);
        }
    }
    if (!Remainder.empty()) {
        ResolveInferModes(Impl, Remainder);
    }
}

// Classifies a FunctionDecl into one of the kinds the AutoRTFM diagnostic
// messages distinguish ("function" / "copy constructor" / "destructor" /
// ...). The integer is consumed by the %select{...} fields in the diagnostic
// definitions and must stay in sync with their option order.
//
// The "lambda" kind is reserved for a closure type's call operator, where
// the bare function name printed by clang ("(lambda at ...)") gives the
// user no clue what kind of call this is. Implicit special members of a
// closure type still classify as "copy constructor" / "destructor" / etc.
// because that disambiguation is what's actually useful in the diagnostic.
enum AutoRTFMFunctionDeclKind : unsigned {
    FDK_Function = 0,
    FDK_Lambda = 1,
    FDK_DefaultConstructor = 2,
    FDK_CopyConstructor = 3,
    FDK_MoveConstructor = 4,
    FDK_Constructor = 5,
    FDK_Destructor = 6,
    FDK_CopyAssignmentOperator = 7,
    FDK_MoveAssignmentOperator = 8,
};

unsigned ClassifyFunctionDecl(const FunctionDecl* FD) {
    if (!FD) {
        return FDK_Function;
    }
    if (const auto* Ctor = dyn_cast<CXXConstructorDecl>(FD)) {
        if (Ctor->isDefaultConstructor()) return FDK_DefaultConstructor;
        if (Ctor->isCopyConstructor())    return FDK_CopyConstructor;
        if (Ctor->isMoveConstructor())    return FDK_MoveConstructor;
        return FDK_Constructor;
    }
    if (isa<CXXDestructorDecl>(FD)) {
        return FDK_Destructor;
    }
    if (const auto* MD = dyn_cast<CXXMethodDecl>(FD)) {
        if (MD->isCopyAssignmentOperator()) return FDK_CopyAssignmentOperator;
        if (MD->isMoveAssignmentOperator()) return FDK_MoveAssignmentOperator;
        const CXXRecordDecl* Parent = MD->getParent();
        if (Parent && Parent->isLambda() &&
            MD->getOverloadedOperator() == OO_Call) {
            return FDK_Lambda;
        }
    }
    return FDK_Function;
}


}  // namespace

// When set, the frontend skips emitting the disabled-call diagnostic.
// Passed by callers as `-mllvm -autortfm-no-validate-disabled-calls`
// (cl::opt registrations are process-global, so an -mllvm flag reaches
// this opt even though the consumer is in the Clang frontend rather
// than an LLVM pass).
static llvm::cl::opt<bool> NoValidateDisabledCallsOpt(
    "autortfm-no-validate-disabled-calls",
    llvm::cl::desc("Suppress the AutoRTFM disabled-call validator"),
    llvm::cl::init(false));

static bool IsDisabledCallValidationSuppressed() {
    return NoValidateDisabledCallsOpt.getValue();
}

// Mirror of NoValidateDisabledCallsOpt above, for the override-mode validator.
static llvm::cl::opt<bool> NoValidateOverrideModesOpt(
    "autortfm-no-validate-override-modes",
    llvm::cl::desc("Suppress the AutoRTFM virtual-override mode-mismatch "
                   "validator"),
    llvm::cl::init(false));

static bool IsOverrideModeValidationSuppressed() {
    return NoValidateOverrideModesOpt.getValue();
}

// Mirror of NoValidateDisabledCallsOpt above, for the caller-must-be-enabled
// validator.
static llvm::cl::opt<bool> NoValidateCallerMustBeEnabledOpt(
    "autortfm-no-validate-caller-must-be-enabled",
    llvm::cl::desc("Suppress the AutoRTFM caller-must-be-enabled validator"),
    llvm::cl::init(false));

static bool IsCallerMustBeEnabledValidationSuppressed() {
    return NoValidateCallerMustBeEnabledOpt.getValue();
}

// Emits a note pointing at the location of the AUTORTFM_* attribute that
// resolved `FD`'s mode. If the attribute lives on an enclosing declaration
// (e.g. a class with [[clang::autortfm(disable)]]), the note also names
// that declaration so the user can see why `FD` is in this mode.
static void EmitModeAttributeNote(DiagnosticsEngine& Diags,
                                  const FunctionDecl* FD) {
    if (!FD) {
        return;
    }
    autortfm_mode Mode{};
    const Decl* SourceDecl = nullptr;
    if (!GetMode(FD, Mode, &SourceDecl) || !SourceDecl) {
        return;
    }
    const AutoRTFMAttr* Attr = SourceDecl->getAttr<AutoRTFMAttr>();
    if (!Attr) {
        return;
    }
    // Resolve macro expansions to the file-level invocation site so Clang
    // doesn't emit a "note: expanded from macro 'AUTORTFM_DISABLE'" note
    // pointing into Defines.h - the attribute's spelling location lives
    // inside the AUTORTFM_* macro body and would otherwise trigger one.
    const SourceManager& SM = FD->getASTContext().getSourceManager();
    SourceLocation AttrLoc = SM.getFileLoc(Attr->getLocation());
    const char* AttrName = ModeAttributeName(Mode);
    // When the attribute lives on the function itself, or on an unnamed
    // enclosing decl we can't describe, fall back to the plain note.
    const NamedDecl* Named =
        (SourceDecl == FD) ? nullptr : dyn_cast<NamedDecl>(SourceDecl);
    if (!Named) {
        Diags.Report(AttrLoc, diag::note_autortfm_mode_attribute_declared_here)
            << AttrName;
        return;
    }
    const char* Kind = "declaration";
    if      (isa<CXXRecordDecl>(SourceDecl)) Kind = "class";
    else if (isa<FunctionDecl>(SourceDecl))  Kind = "function";
    else if (isa<NamespaceDecl>(SourceDecl)) Kind = "namespace";
    Diags.Report(AttrLoc, diag::note_autortfm_mode_attribute_declared_on_here)
        << AttrName << Kind << Named;
}

// Walks the call graph and emits a diagnostic for every unguarded call
// from an AutoRTFM-enabled function to a disabled function. Emits
// standard Clang diagnostics so source locations, macro stacks and
// template-instantiation contexts are surfaced properly.
//
// Must run after infer resolution so `infer` functions have their
// resolved modes, and after external mappings have been applied.
static void ValidateDisabledCalls(Sema& S, ModeTracker::Impl& Impl) {
    if (IsDisabledCallValidationSuppressed()) {
        return;
    }
    DiagnosticsEngine& Diags = S.getDiagnostics();
    for (const auto& Pair : Impl.CallGraph) {
        const FunctionDecl* CallerFD = Pair.first;
        const CallGraphEntry& Entry = Pair.second;
        if (!CallerFD) {
            continue;
        }
        autortfm_mode CallerMode = CurrentMode(Impl, CallerFD);
        // Only AutoRTFM-enabled callers participate in the closed-context
        // contract. Disable, open, and internal callers all run outside the
        // closed clone and may freely call disabled functions; unresolved
        // infer callers (body not visible in this TU) are not yet
        // committed to either side of the boundary and are also exempt.
        if (CallerMode != autortfm_mode_enable) {
            continue;
        }
        for (const auto& Edge : Entry.Callees) {
            if (Edge.GuaranteedOpen || !Edge.Callee) {
                continue;
            }
            autortfm_mode CalleeMode = CurrentMode(Impl, Edge.Callee);
            if (CalleeMode != autortfm_mode_disable) {
                continue;
            }

            // Main error at the call site.
            Diags.Report(Edge.Loc,
                         diag::err_autortfm_call_disabled_from_enabled)
                << ClassifyFunctionDecl(Edge.Callee) << Edge.Callee
                << ClassifyFunctionDecl(CallerFD) << CallerFD;

            // Walk the inference chain: if Edge.Callee was inferred to
            // disable (rather than declared so), emit one note per
            // intermediate inferred function, then the root explicit-
            // disable callee.
            const FunctionDecl* Cursor = Edge.Callee;
            llvm::SmallPtrSet<const FunctionDecl*, 8> Seen;
            Seen.insert(Cursor);
            while (true) {
                auto It = Impl.InferredDisableReason.find(Cursor);
                if (It == Impl.InferredDisableReason.end()) {
                    break;
                }
                Diags.Report(Cursor->getLocation(),
                             diag::note_autortfm_call_chain_via_inferred)
                    << ClassifyFunctionDecl(Cursor) << Cursor;
                Cursor = It->second;
                if (!Seen.insert(Cursor).second) {
                    break;  // cycle guard
                }
            }

            if (Cursor) {
                Diags.Report(
                    Cursor->getLocation(),
                    diag::note_autortfm_disabled_callee_declared_here)
                    << ClassifyFunctionDecl(Cursor) << Cursor;
                // When the disable attribute lives on an enclosing
                // declaration (e.g. a class), or on a different decl than
                // where the function appears in source, point the user at
                // the attribute itself.
                EmitModeAttributeNote(Diags, Cursor);
            }

            // If this call site is downstream of one or more
            // guard-shaped conditions the recognizer couldn't classify,
            // emit a note for each so the user can see why their
            // intended guard (e.g. an unusual `if (...)` or an
            // unsupported wrapper around AutoRTFM::IsClosed) didn't
            // suppress this error. Notes are emitted only for paths
            // that actually reach this call site, but coverage is at
            // the function level: we don't filter to "this specific
            // unrecognized condition dominates this call" because the
            // OR-over-paths bit suffices to show users where to look.
            if (Edge.HasUnrecognizedGuardOnPath) {
                for (SourceLocation Loc : Entry.UnrecognizedGuardLocs) {
                    Diags.Report(Loc, diag::note_autortfm_unrecognized_guard);
                }
            }

            // Actionable advice followed by a pointer to the docs.
            Diags.Report(Edge.Loc, diag::note_autortfm_disabled_call_fixit);
            Diags.Report(Edge.Loc, diag::note_autortfm_see_modes_and_attributes_doc);
        }
    }
}

// Resolves FD's mode to a final value and never returns autortfm_mode_infer.
// The mode is computed the first time it is queried, from the functions FD
// transitively calls, and cached whenever that transitive set is fully known.
// The steps are:
//   1. Delegate the prologue to CurrentMode, which checks the resolved-mode
//      table, then the external mappings, then falls back to GetMode's declared
//      mode, and may return infer. If the result is not infer, return it,
//      because it is already cached or is a declared mode.
//   2. If another query is already resolving FD, which happens during
//      re-entrant constant-expression evaluation inside a forced instantiation,
//      return the safe default and let that query cache the real answer.
//   3. Otherwise walk FD's transitive callees with DriveClosure, propagate
//      disable across them, and read FD's result.
//   4. Freeze the closure only when DriveClosure reports it complete, meaning
//      every reachable infer function had a body to resolve from. When it is
//      incomplete, because some reachable infer function's body is not yet
//      available in this TU, the answer is the sound provisional default but is
//      not frozen: the missing body may appear later in this TU (a definition
//      further down, or an implicit special member synthesized on demand), and
//      that later definition-time query, or Finalize once the graph is whole,
//      must be free to resolve these functions on their real closure. Freezing a
//      partial-graph answer would pin it forever. An explicit AUTORTFM_INFER
//      declaration with no visible body anywhere gets a diagnostic from
//      ValidateInferBodies.
//
// This is the canonical public entry point for the question "what mode is FD?".
// External callers such as CodeGen's call-site marker decisions,
// __autortfm_get_mode constant evaluation, and ResolveModeForCodeGen should all
// use it. The lighter CurrentMode exists for callers that must avoid
// ResolveMode's side effects, namely template instantiation and walking the
// callee graph. See its doc comment for details.
autortfm_mode ModeTracker::ResolveMode(const FunctionDecl* FD) {
    if (!FD) {
        return autortfm_mode_enable;
    }

    // Canonicalize so a query against any redeclaration of FD hits the same
    // resolved-mode table entry, and so the frozen/in-progress lookups below
    // use the same key DriveClosure does.
    FD = FD->getCanonicalDecl();

    // Shared prologue. Look up the resolved-mode table for a frozen entry, check
    // the external mappings, and fall back to the declared mode. This may return
    // infer for an unresolved infer function.
    autortfm_mode Mode = CurrentMode(*impl_, FD);
    if (Mode != autortfm_mode_infer) {
        return Mode;
    }

    // FD's closure is already being driven, which happens when a forced
    // instantiation evaluated a constant expression, an NSDMI or a default
    // argument, that queried FD again. Return the safe default and let the
    // in-progress pass freeze the real answer once the closure is complete.
    if (impl_->InProgress.contains(FD)) {
        return autortfm_mode_enable;
    }

    // Drive FD's transitive callee closure to a recorded, settled state, which
    // forces instantiation of every pending template specialization it reaches
    // and records any body that exists but was not routed through
    // RecordFunctionBody, and resolve the unfrozen infer functions it contains
    // together. DriveClosure marks each member in progress, so clear those marks
    // once resolution is done.
    bool Complete = true;
    llvm::SetVector<const FunctionDecl*> Closure =
        DriveClosure(*this, *impl_, impl_->OwningSema, FD, Complete);
    if (!Closure.empty()) {
        ResolveInferModes(*impl_, Closure);
    }
    for (const FunctionDecl* Member : Closure) {
        impl_->InProgress.erase(Member);
    }

    // Read FD's resolved mode. It is absent only when FD itself had no body to
    // drive, in which case enable is the sound default.
    autortfm_mode Resolved = autortfm_mode_enable;
    if (auto It = impl_->ResolvedModes.find(FD);
        It != impl_->ResolvedModes.end()) {
        Resolved = It->second;
    }

    // If any reachable infer function's body was unavailable, the closure was
    // resolved from an incomplete call graph. Roll back the provisional entries
    // so nothing is pinned to a partial-graph answer; Finalize (or a later query
    // once the body is recorded) resolves them on the full closure. A frozen
    // result is only kept when the whole closure was known.
    if (!Complete) {
        for (const FunctionDecl* Member : Closure) {
            impl_->ResolvedModes.erase(Member);
            impl_->InferredDisableReason.erase(Member);
        }
    }

    return Resolved;
}

// Walks every recorded call edge and emits a diagnostic for any
// explicitly-AUTORTFM_INFER-annotated callee that has no visible body
// in this TU. Without a body the resolver cannot tell whether to treat
// the function as enable or disable. The diagnostic is scoped to
// callees that appear in the call graph (rather than every TU-level
// FunctionDecl) so declarations referenced only via `&Class::Foo` in
// `static_assert` - which never reach IR emission - do not produce
// spurious errors.
static void ValidateInferBodies(Sema& S, ModeTracker::Impl& Impl) {
    DiagnosticsEngine& Diags = S.getDiagnostics();
    llvm::DenseSet<const FunctionDecl*> Reported;
    for (const auto& Pair : Impl.CallGraph) {
        for (const CallGraphEntry::Edge& Edge : Pair.second.Callees) {
            const FunctionDecl* FD = Edge.Callee;
            if (!FD || !Reported.insert(FD).second) {
                continue;
            }
            if (FD->hasBody()) {
                continue;
            }
            if (FD->getDescribedFunctionTemplate()) {
                continue;
            }
            // Implicit (compiler-generated) functions cannot have a user-
            // written body. They inherit AUTORTFM_INFER from an enclosing
            // class attribute (per the lexical+semantic attribute walk).
            // The user has no way to add a body for them, so requiring one
            // here is wrong. Their effective mode is derivable from the
            // members'/bases' corresponding special members, which Sema
            // synthesizes when the implicit body is actually needed; at
            // that point the synthesized body is recorded like any other
            // and feeds the SCC infer resolution normally. Until then
            // we leave the implicit function at `infer`, which the
            // "remaining infer -> enable" tail of infer resolution
            // resolves safely.
            if (FD->isImplicit()) {
                continue;
            }
            autortfm_mode Declared = autortfm_mode_enable;
            const Decl* SourceDecl = nullptr;
            if (!GetMode(FD, Declared, &SourceDecl)) {
                continue;
            }
            if (Declared != autortfm_mode_infer) {
                continue;
            }
            // Only error for *explicit* AUTORTFM_INFER annotations
            // (SourceDecl is non-null). The template/std heuristic that
            // defaults to infer leaves SourceDecl null and silently
            // falls back to enable.
            if (!SourceDecl) {
                continue;
            }
            Diags.Report(FD->getLocation(),
                         diag::err_autortfm_infer_without_body)
                << ClassifyFunctionDecl(FD) << FD;
        }
    }
}

// True iff `D` or any enclosing decl (lexical or semantic parent) carries
// AutoRTFMOverrideMayDisable. Matches the propagation rules used by
// [[clang::autortfm]] and [[clang::autortfm_no_sanitize]].
static bool DeclOrEnclosingHasMayDisable(const Decl* D) {
    if (!D) {
        return false;
    }
    llvm::SmallPtrSet<const Decl*, 8> Visited;
    llvm::SmallVector<const Decl*, 8> Current;
    llvm::SmallVector<const Decl*, 8> Next;
    Current.push_back(D);
    Visited.insert(D);
    while (!Current.empty()) {
        for (const Decl* Cur : Current) {
            if (Cur->hasAttr<AutoRTFMOverrideMayDisableAttr>()) {
                return true;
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
    return false;
}

// True iff `MD`, any virtual it transitively overrides, or any decl
// enclosing such a virtual carries AutoRTFMOverrideMayDisable. The opt-in
// is therefore inherited down the override chain: a multi-level hierarchy
// only needs the attribute on the topmost permitting base.
static bool BaseChainPermitsDisable(const CXXMethodDecl* MD) {
    if (!MD) {
        return false;
    }
    llvm::SmallPtrSet<const CXXMethodDecl*, 8> Visited;
    llvm::SmallVector<const CXXMethodDecl*, 8> Worklist;
    Worklist.push_back(MD);
    while (!Worklist.empty()) {
        const CXXMethodDecl* Cur = Worklist.pop_back_val();
        if (!Cur || !Visited.insert(Cur).second) {
            continue;
        }
        if (DeclOrEnclosingHasMayDisable(Cur)) {
            return true;
        }
        for (const CXXMethodDecl* Up : Cur->overridden_methods()) {
            Worklist.push_back(Up);
        }
    }
    return false;
}

// For each recorded method body that is a virtual override, flag the
// runtime-unsafe enable-base + disable-override pair. Closed dispatch
// through an enable base virtual routes via autortfm_lookup_function on
// the vtable slot, which has nothing to return for a disable override
// (no closed clone, no mode trampoline) and crashes at runtime. Other
// base/override mode combinations are safe; see Design.md for the
// per-case analysis.
//
// Iterates `Impl.CallGraph` rather than every CXXMethodDecl in the TU,
// matching ValidateDisabledCalls. Overrides declared but defined in
// another TU are validated when that TU compiles.
static void ValidateVirtualOverrideModes(Sema& S, ModeTracker::Impl& Impl) {
    if (IsOverrideModeValidationSuppressed()) {
        return;
    }
    DiagnosticsEngine& Diags = S.getDiagnostics();
    for (const auto& Pair : Impl.CallGraph) {
        const auto* OverrideMD = dyn_cast_if_present<CXXMethodDecl>(Pair.first);
        if (!OverrideMD) {
            continue;
        }
        if (OverrideMD->size_overridden_methods() == 0) {
            continue;
        }
        autortfm_mode OverrideMode = CurrentMode(Impl, OverrideMD);
        // Only a disable override is at risk; other modes are safe
        // regardless of base mode.
        if (OverrideMode != autortfm_mode_disable) {
            continue;
        }
        for (const CXXMethodDecl* BaseMD : OverrideMD->overridden_methods()) {
            if (!BaseMD) {
                continue;
            }
            autortfm_mode BaseMode = CurrentMode(Impl, BaseMD);
            // Unresolved infer base - validated in the TU that defines it.
            if (BaseMode == autortfm_mode_infer) {
                continue;
            }
            // Only an enable base hits the unsafe lookup path (see above).
            if (BaseMode != autortfm_mode_enable) {
                continue;
            }
            // Caller-side opt-in: callers must guard the lookup themselves.
            if (BaseChainPermitsDisable(BaseMD)) {
                continue;
            }

            Diags.Report(OverrideMD->getLocation(),
                         diag::err_autortfm_override_mode_mismatch)
                << ClassifyFunctionDecl(OverrideMD) << OverrideMD
                << ModeAttributeName(OverrideMode)
                << ClassifyFunctionDecl(BaseMD)
                << ModeAttributeName(BaseMode);
            Diags.Report(BaseMD->getLocation(),
                         diag::note_autortfm_overridden_method_declared_here)
                << ClassifyFunctionDecl(BaseMD) << BaseMD
                << ModeAttributeName(BaseMode);
            // Point at each mode attribute (may live on an enclosing class).
            EmitModeAttributeNote(Diags, OverrideMD);
            EmitModeAttributeNote(Diags, BaseMD);
            Diags.Report(OverrideMD->getLocation(),
                         diag::note_autortfm_override_mode_fixit);
            Diags.Report(OverrideMD->getLocation(),
                         diag::note_autortfm_see_modes_and_attributes_doc);
        }
    }
}

// Walks every recorded call edge and emits a diagnostic for any call to a
// function marked [[clang::autortfm_caller_must_be_enabled]] whose caller is
// *unconditionally* non-enabled (disable, open, or internal). This is the
// inverse of ValidateDisabledCalls: the constraint is declared on the callee,
// and it is the caller's mode that must be enable.
//
// "Unconditionally" is deliberate. Only a caller whose mode is fixed by an
// explicit, non-conditional [[clang::autortfm(mode)]] attribute (on the function
// or an enclosing declaration) is flagged. A caller whose mode is inferred
// (AUTORTFM_INFER, or the template/std default), or is set only by a conditional
// attribute (AUTORTFM_DISABLE_IF and friends), is never flagged even if it
// happens to resolve to disable, because the author did not commit it
// unconditionally to a non-enabled mode. External-mapping disables are likewise
// not flagged, since the author cannot annotate the caller.
//
// The annotated APIs (AutoRTFM::Open / OnCommit / OnAbort, ...) only behave
// transactionally when reached from an enabled function's closed clone. From
// open, disabled, or internal code they silently run immediately or drop the
// work, so an unconditional such caller is almost always a bug. Call-site guards
// do not exempt the call, because the caller's mode is a whole-function property
// and the APIs still no-op even under a runtime guard from non-enabled code.
static void ValidateCallerMustBeEnabled(Sema& S, ModeTracker::Impl& Impl) {
    if (IsCallerMustBeEnabledValidationSuppressed()) {
        return;
    }
    DiagnosticsEngine& Diags = S.getDiagnostics();
    for (const auto& Pair : Impl.CallGraph) {
        const FunctionDecl* CallerFD = Pair.first;
        const CallGraphEntry& Entry = Pair.second;
        if (!CallerFD) {
            continue;
        }
        // Only an unconditionally declared mode counts. Inferred, defaulted,
        // conditional, and external-mapping modes are all skipped.
        autortfm_mode CallerMode{};
        if (!GetUnconditionalAutoRTFMMode(CallerFD, CallerMode)) {
            continue;
        }
        // enable is exactly what these callees require; infer (declared
        // AUTORTFM_INFER) is a derived mode and is not treated as an
        // unconditional commitment. Only disable, open, and internal are flagged.
        if (CallerMode != autortfm_mode_disable &&
            CallerMode != autortfm_mode_open &&
            CallerMode != autortfm_mode_internal) {
            continue;
        }
        for (const auto& Edge : Entry.Callees) {
            if (!Edge.Callee) {
                continue;
            }
            if (!RequiresEnabledCaller(Edge.Callee)) {
                continue;
            }

            // Main error at the call site.
            Diags.Report(Edge.Loc,
                         diag::err_autortfm_call_requires_enabled_caller)
                << ClassifyFunctionDecl(Edge.Callee) << Edge.Callee
                << ClassifyFunctionDecl(CallerFD) << CallerFD
                << ModeAttributeName(CallerMode);

            // Point at the callee that carries the requirement.
            Diags.Report(
                Edge.Callee->getLocation(),
                diag::note_autortfm_caller_must_be_enabled_declared_here)
                << ClassifyFunctionDecl(Edge.Callee) << Edge.Callee;

            // Show where the caller's non-enabled mode came from (the attribute
            // may live on an enclosing class).
            EmitModeAttributeNote(Diags, CallerFD);

            // Actionable advice followed by a pointer to the docs.
            Diags.Report(Edge.Loc,
                         diag::note_autortfm_caller_must_be_enabled_fixit);
            Diags.Report(Edge.Loc,
                         diag::note_autortfm_see_modes_and_attributes_doc);
        }
    }
}

// Records the bodies of any implicit (compiler-synthesized) FunctionDecls
// that are reachable from the existing call graph but haven't been recorded
// yet. Sema's DefineImplicit {DefaultConstructor, CopyConstructor,
// MoveConstructor, Destructor, CopyAssignment, MoveAssignment} paths synthesize
// these bodies (sometimes empty, with ctor-initializers handling the work
// instead) but DON'T route through ActOnFinishFunctionBody, so our normal
// recording hook never fires for them. Without this pass, an AUTORTFM_INFER
// class with a member whose ctor is AUTORTFM_DISABLE would have its implicit
// default constructor silently resolve to enable - because we'd never see
// the synthesized call edge to the disabled member ctor.
//
// Implementation: iterate the current call graph's callees; for each one
// that is implicit, has a body, and isn't yet a CallGraph key, run
// RecordFunctionBody on it. Newly-recorded bodies may reference further
// implicit functions, so loop until quiescent. RecordFunctionBody resets
// CallGraphDirty, so infer resolution will re-run after this pass.
static void RecordImplicitBodies(Sema& S, ModeTracker& Tracker,
                                 ModeTracker::Impl& Impl) {
    bool Changed = true;
    while (Changed) {
        Changed = false;
        llvm::SmallVector<const FunctionDecl*, 16> Pending;
        for (const auto& Pair : Impl.CallGraph) {
            for (const CallGraphEntry::Edge& Edge : Pair.second.Callees) {
                const FunctionDecl* Callee = Edge.Callee;
                if (!Callee || !Callee->isImplicit()) {
                    continue;
                }
                const FunctionDecl* Canon = Callee->getCanonicalDecl();
                if (Impl.CallGraph.count(Canon)) {
                    continue;
                }
                if (!Callee->hasBody()) {
                    continue;
                }
                Pending.push_back(Callee);
            }
        }
        for (const FunctionDecl* FD : Pending) {
            if (Impl.CallGraph.count(FD->getCanonicalDecl())) {
                continue;  // already covered by an earlier iteration entry
            }
            Stmt* Body = FD->getBody();
            if (!Body) {
                continue;
            }
            Tracker.RecordFunctionBody(S, FD, Body);
            Changed = true;
        }
    }
}

void ModeTracker::Finalize(Sema& S) {
    // Pull synthesized implicit special-member bodies into the call graph
    // before infer resolution runs. See RecordImplicitBodies for rationale.
    RecordImplicitBodies(S, *this, *impl_);
    // Resolve and freeze the global remainder, which is every recorded infer
    // function that an on-demand ResolveMode query has not already frozen.
    // Pending instantiations are complete here, so the call graph is whole and
    // the remainder resolves on the full graph with no driving needed.
    if (impl_->CallGraphDirty) {
        ResolveInferModes(*impl_);
        impl_->CallGraphDirty = false;
    }
    // Once modes are stable, walk every AutoRTFM-enabled function's outgoing
    // call edges and emit a diagnostic for any unguarded call to a
    // disabled function. Runs once per Finalize call.
    if (!impl_->Finalized) {
        ValidateDisabledCalls(S, *impl_);
        ValidateInferBodies(S, *impl_);
        ValidateVirtualOverrideModes(S, *impl_);
        ValidateCallerMustBeEnabled(S, *impl_);
    }
    impl_->Finalized = true;
}

}  // namespace clang::AutoRTFM
