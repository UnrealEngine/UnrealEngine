// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ModeResolution.h"
#include "AutoRTFM.h"
#include "AutoRTFM/Constants.h"
#include "ModuleDefaults.h"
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
#include "llvm/ADT/MapVector.h"
#include "llvm/ADT/SetVector.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/AutoRTFM/ImportedFunctions.h"
#include "llvm/AutoRTFM/ParseExternalMappings.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/TimeProfiler.h"
#include "llvm/Support/raw_ostream.h"

#include <cassert>

namespace clang::AutoRTFM {

namespace {

// When set, the frontend skips emitting the disabled-call diagnostic.
// Passed by callers as `-mllvm -autortfm-no-validate-disabled-calls`
// (cl::opt registrations are process-global, so an -mllvm flag reaches
// this opt even though the consumer is in the Clang frontend rather
// than an LLVM pass).
llvm::cl::opt<bool> NoValidateDisabledCallsOpt(
    "autortfm-no-validate-disabled-calls",
    llvm::cl::desc("Suppress the AutoRTFM disabled-call validator"),
    llvm::cl::init(false));

bool IsDisabledCallValidationSuppressed() {
    return NoValidateDisabledCallsOpt.getValue();
}

// Mirror of NoValidateDisabledCallsOpt above, for the override-mode validator.
llvm::cl::opt<bool> NoValidateOverrideModesOpt(
    "autortfm-no-validate-override-modes",
    llvm::cl::desc("Suppress the AutoRTFM virtual-override mode-mismatch "
                   "validator"),
    llvm::cl::init(false));

bool IsOverrideModeValidationSuppressed() {
    return NoValidateOverrideModesOpt.getValue();
}

// Mirror of NoValidateDisabledCallsOpt above, for the caller-must-be-enabled
// validator.
llvm::cl::opt<bool> NoValidateCallerMustBeEnabledOpt(
    "autortfm-no-validate-caller-must-be-enabled",
    llvm::cl::desc("Suppress the AutoRTFM caller-must-be-enabled validator"),
    llvm::cl::init(false));

bool IsCallerMustBeEnabledValidationSuppressed() {
    return NoValidateCallerMustBeEnabledOpt.getValue();
}

// Mirror of NoValidateDisabledCallsOpt above, for the arg-must-be-enabled
// validator.
llvm::cl::opt<bool> NoValidateArgMustBeEnabledOpt(
    "autortfm-no-validate-arg-must-be-enabled",
    llvm::cl::desc("Suppress the AutoRTFM arg-must-be-enabled validator"),
    llvm::cl::init(false));

bool IsArgMustBeEnabledValidationSuppressed() {
    return NoValidateArgMustBeEnabledOpt.getValue();
}

// Per-function call-graph entry. The Callees vector holds every direct call
// edge from this function to another FunctionDecl. Each edge records whether the
// call is guaranteed open (see Edge::GuaranteedOpen), whether a guard the
// recognizer could not classify sits on a path to it (see
// Edge::HasUnrecognizedGuardOnPath), and the source location of the expression
// that produced it, which lets the disabled-call validator point at the call
// site. That expression is a CallExpr for an ordinary call, and a
// CXXConstructExpr, CXXNewExpr or CXXDeleteExpr for one the source only implies.
// An edge harvested from an implicit destructor CFG element takes the location
// of whatever triggered the destruction. Populated by RecordFunctionBody.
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

// Per-tracker memo of the wrapper analysis, keyed by the annotated function.
// Every path that resolves a wrapper goes through it, so a body is analyzed
// once and a cycle among wrappers terminates. See GetWrapperInfo.
using WrapperInfoCache = llvm::DenseMap<const FunctionDecl*, WrapperInfo>;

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

// True iff `D` or any enclosing decl (lexical or semantic parent) carries
// AutoRTFMOverrideMayDisable. Matches the propagation rules used by
// [[clang::autortfm]] and [[clang::autortfm_no_sanitize]].
bool DeclOrEnclosingHasMayDisable(const Decl* D) {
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
//
// A virtual in the std:: namespace is treated as carrying the attribute,
// because the standard library cannot be annotated. Its overrides include
// type-erased holders (a shared_ptr control block, a std::function target)
// instantiated with types whose members are disabled, and classes in disabled
// code deriving from std::exception or a stream buffer.
bool BaseChainPermitsDisable(const CXXMethodDecl* MD) {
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
        if (DeclOrEnclosingHasMayDisable(Cur) || IsInStdNamespace(Cur)) {
            return true;
        }
        for (const CXXMethodDecl* Up : Cur->overridden_methods()) {
            Worklist.push_back(Up);
        }
    }
    return false;
}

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

// Forward decl. QueryOfCall and AnalyzeWrapperBody are mutually recursive,
// because resolving a call to a wrapper means analyzing that wrapper's body,
// and a wrapper's body can query another wrapper in turn.
QueryInfo QueryOfCall(const CallExpr* Call, WrapperInfoCache& Cache);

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
//
// Reached only through GetWrapperInfo, which is what makes the recursion
// terminate on a wrapper that queries its way back to itself.
WrapperInfo AnalyzeWrapperBody(const FunctionDecl* FD, WrapperInfoCache& Cache) {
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
            QueryInfo Q = QueryOfCall(Inner, Cache);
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
            QueryInfo Q = QueryOfCall(Cond, Cache);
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

// Read-through accessor for the per-tracker wrapper cache. On a miss runs
// AnalyzeWrapperBody and caches the result, Unrecognized answers included. The
// returned reference is invalidated by a later insertion into the cache that
// triggers a rehash.
//
// The entry is created before the analysis runs, holding the default
// Unrecognized pattern while it does. A wrapper whose body queries its way back
// to itself, directly or through another wrapper, then reads that placeholder
// and stops, where otherwise AnalyzeWrapperBody and QueryOfCall would recurse
// until the stack ran out. Unrecognized is also the correct pattern for such a
// wrapper, a cycle being precisely a body that never bottoms out at a C-API
// query.
const WrapperInfo& GetWrapperInfo(WrapperInfoCache& Cache,
                                  const FunctionDecl* FD) {
    auto [It, Inserted] = Cache.try_emplace(FD);
    if (!Inserted) {
        return It->second;
    }
    // Analyzing FD can insert into the cache and invalidate It, so the result
    // is written back through a fresh lookup.
    const WrapperInfo Info = AnalyzeWrapperBody(FD, Cache);
    WrapperInfo& Slot = Cache[FD];
    Slot = Info;
    return Slot;
}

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
//     callee whose body is not yet available (GetDeclaredMode returns nullopt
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
    // may propagate it to disable), or GetDeclaredMode unable to give an answer
    // because the callee is a template/std member whose body has not
    // yet been instantiated in this TU. The last case eventually
    // resolves to infer once the body lands; conservatively treat it
    // as if it already had.
    void RecordPotentialDisabledCallee(const FunctionDecl* FD) {
        if (!FD) {
            return;
        }
        const std::optional<autortfm_mode> Mode = GetDeclaredMode(FD);
        if (!Mode || *Mode == autortfm_mode_disable || *Mode == autortfm_mode_infer) {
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
// query, looking through `[[clang::autortfm_inlined_query]]` Direct wrappers if
// necessary. Returns the underlying QueryInfo, or {} if the callee is not a
// recognized query. One wrapper is resolved here and any it wraps in turn are
// resolved by its own analysis, so a chain of wrappers ending at a C-API query
// is recognized however deep it is. Lazily populates `WrapperCache` for every
// wrapper encountered for the first time.
QueryInfo QueryOfCall(const CallExpr* Call, WrapperInfoCache& WrapperCache) {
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
bool IsClosedSenseTrap(const CallExpr* Call, WrapperInfoCache& Cache) {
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
    WrapperInfoCache& Cache,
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
    WrapperInfoCache& WrapperCache) {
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

// Block-entry states produced by ComputeBlockGuards and consumed by the
// element walk in RecordFunctionBody, indexed by CFGBlock::getBlockID(). Those
// IDs are dense over a CFG's blocks, so a state is one array index away rather
// than a hash lookup, and every block has one whether or not the fixpoint wrote
// to it. An unreachable block keeps the default the vector was filled with and
// nothing reads it.
using BlockStates = llvm::SmallVector<BlockState, 32>;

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
BlockStates ComputeBlockGuards(
    const CFG& Cfg,
    const llvm::BitVector& BlockReachable,
    WrapperInfoCache& WrapperCache,
    const LocalVarPolarityMap& LocalVars,
    llvm::SmallVectorImpl<SourceLocation>& UnrecognizedGuardLocs) {
    auto IsReachable = [&](const CFGBlock& B) {
        const unsigned ID = B.getBlockID();
        return ID < BlockReachable.size() && BlockReachable[ID];
    };

    // Both vectors are indexed by block ID. A default BlockGuardInfo describes a
    // block with no terminator condition and no trap, and a default BlockState is
    // the optimistic {OpenOnly=true, HasUnrec=false} seed of both monotone
    // lattices, so an unreachable block needs nothing written for it. The guard
    // info stays local to this function; only the states are of use to the caller.
    llvm::SmallVector<BlockGuardInfo, 32> Blocks(Cfg.getNumBlockIDs());
    BlockStates States(Cfg.getNumBlockIDs());

    // Per-block terminator classification + trap detection.
    for (const CFGBlock* B : Cfg) {
        if (!B || !IsReachable(*B)) {
            continue;
        }
        BlockGuardInfo& Info = Blocks[B->getBlockID()];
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

    // Forward worklist over the CFG. Every block starts at the optimistic
    // default the vector was filled with, bar the entry block, which starts
    // {false, false} since it has no incoming open-only assertions.
    States[Cfg.getEntry().getBlockID()] = {false, false};

    // Seeded with every block the pass above classified, rather than with the
    // entry alone. The loop below enqueues a successor only when its BlockState
    // changes, and a block whose every incoming edge asserts open-only keeps the
    // optimistic default unchanged, so seeding from the entry alone would leave
    // such a block unprocessed: its own Unrecognized terminator would then never
    // set HasUnrecAtStart on its successors, and a call downstream of it lost the
    // note naming that condition. Both lattices are monotone, so visiting a block
    // before its predecessors have settled costs at most a repeat visit.
    llvm::SetVector<const CFGBlock*> Worklist;
    for (const CFGBlock* B : Cfg) {
        if (B && IsReachable(*B)) {
            Worklist.insert(B);
        }
    }
    while (!Worklist.empty()) {
        const CFGBlock* B = Worklist.pop_back_val();
        const BlockGuardInfo& BInfo = Blocks[B->getBlockID()];
        // A copy, and deliberately so. An in-block trap makes the rest of the
        // block open-only, which is what the successors see, but it must not be
        // written back into this block's own start state: the elements ahead of
        // the trap run without it, and the element walk in RecordFunctionBody
        // needs the untouched start state to say so.
        BlockState BEnd = States[B->getBlockID()];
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

            BlockState& SSt = States[S->getBlockID()];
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
                Worklist.insert(S);
            }
        }
    }

    return States;
}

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

// Returns true if `FD` is something the C++ mangler can name without
// emitting a diagnostic. Function-template patterns, dependent-context
// decls and the constructor / destructor flavours of CXXMethodDecl all
// need special handling that the bare MangleContext::mangleName overload
// cannot provide; external mappings target concrete C-linkage symbols
// anyway, so skipping these does not affect the disable lookup.
bool IsManglableFunctionDecl(const FunctionDecl* FD) {
    if (!FD ||
        FD->getDescribedFunctionTemplate() ||
        FD->isDependentContext() ||
        isa<CXXConstructorDecl>(FD) ||
        isa<CXXDestructorDecl>(FD)) {
        return false;
    }
    // C++20 concepts: a constraint expression is part of the Itanium mangled
    // name, and clang's expression mangler hard-errors on a number of expression
    // kinds. __autortfm_get_mode is one of them, and reaches a constraint
    // routinely through AUTORTFM_MODE_OF, so refuse to mangle a constrained
    // function at all. External disable mappings target stable named symbols
    // rather than constrained template specializations, so the filter costs us
    // nothing in practice.
    //
    // Both places a constraint can be written have to be checked. A
    // trailing-requires-clause belongs to the function, while a requires-clause
    // on the template parameter list, or a constrained parameter, belongs to the
    // template a specialization came from.
    if (FD->getTrailingRequiresClause()) {
        return false;
    }
    if (const FunctionTemplateDecl* Primary = FD->getPrimaryTemplate()) {
        if (Primary->hasAssociatedConstraints()) {
            return false;
        }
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

}  // namespace

///////////////////////////////////////////////////////////////////////////////
// FModeState
///////////////////////////////////////////////////////////////////////////////

// What is known about a function's mode right now, without resolving anything.
// PeekMode produces it by checking each source of a mode in priority order,
// and every question the tracker asks about a function's mode is answered from
// here.
struct FModeState {
    enum class EKind {
        // The mode is decided and immutable, whether by infer resolution here, by
        // an external -autortfm-mappings entry, by the AST file the declaration
        // came from, or by the declaration alone.
        Settled,
        // Declared `infer`, so the mode follows from the callee closure.
        Infer,
        // An outer, still-active DriveClosure has claimed it, so its answer is
        // mid-flight and this query must not re-derive it.
        InProgress,
        // The declaration cannot decide yet, which happens for a template or std
        // member whose body has not been instantiated in this declaration. Not
        // the same as `enable`: once the body lands the mode may be `infer` and
        // resolve to `disable`.
        Unknown,
    };

    EKind Kind = EKind::Unknown;

    // Meaningful unless Kind is InProgress or Unknown. Read it through ModeOr so
    // the fallback for those two is spelled out at the call site.
    autortfm_mode Mode = autortfm_mode_enable;

    // True when nothing later, here or in any other translation unit, can change
    // this mode.
    bool IsFinal() const { return Kind == EKind::Settled; }

    // True when the mode is still to be derived from a callee closure.
    bool IsUnresolved() const {
        return Kind == EKind::Infer || Kind == EKind::InProgress;
    }

    autortfm_mode ModeOr(autortfm_mode Fallback) const {
        return (Kind == EKind::InProgress || Kind == EKind::Unknown) ? Fallback
                                                                    : Mode;
    }
};

///////////////////////////////////////////////////////////////////////////////
// ModeTracker::Impl
///////////////////////////////////////////////////////////////////////////////
struct ModeTracker::Impl {
    Impl(ModeTracker& Tracker, Sema& S) : Tracker{Tracker}, S{S} {}

    // Forwarded from ModeTracker::RecordFunctionBody().
    void RecordFunctionBody(const FunctionDecl* FD, Stmt* Body);

    // Forwarded from ModeTracker::RecordArgMustBeEnabledCheck().
    void RecordArgMustBeEnabledCheck(const Expr* Arg,
                                     const ParmVarDecl* Param,
                                     SourceLocation CallLoc);

    // Resolves FD's mode to a final value and never returns autortfm_mode_infer.
    // The mode is computed the first time it is queried, from the functions FD
    // transitively calls, and cached whenever that transitive set is fully known.
    // The steps are:
    //   1. Ask PeekMode. Anything but a declared `infer` is the answer outright,
    //      whether frozen, declared, mid-flight in an outer query, or not yet
    //      knowable; the last two take the safe default.
    //   2. Otherwise walk FD's transitive callees with DriveClosure, propagate
    //      disable across them, and read FD's result.
    //   3. Freeze the closure only when DriveClosure reports it complete, meaning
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
    // use it. PeekMode is for callers that must avoid ResolveMode's side effects,
    // namely template instantiation and walking the callee graph.
    autortfm_mode ResolveMode(const FunctionDecl* FD);

    // Forwarded from ModeTracker::Finalize().
    void Finalize();

    // Takes the parsed -autortfm-mappings.
    // Called once, from the ModeTracker constructor.
    void SetExternalMappings(llvm::AutoRTFM::FExternalMappings Mappings) {
        ExternalMappings = std::move(Mappings);
    }

private:
    // Whether a -autortfm-mappings `disable` entry names FD. Such an entry
    // outranks every declared mode, so anything deciding whether FD's mode is a
    // fixed input has to ask.
    bool IsExternallyDisabled(const FunctionDecl* FD);

    // Applies an external -autortfm-mappings disable to FD if one names it, caching
    // the result in ResolvedModes, and reports whether it did.
    //
    // A mapping outranks every declared mode, including `infer` and a declaration
    // GetDeclaredMode cannot read a mode from at all, so anything deciding whether FD's mode
    // is a fixed input has to ask. Inference in particular must not treat a mapped
    // function as one of its own to decide: it would write an answer contradicting
    // the mapping, and because ResolvedModes is consulted ahead of the mappings,
    // that answer would then stand.
    bool ApplyExternalDisable(const FunctionDecl* FD);

    // What is known about FD's mode, without driving any callee closure or
    // forcing any instantiation. It checks each source of a mode in priority
    // order, which runs ResolvedModes, then the external -autortfm-mappings
    // index, then any AutoRTFMResolvedMode carried by an AST file, then
    // InProgress, and finally GetDeclaredMode. Canonicalizes FD so callers can
    // pass any redeclaration.
    //
    // This is the tracker's one non-resolving mode query, and the only place
    // that priority order is written down. Callers that need a final answer, and can afford
    // template instantiation and a callee-graph walk to get one, want ResolveMode
    // instead; it is built on this.
    FModeState PeekMode(const FunctionDecl* FD);

    // Records FD's final mode. A mode depends only on FD's transitive callee
    // closure, which is a property of the source rather than of instantiation or
    // emission order, so a frozen mode is immutable and a second write has to
    // agree with the first. Nothing writes ResolvedModes except through here.
    void FreezeMode(const FunctionDecl* FD, autortfm_mode Mode) {
        auto [It, Inserted] = ResolvedModes.try_emplace(FD, Mode);
        assert((Inserted || It->second == Mode) &&
               "AutoRTFM: a frozen mode was overwritten with a different mode");
        (void)It;
        (void)Inserted;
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
    // A callee whose mode PeekMode already settles is a fixed input and is not
    // driven. A callee it cannot settle is left out of the returned set, so it is
    // not resolved here: an `infer` callee whose body is unavailable in this
    // translation unit, a callee whose mode is not yet determinable, and a callee
    // an outer, still-active query has claimed. Such a callee is what makes a
    // member's `enable` provisional, and ComputeIncompleteMembers is what finds
    // the members resting on one.
    //
    // A visited set bounds cycles such as mutually recursive infer functions. Every
    // returned member is guaranteed to have a CallGraph entry, so the scoped
    // resolver below can read its edges directly.
    llvm::SetVector<const FunctionDecl*> DriveClosure(const FunctionDecl* Root);

    // Returns the closure members whose `enable` answer cannot be final yet,
    // because something they reach is not knowable in this translation unit.
    //
    // The two answers infer resolution can reach are not equally robust. `disable`
    // only ever comes from a callee already known to be disabled, is never assumed,
    // and nothing learned later can take it back, so it is final as soon as it is
    // derived. `enable` means "nothing reachable is disabled", which is only
    // knowable once everything reachable has been seen, so freezing one derived
    // from a partial graph pins the function to a wrong answer.
    //
    // A member is incomplete if an unguarded edge leaves it for a callee that is
    // neither settled nor a fellow closure member, so one this pass can neither
    // read nor resolve. That then spreads backwards through the called-by graph,
    // since a caller whose only route to an answer runs through an unknowable
    // callee is equally unknowable. Members already resolved to `disable` are
    // excluded throughout, their answer being final.
    //
    // Only worth asking where the graph really can grow. See the DeferIncomplete
    // parameter of ResolveInferModes.
    llvm::DenseSet<const FunctionDecl*> ComputeIncompleteMembers(
        const llvm::SetVector<const FunctionDecl*>& Closure,
        const llvm::DenseMap<const FunctionDecl*,
                            llvm::SmallVector<const FunctionDecl*, 4>>& CalledBy);

    // Resolves the functions in `Closure` to either `enable` or `disable`. The
    // closure is the set of unfrozen `infer` functions from a single query's
    // transitive callee closure, and every member has a CallGraph entry (see
    // DriveClosure). Frozen and non-infer callees outside the closure are read
    // through PeekMode as fixed inputs.
    //
    // A member with an unguarded edge to a non-infer disabled callee is marked
    // disabled, and that status propagates backward through the called-by graph
    // among the closure members. Every remaining member becomes enable. Results are
    // frozen into ResolvedModes; existing entries are never erased, because a mode
    // is immutable once frozen.
    //
    // `DeferIncomplete` asks for the members ComputeIncompleteMembers reports as
    // not yet knowable to be left unfrozen rather than frozen `enable`. Pass it
    // only where the call graph really can still grow, which means an on-demand
    // query, whose closure is whatever that one query reached, or the Finalize of a
    // translation-unit prefix, whose missing definitions arrive in the translation
    // units that consume it. The Finalize of a complete translation unit is the
    // opposite case and freezes everything: its pending instantiations have run and
    // RecordReachableBodies has just run, so a callee it cannot decide is one
    // nothing later can decide either, and leaving the member at `infer` would only
    // hide it from the validators that skip `infer`.
    void ResolveInferModes(
        const llvm::SetVector<const FunctionDecl*>& Closure,
        bool DeferIncomplete);

    // Resolves the global remainder as a single closure. The remainder is every
    // recorded `infer` function that an on-demand ResolveMode query has not already
    // frozen. Finalize uses this once pending instantiations and RecordReachableBodies
    // are done, so no driving is needed. `DeferIncomplete` is forwarded; see the
    // overload above.
    void ResolveInferModes(bool DeferIncomplete);

    // The callee whose own disabled mode is why `FD` was inferred to disable, or
    // null when `FD` was not inferred to disable. Following it from one function to
    // the next reaches the explicitly disabled function at the root, which is the
    // cause the disabled-call diagnostic reports.
    //
    // What this translation unit derived comes first, then what the AST file `FD`
    // came from recorded. A consumer has no entry of its own for a mode it read out
    // of an AST file, because reading it is what saves the consumer rebuilding the
    // call graph that would have produced the entry. Without the fallback the walk
    // would stop at `FD` and report an AUTORTFM_INFER declaration as though it were
    // declared disabled, so precompiling a header would change the diagnostic.
    const FunctionDecl* InferredDisableReasonOf(const FunctionDecl* FD);

    // Emits a note pointing at the location of the AUTORTFM_* attribute that
    // resolved `FD`'s mode. If the attribute lives on an enclosing declaration
    // (e.g. a class with [[clang::autortfm(disable)]]), the note also names
    // that declaration so the user can see why `FD` is in this mode.
    void EmitModeAttributeNote(DiagnosticsEngine& Diags, const FunctionDecl* FD);

    // Walks the call graph and emits a diagnostic for every unguarded call
    // from an AutoRTFM-enabled function to a disabled function. Emits
    // standard Clang diagnostics so source locations, macro stacks and
    // template-instantiation contexts are surfaced properly.
    //
    // Must run after infer resolution so `infer` functions have their
    // resolved modes, and after external mappings have been applied.
    void ValidateDisabledCalls();

    // For each recorded method body that is a virtual override, flag the
    // runtime-unsafe enable-base + disable-override pair. Closed dispatch
    // through an enable base virtual routes via autortfm_lookup_function on
    // the vtable slot, which has nothing to return for a disable override
    // (no closed clone, no mode trampoline) and crashes at runtime. Other
    // base/override mode combinations are safe; see Design.md for the
    // per-case analysis.
    //
    // Iterates `CallGraph` rather than every CXXMethodDecl in the TU,
    // matching ValidateDisabledCalls. Overrides declared but defined in
    // another TU are validated when that TU compiles.
    void ValidateVirtualOverrideModes();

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
    void ValidateCallerMustBeEnabled();

    // Validates all recorded [[clang::autortfm_arg_must_be_enabled]] argument
    // checks once infer resolution has settled target modes.
    void ValidateArgMustBeEnabled();

    struct ArgMustBeEnabledCheck {
        enum class EKind {
            DirectFunction,
            NullPointer,
            Unverifiable,
        };
        EKind Kind;
        const FunctionDecl* Target = nullptr;
        const ParmVarDecl* Param = nullptr;
        SourceLocation ArgLoc;
    };

    // Records the reachable bodies that never passed through Sema's
    // ActOnFinishFunctionBody, the hook that normally feeds RecordFunctionBody.
    // Until this runs they are invisible to every validator. Two kinds arrive that
    // way.
    //
    // The first is an implicit (compiler-synthesized) special member. Sema's
    // DefineImplicit {DefaultConstructor, CopyConstructor, MoveConstructor,
    // Destructor, CopyAssignment, MoveAssignment} paths synthesize these bodies
    // without routing them through the hook. Without this pass an AUTORTFM_INFER
    // class with an AUTORTFM_DISABLE member ctor would have its implicit default
    // constructor silently resolve to enable, the synthesized edge never having
    // been seen.
    //
    // The second is a body deserialized from an AST file, so a precompiled header
    // or a C++20 module. Clang parses those bodies once, while the AST file is
    // produced; consumers deserialize the finished AST without replaying a parser
    // action, so the hook never fires for them again.
    //
    // Bodies the AST file already settled carry AutoRTFMValidated and are skipped
    // outright, along with everything behind them (see StampSettledFacts). What is
    // left is the remainder whose answer genuinely depends on this TU, which
    // happens when a callee that was `infer` with no body in the AST file gets its
    // definition here. Keeping that set small is what keeps the cost of a
    // precompiled header's contents off every consumer.
    //
    // RecordFunctionBody marks the graph dirty, so infer resolution re-runs after
    // this pass.
    void RecordReachableBodies();

    // Writes the facts this translation unit settled onto the declarations
    // themselves, so that the AST file it is about to produce carries them to
    // every consumer.
    //
    // Three facts are worth carrying. AutoRTFMResolvedMode carries a mode inference
    // derived, which a declaration cannot reproduce on its own and which a consumer
    // would otherwise rebuild the whole call graph to re-derive.
    // AutoRTFMInferredDisableReason accompanies a derived `disable` with the callee
    // it came from, so a consumer reporting a call to that function can still name
    // the explicitly disabled root rather than stopping at the function itself.
    // AutoRTFMValidated says a body's edges were all decided here, so a consumer
    // need neither re-record nor re-validate it.
    //
    // AutoRTFMValidated is deliberately transitive. A function earns it only if
    // everything reachable from it earned it too. A consumer skips a marked body
    // outright rather than walking through it, so a mark covering only the function
    // itself could hide an unmarked body further down. The pass below therefore
    // starts from the locally decided functions and takes the mark back from any
    // that can reach one that is not. Anything unmarked is simply recomputed by the
    // consumer, so being over-cautious here costs nothing but time.
    //
    // Every outgoing edge counts, including the guaranteed-open ones that infer
    // resolution and the disabled-call validator both ignore, because two of the
    // validators read edges those two do not. ValidateCallerMustBeEnabled looks at
    // every edge regardless of guarding, the caller's mode being a whole-function
    // property a runtime guard cannot change. ValidateInferBodies reports that a
    // callee has no body at all, which has nothing to do with the path that reaches
    // it, and it is the one validator a prefix defers, so marking over a guarded
    // edge to an undecided callee would suppress the only check left to catch it.
    void StampSettledFacts();

    // Walks every recorded call edge and emits a diagnostic for any
    // explicitly-AUTORTFM_INFER-annotated callee that has no visible body
    // in this TU. Without a body the resolver cannot tell whether to treat
    // the function as enable or disable. The diagnostic is scoped to
    // callees that appear in the call graph (rather than every TU-level
    // FunctionDecl) so declarations referenced only via `&Class::Foo` in
    // `static_assert` - which never reach IR emission - do not produce
    // spurious errors.
    void ValidateInferBodies();

    // The owning ModeTracker.
    ModeTracker& Tracker;

    // The Sema that owns this tracker, and the only one it ever sees, since every
    // public entry point is reached from one of that Sema's own hooks.
    Sema& S;

    // Resolved AutoRTFM mode for each FunctionDecl whose mode is settled, that
    // is, no longer infer. This is the tracker's cache of final modes, keyed by
    // canonical FunctionDecl and kept beside the AST rather than stored on the
    // FunctionDecl itself. An entry is written when infer resolution freezes a
    // mode, when an external -autortfm-mappings file disables a function, or when
    // a previously queried non-infer declared mode is cached to avoid re-work. An
    // absent entry means no mode is recorded here, so the declared mode from
    // GetDeclaredMode() is authoritative.
    llvm::DenseMap<const FunctionDecl*, autortfm_mode> ResolvedModes;

    // Call-graph entry per function whose body has been seen.
    // Populated by RecordFunctionBody.
    //
    // Uses a MapVector to keep diagnostic printing deterministic.
    llvm::MapVector<const FunctionDecl*, CallGraphEntry> CallGraph;

    // For diagnostics: maps each function inferred-to-disable to the
    // callee edge that caused it. Walked from caller to root explicitly-
    // disabled function to produce the chain of notes attached to the
    // enabled->disabled-call diagnostic.
    llvm::DenseMap<const FunctionDecl*, const FunctionDecl*> InferredDisableReason;

    // Cache of [[clang::autortfm_inlined_query]] annotated wrapper
    // analyses. Populated on first lookup per wrapper. Unrecognized
    // entries are cached so misuse diagnostics are only emitted once.
    WrapperInfoCache WrapperCache;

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

    llvm::SmallVector<ArgMustBeEnabledCheck, 16> ArgMustBeEnabledChecks;

    llvm::AutoRTFM::FExternalMappings ExternalMappings;

    std::unique_ptr<MangleContext> Mangler;

    llvm::DenseMap<const FunctionDecl*, bool> ExternallyDisabledCache;
};

void ModeTracker::Impl::RecordFunctionBody(const FunctionDecl* FD, Stmt* Body) {
    if (!FD || !Body) {
        return;
    }

    // Skip uninstantiated template patterns (function templates, class
    // template members, lambdas inside either).
    // Their specializations are recorded separately when instantiated.
    if (FD->isDependentContext()) {
        return;
    }

    // Early out if we've already created an entry for this function.
    // This can only happen with a function redeclaration.
    const FunctionDecl* Canonical = FD->getCanonicalDecl();
    if (CallGraph.contains(Canonical)) {
        return;
    }
    CallGraphEntry& Entry = CallGraph[Canonical];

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
        const std::optional<autortfm_mode> SubMode = GetDeclaredMode(SubDtor);
        if (!SubMode || *SubMode == autortfm_mode_disable ||
            *SubMode == autortfm_mode_infer) {
            HasDisabledSubobjectDtor = true;
            break;
        }
    }

    // Shared per-function visited set so a call expression appearing in
    // more than one CFGStmt contributes one edge total.
    llvm::DenseSet<const Expr*> VisitedCalls;

    // Recording a new body invalidates any prior infer-resolution result.
    CallGraphDirty = true;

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
    const std::optional<autortfm_mode> CallerDeclaredMode = GetDeclaredMode(FD);
    bool RunAnalysis = true;
    if (IsFixedMode(CallerDeclaredMode) &&
        *CallerDeclaredMode != autortfm_mode_enable) {
        RunAnalysis = false;
    } else if (!PreScan.HasClosedSenseQuery) {
        RunAnalysis = false;
    } else if (CallerDeclaredMode == autortfm_mode_enable &&
               !PreScan.HasPotentialDisabledCallee && !HasDisabledSubobjectDtor) {
        RunAnalysis = false;
    }

    BlockStates GuardStates;
    if (RunAnalysis) {
        // Local bool vars whose value is an immutable copy of a
        // closed-sense expression - lets ClassifyCondition recognize
        // `bool x = AutoRTFM::IsClosed(); if (!x) {...}` as a guard.
        LocalVarPolarityMap LocalVars = BuildLocalVarPolarityMap(PreScan, WrapperCache);
        GuardStates = ComputeBlockGuards(Cfg, BlockReachable,
                                         WrapperCache, LocalVars,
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
        // With the analysis skipped there are no states to read, and every
        // element takes the conservative (GuaranteedOpen=false, HasUnrec=false)
        // default. A block the fixpoint never wrote to still holds the
        // optimistic {OpenOnly=true, HasUnrec=false} seed, which says every path
        // from entry to it asserts open-only.
        bool CurGuaranteedOpen = false;
        bool BlockHasUnrec = false;
        if (RunAnalysis) {
            const BlockState& BlockSt = GuardStates[BB->getBlockID()];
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
                        if (IsClosedSenseTrap(Call, WrapperCache)) {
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
    // block's OpenOnlyAtStart. When the analysis was skipped there is no
    // open-only guard to honor, so the edges stay not-guaranteed-open.
    bool SubobjectDtorGuaranteedOpen = false;
    bool SubobjectDtorHasUnrec = false;
    if (RunAnalysis) {
        const CFGBlock& ExitBlock = Cfg.getExit();
        if (IsReachable(ExitBlock)) {
            const BlockState& ExitSt = GuardStates[ExitBlock.getBlockID()];
            SubobjectDtorGuaranteedOpen = ExitSt.OpenOnlyAtStart;
            SubobjectDtorHasUnrec = ExitSt.HasUnrecAtStart;
        }
    }
    for (const auto& [SubDtor, Loc] : SubobjectDtors) {
        Entry.Callees.push_back({SubDtor, SubobjectDtorGuaranteedOpen,
                                 SubobjectDtorHasUnrec, Loc});
    }
}

autortfm_mode ModeTracker::Impl::ResolveMode(const FunctionDecl* FD) {
    if (!FD) {
        return autortfm_mode_enable;
    }

    // Canonicalize so a query against any redeclaration of FD hits the same
    // ResolvedModes entry, and so the lookups below use the same key DriveClosure
    // does.
    FD = FD->getCanonicalDecl();

    // Anything but a declared `infer` is answerable without driving a closure. A
    // settled mode is the answer outright. `InProgress` means a forced
    // instantiation evaluated a constant expression, an NSDMI or a default
    // argument, that queried FD again, so the safe default stands here and the
    // in-progress pass freezes the real answer once its closure is done.
    // `Unknown` takes the same default: FD's own declaration cannot say yet.
    const FModeState State = PeekMode(FD);
    if (State.Kind != FModeState::EKind::Infer) {
        return State.ModeOr(autortfm_mode_enable);
    }

    // Drive FD's transitive callee closure to a recorded, settled state, which
    // forces instantiation of every pending template specialization it reaches
    // and records any body that exists but was not routed through
    // RecordFunctionBody, and resolve the unfrozen infer functions it contains
    // together. DriveClosure marks each member in progress, so clear those marks
    // once resolution is done.
    llvm::SetVector<const FunctionDecl*> Closure = DriveClosure(FD);
    if (!Closure.empty()) {
        // An on-demand query sees only what this one closure reached, so an
        // `enable` derived over a callee it could not decide must not be frozen.
        ResolveInferModes(Closure, /*DeferIncomplete=*/true);
    }
    for (const FunctionDecl* Member : Closure) {
        InProgress.erase(Member);
    }

    // Read FD's resolved mode. It is absent when FD had no body to drive, and
    // when ComputeIncompleteMembers left FD unfrozen because its answer rests on
    // something this closure could not reach. Both take the sound provisional
    // default, and a later query, or Finalize once the call graph is whole,
    // resolves FD on its real closure.
    if (auto It = ResolvedModes.find(FD); It != ResolvedModes.end()) {
        return It->second;
    }
    return autortfm_mode_enable;
}

void ModeTracker::Impl::Finalize() {
    llvm::TimeTraceScope TimeScope("AutoRTFMFinalize");

    // A translation-unit prefix is the compilation that produces a precompiled
    // header. It has read the headers but not the main file that includes them,
    // so anything those headers only declared may still be defined later. It
    // has also not defined vtables, and unless -fpch-instantiate-templates is
    // on it has not run pending instantiations, so parts of its call graph are
    // missing on that count as well. Everything else reaching Finalize has been
    // through ActOnEndOfTranslationUnitFragment and sees a whole program.
    //
    // Nothing a prefix decides rests on the missing parts. Infer resolution
    // freezes `disable`, which nothing can take back, but leaves an `enable`
    // derived from an incomplete closure unfrozen (see the DeferIncomplete
    // argument below), and the validators that run read only decided facts.
    // ValidateInferBodies is the one exception, gated below.
    const bool IsPrefix = S.TUKind == TU_Prefix;

    // Writing facts onto declarations is only worth it if they are about to be
    // serialized. A prefix and a clang module both do that; an ordinary
    // translation unit's declarations die here.
    //
    // A C++20 named module interface also produces an AST file but reports
    // TU_Complete, and Sema offers nothing here to tell it apart from a plain
    // translation unit, so it is left unstamped. That costs its consumers the
    // rederivation and cannot make them wrong, since anything unstamped is
    // simply worked out again.
    const bool WritesASTFile = IsPrefix || S.TUKind == TU_ClangModule;

    // Pull in the reachable bodies that never went through the recording hook,
    // synthesized special members and bodies from a precompiled header among
    // them, before infer resolution and validation run.
    RecordReachableBodies();

    // Resolve the global remainder, which is every recorded infer function that
    // an on-demand ResolveMode query has not already frozen.
    //
    // A complete translation unit freezes all of it, a prefix only what it can
    // settle. The distinction matters because an unfrozen mode reads as `infer`,
    // and `infer` is what ValidateVirtualOverrideModes and the callee arm of
    // ValidateDisabledCalls pass over rather than judge. A prefix wants that:
    // the definitions it lacks arrive in its consumers, which validate them
    // there. A complete translation unit does not, because its pending
    // instantiations have run and RecordReachableBodies has just run, so a
    // callee it cannot decide is one no later pass can decide either. Deferring
    // there would not improve the mode, ResolveMode going on to return the same
    // provisional answer to CodeGen, and would only move the freeze past the
    // validators below, which run once.
    if (CallGraphDirty) {
        ResolveInferModes(/*DeferIncomplete=*/IsPrefix);
        CallGraphDirty = false;
    }

    // Once modes are stable, walk every AutoRTFM-enabled function's outgoing
    // call edges and emit a diagnostic for any unguarded call to a
    // disabled function. Runs once per Finalize call.
    if (!Finalized) {
        // Safe on a partial graph. The diagnostic needs an `enable` caller with
        // an unguarded edge to a `disable` callee, and an inferred caller with
        // such an edge resolves to `disable` by that very edge and is exempt,
        // so every caller that can reach it is `enable` by a declared fact.
        ValidateDisabledCalls();
        // Never in a prefix. This one reports that a body is missing, which a
        // prefix cannot know. The main file it precedes has not been read, so a
        // function the headers only declared may well be defined there.
        // -fpch-instantiate-templates fixes a different false positive, an
        // uninstantiated specialization, and does nothing about this one.
        // Consumers run it instead, and since a body whose callee is undecided
        // never earns AutoRTFMValidated, each consumer re-records that body and
        // sees the same edges. The cost is that such a violation is reported
        // once per consumer rather than once.
        if (!IsPrefix) {
            ValidateInferBodies();
        }
        // Needs a `disable` override against an `enable` base. Both are read
        // through PeekMode, which reports `infer` for anything left
        // unfrozen, and both arms skip `infer`, so an unsettled override or
        // base is passed over rather than guessed at.
        ValidateVirtualOverrideModes();
        // Reads only unconditionally declared modes, so a partial graph cannot
        // affect it.
        ValidateCallerMustBeEnabled();
        // Validates [[clang::autortfm_arg_must_be_enabled]] call sites once
        // target modes have settled.
        ValidateArgMustBeEnabled();
    }
    // All of the above is discarded with this Sema. When an AST file is being
    // produced, write what was settled onto the declarations so it survives.
    if (WritesASTFile) {
        StampSettledFacts();
    }
    Finalized = true;
}

bool ModeTracker::Impl::IsExternallyDisabled(const FunctionDecl* FD) {
    // Without any mappings there is nothing to match, and every mode query would
    // otherwise pay for mangling a name no index will be asked about.
    if (ExternalMappings.ByOpenName.empty()) {
        return false;
    }
    const FunctionDecl* Canonical = FD->getCanonicalDecl();
    auto [It, Inserted] = ExternallyDisabledCache.try_emplace(Canonical, false);
    if (!Inserted) {
        return It->second;
    }
    if (!Mangler) {
        Mangler.reset(FD->getASTContext().createMangleContext());
    }
    const std::string Name = GetMangledName(*Mangler, Canonical);
    // Nothing above touches the cache, so `It` still points at the entry just
    // inserted for Canonical.
    It->second = !Name.empty() && ExternalMappings.IsDisabled(Name);
    return It->second;
}

bool ModeTracker::Impl::ApplyExternalDisable(const FunctionDecl* FD) {
    if (!IsExternallyDisabled(FD)) {
        return false;
    }
    FreezeMode(FD->getCanonicalDecl(), autortfm_mode_disable);
    return true;
}

FModeState ModeTracker::Impl::PeekMode(const FunctionDecl* FD) {
    using EKind = FModeState::EKind;
    if (!FD) {
        return {EKind::Settled, autortfm_mode_enable};
    }
    FD = FD->getCanonicalDecl();

    if (auto It = ResolvedModes.find(FD); It != ResolvedModes.end()) {
        return {EKind::Settled, It->second};
    }
    // Checked ahead of AutoRTFMResolvedMode below so an external disable keeps
    // overriding a mode settled elsewhere, without relying on the build system
    // to rebuild AST files when the mapping files change. Checked ahead of the
    // declaration because a mapping outranks it.
    if (ApplyExternalDisable(FD)) {
        return {EKind::Settled, autortfm_mode_disable};
    }
    // A mode that inference settled in the AST file this declaration came
    // from. Reading it saves every consumer of a precompiled header rebuilding
    // the call graph to re-derive an answer that cannot differ between
    // translation units. Cache it so it behaves like a mode frozen here, which
    // is why an unsettled one is passed over rather than adopted.
    if (const auto* Resolved = FD->getAttr<AutoRTFMResolvedModeAttr>()) {
        if (Resolved->getMode() != autortfm_mode_infer) {
            const auto Mode = static_cast<autortfm_mode>(Resolved->getMode());
            FreezeMode(FD, Mode);
            return {EKind::Settled, Mode};
        }
    }
    if (InProgress.contains(FD)) {
        return {EKind::InProgress};
    }
    const std::optional<autortfm_mode> Declared = GetDeclaredMode(FD);
    if (!Declared) {
        return {EKind::Unknown};
    }
    if (*Declared == autortfm_mode_infer) {
        // Not cached: infer entries are owned by ResolveInferModes, which expects
        // them not to be pre-stamped here.
        return {EKind::Infer, autortfm_mode_infer};
    }
    // Cached so a later query skips the external-mapping lookup.
    FreezeMode(FD, *Declared);
    return {EKind::Settled, *Declared};
}

llvm::SetVector<const FunctionDecl*>
ModeTracker::Impl::DriveClosure(const FunctionDecl* Root) {
    llvm::SetVector<const FunctionDecl*> Result;
    llvm::DenseSet<const FunctionDecl*> Visited;
    llvm::SmallVector<const FunctionDecl*, 16> Work;
    Work.push_back(Root->getCanonicalDecl());

    while (!Work.empty()) {
        const FunctionDecl* F = Work.pop_back_val()->getCanonicalDecl();
        if (!Visited.insert(F).second) {
            continue;  // already processed (cycle / shared callee)
        }
        const FModeState State = PeekMode(F);
        switch (State.Kind) {
        case FModeState::EKind::Settled:
            continue;  // a fixed input, so nothing to drive
        case FModeState::EKind::InProgress:
            // An outer, still-active DriveClosure owns F, reached here through
            // re-entrant constant-expression evaluation during a forced
            // instantiation. This nested walk must not re-drive it, freeze it, or
            // release the outer's claim, so leave F to the outer pass, a later
            // query, or Finalize.
            continue;
        case FModeState::EKind::Unknown:
            // F is a template or std member whose body has not been instantiated
            // in this declaration, so its mode is genuinely unknown: once the body
            // exists it may be `infer` and resolve to `disable`. Freezing the
            // querying function against the `enable` fallback is the bug this
            // guards against, and an implicit derived destructor reaching
            // `disable` only through such a base was wrongly frozen `enable`.
            //
            // Do not force F's body to learn its mode. That resolves modes in a
            // different order from ordinary compilation, and can materialize a
            // body that is ill-formed in the current context, for instance a
            // TUniquePtr deleter that deletes a still-incomplete type, emitting
            // diagnostics the ordinary build never would.
            continue;
        case FModeState::EKind::Infer:
            break;
        }
        // Claim F as in-progress before forcing its body so a constant-
        // expression query that re-enters ResolveMode while F is being
        // instantiated (for instance via an NSDMI or default argument) reads
        // the safe default instead of recursively re-instantiating F. Cleared
        // by the caller (ResolveMode) once the closure is frozen.
        InProgress.insert(F);

        // For a function-template specialization whose body has not been
        // instantiated yet, force it so its call edges are recorded.
        if (!CallGraph.contains(F) && F->isTemplateInstantiation() &&
            !F->hasBody()) {
            SourceLocation Loc = F->getLocation();
            S.InstantiateFunctionDefinition(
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
        // RecordReachableBodies does at end of TU, brought forward so an
        // on-demand query resolves on the same complete closure.
        if (!CallGraph.contains(F) && F->hasBody()) {
            if (Stmt* Body = F->getBody()) {
                Tracker.RecordFunctionBody(F, Body);
            }
        }

        auto It = CallGraph.find(F);
        if (It == CallGraph.end()) {
            // F is `infer` but its body is not available in this TU and could
            // not be forced or recorded, so its transitive callees are unknown
            // and the closure is not resolvable to a final answer yet. Release
            // the in-progress claim and leave F out of the closure.
            InProgress.erase(F);
            continue;
        }
        Result.insert(F);

        // Snapshot callee pointers before recursing, because a later forced
        // instantiation or body recording can grow CallGraph and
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

llvm::DenseSet<const FunctionDecl*>
ModeTracker::Impl::ComputeIncompleteMembers(
    const llvm::SetVector<const FunctionDecl*>& Closure,
    const llvm::DenseMap<const FunctionDecl*,
                         llvm::SmallVector<const FunctionDecl*, 4>>& CalledBy) {
    llvm::DenseSet<const FunctionDecl*> Incomplete;
    llvm::SmallVector<const FunctionDecl*, 16> Work;

    auto IsAlreadyDisabled = [&](const FunctionDecl* F) {
        auto It = ResolvedModes.find(F);
        return It != ResolvedModes.end() &&
               It->second == autortfm_mode_disable;
    };
    auto Mark = [&](const FunctionDecl* F) {
        if (!IsAlreadyDisabled(F) && Incomplete.insert(F).second) {
            Work.push_back(F);
        }
    };

    for (const FunctionDecl* F : Closure) {
        if (IsAlreadyDisabled(F)) {
            continue;
        }
        // Look up rather than subscript. Every closure member has an entry, so
        // this cannot miss, but subscripting would create an empty one if that
        // ever changed, and an empty entry reads as a recorded body with no
        // callees, which is exactly what makes an unrecorded function look
        // settled. Nothing in the loop touches CallGraph, so the iterator
        // stays valid.
        auto EntryIt = CallGraph.find(F);
        if (EntryIt == CallGraph.end()) {
            continue;
        }
        for (const auto& Edge : EntryIt->second.Callees) {
            if (Edge.GuaranteedOpen || !Edge.Callee) {
                continue;
            }
            const FunctionDecl* Callee = Edge.Callee->getCanonicalDecl();
            // A settled callee is a fixed input, whether the answer was frozen by
            // an earlier pass or comes straight from its declaration, and a fellow
            // closure member is resolved alongside F. Neither makes F incomplete.
            if (PeekMode(Callee).IsFinal() || Closure.contains(Callee)) {
                continue;
            }
            // Anything else leaves F resting on an answer this pass cannot reach:
            // a mode not yet determinable, an `infer` callee whose body is not
            // recorded so its own callees are hidden, or one an outer, still-active
            // query has claimed.
            Mark(F);
            break;
        }
    }

    while (!Work.empty()) {
        const FunctionDecl* F = Work.pop_back_val();
        auto It = CalledBy.find(F);
        if (It == CalledBy.end()) {
            continue;
        }
        for (const FunctionDecl* Caller : It->second) {
            Mark(Caller);
        }
    }
    return Incomplete;
}

void ModeTracker::Impl::ResolveInferModes(
        const llvm::SetVector<const FunctionDecl*>& Closure,
        bool DeferIncomplete) {
    // Drop any stale disable reason for the members we are about to re-decide.
    // Reasons for functions outside this closure (frozen by an earlier query)
    // describe their own diagnostic chains and must survive.
    for (const FunctionDecl* FD : Closure) {
        InferredDisableReason.erase(FD);
    }

    // Build the reverse graph (called-by) among the closure's infer functions,
    // and seed the worklist with members that directly call a non-infer
    // disabled callee via an unguarded edge.
    llvm::DenseMap<const FunctionDecl*,
                   llvm::SmallVector<const FunctionDecl*, 4>>
        CalledBy;
    llvm::SetVector<const FunctionDecl*> ToDisable;

    for (const FunctionDecl* F : Closure) {
        // Every closure member is guaranteed to have an entry (see
        // DriveClosure). Read it through find rather than operator[], which
        // would insert an empty entry if that ever slipped, and an entry once
        // written is never replaced.
        auto It = CallGraph.find(F);
        if (It == CallGraph.end()) {
            continue;
        }
        for (const CallGraphEntry::Edge& Edge : It->second.Callees) {
            if (Edge.GuaranteedOpen || !Edge.Callee) {
                continue;
            }
            const FModeState Callee = PeekMode(Edge.Callee);
            if (Callee.IsUnresolved()) {
                CalledBy[Edge.Callee].push_back(F);
            } else if (Callee.ModeOr(autortfm_mode_enable) ==
                       autortfm_mode_disable) {
                if (!InferredDisableReason.contains(F)) {
                    InferredDisableReason[F] = Edge.Callee;
                    ToDisable.insert(F);
                }
            }
        }
    }

    // Propagate disabled status through the called-by graph.
    while (!ToDisable.empty()) {
        const FunctionDecl* F = ToDisable.back();
        ToDisable.pop_back();

        auto Existing = ResolvedModes.find(F);
        if (Existing != ResolvedModes.end() &&
            Existing->second == autortfm_mode_disable) {
            continue;
        }
        FreezeMode(F, autortfm_mode_disable);

        auto It = CalledBy.find(F);
        if (It == CalledBy.end()) {
            continue;
        }
        for (const FunctionDecl* Caller : It->second) {
            auto CallerExisting = ResolvedModes.find(Caller);
            if (CallerExisting != ResolvedModes.end() &&
                CallerExisting->second == autortfm_mode_disable) {
                continue;
            }
            InferredDisableReason.try_emplace(Caller, F);
            ToDisable.insert(Caller);
        }
    }

    // Remaining infer functions become enable. Where the graph can still grow
    // that answer is only provisional, so a member that reaches something
    // unknowable is left unfrozen and stays infer, for a later query or the
    // Finalize of a translation unit that supplies the missing definition to
    // resolve on the whole graph. The disable answers written above need no such
    // care, being final already.
    llvm::DenseSet<const FunctionDecl*> Incomplete;
    if (DeferIncomplete) {
        Incomplete = ComputeIncompleteMembers(Closure, CalledBy);
    }
    for (const FunctionDecl* F : Closure) {
        if (Incomplete.contains(F)) {
            continue;
        }
        if (!ResolvedModes.contains(F)) {
            FreezeMode(F, autortfm_mode_enable);
        }
    }
}

void ModeTracker::Impl::ResolveInferModes(bool DeferIncomplete) {
    llvm::SetVector<const FunctionDecl*> Remainder;
    for (auto& [FD, _] : CallGraph) {
        const FunctionDecl* Canonical = FD->getCanonicalDecl();
        // PeekMode rather than GetDeclaredMode, so that every fixed input is
        // recognised as one: a mode frozen here, a mode adopted from an AST file,
        // a declared non-infer mode, and an external -autortfm-mappings disable.
        // That last one is why the shallower test will not do. A mapping outranks
        // a declared `infer`, but the only other place this pass consults the
        // mappings is the seed loop's walk of unguarded edges, so a mapped
        // function no unguarded edge reaches would fall into the remainder and
        // have the enable tail write an answer its mapping contradicts.
        if (PeekMode(Canonical).IsUnresolved()) {
            Remainder.insert(Canonical);
        }
    }
    if (!Remainder.empty()) {
        ResolveInferModes(Remainder, DeferIncomplete);
    }
}

const FunctionDecl* ModeTracker::Impl::InferredDisableReasonOf(const FunctionDecl* FD) {
    if (!FD) {
        return nullptr;
    }
    FD = FD->getCanonicalDecl();
    if (auto It = InferredDisableReason.find(FD);
        It != InferredDisableReason.end()) {
        return It->second;
    }
    if (const auto* Attr = FD->getAttr<AutoRTFMInferredDisableReasonAttr>()) {
        return Attr->getReason();
    }
    return nullptr;
}

// Emits a note explaining where `FD`'s mode came from, which is either the
// AUTORTFM_* attribute that established it or the default the build system
// published for `FD`'s module. If the attribute lives on an enclosing
// declaration (e.g. a class with [[clang::autortfm(disable)]]), the note also
// names that declaration so the user can see why `FD` is in this mode.
void ModeTracker::Impl::EmitModeAttributeNote(
        DiagnosticsEngine& Diags, const FunctionDecl* FD) {
    if (!FD) {
        return;
    }
    const Decl* SourceDecl = nullptr;
    const std::optional<autortfm_mode> Mode =
        GetDeclaredMode(FD, &SourceDecl, /* bDiagnoseUndeclared */ false);
    if (!Mode) {
        return;
    }
    const AutoRTFMAttr* Attr =
        SourceDecl ? SourceDecl->getAttr<AutoRTFMAttr>() : nullptr;
    if (!Attr) {
        if (const std::optional<FModuleDefault> Default = GetModuleDefault(FD, /* bDiagnoseUndeclared */ false)) {
            Diags.Report(FD->getLocation(), diag::note_autortfm_mode_from_module_default)
                << ModeAttributeName(Default->Mode) << Default->Module;
        }
        return;
    }
    // Resolve macro expansions to the file-level invocation site so Clang
    // doesn't emit a "note: expanded from macro 'AUTORTFM_DISABLE'" note
    // pointing into Defines.h - the attribute's spelling location lives
    // inside the AUTORTFM_* macro body and would otherwise trigger one.
    const SourceManager& SM = FD->getASTContext().getSourceManager();
    SourceLocation AttrLoc = SM.getFileLoc(Attr->getLocation());
    const char* AttrName = ModeAttributeName(*Mode);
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

void ModeTracker::Impl::ValidateDisabledCalls() {
    if (IsDisabledCallValidationSuppressed()) {
        return;
    }
    DiagnosticsEngine& Diags = S.getDiagnostics();
    for (const auto& Pair : CallGraph) {
        const FunctionDecl* CallerFD = Pair.first;
        const CallGraphEntry& Entry = Pair.second;
        if (!CallerFD) {
            continue;
        }
        autortfm_mode CallerMode = PeekMode(CallerFD).ModeOr(autortfm_mode_enable);
        // Only AutoRTFM-enabled callers participate in the closed-context
        // contract. Disable, open, and internal callers all run outside the
        // closed clone and may freely call disabled functions; unresolved
        // infer callers (body not visible in this TU) are not yet
        // committed to either side of the boundary and are also exempt.
        if (CallerMode != autortfm_mode_enable) {
            continue;
        }
        // A caller that is enabled only because its file's module default is
        // undeclared may well be disabled once the build system describes the
        // file. The undeclared-mode diagnostic already reports the file, so
        // where asked to, its calls are not judged against a guess.
        if (S.getLangOpts().AutoRTFMSkipUndeclaredDefaultModeErrors &&
            ModeRestsOnUndeclaredDefault(CallerFD)) {
            continue;
        }
        for (const auto& Edge : Entry.Callees) {
            if (Edge.GuaranteedOpen || !Edge.Callee) {
                continue;
            }
            autortfm_mode CalleeMode =
                PeekMode(Edge.Callee).ModeOr(autortfm_mode_enable);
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
            while (const FunctionDecl* Reason = InferredDisableReasonOf(Cursor)) {
                Diags.Report(Cursor->getLocation(),
                             diag::note_autortfm_call_chain_via_inferred)
                    << ClassifyFunctionDecl(Cursor) << Cursor;
                Cursor = Reason;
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

void ModeTracker::Impl::ValidateVirtualOverrideModes() {
    if (IsOverrideModeValidationSuppressed()) {
        return;
    }
    DiagnosticsEngine& Diags = S.getDiagnostics();
    for (const auto& Pair : CallGraph) {
        const auto* OverrideMD = dyn_cast_if_present<CXXMethodDecl>(Pair.first);
        if (!OverrideMD) {
            continue;
        }
        if (OverrideMD->size_overridden_methods() == 0) {
            continue;
        }
        autortfm_mode OverrideMode =
            PeekMode(OverrideMD).ModeOr(autortfm_mode_enable);
        // Only a disable override is at risk; other modes are safe
        // regardless of base mode.
        if (OverrideMode != autortfm_mode_disable) {
            continue;
        }
        for (const CXXMethodDecl* BaseMD : OverrideMD->overridden_methods()) {
            if (!BaseMD) {
                continue;
            }
            autortfm_mode BaseMode = PeekMode(BaseMD).ModeOr(autortfm_mode_enable);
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
            // A mode that rests on an undeclared module default is a guess,
            // and the undeclared-mode diagnostic already reports its file.
            if (S.getLangOpts().AutoRTFMSkipUndeclaredDefaultModeErrors &&
                (ModeRestsOnUndeclaredDefault(OverrideMD) ||
                 ModeRestsOnUndeclaredDefault(BaseMD))) {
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

void ModeTracker::Impl::ValidateCallerMustBeEnabled() {
    if (IsCallerMustBeEnabledValidationSuppressed()) {
        return;
    }
    DiagnosticsEngine& Diags = S.getDiagnostics();
    for (const auto& Pair : CallGraph) {
        const FunctionDecl* CallerFD = Pair.first;
        const CallGraphEntry& Entry = Pair.second;
        if (!CallerFD) {
            continue;
        }
        // Only an unconditionally declared mode counts. Inferred, defaulted,
        // conditional, and external-mapping modes are all skipped.
        const std::optional<autortfm_mode> Declared =
            GetUnconditionallyDeclaredMode(CallerFD);
        if (!Declared) {
            continue;
        }
        // enable is exactly what these callees require; infer (declared
        // AUTORTFM_INFER) is a derived mode and is not treated as an
        // unconditional commitment. Only disable, open, and internal are flagged.
        const autortfm_mode CallerMode = *Declared;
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

namespace {

// Unwraps parens, implicit/explicit no-op casts, default-arg wrappers, etc.
// to recover a directly referenced FunctionDecl (via `Func` or `&Class::Method`),
// or distinguishes an explicit null pointer constant from an indirect/opaque
// function-pointer expression.
const Expr* StripArgExprWrappers(const Expr* E) {
    while (E) {
        E = E->IgnoreParens();
        if (const auto* DAE = dyn_cast<CXXDefaultArgExpr>(E)) {
            E = DAE->getExpr();
            continue;
        }
        if (const auto* EWC = dyn_cast<ExprWithCleanups>(E)) {
            E = EWC->getSubExpr();
            continue;
        }
        if (const auto* MTE = dyn_cast<MaterializeTemporaryExpr>(E)) {
            E = MTE->getSubExpr();
            continue;
        }
        if (const auto* CE = dyn_cast<CastExpr>(E)) {
            switch (CE->getCastKind()) {
            case CK_FunctionToPointerDecay:
            case CK_NoOp:
            case CK_LValueToRValue:
            case CK_BaseToDerivedMemberPointer:
            case CK_DerivedToBaseMemberPointer:
                E = CE->getSubExpr();
                continue;
            default:
                break;
            }
        }
        break;
    }
    return E;
}

}  // namespace

void ModeTracker::Impl::RecordArgMustBeEnabledCheck(const Expr* Arg,
                                                    const ParmVarDecl* Param,
                                                    SourceLocation CallLoc) {
    if (!Arg || !Param) {
        return;
    }
    if (Arg->isValueDependent() || Arg->isTypeDependent() ||
        Param->getType()->isDependentType()) {
        return;
    }
    if (!ArgMustBeEnabled(Param)) {
        return;
    }

    const SourceLocation ArgLoc =
        Arg->getExprLoc().isValid() ? Arg->getExprLoc() : CallLoc;
    const Expr* Stripped = StripArgExprWrappers(Arg);
    if (!Stripped) {
        ArgMustBeEnabledChecks.push_back(
            {ArgMustBeEnabledCheck::EKind::Unverifiable, nullptr, Param, ArgLoc});
        return;
    }

    // Detect explicit null pointer constants (nullptr, 0, NULL).
    if (Stripped->isNullPointerConstant(
            S.getASTContext(), Expr::NPC_ValueDependentIsNotNull) !=
        Expr::NPCK_NotNull) {
        ArgMustBeEnabledChecks.push_back(
            {ArgMustBeEnabledCheck::EKind::NullPointer, nullptr, Param, ArgLoc});
        return;
    }

    // Direct function reference (`Func`, `&Func`, `&Class::Method`).
    const Expr* Inner = Stripped;
    if (const auto* UO = dyn_cast<UnaryOperator>(Inner)) {
        if (UO->getOpcode() == UO_AddrOf) {
            Inner = UO->getSubExpr()->IgnoreParens();
        }
    }
    if (const auto* DRE = dyn_cast<DeclRefExpr>(Inner)) {
        if (const auto* FD = dyn_cast<FunctionDecl>(DRE->getDecl())) {
            ArgMustBeEnabledChecks.push_back(
                {ArgMustBeEnabledCheck::EKind::DirectFunction,
                 FD->getCanonicalDecl(), Param, ArgLoc});
            return;
        }
    }

    // Use the lambda's call operator as the target of the mode check.
    const QualType StrippedTy = Stripped->getType().getNonReferenceType();
    if (const CXXRecordDecl* RD = StrippedTy->getAsCXXRecordDecl()) {
        if (RD->isLambda()) {
            if (const CXXMethodDecl* CallOp = RD->getLambdaCallOperator()) {
                ArgMustBeEnabledChecks.push_back(
                    {ArgMustBeEnabledCheck::EKind::DirectFunction,
                     CallOp->getCanonicalDecl(), Param, ArgLoc});
                return;
            }
        }
    }

    // Indirect function pointer or member function pointer variable/expression:
    // cannot statically verify its AutoRTFM mode.
    //
    // Allow forwarding from an enclosing function's own parameter that is
    // itself marked [[clang::autortfm_arg_must_be_enabled]] (e.g., AddRaw
    // forwarding InFunc to CreateRaw, or AddLambda forwarding Forward<F>(InFunctor)
    // to CreateLambda). The outer call site checks the actual argument passed in.
    const Expr* ForwardInner = Stripped;
    if (const auto* Call = dyn_cast<CallExpr>(ForwardInner)) {
        if (Call->getNumArgs() == 1) {
            if (const FunctionDecl* Callee = Call->getDirectCallee()) {
                const StringRef Name = Callee->getName();
                const bool bIsStdForward =
                    Callee->isInStdNamespace() &&
                    (Name == "forward" || Name == "move");
                const bool bIsGlobalUEForward =
                    Callee->getDeclContext()->isTranslationUnit() &&
                    (Name == "Forward" || Name == "MoveTemp");
                if (bIsStdForward || bIsGlobalUEForward) {
                    ForwardInner = StripArgExprWrappers(Call->getArg(0));
                }
            }
        }
    }
    if (const auto* DRE = dyn_cast_or_null<DeclRefExpr>(ForwardInner)) {
        if (const auto* ForwardingParam = dyn_cast<ParmVarDecl>(DRE->getDecl())) {
            if (ArgMustBeEnabled(ForwardingParam)) {
                return;
            }
        }
    }

    ArgMustBeEnabledChecks.push_back(
        {ArgMustBeEnabledCheck::EKind::Unverifiable, nullptr, Param, ArgLoc});
}

void ModeTracker::Impl::ValidateArgMustBeEnabled() {
    if (IsArgMustBeEnabledValidationSuppressed()) {
        return;
    }
    DiagnosticsEngine& Diags = S.getDiagnostics();
    for (const ArgMustBeEnabledCheck& Check : ArgMustBeEnabledChecks) {
        switch (Check.Kind) {
        case ArgMustBeEnabledCheck::EKind::NullPointer:
            Diags.Report(Check.ArgLoc,
                         diag::err_autortfm_arg_must_be_enabled_null);
            if (Check.Param) {
                Diags.Report(Check.Param->getLocation(),
                             diag::note_autortfm_arg_must_be_enabled_param_here);
            }
            break;
        case ArgMustBeEnabledCheck::EKind::Unverifiable:
            Diags.Report(Check.ArgLoc,
                         diag::err_autortfm_arg_must_be_enabled_unverifiable);
            if (Check.Param) {
                Diags.Report(Check.Param->getLocation(),
                             diag::note_autortfm_arg_must_be_enabled_param_here);
            }
            Diags.Report(Check.ArgLoc,
                         diag::note_autortfm_arg_must_be_enabled_fixit);
            break;
        case ArgMustBeEnabledCheck::EKind::DirectFunction: {
            const FunctionDecl* Target = Check.Target;
            if (!Target) {
                continue;
            }
            const FModeState TargetState = PeekMode(Target);
            if (!TargetState.IsFinal()) {
                // Unsettled infer function (e.g. prefix/PCH); skip rather than
                // guessing, matching ValidateDisabledCalls.
                continue;
            }
            const autortfm_mode TargetMode =
                TargetState.ModeOr(autortfm_mode_enable);
            if (TargetMode != autortfm_mode_disable) {
                // enable, open, and internal all have closed clones or safe
                // open trampolines and can be invoked from closed code.
                continue;
            }
            if (S.getLangOpts().AutoRTFMSkipUndeclaredDefaultModeErrors &&
                ModeRestsOnUndeclaredDefault(Target)) {
                continue;
            }
            Diags.Report(Check.ArgLoc,
                         diag::err_autortfm_arg_must_be_enabled_disabled)
                << ClassifyFunctionDecl(Target) << Target;
            Diags.Report(Target->getLocation(),
                         diag::note_autortfm_disabled_callee_declared_here)
                << ClassifyFunctionDecl(Target) << Target;
            EmitModeAttributeNote(Diags, Target);
            if (Check.Param) {
                Diags.Report(Check.Param->getLocation(),
                             diag::note_autortfm_arg_must_be_enabled_param_here);
            }
            Diags.Report(Check.ArgLoc,
                         diag::note_autortfm_arg_must_be_enabled_fixit);
            Diags.Report(Check.ArgLoc,
                         diag::note_autortfm_see_modes_and_attributes_doc);
            break;
        }
        }
    }
}

void ModeTracker::Impl::RecordReachableBodies() {
    llvm::SmallVector<const FunctionDecl*, 32> Work;
    llvm::DenseSet<const FunctionDecl*> Seen;
    auto Enqueue = [&](const FunctionDecl* FD) {
        if (!FD) {
            return;
        }
        const FunctionDecl* Canon = FD->getCanonicalDecl();
        if (Seen.insert(Canon).second) {
            Work.push_back(Canon);
        }
    };

    // Seed with every callee one edge away from an already-recorded body.
    // Recording invalidates iterators into CallGraph, so gather the whole
    // seed set before recording anything.
    for (const auto& Pair : CallGraph) {
        for (const CallGraphEntry::Edge& Edge : Pair.second.Callees) {
            Enqueue(Edge.Callee);
        }
    }
    // Also seed direct targets of [[clang::autortfm_arg_must_be_enabled]]
    // checks so infer-mode functions passed by address get their bodies
    // recorded and resolved before ValidateArgMustBeEnabled runs.
    for (const ArgMustBeEnabledCheck& Check : ArgMustBeEnabledChecks) {
        if (Check.Kind == ArgMustBeEnabledCheck::EKind::DirectFunction) {
            Enqueue(Check.Target);
        }
    }

    while (!Work.empty()) {
        const FunctionDecl* FD = Work.pop_back_val();
        if (CallGraph.contains(FD)) {
            continue;  // already recorded, and the seed loop took its callees
        }
        // The AST file FD came from already recorded, resolved and validated
        // this body and everything reachable from it, so rebuilding its call
        // graph would recompute an answer that cannot have changed, and walking
        // through it cannot uncover a body that still needs one.
        if (FD->hasAttr<AutoRTFMValidatedAttr>()) {
            continue;
        }
        // Record against the declaration that owns the body rather than the one
        // the call site named. For a body from an AST file those are routinely
        // different redeclarations.
        const FunctionDecl* Definition = nullptr;
        Stmt* Body = FD->getBody(Definition);
        if (!Body || !Definition) {
            continue;
        }
        Tracker.RecordFunctionBody(Definition, Body);

        // RecordFunctionBody declines some bodies, an uninstantiated template
        // pattern among them, leaving no entry and nothing new to walk. `Seen`
        // stops such a function being retried, so the walk terminates either
        // way.
        auto It = CallGraph.find(FD);
        if (It == CallGraph.end()) {
            continue;
        }
        // Snapshot the callees before enqueuing them, because the next
        // RecordFunctionBody can invalidate It.
        llvm::SmallVector<const FunctionDecl*, 8> Callees;
        for (const CallGraphEntry::Edge& Edge : It->second.Callees) {
            Callees.push_back(Edge.Callee);
        }
        for (const FunctionDecl* Callee : Callees) {
            Enqueue(Callee);
        }
    }
}

void ModeTracker::Impl::StampSettledFacts() {
    ASTContext& Ctx = S.getASTContext();

    // GetDeclaredMode walks a declaration's lexical and semantic parents, and the
    // passes below ask about the same function once per incoming edge. Memoize,
    // but only for the duration of this pass: GetDeclaredMode also reads body
    // availability, which keeps changing until the last pending instantiation
    // has run, so a longer-lived memo would need a story about when it expires.
    llvm::DenseMap<const FunctionDecl*, bool> DecidedModeMemo;
    auto Decided = [&](const FunctionDecl* F) {
        if (!F) {
            return false;
        }
        auto [It, Inserted] =
            DecidedModeMemo.try_emplace(F->getCanonicalDecl(), false);
        if (Inserted) {
            It->second = PeekMode(F).IsFinal();
        }
        return It->second;
    };

    // Carry across every mode a declaration cannot reproduce on its own, which
    // is any frozen mode whose declared form is infer or undecidable.
    //
    // Never onto a template pattern. Sema::InstantiateAttrs copies attributes
    // from a pattern to every specialization, and two specializations of one
    // pattern legitimately resolve to different modes, so a stamped pattern
    // would hand all but one of them an answer computed for a different one.
    // Nothing reaches this loop with a pattern today, but the cost of that
    // changing is a silently wrong mode rather than a diagnostic. The patch
    // declaring these attributes also stops InstantiateAttrs copying them; this
    // is the second lock on the same door.
    for (const auto& [FD, Mode] : ResolvedModes) {
        if (!FD || FD->hasAttr<AutoRTFMResolvedModeAttr>() ||
            FD->isDependentContext() || FD->getDescribedFunctionTemplate()) {
            continue;
        }
        // A declared mode is one the consumer derives for itself, from the
        // attributes already serialized or from the module defaults its own
        // command line names. A module default is a property of a command line
        // rather than of the source, exactly as an -autortfm-mappings disable
        // is, and both are left out of the AST file for that reason. The
        // difference is that a consumer which cannot see the module a
        // declaration came from says so, through the undeclared-mode
        // diagnostic, rather than quietly deriving enable.
        if (IsFixedMode(GetDeclaredMode(FD))) {
            continue;
        }
        // An -autortfm-mappings disable is a property of a command line rather
        // than of the source, and it looks exactly like an inferred answer here:
        // GetDeclaredMode reports infer, or declines, for the std and template functions
        // such a mapping usually names. Writing it into the AST file would hold
        // every consumer to it, including one whose own command line never asked
        // for it and which cannot rebuild the file to escape it. Consumers given
        // the same mapping set read the same mode either way, PeekMode
        // consulting the mappings ahead of this attribute. Left last of the
        // checks because it mangles FD. See PrecompiledHeaderExternalMapping.cpp
        // and PrecompiledHeaderMappingOnlyInPrefix.cpp.
        if (IsExternallyDisabled(FD)) {
            continue;
        }
        const_cast<FunctionDecl*>(FD)->addAttr(
            AutoRTFMResolvedModeAttr::CreateImplicit(
                Ctx, static_cast<unsigned>(Mode)));
        // A disable that inference derived needs the callee it came from as
        // well. A consumer that reads the mode out of the AST file, rather than
        // deriving it, has no InferredDisableReason entry to walk, and would
        // report this function as though it were the explicitly disabled one.
        // See InferredDisableReasonOf.
        if (Mode != autortfm_mode_disable ||
            FD->hasAttr<AutoRTFMInferredDisableReasonAttr>()) {
            continue;
        }
        auto ReasonIt = InferredDisableReason.find(FD);
        if (ReasonIt != InferredDisableReason.end() && ReasonIt->second) {
            const_cast<FunctionDecl*>(FD)->addAttr(
                AutoRTFMInferredDisableReasonAttr::CreateImplicit(
                    Ctx, const_cast<FunctionDecl*>(ReasonIt->second)));
        }
    }

    // The mark claims the validators ran over this body and found nothing. With
    // any of them switched off that claim is false, and a consumer compiled
    // without the switch would skip a body nobody ever checked. The resolved
    // modes above are unaffected and still worth carrying; mark nothing.
    if (IsDisabledCallValidationSuppressed() ||
        IsOverrideModeValidationSuppressed() ||
        IsCallerMustBeEnabledValidationSuppressed() ||
        IsArgMustBeEnabledValidationSuppressed()) {
        return;
    }

    // A function is locally decided when its own mode is decided, every
    // outgoing edge lands on a decided callee, and for an override every
    // overridden base is decided too. Those are the inputs the validators read,
    // so their answers about such a function cannot come out differently
    // anywhere else.
    llvm::DenseSet<const FunctionDecl*> LocallyDecided;
    for (const auto& [FD, Entry] : CallGraph) {
        if (FD->isDependentContext() || !Decided(FD)) {
            continue;
        }
        bool AllDecided = true;
        for (const CallGraphEntry::Edge& Edge : Entry.Callees) {
            if (Edge.Callee && !Decided(Edge.Callee)) {
                AllDecided = false;
                break;
            }
        }
        if (AllDecided) {
            if (const auto* MD = dyn_cast<CXXMethodDecl>(FD)) {
                for (const CXXMethodDecl* Base : MD->overridden_methods()) {
                    if (!Decided(Base)) {
                        AllDecided = false;
                        break;
                    }
                }
            }
        }
        if (AllDecided) {
            LocallyDecided.insert(FD);
        }
    }

    // Take the mark back from anything that reaches a recorded body which did
    // not earn it, repeating until nothing more changes. A callee with no
    // recorded body contributes no edges of its own, and RecordReachableBodies
    // has already run, so every reachable body that could be recorded is in the
    // graph; the loop above already required its mode to be decided, so it does
    // not disqualify its caller.
    //
    // Driven backwards from the functions that lose the mark rather than by
    // rescanning the graph, so the cost is one pass over the edges plus one
    // visit per withdrawal, not one pass per level of the deepest chain.
    llvm::DenseMap<const FunctionDecl*, llvm::SmallVector<const FunctionDecl*, 4>>
        CalledBy;
    for (const auto& [FD, Entry] : CallGraph) {
        for (const CallGraphEntry::Edge& Edge : Entry.Callees) {
            if (!Edge.Callee) {
                continue;
            }
            const FunctionDecl* Callee = Edge.Callee->getCanonicalDecl();
            if (Callee != FD) {
                CalledBy[Callee].push_back(FD);
            }
        }
    }
    llvm::SmallVector<const FunctionDecl*, 32> Withdrawn;
    for (const auto& [FD, Entry] : CallGraph) {
        if (!LocallyDecided.contains(FD)) {
            Withdrawn.push_back(FD);
        }
    }
    while (!Withdrawn.empty()) {
        const FunctionDecl* FD = Withdrawn.pop_back_val();
        auto It = CalledBy.find(FD);
        if (It == CalledBy.end()) {
            continue;
        }
        for (const FunctionDecl* Caller : It->second) {
            if (LocallyDecided.erase(Caller)) {
                Withdrawn.push_back(Caller);
            }
        }
    }
    for (const FunctionDecl* FD : LocallyDecided) {
        if (!FD->hasAttr<AutoRTFMValidatedAttr>()) {
            const_cast<FunctionDecl*>(FD)->addAttr(
                AutoRTFMValidatedAttr::CreateImplicit(Ctx));
        }
    }
}

void ModeTracker::Impl::ValidateInferBodies() {
    DiagnosticsEngine& Diags = S.getDiagnostics();
    // A callee reached by several edges is judged once. Every function that gets
    // past the null check lands here, whether or not it goes on to be reported,
    // so the checks below run once per callee rather than once per call.
    llvm::DenseSet<const FunctionDecl*> Examined;
    for (const auto& Pair : CallGraph) {
        for (const CallGraphEntry::Edge& Edge : Pair.second.Callees) {
            const FunctionDecl* FD = Edge.Callee;
            if (!FD || !Examined.insert(FD).second) {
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
            const Decl* SourceDecl = nullptr;
            if (GetDeclaredMode(FD, &SourceDecl) != autortfm_mode_infer) {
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

///////////////////////////////////////////////////////////////////////////////
// ModeTracker::ModeTracker
///////////////////////////////////////////////////////////////////////////////
ModeTracker::ModeTracker(Sema& S) : impl_(std::make_unique<Impl>(*this, S)) {
    // Parse -autortfm-mappings up front so per-FD mode resolution can
    // consult the result via Impl::IsExternallyDisabled.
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
            impl_->SetExternalMappings(std::move(*Parsed));
        } else {
            S.getDiagnostics().Report(
                diag::err_autortfm_error_reading_mapping_files)
                << llvm::toString(Parsed.takeError());
        }
    }

    // Build the -autortfm-module-defaults table here too, rather than leaving it
    // to the first declaration that needs an answer from it. A malformed file is
    // a broken build, and a translation unit whose every mode happens to be
    // decided by an attribute would otherwise never read it and never report it.
    // Doing it here also gives the diagnostic a deterministic point to come out
    // of, the same one the mapping files use.
    GetModuleDefaults(Ctx);
}

ModeTracker::~ModeTracker() = default;

void ModeTracker::RecordFunctionBody(const FunctionDecl* FD, Stmt* Body) {
    impl_->RecordFunctionBody(FD, Body);
}

void ModeTracker::RecordArgMustBeEnabledCheck(const Expr* Arg,
                                              const ParmVarDecl* Param,
                                              SourceLocation CallLoc) {
    impl_->RecordArgMustBeEnabledCheck(Arg, Param, CallLoc);
}

autortfm_mode ModeTracker::ResolveMode(const FunctionDecl* FD) {
    return impl_->ResolveMode(FD);
}

void ModeTracker::Finalize() {
    impl_->Finalize();
}

}  // namespace clang::AutoRTFM
