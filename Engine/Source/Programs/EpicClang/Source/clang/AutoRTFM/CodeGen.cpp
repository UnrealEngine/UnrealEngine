// Copyright Epic Games, Inc. All Rights Reserved.

#include "CodeGen.h"
#include "ModeResolution.h"

// Private clang/lib/CodeGen headers. This file is compiled into
// clangCodeGen (see clang/lib/CodeGen/CMakeLists.txt patch), which puts
// clang/lib/CodeGen on the include path.
#include "CGCleanup.h"
#include "CodeGenFunction.h"
#include "CodeGenModule.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/Basic/LangOptions.h"
#include "clang/Basic/Sanitizers.h"
#include "clang/Basic/TargetInfo.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/AutoRTFM/ImportedFunctions.h"
#include "llvm/IR/Attributes.h"
#include "llvm/IR/BasicBlock.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/DerivedTypes.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/Type.h"
#include "llvm/TargetParser/Triple.h"

namespace clang::AutoRTFM::CodeGen {

namespace {

using clang::CodeGen::CodeGenFunction;
using clang::CodeGen::CodeGenModule;
using clang::CodeGen::Address;
using clang::CodeGen::EHCleanup;
using clang::CodeGen::EHScopeStack;
using RuntimeNames = llvm::AutoRTFM::ImportedFunctions::Names;

// Declares `i8* @autortfm_begin_mode(i32)` if not already present.
llvm::FunctionCallee GetBeginModeFn(CodeGenModule& CGM) {
    return llvm::AutoRTFM::ImportedFunctions(CGM.getModule()).BeginMode();
}

// Declares `void @autortfm_end_mode(i8*, i32)` if not already present.
llvm::FunctionCallee GetEndModeFn(CodeGenModule& CGM) {
    return llvm::AutoRTFM::ImportedFunctions(CGM.getModule()).EndMode();
}

// Declares `void @autortfm_pre_static_local_initializer()` if needed.
llvm::FunctionCallee GetPreStaticLocalInitFn(CodeGenModule& CGM) {
    return llvm::AutoRTFM::ImportedFunctions(CGM.getModule()).PreStaticLocalInitializer();
}

// Declares `void @autortfm_post_static_local_initializer()` if needed.
llvm::FunctionCallee GetPostStaticLocalInitFn(CodeGenModule& CGM) {
    return llvm::AutoRTFM::ImportedFunctions(CGM.getModule()).PostStaticLocalInitializer();
}

// Emits a call to a nounwind AutoRTFM marker runtime function with the
// funclet operand bundle attached when the current insertion point lives
// inside a Windows EH funclet. Calls inside a funclet that lack the
// funclet bundle are treated by codegen as belonging to the parent
// frame, which on MSVC produces unwind-state mismatches and an int 3
// fault when an exception propagates through the cleanup.
llvm::CallInst* EmitMarkerCall(CodeGenFunction& CGF, llvm::FunctionCallee Fn,
                               llvm::ArrayRef<llvm::Value*> Args) {
    auto Bundles = CGF.getBundlesForFunclet(Fn.getCallee());
    return CGF.Builder.CreateCall(Fn, Args, Bundles);
}

// EH cleanup that emits `autortfm_end_mode(handle, mode)` on the unwind
// path of a wrapped call site. The handle is loaded from a stack slot
// populated by the surrounding begin_mode emission, so the cleanup -
// which may execute in a different basic block than the begin_mode -
// can still find it.
class CallSiteEndModeCleanup final : public EHScopeStack::Cleanup {
public:
    CallSiteEndModeCleanup(Address HandleSlot, int Mode)
        : HandleSlot_(HandleSlot), Mode_(Mode) {}

    void Emit(CodeGenFunction& CGF, Flags /*flags*/) override {
        llvm::Value* Handle = CGF.Builder.CreateLoad(HandleSlot_);
        llvm::Value* ModeVal = llvm::ConstantInt::get(CGF.Builder.getInt32Ty(), Mode_);
        EmitMarkerCall(CGF, GetEndModeFn(CGF.CGM), {Handle, ModeVal});
    }

private:
    Address HandleSlot_;
    int Mode_;
};

// EH cleanup emitted on the unwind path of a wrapped static-local init.
// Mirrors what the normal-path epilogue emits, just dispatched via
// EHScopeStack so it runs when the init body throws. Order on unwind is
// (LIFO): post_hook + end_mode from this cleanup, then __cxa_guard_abort
// from the ABI-pushed cleanup.
//
// Critically, post_hook must run BEFORE end_mode: the
// autortfm_post_static_local_initializer runtime function is
// AUTORTFM_DISABLE (only has an open variant). Calling it after the
// end_mode switches us back to closed/enable mode would resolve to
// a non-existent closed clone.
class StaticInitCleanup final : public EHScopeStack::Cleanup {
public:
    explicit StaticInitCleanup(Address HandleSlot) : HandleSlot_(HandleSlot) {}

    void Emit(CodeGenFunction& CGF, Flags /*flags*/) override {
        EmitMarkerCall(CGF, GetPostStaticLocalInitFn(CGF.CGM), {});
        llvm::Value* Handle = CGF.Builder.CreateLoad(HandleSlot_);
        llvm::Value* ModeVal = llvm::ConstantInt::get(
            CGF.Builder.getInt32Ty(), autortfm_mode_open);
        EmitMarkerCall(CGF, GetEndModeFn(CGF.CGM), {Handle, ModeVal});
    }

private:
    Address HandleSlot_;
};

// Resolves the (caller, callee) mode matrix. Returns the callee mode
// to wrap with, or nullopt to mean "no marker needed".
//
//     callee →
// caller    |  enable  |  disable |  open     |  internal |
// ↓ --------+----------+----------+-----------+-----------|
//  enable   | skip (1) | skip (2) |  emit (3) |  emit (3) |
//  disable  | skip (4) | skip (1) |  skip (5) |  emit (7) |
//  open     | skip (4) | skip (6) |  skip (1) |  emit (7) |
//  internal | skip (4) | skip (6) |  skip (5) |  skip (1) |
//
// (1) Same caller/callee mode - marker would be a no-op.
// (2) Compile-time error (disabled-call validator).
// (3) Marker required so ClosedInstrumentationVisitor recognizes the
//     inlined body and ConvertModeMarkers inserts maybe_throw at the
//     open->enabled transition.
// (4) Non-enabled callers call the open variant - no transition.
// (5) maybe_throw is only emitted at an open->enabled edge.
// (6) Already in open mode.
// (7) Sanitizer-only: marks the inlined internal body so
//     OpenSanitizerVisitor sees it as internal (not in
//     TargetModes={open, disable}) and doesn't emit
//     autortfm_sanitizer_open_write for its writes.
//
// In addition:
//   * Direct calls only (indirect / virtual have no FunctionDecl).
//   * AutoRTFM C-API status queries are skipped by name: the LLVM-side
//     PostProcessAutoRTFMCalls constant-folds these, and a wrapping
//     marker would defeat the fold.
std::optional<autortfm_mode> ResolveMarkerMode(CodeGenFunction& CGF,
                                               const Decl* TargetDecl) {
    if (!CGF.getLangOpts().AutoRTFM) {
        return std::nullopt;
    }
    const auto* CalleeFD = llvm::dyn_cast_or_null<FunctionDecl>(TargetDecl);
    if (!CalleeFD) {
        return std::nullopt;
    }
    if (const IdentifierInfo* II = CalleeFD->getIdentifier()) {
        llvm::StringRef Name = II->getName();
        if (Name == RuntimeNames::GetContextStatus ||
            Name == RuntimeNames::IsContextStatus) {
            return std::nullopt;
        }
    }
    clang::AutoRTFM::ModeTracker* Tracker = CGF.getContext().AutoRTFMModeTracker;
    if (!Tracker) {
        return std::nullopt;
    }
    autortfm_mode CalleeMode = Tracker->ResolveMode(CalleeFD);
    autortfm_mode CallerMode = autortfm_mode_enable;
    // Use CurCodeDecl, not CurFuncDecl. For a lambda's call operator
    // CurFuncDecl is the non-closure enclosing function (the lambda's
    // semantic parent), not the lambda itself. An AUTORTFM_ENABLE
    // lambda inside an AUTORTFM_DISABLE outer function would otherwise
    // resolve the caller as the outer disable function and skip
    // wrapping calls to open/internal callees - leaving the open call
    // unbracketed. See the matching note in ShouldWrapStaticInit.
    if (const auto* CallerFD = llvm::dyn_cast_or_null<FunctionDecl>(CGF.CurCodeDecl)) {
        CallerMode = Tracker->ResolveMode(CallerFD);
    }

    const bool SanitizerOn = CGF.getLangOpts().Sanitize.has(SanitizerKind::AutoRTFM);

    const bool ShouldWrap =
        (CallerMode == autortfm_mode_enable &&
         (CalleeMode == autortfm_mode_open || CalleeMode == autortfm_mode_internal)) ||
        (SanitizerOn && CalleeMode == autortfm_mode_internal &&
         (CallerMode == autortfm_mode_open || CallerMode == autortfm_mode_disable));

    if (!ShouldWrap) {
        return std::nullopt;
    }
    return CalleeMode;
}

// Builds an Address that references the alloca pointed to by `Slot`.
// Used to reconstruct an Address from the opaque pointer stored in the
// marker state structs (which can't include private CodeGen headers).
Address SlotAddress(CodeGenFunction& CGF, llvm::Value* Slot) {
    return Address(Slot, llvm::PointerType::getUnqual(CGF.getLLVMContext()), CGF.getPointerAlign());
}

// True iff `BB` already contains a call to `autortfm_end_mode`. Used to
// avoid double-patching invokes whose unwind dest was previously
// rewritten by a different call to EmitNoexceptEHEndModeBlock (for
// example a nested call-site marker emitted inside a static-local
// init body).
bool UnwindDestHasEndMode(llvm::BasicBlock* BB) {
    for (llvm::Instruction& I : *BB) {
        auto* CI = llvm::dyn_cast<llvm::CallBase>(&I);
        if (!CI) {
            continue;
        }
        llvm::Function* Callee = CI->getCalledFunction();
        if (Callee && Callee->getName() == RuntimeNames::EndMode) {
            return true;
        }
    }
    return false;
}

// Splices a manual end_mode cleanup block onto the unwind edge of `II`
// for the noexcept-caller demoted-cleanup case. The new block runs
// end_mode(<load HandleSlot>, Mode) and then chains to the original
// unwind dest:
//   * WinEH: cleanuppad + end_mode (with funclet bundle) +
//            cleanupret unwind to OrigUnwindDest.
//   * Itanium: landingpad cleanup + end_mode + resume. The resume
//     propagates the exception up the stack; the personality routine
//     for the surrounding noexcept function still calls terminate, so
//     the observable effect (end_mode then process terminates) is
//     preserved. OrigUnwindDest's explicit __clang_call_terminate
//     handler is bypassed for this invoke, but that handler is shared
//     across the function and stays reachable from other invokes that
//     don't have an AutoRTFM cleanup of their own.
//
// Mirrors `CreateEndModeCleanupBlock` in llvm/AutoRTFM/Passes.cpp.
void EmitNoexceptEHEndModeBlock(CodeGenFunction& CGF,
                                llvm::Value* HandleSlot,
                                autortfm_mode Mode,
                                llvm::InvokeInst* II) {
    llvm::LLVMContext& C = CGF.getLLVMContext();
    llvm::Function* F = II->getFunction();
    llvm::BasicBlock* OrigUnwindDest = II->getUnwindDest();
    llvm::BasicBlock* InvokeBB = II->getParent();

    const bool IsWindows = llvm::Triple(F->getParent()->getTargetTriple()).isOSWindows();

    llvm::BasicBlock* CleanupBB = llvm::BasicBlock::Create(
        C, "autortfm.noexcept.cleanup", F);
    llvm::IRBuilder<> Builder(CleanupBB);
    Builder.SetCurrentDebugLocation(II->getDebugLoc());

    llvm::Value* ModeVal = llvm::ConstantInt::get(
        Builder.getInt32Ty(), static_cast<int>(Mode));
    llvm::Type* PtrTy = llvm::PointerType::getUnqual(C);

    if (IsWindows) {
        llvm::CleanupPadInst* Pad = Builder.CreateCleanupPad(
            llvm::ConstantTokenNone::get(C), {});
        // The handle alloca lives in the parent function's frame, so
        // we can load it directly inside the funclet. The end_mode
        // call needs a funclet operand bundle so codegen recognizes
        // it as belonging to this cleanuppad.
        llvm::Value* Handle = Builder.CreateLoad(PtrTy, HandleSlot);
        Builder.CreateCall(GetEndModeFn(CGF.CGM), {Handle, ModeVal},
                           {llvm::OperandBundleDef("funclet", Pad)});
        Builder.CreateCleanupRet(Pad, OrigUnwindDest);
        // cleanupret chains to OrigUnwindDest, so update its PHI
        // predecessors from InvokeBB to CleanupBB.
        OrigUnwindDest->replacePhiUsesWith(InvokeBB, CleanupBB);
    } else {
        llvm::Type* ExTy = llvm::StructType::get(PtrTy, Builder.getInt32Ty());
        llvm::LandingPadInst* LP = Builder.CreateLandingPad(ExTy, 0);
        LP->setCleanup(true);
        llvm::Value* Handle = Builder.CreateLoad(PtrTy, HandleSlot);
        Builder.CreateCall(GetEndModeFn(CGF.CGM), {Handle, ModeVal});
        Builder.CreateResume(LP);
        // resume propagates up - no successor in the CFG - so
        // InvokeBB is simply no longer a predecessor of OrigUnwindDest.
        OrigUnwindDest->removePredecessor(InvokeBB,
                                          /*KeepOneInputPHIs=*/true);
    }

    II->setUnwindDest(CleanupBB);
}

// True iff the static-local VarDecl `D` being emitted inside the
// current function should have its initializer wrapped with AutoRTFM
// open-mode markers + pre/post runtime hooks. Only enable-mode callers
// need the wrap (other modes have no closed clone and the static-init
// body would not be cloned-and-instrumented).
bool ShouldWrapStaticInit(CodeGenFunction& CGF, const VarDecl& D) {
    if (!CGF.getLangOpts().AutoRTFM) {
        return false;
    }
    if (!D.isStaticLocal()) {
        return false;
    }
    // Use CurCodeDecl, not CurFuncDecl. For a lambda's call operator,
    // CGF.CurFuncDecl is the *non-closure* enclosing function (i.e. the
    // outer function the lambda is defined in) - see
    // CodeGenFunction::StartFunction:
    //   CurCodeDecl = D;
    //   CurFuncDecl = (D ? D->getNonClosureContext() : nullptr);
    //
    // For a `static MyStruct Mine;` declared INSIDE an AUTORTFM_ENABLE
    // lambda living in an AUTORTFM_DISABLE outer function, the static
    // init runs while the lambda's call op is being codegen'd - but
    // CurFuncDecl points at the outer disable function, making our
    // earlier check resolve to disable and skip the wrap. CurCodeDecl
    // points at the lambda's call op itself, which is what actually
    // executes the init and whose enable mode is what should govern
    // whether the open-mode bracket gets emitted.
    const auto* CallerFD = llvm::dyn_cast_or_null<FunctionDecl>(CGF.CurCodeDecl);
    if (!CallerFD) {
        return false;
    }
    clang::AutoRTFM::ModeTracker* Tracker = CGF.getContext().AutoRTFMModeTracker;
    if (!Tracker) {
        return false;
    }
    return Tracker->ResolveMode(CallerFD) == autortfm_mode_enable;
}

}  // namespace

CallSiteMarker BeginCallSiteMarker(CodeGenFunction& CGF, const Decl* TargetDecl,
                                   bool IsMustTail) {
    CallSiteMarker Marker;
    Marker.Mode = ResolveMarkerMode(CGF, TargetDecl);
    if (!Marker.Mode) {
        return Marker;
    }
    llvm::Value* ModeVal = llvm::ConstantInt::get(
        CGF.Builder.getInt32Ty(), static_cast<int>(*Marker.Mode));
    Marker.Handle = EmitMarkerCall(CGF, GetBeginModeFn(CGF.CGM), {ModeVal});
    if (!IsMustTail) {
        Address Slot = CGF.CreateMemTemp(CGF.getContext().VoidPtrTy, "autortfm.handle");
        CGF.Builder.CreateStore(Marker.Handle, Slot);
        Marker.HandleSlot = Slot.getBasePointer();

        // If the innermost EH scope is Terminate (noexcept caller),
        // EHScopeStack::pushCleanup silently clears the IsEHCleanup
        // bit on the cleanup we are about to push: per C++
        // [except.terminate] it is implementation-defined whether
        // cleanups run before std::terminate, and Clang elects to
        // skip them. That means our end_mode body is dropped from
        // the EH path - invokes route straight to the noexcept
        // terminate landing pad with no end_mode. The mode-stack
        // walker compares stack sizes at non-EH-pad merge points
        // (e.g. the join block that holds __clang_call_terminate),
        // so if an OPEN-mode begin_mode cleanup inlined from a
        // non-noexcept helper reaches the same join with its
        // end_mode intact while our INTERNAL-mode begin_mode does
        // not, the walker reports a mode stack mismatch.
        //
        // Record this so EndCallSiteMarker can splice a manual
        // end_mode block onto the invoke's unwind edge after the
        // call is emitted.
        //
        // Note: by construction, no other AutoRTFM call-site
        // cleanups are active on the EHStack at this point. Args
        // are evaluated before BeginCallSiteMarker, and every
        // BeginCallSiteMarker push is paired with an
        // EndCallSiteMarker pop inside the same EmitCall. So this
        // patch-up only ever needs to emit one end_mode. If we
        // ever support nesting AutoRTFM markers (e.g. open-coded
        // begin_mode/end_mode in source, or wrapping an entire
        // expression rather than a single call), the logic below
        // must be extended to walk the active AutoRTFM cleanups
        // and emit end_mode for each in reverse order.
        auto InnermostEH = CGF.EHStack.getInnermostEHScope();
        if (InnermostEH != CGF.EHStack.stable_end() &&
            CGF.EHStack.find(InnermostEH)->getKind() ==
                clang::CodeGen::EHScope::Terminate) {
            Marker.NeedsManualEHCleanup = true;
        }

        CGF.EHStack.pushCleanup<CallSiteEndModeCleanup>(
            EHCleanup, Slot, static_cast<int>(*Marker.Mode));
        Marker.HasCleanup = true;
    }
    return Marker;
}

void AddMustTailBundle(
    CodeGenFunction& CGF, const CallSiteMarker& Marker, bool IsMustTail,
    llvm::SmallVectorImpl<llvm::OperandBundleDef>& Bundles) {
    if (!Marker.Mode || !IsMustTail) {
        return;
    }
    llvm::Value* ModeVal = llvm::ConstantInt::get(
        CGF.Builder.getInt32Ty(), static_cast<int>(*Marker.Mode));
    Bundles.emplace_back(
        "autortfm.end_modes",
        llvm::ArrayRef<llvm::Value*>{Marker.Handle, ModeVal});
}

void EndCallSiteMarker(CodeGenFunction& CGF, const CallSiteMarker& Marker,
                       llvm::CallBase* CallOrInvoke) {
    if (!Marker.HasCleanup) {
        return;
    }
    Address Slot = SlotAddress(CGF, Marker.HandleSlot);
    llvm::Value* Handle = CGF.Builder.CreateLoad(Slot);
    llvm::Value* ModeVal = llvm::ConstantInt::get(
        CGF.Builder.getInt32Ty(), static_cast<int>(*Marker.Mode));
    EmitMarkerCall(CGF, GetEndModeFn(CGF.CGM), {Handle, ModeVal});
    // EH-only cleanup: PopCleanupBlock just releases the unwind landing
    // pad without emitting anything on the normal path.
    CGF.PopCleanupBlock();

    // Noexcept caller fix-up: Clang's pushCleanup demoted our EHCleanup
    // (terminate-scope absorbs all EH cleanups), so the unwind path of
    // any invoke produced by EmitCall has no end_mode. The walker would
    // otherwise see a stack-size mismatch at the join block that holds
    // __clang_call_terminate. Splice a real cleanup pad now.
    if (Marker.NeedsManualEHCleanup) {
        if (auto* II = llvm::dyn_cast_or_null<llvm::InvokeInst>(CallOrInvoke)) {
            EmitNoexceptEHEndModeBlock(CGF, Marker.HandleSlot, *Marker.Mode, II);
        }
    }
}

StaticInitMarker BeginStaticInitMarker(CodeGenFunction& CGF, const VarDecl& D) {
    StaticInitMarker Marker;
    if (!ShouldWrapStaticInit(CGF, D)) {
        return Marker;
    }
    // Emit begin_mode(open) BEFORE the pre-hook so the
    // autortfm_pre_static_local_initializer call resolves to its
    // (only) open variant. The runtime function is AUTORTFM_DISABLE
    // and has no closed clone; calling it from the surrounding
    // enable/closed context would look up a non-existent symbol.
    Address Slot = CGF.CreateTempAlloca(
        llvm::PointerType::getUnqual(CGF.getLLVMContext()),
        CGF.getPointerAlign(), "autortfm.init.handle");
    llvm::Value* ModeVal = llvm::ConstantInt::get(CGF.Builder.getInt32Ty(), autortfm_mode_open);
    llvm::Value* Handle = EmitMarkerCall(CGF, GetBeginModeFn(CGF.CGM), {ModeVal});
    CGF.Builder.CreateStore(Handle, Slot);

    EmitMarkerCall(CGF, GetPreStaticLocalInitFn(CGF.CGM), {});

    // Same noexcept demotion concern as BeginCallSiteMarker: if the
    // enclosing function is noexcept (innermost EH scope is Terminate),
    // the EHCleanup we are about to push will be silently stripped of
    // its EH side. That leaves any invoke inside the init body
    // (typically the static-local's constructor call) unwinding
    // straight to __clang_call_terminate with no end_mode, breaking
    // mode-stack balance. Capture state here so EndStaticInitMarker
    // can rewalk the init body and splice end_mode cleanup blocks
    // onto the offending invokes.
    auto InnermostEH = CGF.EHStack.getInnermostEHScope();
    if (InnermostEH != CGF.EHStack.stable_end() &&
        CGF.EHStack.find(InnermostEH)->getKind() ==
            clang::CodeGen::EHScope::Terminate) {
        Marker.NeedsManualEHCleanup = true;
        Marker.StartBlock = CGF.Builder.GetInsertBlock();
    }

    CGF.EHStack.pushCleanup<StaticInitCleanup>(EHCleanup, Slot);
    Marker.HandleSlot = Slot.getBasePointer();
    Marker.Active = true;
    return Marker;
}

void EndStaticInitMarker(CodeGenFunction& CGF, const StaticInitMarker& Marker) {
    if (!Marker.Active) {
        return;
    }
    // Symmetric to BeginStaticInitMarker: post-hook runs BEFORE end_mode
    // so it executes while still in open mode and resolves to the
    // (only) open variant of autortfm_post_static_local_initializer.
    EmitMarkerCall(CGF, GetPostStaticLocalInitFn(CGF.CGM), {});
    Address Slot = SlotAddress(CGF, Marker.HandleSlot);
    llvm::Value* Handle = CGF.Builder.CreateLoad(Slot);
    llvm::Value* ModeVal = llvm::ConstantInt::get(CGF.Builder.getInt32Ty(), autortfm_mode_open);
    EmitMarkerCall(CGF, GetEndModeFn(CGF.CGM), {Handle, ModeVal});
    CGF.PopCleanupBlock();

    // Noexcept caller fix-up: same shape as EndCallSiteMarker, but the
    // init body may have emitted multiple invokes (e.g. a constructor
    // taking arguments whose evaluation itself can throw). Walk the
    // basic blocks of the current function from StartBlock onward
    // (i.e. the blocks that the init body emitted) and patch any
    // invoke whose unwind dest doesn't already carry an end_mode.
    //
    // Without this scoping, walking from the function entry would mean
    // patching enable-mode invokes that came BEFORE this static-local
    // (they have no AutoRTFM marker, so UnwindDestHasEndMode is also
    // false for them) - injecting a stray end_mode(open) into their
    // unwind path would then look like an end_mode with no matching
    // begin_mode to the mode-stack walker.
    //
    // We compare BasicBlock pointers rather than calling
    // Marker.StartBlock->getParent() / getIterator() directly: if
    // StartBlock has somehow been detached or freed since
    // BeginStaticInitMarker recorded it, the equality check just
    // never fires and we safely skip the walk. Pointer comparison
    // doesn't dereference the (potentially stale) StartBlock.
    if (Marker.NeedsManualEHCleanup && Marker.StartBlock && CGF.CurFn) {
        llvm::Function* F = CGF.CurFn;
        bool InRange = false;
        llvm::SmallVector<llvm::InvokeInst*, 4> ToPatch;
        for (llvm::BasicBlock& BB : *F) {
            if (!InRange) {
                if (&BB == Marker.StartBlock) {
                    InRange = true;
                } else {
                    continue;
                }
            }
            auto* Term = BB.getTerminator();
            if (auto* II = llvm::dyn_cast_or_null<llvm::InvokeInst>(Term)) {
                if (!UnwindDestHasEndMode(II->getUnwindDest())) {
                    ToPatch.push_back(II);
                }
            }
        }
        for (llvm::InvokeInst* II : ToPatch) {
            EmitNoexceptEHEndModeBlock(CGF, Marker.HandleSlot,
                                       autortfm_mode_open, II);
        }
    }
}

}  // namespace clang::AutoRTFM::CodeGen
