// Copyright Epic Games, Inc. All Rights Reserved.

// STL headers
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>

// LLVM headers
#include "llvm/ADT/PostOrderIterator.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/Analysis/MemoryBuiltins.h"
#include "llvm/Analysis/PostDominators.h"
#include "llvm/Analysis/TargetLibraryInfo.h"
#include "llvm/Config/llvm-config.h"
#include "llvm/InitializePasses.h"
#include "llvm/IR/AssemblyAnnotationWriter.h"
#include "llvm/IR/DebugInfo.h"
#include "llvm/IR/DIBuilder.h"
#include "llvm/IR/Dominators.h"
#include "llvm/IR/InstVisitor.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/MDBuilder.h"
#include "llvm/IR/Verifier.h"
#include "llvm/Pass.h"
#include "llvm/Passes/PassBuilder.h"
#include "llvm/PassRegistry.h"
#include "llvm/Support/FormattedStream.h"
#include "llvm/TargetParser/Triple.h"
#include "llvm/Transforms/Utils/BasicBlockUtils.h"
#include "llvm/Transforms/Utils/Cloning.h"
#include "llvm/Transforms/Utils/CodeExtractor.h"
#include "llvm/Transforms/Utils/ModuleUtils.h"
#include "llvm/Transforms/Utils/ValueMapper.h"

#include "BasicTypes.h"
#include "ClosedInstrumentationVisitor.h"
#include "Diagnostics.h"
#include "ForceFixupCall.h"
#include "InstrumentedFunctionMap.h"
#include "ModeStackWalker.h"
#include "Passes.h"
#include "OpenSanitizerVisitor.h"
#include "Utils.h"

// Local AutoRTFM headers
#include "AutoRTFM/Constants.h"

// When 1, disables optimizations for the file to help with debugging and
// enables debugging macros.
#define ENABLE_DEBUG 0

#if ENABLE_DEBUG
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#pragma clang optimize off
#define WAIT_FOR_DEBUGGER() \
    if (!IsDebuggerPresent()) { \
        printf("Waiting for debugger..."); \
        while(!IsDebuggerPresent()) { Sleep(1000); } \
        DebugBreak(); \
    }
#endif

using OptimizationLevel = llvm::OptimizationLevel;

using namespace llvm;

// Copies the "funclet" operand bundle (if present) from a call instruction
// into a bundle list suitable for creating a replacement call. Only "funclet"
// is copied -- other bundle types (deopt, gc-transition, etc.) carry
// call-site-specific state that must not be propagated to unrelated calls.
static SmallVector<OperandBundleDef, 1> CopyFuncletBundle(CallBase* CB)
{
    SmallVector<OperandBundleDef, 1> Bundles;
    if (auto Funclet = CB->getOperandBundle(LLVMContext::OB_funclet))
    {
        Bundles.emplace_back(*Funclet);
    }
    return Bundles;
}

// True for a function compiled with clang-cl /hotpatch (-fms-hotpatch).
static bool IsHotPatchable(const Function& F)
{
    return F.getFnAttribute("patchable-function").getValueAsString() == "prologue-short-redirect";
}

static cl::opt<bool> VerifyOpt("autortfm-verify", cl::desc("Run verification after the AutoRTFM compiler pass"), cl::init(false));

static cl::opt<bool> NoMagicPrefixOpt("autortfm-no-magic-prefix", cl::desc("Disable the use of a magic prefix on functions"), cl::init(false));

static cl::opt<bool> StaticLinkageOpt("autortfm-closed-static-linkage", cl::desc("Statically link known closed functions"), cl::init(false));

static cl::opt<bool> ErrorOnUnsupportedInstructionOpt("autortfm-error-on-unsupported", cl::desc("Error for unsupported instructions instead of emitting an autortfm_llvm_fail call"), cl::init(false));

static cl::opt<bool> EnableRedirectionInstrumentation("autortfm-enable-redirection-instrumentation", cl::desc("Enable load and store instrumentation in support of redirection to runtime handlers"), cl::init(false));

// Test-only override: allows opt-driven lit tests to exercise the
// SanitizerEnabled code paths (EmitSanitizerCalls in EarlyPass and
// OpenSanitizerVisitor in InstrumentationPass) without going through
// the clang driver's -fsanitize=autortfm wiring.
static cl::opt<bool> ForceSanitizerEnabledOpt("autortfm-force-sanitizer-enabled", cl::desc("Force SanitizerEnabled=true (test-only; ignored when the pass already runs with sanitizer enabled)"), cl::init(false));

static cl::opt<bool> CoverageOpt("autortfm-coverage", cl::desc("Record which functions execute in closed context, one byte per function"), cl::init(false));

#define Check(Condition) if (LLVM_UNLIKELY(VerifyOpt) && LLVM_UNLIKELY(!(Condition))) { llvm::errs() << __FILE__ << ":" << __LINE__ << ": Check '" << #Condition << "' failed!\n"; llvm::errs().flush(); abort(); }

namespace llvm::AutoRTFM {

namespace {

// A pair of LLVM functions, one representing the 'open' variant, the other the 'closed' variant.
// The 'open' is a `GlobalValue` rather than a `Function` because it could be a `GlobalAlias`
// or a `Function`, so we have to track with the base class of both.
struct OpenClosedFnPair
{
    GlobalValue* Open;
    Function* Closed;
};

// TODO(SOL-7455): lookup_and_call optimization disabled due to mis-compile.
constexpr bool bAlwaysCallSlow = true;

void CloneInstrumentedFunctions(Module& M, const InstrumentedFunctionMap& IFM, ValueToValueMapTy &VMap, ArrayRef<Function*> InstrumentedClones)
{
    // We re-use a single debug info finder for every function, and process
    // the module once upfront so that it is populated with all the debug
    // info we will need during cloning.
    DebugInfoFinder DIFinder;
    DIFinder.processModule(M);

    DenseSet<const DISubprogram*> Subprograms;

    // Pair each instrumented clone (gathered by the caller) with its open function.
    SmallVector<OpenClosedFnPair, 8> ToClone;
    ToClone.reserve(InstrumentedClones.size());
    for (Function* const Closed : InstrumentedClones)
    {
        Function* const Open = IFM.MapClosedToOpen(Closed);
        Check(!Open->isDeclaration());
        ToClone.push_back(OpenClosedFnPair{Open, Closed});
    }

    for (const OpenClosedFnPair& Fns : ToClone)
    {
		Function* const Open = dyn_cast<Function>(Fns.Open);

		if (!Open)
		{
			continue;
		}

        // Loop over all of the basic blocks in the function, cloning them as
        // appropriate.  Note that we save BE this way in order to handle cloning of
        // recursive functions into themselves.
        for (const BasicBlock& BB : *Open)
        {
            // Create a new basic block and copy instructions into it!
#if LLVM_VERSION_MAJOR >= 20
            BasicBlock* const CBB = CloneBasicBlock(&BB, VMap, "", Fns.Closed, /* CodeInfo */ nullptr);
#else
            BasicBlock* const CBB = CloneBasicBlock(&BB, VMap, "", Fns.Closed, /* CodeInfo */ nullptr, &DIFinder);
#endif

            // Add basic block mapping.
            VMap[&BB] = CBB;

            // It is only legal to clone a function if a block address within that
            // function is never referenced outside of the function.  Given that, we
            // want to map block addresses from the old function to block addresses in
            // the clone. (This is different from the generic ValueMapper
            // implementation, which generates an invalid blockaddress when
            // cloning a function.)
            if (BB.hasAddressTaken())
            {
                Constant* const OldBBAddr = BlockAddress::get(const_cast<Function *>(Open), const_cast<BasicBlock *>(&BB));
                VMap[OldBBAddr] = BlockAddress::get(Fns.Closed, CBB);
            }
        }

        if (const DISubprogram* const DIS = Open->getSubprogram())
        {
            Subprograms.insert(DIS);
        }
    }

    SmallPtrSet<const DISubprogram*, 16> MappedToSelfSPs;

    auto mapToSelfIfNew = [&VMap](MDNode* const N)
    {
        // Avoid clobbering an existing mapping.
        (void)VMap.MD().try_emplace(N, N);
    };

    bool ModuleLevelChanges = false;

    if (DIFinder.subprogram_count() > 0)
    {
        // Turn on module-level changes, since we need to clone (some of) the
        // debug info metadata.
        //
        // FIXME: Metadata effectively owned by a function should be made
        // local, and only that local metadata should be cloned.
        ModuleLevelChanges = true;

        // Avoid cloning types, compile units, and (other) subprograms.
        for (DISubprogram* const ISP : DIFinder.subprograms())
        {
            // Skip subprograms we are cloning.
            if (Subprograms.contains(ISP))
            {
                continue;
            }

            mapToSelfIfNew(ISP);
            MappedToSelfSPs.insert(ISP);
        }

        // If a subprogram isn't going to be cloned skip its lexical blocks as well.
        for (DIScope* const S : DIFinder.scopes())
        {
            DILocalScope* const LScope = dyn_cast<DILocalScope>(S);

            if (LScope && MappedToSelfSPs.count(LScope->getSubprogram()))
            {
                mapToSelfIfNew(S);
            }
        }

        for (DICompileUnit* const CU : DIFinder.compile_units())
        {
            mapToSelfIfNew(CU);
        }

        // Static locals describe shared storage, not a second variable in the clone.
        for (DIGlobalVariableExpression* const GVE : DIFinder.global_variables())
        {
            mapToSelfIfNew(GVE);
        }

        for (DIType* const Type : DIFinder.types())
        {
            // Scopeless type wrappers (including arrays) may refer to local types.
            // Let ValueMapper reuse them only when their operands are unchanged.
            if (!Type->getScope() && !isa<DIBasicType>(Type))
            {
                continue;
            }

            // Nested types inherit the ownership of their enclosing local type.
            const DIScope* Scope = Type->getScope();
            while (const auto* EnclosingType = dyn_cast_or_null<DIType>(Scope))
            {
                Scope = EnclosingType->getScope();
            }
            const auto* LocalScope = dyn_cast_or_null<DILocalScope>(Scope);
            if (LocalScope && Subprograms.contains(LocalScope->getSubprogram()))
            {
                continue;
            }
            mapToSelfIfNew(Type);
        }
    }

    const auto RemapFlag = ModuleLevelChanges ? RF_None : RF_NoModuleLevelChanges;

    for (const OpenClosedFnPair& Fns : ToClone)
    {
		const Function* const Open = dyn_cast<const Function>(Fns.Open);

		if (!Open)
		{
			continue;
		}

        // Duplicate the metadata that is attached to the cloned function.
        // Subprograms/CUs/types that were already mapped to themselves won't be
        // duplicated.
        SmallVector<std::pair<unsigned, MDNode*>, 1> MDs;
        Open->getAllMetadata(MDs);

        for (auto [Kind, OpenMD] : MDs)
        {
            MDNode& ClosedMD = *MapMetadata(OpenMD, VMap, RemapFlag, /* TypeMapper */ nullptr, /* Materializer */ nullptr);
            Fns.Closed->addMetadata(Kind, ClosedMD);
        }

        // Fix the subprogram linkage name for the closed function.
        if (DISubprogram* Subprogram = Fns.Closed->getSubprogram())
        {
            Check(Subprogram != Open->getSubprogram() && Subprogram->isDistinct());
            Subprogram->replaceLinkageName(MDString::get(M.getContext(), Fns.Closed->getName()));

            // Static locals keep the original scope and storage, as in LLVM's
            // CloneFunctionInto. Only the original subprogram retains them.
            SmallVector<Metadata*, 8> RetainedNodes;
            bool HasStaticLocal = false;
            for (MDNode* const Node : Subprogram->getRetainedNodes())
            {
                if (isa<DIGlobalVariableExpression>(Node))
                {
                    HasStaticLocal = true;
                }
                else
                {
                    RetainedNodes.push_back(Node);
                }
            }
            if (HasStaticLocal)
            {
                Subprogram->replaceRetainedNodes(MDTuple::get(M.getContext(), RetainedNodes));
            }
        }
    }

    for (const OpenClosedFnPair& Fns : ToClone)
    {
		const Function* const Open = dyn_cast<const Function>(Fns.Open);

		if (!Open)
		{
			continue;
		}

        // Loop over all of the instructions in the new function, fixing up operand
        // references as we go. This uses VMap to do all the hard work.
        for (Function::iterator BB = cast<BasicBlock>(VMap[&Open->front()])->getIterator(), BE = Fns.Closed->end(); BB != BE; ++BB)
        {
            // Loop over all instructions, fixing each one as we find it...
            for (Instruction& II : *BB)
            {
                RemapInstruction(&II, VMap, RemapFlag, /* TypeMapper */ nullptr, /* Materializer */ nullptr);
#if LLVM_VERSION_MAJOR >= 19
                RemapDbgRecordRange(II.getModule(), II.getDbgRecordRange(), VMap, RemapFlag, /* TypeMapper */ nullptr, /* Materializer */ nullptr);
#endif
            }
        }
    }
}

// LLVM doesn't believe that a mismatch of calling conventions between a
// caller and callee is a verification failure, instead turning any such
// call into a poison value. There are historical reasons why this is the
// case, but we never ever ever want to generate that kind of code so we
// check for it here.
bool VerifyCallingConv(Module& M, raw_string_ostream* const Stream)
{
    for (const Function& F : M.functions())
    {
        for (const User* const U : F.users())
        {
            const CallBase* const Call = dyn_cast<const CallBase>(U);

            // Skip any users that aren't calls.
            if (!Call)
            {
                continue;
            }

            // Skip any calls that aren't calling our function (our function
            // could be a function pointer argument to another function).
            if (Call->getCalledFunction() != &F)
            {
                continue;
            }

            if (Call->getCallingConv() != F.getCallingConv())
            {
                *Stream << "Calling convention mismatch with function '"
                        << F.getName() << "'\n  Call: " << *Call
                        << "\n  Calling Convention "
                        << F.getCallingConv() << " vs "
                        << Call->getCallingConv() << "\n";
                return true;
            }
        }
    }

    return false;
}

void Verify(std::string_view Pass, Module& M)
{
    if (VerifyOpt)
    {
        std::string Output;
        raw_string_ostream Stream(Output);

        if (verifyModule(M, &Stream) || VerifyCallingConv(M, &Stream))
        {
            Stream.flush();
            errs() << "*************************************************************\n";
            errs() << "**              AutoRTFM verification failure              **\n";
            errs() << "*************************************************************\n";
            errs() << "  Pass: " << Pass << "\n\n";
            
            M.getContext().diagnose(DiagnosticError::Create(std::move(Output)));
            
            errs() << "\n";
            errs() << "*************************************************************\n";
            errs() << "**                        Module IR                        **\n";
            errs() << "*************************************************************\n";
            M.print(errs(), /* AssemblyAnnotationWriter */ nullptr);
        }
    }
}

} // anonymous namespace

namespace
{

// Gathers functions that will never be called from a closed transaction context.
// Used by CloneFunctions (InstrumentationPass) to skip functions that don't
// need cloning.
//
// Unconditionally excludes:
//   - Global constructors/destructors (compiler-generated, run before main)
//   - Non-enable-mode functions (open, disable, internal, etc.)
//   - Either side of a pairing already recorded in IFM
//
// Transitively excludes (fixed-point - only if ALL callers are excluded):
//   - Functions passed to atexit / __cxa_atexit
//   - Functions only called from autortfm_open / transact_then_open
//   - Functions only called from IsClosed()-guarded open blocks
//   - Internal/linkonce_odr functions only called from other excluded functions
// Cache type for open-only blocks, shared across callers to avoid redundant
// dominator tree construction.
using OpenOnlyBlocksCacheType = DenseMap<Function*, DenseSet<BasicBlock*>>;

// Returns the compiler-generated wrappers named by llvm.global_ctors and
// llvm.global_dtors (e.g. _GLOBAL__sub_I_foo.cpp). They are only called by the
// runtime before and after main, never from user code, so they are never
// reached from a closed transaction.
DenseSet<Function*> GatherGlobalCtorDtorRoots(Module& M)
{
    DenseSet<Function*> Roots;

    for (const char* Name : {"llvm.global_ctors", "llvm.global_dtors"})
    {
        if (GlobalVariable* GV = M.getGlobalVariable(Name))
        {
            if (ConstantArray* CA = dyn_cast<ConstantArray>(GV->getInitializer()))
            {
                for (Use& U : CA->operands())
                {
                    if (ConstantStruct* CS = dyn_cast<ConstantStruct>(U.get()))
                    {
                        if (Function* F = dyn_cast<Function>(CS->getOperand(1)))
                        {
                            Roots.insert(F);
                        }
                    }
                }
            }
        }
    }

    return Roots;
}

DenseSet<Function*> GatherNonTransactionalFunctions(
    Module& M,
    OpenOnlyBlocksCacheType& OpenOnlyBlocksCache,
    const InstrumentedFunctionMap& IFM)
{
    // 1) Global ctor/dtor roots.
    DenseSet<Function*> Exclude = GatherGlobalCtorDtorRoots(M);

    // 2) Non-enable-mode functions, and both sides of a pairing that
    // ResolveExternalMappings has already recorded.
    for (Function& F : M)
    {
        if (GetStampedMode(F) != autortfm_mode_enable || IFM.Contains(&F))
        {
            Exclude.insert(&F);
        }
    }

    // 3) Transitive fixed-point: expand to include internal/linkonce_odr
    // functions whose ALL callers are in excluded or non-transactional contexts.
    // "Non-transactional context" includes: atexit/cxa_atexit registration,
    // autortfm_open/transact_then_open calls, and IsClosed()-guarded blocks.
    //
    // Only the entry points this module actually references are collected.
    // M.getFunction returns nullptr for the rest, and a nullptr must never be
    // compared against a call's callee: CallBase::getCalledFunction also
    // returns nullptr when the call's function type does not match the
    // callee's (e.g. an MS ABI vcall thunk `void (ptr, ...)` called as
    // `i32 (ptr, i32)`), and nullptr == nullptr would misclassify that call
    // as an atexit-style registration.
    SmallPtrSet<Function*, 8> NonTransactionalEntryPoints;
    for (const char* const Name : {
        ImportedFunctions::Names::Open,
        ImportedFunctions::Names::OpenNoSanitize,
        ImportedFunctions::Names::TransactThenOpen,
        ImportedFunctions::Names::AtExit,
        ImportedFunctions::Names::CxaAtExit})
    {
        if (Function* const F = M.getFunction(Name))
        {
            NonTransactionalEntryPoints.insert(F);
        }
    }

    auto IsInOpenOnlyBlock = [&](Instruction& I) -> bool
    {
        Function* F = I.getFunction();
        auto It = OpenOnlyBlocksCache.find(F);
        if (It == OpenOnlyBlocksCache.end())
        {
            DominatorTree DT(*F);
            It = OpenOnlyBlocksCache.try_emplace(F, ComputeOpenOnlyBlocks(*F, DT)).first;
        }
        return It->second.count(I.getParent()) != 0;
    };

    auto AllUsesAreExcluded = [&](Function& Fn)
    {
        // Walk uses rather than users: one call can reference Fn both as its
        // callee and as an argument, and each occurrence is classified on its
        // own.
        for (Use& U : Fn.uses())
        {
            CallBase* const Call = dyn_cast<CallBase>(U.getUser());
            if (!Call)
            {
                return false;
            }

            // Fn is the call target. isCallee is a structural check on the
            // operand, so it also recognises direct calls whose function type
            // differs from Fn's (which getCalledFunction() would report as
            // an indirect call).
            if (Call->isCallee(&U))
            {
                // Caller is already excluded. Checked first as it is a single
                // set lookup, whereas IsInOpenOnlyBlock may need to build a
                // dominator tree on a cache miss.
                if (Exclude.contains(Call->getFunction()))
                {
                    continue;
                }

                // Call site is in an IsClosed()-guarded open block.
                if (IsInOpenOnlyBlock(*Call))
                {
                    continue;
                }

                return false;
            }

            // Fn is passed as an argument to a known non-transactional entry
            // point (atexit, autortfm_open, ...) - that registration never
            // runs Fn in the closed. The set lookup goes first: it is cheaper
            // than walking the operands, and it rejects indirect calls (null
            // callee) and every other callee without looking at them.
            Function* const CalledFunction = Call->getCalledFunction();
            if (CalledFunction &&
                NonTransactionalEntryPoints.contains(CalledFunction) &&
                Call->isArgOperand(&U))
            {
                continue;
            }

            // Fn used as an argument to some other call, or in an operand
            // bundle - its address escapes.
            return false;
        }
        return true;
    };

    bool Changed = true;
    while (Changed)
    {
        Changed = false;
        for (Function& F : M)
        {
            const bool bIsInternalOrLinkOnceODR =
                F.getLinkage() == GlobalValue::InternalLinkage ||
                F.getLinkage() == GlobalValue::LinkOnceODRLinkage;
            if (bIsInternalOrLinkOnceODR && !Exclude.contains(&F) && AllUsesAreExcluded(F))
            {
                Exclude.insert(&F);
                Changed = true;
            }
        }
    }

    return Exclude;
}

// For every open and internal function whose address is taken
// (vtable slot, &F, std::function capture, anything that is not a direct call),
// synthesize an alwaysinline, enable-mode trampoline that brackets a direct
// call to the function with begin_mode / end_mode, and redirect every non-call
// use of F to the trampoline. The clang frontend handles direct call sites;
// this pass handles the address-take surface, which is where the optimizer's
// indirect-call resolution ultimately bottoms out.
// Without this, devirtualization + inlining would land the callee's body inside
// a closed clone with no surrounding mode marker.
static void EmitModeTrampolinesForAddressTakes(Module& M, ImportedFunctions& Import)
{
    auto IsDirectCallUse = [](const Use& U) -> bool
    {
        if (const auto* CB = dyn_cast<CallBase>(U.getUser()))
        {
            return CB->isCallee(&U);
        }
        return false;
    };

    auto IsInLLVMUsedGlobal = [](const Use& U) -> bool
    {
        if (const auto* GV = dyn_cast<GlobalVariable>(U.getUser()))
        {
            const StringRef N = GV->getName();
            return N == "llvm.used" || N == "llvm.compiler.used";
        }
        return false;
    };

    // GlobalAlias users represent "this is the same function under
    // another name" (e.g., the Itanium ABI's C1/C2 constructor and
    // D1/D2 destructor aliases that all share one implementation, or
    // explicit `__attribute__((alias))` aliases). The clang frontend wraps
    // calls through the alias the same way it wraps calls through the
    // original function name, so we do not want to redirect the alias
    // target to the trampoline - that would route every caller of the
    // alias through the trampoline, pulling transitive callees into the
    // closed call graph and generally breaking the "same function"
    // semantics. Address-takes of the alias itself are still rewritten
    // when they reach our use walk through the alias's own users.
    auto IsGlobalAliasTargetUse = [](const Use& U) -> bool
    {
        return isa<GlobalAlias>(U.getUser());
    };

    auto ShouldRewriteUse = [&](const Use& U) -> bool
    {
        return !IsDirectCallUse(U) && !IsInLLVMUsedGlobal(U)
            && !IsGlobalAliasTargetUse(U);
    };

    auto NeedsModeTrampoline = [](autortfm_mode Mode) -> bool
    {
        return Mode == autortfm_mode_open || Mode == autortfm_mode_internal;
    };

    // Collect candidates first to avoid mutating the module while
    // iterating M.functions().
    SmallVector<Function*, 16> Candidates;
    for (Function& F : M.functions())
    {
        if (F.isIntrinsic())
        {
            continue;
        }
        if (!NeedsModeTrampoline(GetStampedMode(F)))
        {
            continue;
        }
        if (F.getFunctionType()->isVarArg())
        {
            // Can't forward varargs through the trampoline.
            // BuildClosedToOpenTrampoline diagnoses this case for open
            // varargs later, so just skip here.
            continue;
        }
        Candidates.push_back(&F);
    }

    LLVMContext& C = M.getContext();

    // clang-cl /hotpatch marks every function definition it emits, but no
    // declaration, and the setting itself is not visible to IR passes.
    const bool bModuleIsHotPatchable = any_of(M.functions(), [](const Function& Fn)
    {
        return !Fn.isDeclaration() && IsHotPatchable(Fn);
    });

    for (Function* F : Candidates)
    {
        // Quick check: are there any non-call uses to rewrite? Iterating
        // F->uses() costs O(uses); the typical function has few
        // address-takes (or none).
        const bool bHasNonCallUse = any_of(F->uses(), ShouldRewriteUse);
        if (!bHasNonCallUse)
        {
            continue;
        }

        const autortfm_mode FMode = GetStampedMode(*F);
        Value* const ModeArg = ConstantInt::get(
            Import.Ty.Int32, static_cast<int>(FMode));

        const std::string TrampolineName =
            (AutoRTFMPrefix + "ModeTrampoline." + F->getName()).str();

        // Synthesize the trampoline:
        //
        //   define linkonce_odr hidden <retty>
        //   @__RTFM.ModeTrampoline.<F>(<args>) comdat alwaysinline autortfm(enable) {
        //     %h = call ptr @autortfm_begin_mode(i32 <F's mode>)
        //     %r = call <retty> @<F>(<args>)                    ; same CC + attrs
        //     call void @autortfm_end_mode(ptr %h, i32 <F's mode>)
        //     ret <retty> %r
        //   }
        Function* const Trampoline = Function::Create(
            F->getFunctionType(),
            GlobalValue::LinkOnceODRLinkage,
            F->getAddressSpace(),
            TrampolineName,
            &M);
        Trampoline->setVisibility(GlobalValue::HiddenVisibility);
        Trampoline->setComdat(M.getOrInsertComdat(TrampolineName));
        Trampoline->setCallingConv(F->getCallingConv());
        // Copy ret + arg attributes (ABI: byval/sret/etc.) from F.
        // Deliberately do NOT copy function-level attributes - we want
        // a clean attribute set with alwaysinline + autortfm(enable).
        AttributeList SrcAttrs = F->getAttributes();
        AttributeList NewAttrs;
        {
            AttrBuilder RetB(C, SrcAttrs.getRetAttrs());
            NewAttrs = NewAttrs.addRetAttributes(C, RetB);
        }
        for (unsigned I = 0, E = F->arg_size(); I < E; ++I)
        {
            AttrBuilder ParamB(C, SrcAttrs.getParamAttrs(I));
            NewAttrs = NewAttrs.addParamAttributes(C, I, ParamB);
        }
        Trampoline->setAttributes(NewAttrs);
        Trampoline->addFnAttr(Attribute::AlwaysInline);
        SetMode(*Trampoline, autortfm_mode_enable);

        // Propagate the hot-patch padding of a hot-patchable function
        // (INSTRUMENTATION_FUNCTION_HOTPATCHABLE) to its trampoline. Such a
        // function reserves NOP padding around its entry so the instrumentation
        // runtime can patch it atomically. Once its address is taken, the
        // trampoline is the entry point reached through the function pointer or
        // vtable slot, so it must carry the same padding to stay patchable.
        for (const char* AttrName :
            { "patchable-function-entry", "patchable-function-prefix" })
        {
            if (F->hasFnAttribute(AttrName))
            {
                Trampoline->addFnAttr(F->getFnAttribute(AttrName));
            }
        }

        // Likewise under clang-cl /hotpatch, which also selects the padded
        // magic prefix. F may be a declaration (an imported virtual, say), so
        // the module rather than F says whether /hotpatch is in effect.
        if (bModuleIsHotPatchable)
        {
            Trampoline->addFnAttr("patchable-function", "prologue-short-redirect");
        }

        BasicBlock* const BB = BasicBlock::Create(C, "", Trampoline);
        IRBuilder<> Builder(BB);

        CallInst* const Handle = Builder.CreateCall(Import.BeginMode(), { ModeArg });
        ForceFixupCall(Handle);

        SmallVector<Value*, 8> CallArgs;
        CallArgs.reserve(Trampoline->arg_size());
        for (Argument& Arg : Trampoline->args())
        {
            CallArgs.push_back(&Arg);
        }
        CallInst* const Inner = Builder.CreateCall(F->getFunctionType(), F, CallArgs);
        Inner->setCallingConv(F->getCallingConv());
        Inner->setAttributes(NewAttrs);
        ForceFixupCall(Inner);

        ForceFixupCall(Builder.CreateCall(Import.EndMode(), { Handle, ModeArg }));

        if (F->getReturnType()->isVoidTy())
        {
            Builder.CreateRetVoid();
        }
        else
        {
            Builder.CreateRet(Inner);
        }

        // Redirect every non-call use of F to the trampoline. Call uses
        // are left pointing at F so The clang frontend's existing
        // direct-call marker wrapping continues to apply.
        F->replaceUsesWithIf(Trampoline, ShouldRewriteUse);
    }
}

// The section the linker gathers every coverage flag byte into. The runtime
// finds each image's run of flags from this section's bounds, and the offline
// tooling turns a byte's offset within it back into the function it belongs to.
//
// The ELF name is a C identifier, which is what makes the linker synthesize the
// __start___autortfm_coverage and __stop___autortfm_coverage bounds symbols, and
// MachO synthesizes section$start$ and section$end$ symbols for any section. COFF
// has neither, so GetCoverageBounds places a bracketing byte either side of these
// contributions instead.
static std::string CoverageSectionName(const Module& M)
{
    const Triple::ObjectFormatType Format = Triple(M.getTargetTriple()).getObjectFormat();

    if (Format == Triple::COFF)
    {
        return ".artfmc$M";
    }
    if (Format == Triple::MachO)
    {
        return "__DATA,__autortfm_cov";
    }
    return "__autortfm_coverage";
}

// The objects every coverage-instrumented image carries exactly one of.
//
// Each translation unit that emits a flag emits a copy of each, and the linker
// keeps one per linked image. That is what makes an image a unit of coverage on
// its own. A modular build loads many images, each with its own run of flags,
// its own bias and its own record, and a monolithic build is the case with only
// one. Nothing here is ever shared between images, which is why each is hidden.
static constexpr char CoverageBiasName[] = "__RTFM.$coverage_bias";
static constexpr char CoverageImageName[] = "__RTFM.$coverage_image";
static constexpr char CoverageBeginName[] = "__RTFM.$coverage_begin";
static constexpr char CoverageEndName[] = "__RTFM.$coverage_end";
static constexpr char CoverageRegisterName[] = "__RTFM.$coverage_register";
static constexpr char CoverageUnregisterName[] = "__RTFM.$coverage_unregister";

// The layout version of autortfm_coverage_image, which the runtime declares in
// Public/AutoRTFM/CAPI.h and checks before it reads anything else in a record.
static constexpr uint32_t CoverageImageVersion = 1;

// Gives GO the linkage that leaves exactly one copy in each linked image.
//
// linkonce_odr folds the copies within a link, and hidden visibility stops the
// dynamic linker binding one image's references to another image's copy. An
// exported definition would let it do exactly that on ELF, where the first image
// loaded would then own every later image's bias and record.
static void MakeOnePerImage(Module& M, GlobalObject& GO)
{
    GO.setLinkage(GlobalValue::LinkOnceODRLinkage);
    GO.setVisibility(GlobalValue::HiddenVisibility);
    GO.setDSOLocal(true);

    // MachO has no comdats, and its linker coalesces weak definitions by name
    // without one.
    if (!Triple(M.getTargetTriple()).isMacOSX())
    {
        Comdat* const Own = M.getOrInsertComdat(GO.getName());
        Own->setSelectionKind(Comdat::Any);
        GO.setComdat(Own);
    }
}

// The displacement the runtime publishes so that this image's flags can be
// marked somewhere other than where the linker put them.
//
// It is zero until the runtime has mapped the image's coverage file, so a mark
// made before that lands on the flag itself and the runtime folds it in. Every
// image has its own, because every image's flags are mapped separately and no
// one displacement could reach them all.
static GlobalVariable* GetCoverageBias(Module& M, BasicTypes& Ty)
{
    if (GlobalVariable* const Existing = M.getGlobalVariable(CoverageBiasName))
    {
        return Existing;
    }

    GlobalVariable* const Bias = new GlobalVariable(
        M, Ty.Int64, /* isConstant */ false, GlobalValue::LinkOnceODRLinkage,
        ConstantInt::get(Ty.Int64, 0), CoverageBiasName);
    Bias->setAlignment(Align(8));
    MakeOnePerImage(M, *Bias);
    return Bias;
}

// Returns the address a probe should mark, which is its flag displaced by the
// bias the runtime published.
//
// The displacement is what lets the runtime record coverage in a mapping of the
// coverage file rather than in the image, without needing the file to land on
// the array's own pages. compiler-rt reaches for the same thing on every
// platform but Darwin, through __llvm_profile_counter_bias.
//
// The load is not volatile, so the several probes an inlined body accumulates
// share one load of the bias, and it is hoisted out of any loop the inliner
// dropped them into. Only the store has to stay exactly where it was placed.
static Value* RelocateCoverageFlag(IRBuilder<>& Builder, Value* Flag, GlobalVariable* Bias)
{
    LoadInst* const Offset = Builder.CreateAlignedLoad(
        Bias->getValueType(), Bias, Align(8), "autortfm.covbias");

    // Deliberately not inbounds. The result leaves the one byte object the flag
    // is, which is the whole point of the displacement.
    return Builder.CreateGEP(Builder.getInt8Ty(), Flag, Offset);
}

// Returns the first flag byte of this image and one past its last.
//
// ELF and MachO name the bounds of a section with symbols the linker
// synthesizes, and declaring them hidden binds each image's references to its
// own section. COFF synthesizes nothing, so a bracketing byte goes either side
// of the flags. The linker sorts grouped sections by the text after the `$`, so
// `$A` lands before the flags' `$M` and `$Z` after it, which is the arrangement
// compiler-rt uses for the profiling counters in InstrProfilingPlatformWindows.c.
// The opening bracket is itself a byte of the section, so the flags start one
// past it.
static std::pair<Constant*, Constant*> GetCoverageBounds(Module& M, BasicTypes& Ty, SmallVectorImpl<GlobalValue*>& Used)
{
    const Triple::ObjectFormatType Format = Triple(M.getTargetTriple()).getObjectFormat();

    if (Format == Triple::COFF)
    {
        auto Bracket = [&](const char* Name, const char* Section) -> GlobalVariable*
        {
            GlobalVariable* const GV = new GlobalVariable(
                M, Ty.Int8, /* isConstant */ false, GlobalValue::LinkOnceODRLinkage,
                ConstantInt::get(Ty.Int8, 0xFF), Name);
            GV->setAlignment(Align(1));
            GV->setSection(Section);
            MakeOnePerImage(M, *GV);
            Used.push_back(GV);
            return GV;
        };

        GlobalVariable* const Begin = Bracket(CoverageBeginName, ".artfmc$A");
        GlobalVariable* const End = Bracket(CoverageEndName, ".artfmc$Z");

        Constant* const First = ConstantExpr::getGetElementPtr(Ty.Int8, Begin, ConstantInt::get(Ty.Int64, 1));
        return { First, End };
    }

    auto Bound = [&](const char* Name) -> GlobalVariable*
    {
        GlobalVariable* const GV = new GlobalVariable(
            M, Ty.Int8, /* isConstant */ false, GlobalValue::ExternalLinkage,
            /* Initializer */ nullptr, Name);
        GV->setVisibility(GlobalValue::HiddenVisibility);
        GV->setDSOLocal(true);
        return GV;
    };

    if (Format == Triple::MachO)
    {
        return { Bound("section$start$__DATA$__autortfm_cov"), Bound("section$end$__DATA$__autortfm_cov") };
    }

    return { Bound("__start___autortfm_coverage"), Bound("__stop___autortfm_coverage") };
}

// Emits the record that tells the runtime where this image's flags are, and the
// constructor that hands it over.
//
// The record is laid out as autortfm_coverage_image in Public/AutoRTFM/CAPI.h.
// The compiler fills in where the flags are and where the bias is, and the
// runtime owns the rest, so registering an image needs no allocation and can
// happen before the runtime is initialized.
//
// The constructor is keyed to its own comdat, so it runs once per image rather
// than once per translation unit, and it registers the matching unregistration
// with atexit. That is the mechanism a C++ static destructor uses, so it runs
// when a shared library is unloaded as well as when the process exits. The
// constructor is also in llvm.used, because nothing else references it. On COFF
// the constructor table entry is associative to the constructor's comdat, and
// /OPT:REF would otherwise discard both.
static void EmitCoverageImage(Module& M, ImportedFunctions& Import, SmallVectorImpl<GlobalValue*>& Used)
{
    if (M.getGlobalVariable(CoverageImageName))
    {
        return;
    }

    BasicTypes& Ty = Import.Ty;
    LLVMContext& C = M.getContext();

    const auto [Start, Stop] = GetCoverageBounds(M, Ty, Used);
    GlobalVariable* const Bias = GetCoverageBias(M, Ty);

    // { Version, State, Start, Stop, Bias, Next, View }
    StructType* const RecordTy = StructType::get(C, { Ty.Int32, Ty.Int32, Ty.Ptr, Ty.Ptr, Ty.Ptr, Ty.Ptr, Ty.Ptr });
    Constant* const Null = ConstantPointerNull::get(Ty.Ptr);

    GlobalVariable* const Record = new GlobalVariable(
        M, RecordTy, /* isConstant */ false, GlobalValue::LinkOnceODRLinkage,
        ConstantStruct::get(RecordTy, {
            ConstantInt::get(Ty.Int32, CoverageImageVersion),
            ConstantInt::get(Ty.Int32, 0),
            Start,
            Stop,
            Bias,
            Null,
            Null,
        }),
        CoverageImageName);
    Record->setAlignment(Align(8));
    MakeOnePerImage(M, *Record);

    auto MakeFunction = [&](const char* Name) -> Function*
    {
        Function* const F = Function::Create(
            FunctionType::get(Ty.Void, /* isVarArg */ false),
            GlobalValue::LinkOnceODRLinkage,
            M.getDataLayout().getProgramAddressSpace(),
            Name, &M);
        MakeOnePerImage(M, *F);

        // Start-up plumbing that only ever runs in open context, so it gets no
        // closed variant and no probe of its own.
        SetMode(*F, autortfm_mode_disable);
        F->setUWTableKind(UWTableKind::Default);
        F->addFnAttr(Attribute::MinSize);
        F->addFnAttr(Attribute::NoUnwind);
#if LLVM_VERSION_MAJOR >= 19 && LLVM_VERSION_MAJOR < 21
        F->setIsNewDbgInfoFormat(M.IsNewDbgInfoFormat);
#endif
        return F;
    };

    Function* const Unregister = MakeFunction(CoverageUnregisterName);
    {
        IRBuilder<> Builder(BasicBlock::Create(C, "", Unregister));
        ForceFixupCall(Builder.CreateCall(Import.CoverageUnregisterImage(), { Record }));
        Builder.CreateRetVoid();
    }

    Function* const Register = MakeFunction(CoverageRegisterName);
    {
        IRBuilder<> Builder(BasicBlock::Create(C, "", Register));
        ForceFixupCall(Builder.CreateCall(Import.CoverageRegisterImage(), { Record }));
        Builder.CreateCall(Import.AtExit(), { Unregister });
        Builder.CreateRetVoid();
    }

    appendToGlobalCtors(M, Register, /* Priority */ 0, /* Data */ Register);
    appendToUsed(M, { Register });
}

// Places a coverage probe at the top of every enable-mode function, and creates
// the flag byte that probe marks.
//
// This runs before optimization so that inlining carries a copy of the probe
// into every caller. A function that survives only as inlined copies still has
// its flag set when one of those copies executes, which a probe emitted after
// optimization could not achieve because there would be no body left to place it
// in. LowerCoverageProbes (InstrumentationPass) keeps the copies that ended up
// inside a closed clone and erases every other copy.
//
// The probe is a call rather than a store because a call is what survives
// inlining unchanged, the same reason the mode markers are calls.
static void EmitCoverageProbes(Module& M, ImportedFunctions& Import)
{
    const DenseSet<Function*> CtorDtorRoots = GatherGlobalCtorDtorRoots(M);
    const std::string SectionName = CoverageSectionName(M);
    const bool bSupportsComdat = !Triple(M.getTargetTriple()).isMacOSX();

    BasicTypes& Ty = Import.Ty;

    // 0xFF means "never executed", and a covered function is marked by storing
    // zero. The inverted sense lets AArch64 mark with the zero register, which
    // is `adrp` plus `strb wzr` at 8 bytes rather than the 12 an immediate 1
    // would need.
    Constant* const NotCovered = ConstantInt::get(Ty.Int8, 0xFF);

    // One DIBuilder per compile unit, finalized once at the end. Constructing
    // one per function would be quadratic in the size of the debug info.
    DenseMap<DICompileUnit*, std::unique_ptr<DIBuilder>> Builders;
    DenseMap<DICompileUnit*, DIType*> ByteTypes;

    // Where a flag goes when its function has no subprogram to name a unit. A
    // translation unit has one, and a module built without debug info has none,
    // which is the only case that can still leave a flag unnamed.
    DICompileUnit* DefaultUnit = nullptr;
    if (NamedMDNode* const Units = M.getNamedMetadata("llvm.dbg.cu"))
    {
        if (Units->getNumOperands() > 0)
        {
            DefaultUnit = dyn_cast<DICompileUnit>(Units->getOperand(0));
        }
    }

    SmallVector<GlobalValue*, 32> Used;

    for (Function& F : M)
    {
        if (F.isDeclaration())
        {
            continue;
        }

        // Skip anything this pass synthesized (e.g. trampolines), which are
        // stamped enable and so would slip past the mode check below.
        if (F.getName().starts_with(AutoRTFMPrefix))
        {
            continue;
        }

        // We only want coverage information for enabled functions.
        if (GetStampedMode(F) != autortfm_mode_enable)
        {
            continue;
        }

        // Ignore global ctors and dtors as they're not transactional.
        if (CtorDtorRoots.contains(&F))
        {
            continue;
        }

        GlobalVariable* const Flag = new GlobalVariable(
            M,
            Ty.Int8,
            /* isConstant */ false,
            GlobalValue::ExternalLinkage,  // Replaced below.
            NotCovered,
            (Twine(AutoRTFMPrefix) + "$covered." + F.getName()).str());

        Flag->setAlignment(Align(1));
        Flag->setSection(SectionName);

        // The flag's linkage mirrors the function's so that the byte is unique
        // per function and shared by every copy of it within the image. A
        // linkonce_odr function's probe can be inlined into a different
        // translation unit, and both copies have to resolve to the same byte.
        if (F.hasLocalLinkage())
        {
            Flag->setLinkage(GlobalValue::InternalLinkage);
        }
        else if (F.hasExternalLinkage())
        {
            Flag->setLinkage(GlobalValue::ExternalLinkage);
        }
        else
        {
            // linkonce, weak, and available_externally all collapse to one weak
            // definition that the linker folds across translation units.
            Flag->setLinkage(GlobalValue::LinkOnceODRLinkage);
        }

        // A flag is hidden whatever its function's visibility, so that every
        // reference binds to the copy in its own image. A probe marks its flag
        // displaced by its own image's bias, so a reference the dynamic linker
        // bound to another image's copy of an exported inline function's flag
        // would store to an address that is in neither image's coverage file.
        if (!Flag->hasLocalLinkage())
        {
            Flag->setVisibility(GlobalValue::HiddenVisibility);
            Flag->setDSOLocal(true);
        }

        // A flag that more than one translation unit can define is keyed by its
        // own name, so the copies fold onto one byte.
        //
        // It deliberately does not join the function's comdat. On COFF that
        // makes the flag an external symbol inside an associative comdat, and
        // the prefix-data preference in handleComdatSelection
        // (lld/COFF/InputFiles.cpp) can select a second copy of the function's
        // comdat after the first has already been kept. The associative
        // children of both copies then stay live and the flag is defined twice.
        if (bSupportsComdat && Flag->hasLinkOnceODRLinkage())
        {
            Comdat* const Own = M.getOrInsertComdat(Flag->getName());
            Own->setSelectionKind(Comdat::Any);
            Flag->setComdat(Own);
        }

        // Describe the flag as a global variable sitting at the function's own
        // source location. The offline tooling reads a flag's address and its
        // function's file and line straight from it, including for functions
        // that survive only as inlined copies and so have no code address of
        // their own to look up.
        //
        // Every flag gets this, whether or not its function has a subprogram to
        // take the location from, because on COFF the debug info is what carries
        // the name. A PE image has no symbol table, so an internal-linkage flag
        // reaches the PDB only as the S_LDATA32 record CodeView emits from the
        // compile unit's global list. Without one it has no name anywhere and
        // the tooling cannot say which function its byte belongs to, which for a
        // byte recording that the function ran is the one failure that matters.
        // Clang emits no subprogram for a function marked nodebug, which covers
        // every intrinsic header, so the compile unit stands in and the flag
        // gives up its line number rather than its identity.
        DISubprogram* const SP = F.getSubprogram();
        DICompileUnit* const Unit = SP && SP->getUnit() ? SP->getUnit() : DefaultUnit;

        if (Unit)
        {
            std::unique_ptr<DIBuilder>& DB = Builders[Unit];
            if (!DB)
            {
                DB = std::make_unique<DIBuilder>(M, /* AllowUnresolved */ true, Unit);
            }

            DIType*& ByteType = ByteTypes[Unit];
            if (!ByteType)
            {
                ByteType = DB->createBasicType("unsigned char", 8, dwarf::DW_ATE_unsigned_char);
            }

            Flag->addDebugInfo(DB->createGlobalVariableExpression(
                Unit,
                Flag->getName(),
                Flag->getName(),
                SP ? SP->getFile() : Unit->getFile(),
                SP ? SP->getLine() : 0,
                ByteType,
                /* IsLocalToUnit */ Flag->hasLocalLinkage()));
        }

        // Keep the flag alive even once the function's own body has been deleted
        // because every caller inlined it. The inlined probe copies still refer
        // to this byte.
        Used.push_back(Flag);

        IRBuilder<> Builder(&*F.getEntryBlock().getFirstInsertionPt());
        Builder.CreateCall(Import.CoverageProbe(), { Flag });
    }

    for (auto& Entry : Builders)
    {
        Entry.second->finalize();
    }

    // A module with no flags has nothing to register, and emitting a record
    // anyway would give an image an empty coverage file.
    if (Used.empty())
    {
        return;
    }

    EmitCoverageImage(M, Import, Used);

    appendToCompilerUsed(M, Used);
}

struct AutoRTFMEarlyPassImpl final
{
    AutoRTFMEarlyPassImpl(
        Module &M,
        std::shared_ptr<FExternalMappings> ExternalMappings,
        bool AutoRTFMEnabled,
        bool CXXExceptions,
        bool SanitizerEnabled)
            : M{M}
            , C{M.getContext()}
            , DL{M.getDataLayout()}
            , ExternalMappings{ExternalMappings}
            , AutoRTFMEnabled{AutoRTFMEnabled}
            , CXXExceptions{CXXExceptions}
            , SanitizerEnabled{SanitizerEnabled}
    {}

    // Checks that the module agrees with the external mappings. A disable mapping
    // must already be reflected in the function's mode, and an open->closed mapping
    // must name something the optimizer cannot inline past.
    void ValidateExternalMappings()
    {
        if (!ExternalMappings)
        {
            return;
        }

        for (const FExternalMapping& Mapping : ExternalMappings->Functions)
        {
            Function* Open = M.getFunction(Mapping.Open.Name);
            if (!Open)
            {
                continue;
            }

            if (Mapping.IsDisable())
            {
                // The frontend's ModeTracker consults the disable mappings for every
                // function it resolves a mode for, ahead of every other source of a
                // mode, so CodeGen has already stamped the attribute by the time this
                // pass runs. Any other mode here means the frontend matched the
                // mangled name differently from this lookup, and stamping the mode
                // now would hide that disagreement behind IR that happens to work.
                const autortfm_mode Mode = GetStampedMode(*Open);
                if (Mode != autortfm_mode_disable)
                {
                    Error{*Open}
                        << "AutoRTFM internal error: '"
                        << DemangleOrMangled(Open->getName())
                        << "' is named by a disable mapping in "
                        << ExternalMappings->Files[Mapping.File] << ":" << (Mapping.Line + 1)
                        << " but the frontend resolved its mode as "
                        << autortfm_mode_to_string(Mode);
                }
            }
            else
            {
                // Open -> closed mapping.
                // Can only be applied to declarations, unless the function is also marked noinline.
                // If the function has a definition and can be inlined, the mapping may be bypassed:
                // the optimizer can inline the source function directly rather than routing through
                // the explicit closed variant.
                if (!Open->isDeclaration() && !Open->hasFnAttribute(Attribute::NoInline))
                {
                    std::string_view File = ExternalMappings->Files[Mapping.File];
                    Error{*Open} << "external mappings cannot be applied to inlinable functions with a definition";
                    Note{*Open}
                        << "external mapping for function '"
                        << DemangleOrMangled(Open->getName())
                        << "' declared at "
                        << File << ":" << (Mapping.Line + 1);
                }
            }
        }
    }

    // Returns a personality function suitable for exception handling cleanup.
    Constant* FindOrDeclarePersonality()
    {
        Triple TT(M.getTargetTriple());
        StringRef Name = TT.isOSWindows()
            ? "__CxxFrameHandler3"
            : "__gxx_personality_v0";
        FunctionType* FT = FunctionType::get(Import.Ty.Int32, true);
        return cast<Constant>(M.getOrInsertFunction(Name, FT).getCallee());
    }

    // Creates a cleanup basic block that calls enable_sanitizer(Handle) then
    // chains to UnwindDest (or unwinds to caller if null). Handles both WinEH
    // (cleanuppad + cleanupret) and Itanium (landingpad + resume).
    BasicBlock* CreateEnableSanitizerCleanupBlock(
        Function& F, StringRef Name, Value* Handle,
        BasicBlock* UnwindDest, DebugLoc DL)
    {
        BasicBlock* CleanupBB = BasicBlock::Create(C, Name, &F);
        IRBuilder<> Builder(CleanupBB);
        Builder.SetCurrentDebugLocation(DL);

        if (bIsTargetWindows)
        {
            CleanupPadInst* Pad = Builder.CreateCleanupPad(
                ConstantTokenNone::get(C), {});
            ForceFixupCall(Builder.CreateCall(
                Import.EnableSanitizer(), { Handle },
                { OperandBundleDef("funclet", Pad) }));
            Builder.CreateCleanupRet(Pad, UnwindDest);
        }
        else
        {
            Type* ExTy = StructType::get(Import.Ty.Ptr, Import.Ty.Int32);
            LandingPadInst* LP = Builder.CreateLandingPad(ExTy, 0);
            LP->setCleanup(true);
            ForceFixupCall(Builder.CreateCall(
                Import.EnableSanitizer(), { Handle }));
            Builder.CreateResume(LP);
        }

        return CleanupBB;
    }

    // For an AutoRTFMNoSanitize function that received direct disable_sanitizer /
    // enable_sanitizer calls, converts potentially-throwing call instructions
    // to invoke + cleanup landing pad. The cleanup pad calls
    // enable_sanitizer(Handle) then resumes, ensuring the sanitizer is
    // re-enabled on the unwind path.
    void AddEnableSanitizerCleanupForExceptions(Function& F, CallInst* Handle)
    {
        if (!CXXExceptions || F.doesNotThrow())
        {
            return;
        }

        Constant* PersonalityFn = FindOrDeclarePersonality();

        if (!F.hasPersonalityFn())
        {
            F.setPersonalityFn(PersonalityFn);
        }

        // Collect non-nounwind call instructions that might throw.
        SmallVector<CallInst*, 16> CallsToConvert;
        for (BasicBlock& BB : F)
        {
            for (Instruction& I : BB)
            {
                auto* CI = dyn_cast<CallInst>(&I);
                if (!CI || CI->doesNotThrow() || CI->isInlineAsm())
                {
                    continue;
                }
                // Skip our own sanitizer calls (they are nounwind, but be explicit).
                Function* Callee = CI->getCalledFunction();
                if (Callee &&
                    (Callee->getName() == ImportedFunctions::Names::DisableSanitizer ||
                     Callee->getName() == ImportedFunctions::Names::EnableSanitizer))
                {
                    continue;
                }
                CallsToConvert.push_back(CI);
            }
        }

        if (CallsToConvert.empty())
        {
            return;
        }

        // Create a shared cleanup BB that calls enable_sanitizer then unwinds
        // to caller.
        BasicBlock* CleanupBB = CreateEnableSanitizerCleanupBlock(
            F, "autortfm_sanitizer_cleanup",
            Handle,
            /* UnwindDest */ nullptr,
            Handle->getDebugLoc());

        // Convert each call to an invoke targeting the shared cleanup BB.
        for (CallInst* CI : CallsToConvert)
        {
            if (CI->isMustTailCall())
            {
                continue;
            }

            BasicBlock* OrigBB = CI->getParent();
            BasicBlock::iterator SplitPt(CI->getNextNode());
            BasicBlock* NormalDest = OrigBB->splitBasicBlock(SplitPt, "invoke.cont");
            OrigBB->getTerminator()->eraseFromParent();

            SmallVector<OperandBundleDef, 2> Bundles;
            CI->getOperandBundlesAsDefs(Bundles);

            SmallVector<Value*, 8> Args(CI->args());
            InvokeInst* II = InvokeInst::Create(
                CI->getFunctionType(), CI->getCalledOperand(),
                NormalDest, CleanupBB, Args, Bundles,
                CI->getName(), OrigBB);
            II->setCallingConv(CI->getCallingConv());
            II->setAttributes(CI->getAttributes());
            II->setDebugLoc(CI->getDebugLoc());
            CI->replaceAllUsesWith(II);
            CI->eraseFromParent();
        }
    }

    // For functions carrying the AutoRTFMNoSanitize attribute, inserts a
    // direct autortfm_disable_sanitizer() at function entry and
    // autortfm_enable_sanitizer() before every exit. This handles sanitizer
    // suspension across inlining: the bracket is the IR evidence the
    // OpenSanitizerVisitor uses to suppress autortfm_sanitizer_open_write
    // emission inside the no_sanitize body, and at runtime the calls bump
    // the sanitizer's disable depth so any open_write calls in regular
    // callees within the bracket are suspended.
    //
    // Internal-mode functions are explicitly NOT bracketed. Static suppression
    // for internal-mode regions is handled by the marker matrix instead
    // (begin_mode(internal) wraps every non-internal -> internal call site
    // when the sanitizer is enabled), and OpenSanitizerVisitor walks each
    // internal-mode function with BaseMode=internal so its body is never
    // in InstructionsToInstrument.
    void EmitSanitizerCalls()
    {
        if (!SanitizerEnabled)
        {
            return;
        }

        for (Function& F : M)
        {
            if (F.isDeclaration())
            {
                continue;
            }

            if (!HasNoSanitize(F))
            {
                continue;
            }

            // Insert disable_sanitizer() after first non-alloca.
            Instruction* InsertPt = &*F.getEntryBlock().getFirstNonPHIOrDbgOrAlloca();
            IRBuilder<> EntryBuilder(InsertPt);
            EntryBuilder.SetCurrentDebugLocation(InsertPt->getDebugLoc());
            CallInst* Handle = EntryBuilder.CreateCall(Import.DisableSanitizer(), {});
            ForceFixupCall(Handle);

            // Insert enable_sanitizer(Handle) before every exit terminator,
            // including musttail paths (enable BEFORE the musttail call).
            for (BasicBlock& BB : F)
            {
                Instruction* Term = BB.getTerminator();

                // For musttail+ret, insert enable_sanitizer before the musttail
                // call. Unlike mode markers (which must defer via bundles because
                // the mode region should include the tail call), the sanitizer
                // must be re-enabled before transferring control.
                if (isa<ReturnInst>(Term))
                {
#if LLVM_VERSION_MAJOR >= 22
                    if (auto* Prev = Term->getPrevNode())
#else
                    if (auto* Prev = Term->getPrevNonDebugInstruction())
#endif
                    {
                        if (auto* CI = dyn_cast<CallInst>(Prev))
                        {
                            if (CI->isMustTailCall())
                            {
                                IRBuilder<> Builder(CI);
                                Builder.SetCurrentDebugLocation(CI->getDebugLoc());
                                ForceFixupCall(Builder.CreateCall(
                                    Import.EnableSanitizer(), { Handle }));
                                continue;
                            }
                        }
                    }
                }

                bool bIsExit = isa<ReturnInst>(Term) || isa<ResumeInst>(Term)
                            || isa<UnreachableInst>(Term);
                if (!bIsExit)
                {
                    if (auto* CR = dyn_cast<CleanupReturnInst>(Term))
                    {
                        bIsExit = !CR->hasUnwindDest();
                    }
                }

                if (bIsExit)
                {
                    SmallVector<OperandBundleDef, 1> Bundles;
                    if (auto* CR = dyn_cast<CleanupReturnInst>(Term))
                    {
                        Bundles.emplace_back("funclet", CR->getCleanupPad());
                    }
                    IRBuilder<> ExitBuilder(Term);
                    ExitBuilder.SetCurrentDebugLocation(Term->getDebugLoc());
                    ForceFixupCall(ExitBuilder.CreateCall(
                        Import.EnableSanitizer(), { Handle }, Bundles));
                }
            }

            // Add exception cleanup (enable_sanitizer on unwind path).
            AddEnableSanitizerCleanupForExceptions(F, Handle);
        }
    }

    void Run()
    {
        DebugDumpTaggedFunctions(M, "pre-EarlyPass");

        if (AutoRTFMEnabled)
        {
            ValidateExternalMappings();
            EmitModeTrampolinesForAddressTakes(M, Import);

            if (CoverageOpt)
            {
                EmitCoverageProbes(M, Import);
            }

            EmitSanitizerCalls();

            Verify("Early", M);
        }

        DebugDumpTaggedFunctions(M, "post-EarlyPass");
    }

private:
    Module& M;
    LLVMContext& C;
    const DataLayout& DL;
    std::shared_ptr<FExternalMappings> ExternalMappings;
    ImportedFunctions Import{M};

    const bool AutoRTFMEnabled;
    const bool CXXExceptions;
    const bool SanitizerEnabled;

    const bool bIsTargetWindows = Triple(M.getTargetTriple()).isOSWindows();

    // Shared cache for ComputeOpenOnlyBlocks results. Populated by
    // GatherNonTransactionalFunctions to avoid redundant dominator tree
    // construction across helpers in this pass.
    OpenOnlyBlocksCacheType OpenOnlyBlocksCache;
};

////////////////////////////////////////////////////////////////////////////////////////////////////
// AutoRTFMInstrumentationPassImpl
////////////////////////////////////////////////////////////////////////////////////////////////////
struct AutoRTFMInstrumentationPassImpl final
{
    AutoRTFMInstrumentationPassImpl(
        Module &M,
        function_ref<TargetLibraryInfo& (Function&)> GetTLI,
        std::shared_ptr<FExternalMappings> ExternalMappings,
        bool AutoRTFMEnabled,
        bool SanitizerEnabled)
            : M{M}
            , GetTLI{GetTLI}
            , C{M.getContext()}
            , DL{M.getDataLayout()}
            , ExternalMappings{ExternalMappings}
            , AutoRTFMEnabled{AutoRTFMEnabled}
            , SanitizerEnabled{SanitizerEnabled}
    {}

    void MakeComdat(GlobalObject* const GO)
    {
        if (!Triple(M.getTargetTriple()).isMacOSX())
        {
            Comdat* const NewComdat = M.getOrInsertComdat(GO->getName());
            NewComdat->setSelectionKind(Comdat::Any);
            GO->setComdat(NewComdat);
        }
    }

    // Resolves every name in ExternalMappings to a Function and records the resulting
    // pairings in the open<->closed map.
    // Also replaces any use of the "autortfm_external_mappings" global variable with a
    // populated autortfm_open_to_closed_mappings table.
    void ResolveExternalMappings()
    {
        if (!ExternalMappings)
        {
            return;
        }

        for (const FExternalMapping& Mapping : ExternalMappings->Functions)
        {
            if (Mapping.IsDisable())
            {
                continue;
            }

            Function* Open = M.getFunction(Mapping.Open.Name);
            if (!Open)
            {
                // Open function is not used by the module.
                continue;
            }

            Function* Closed = IFM.MapOpenToClosed(Open);
            if (Closed)
            {
                // Already a closed function declared for this open function.
                continue;
            }

            // Does the module have a declaration for the closed function?
            Closed = M.getFunction(Mapping.Closed.Name);
            if (!Closed)
            {
                // Closed function is unknown. Stub an external declaration.
                FunctionType* FnTy = Open->getFunctionType();
                Closed = Function::Create(FnTy, Function::ExternalLinkage, Mapping.Closed.Name, &M);
                Closed->setCallingConv(Open->getCallingConv());
            }

            IFM.AddUninstrumentedMapping(Open, Closed);
            TrySkipGlobalRegister(Open);
        }

        // If the module uses a variable called autortfm_external_mappings then
        // provide an initializer for this table.
        // Note: this is an internal function and there should be only one call to 
        // this function in the program.
        static constexpr const char* ExternalMappingsName = "autortfm_external_mappings";
        if (GlobalVariable* ExternalMappingsGlobal = M.getGlobalVariable(ExternalMappingsName))
        {
            FunctionType* UnknownFnTy = FunctionType::get(Ty.Void, {}, /* isVarArg */ false);
            auto AddressOf = [&](const FFunctionInfo& Info) -> Function*
            {
                Function* Fn = M.getFunction(Info.Name);
                if (!Fn)
                {
                    Fn = Function::Create(UnknownFnTy, Function::ExternalLinkage, Info.Name, &M);
                }
                return Fn;
            };

            SmallVector<OpenClosedFnPair, 32> Functions;
            for (const FExternalMapping& Mapping : ExternalMappings->Functions)
            {
                if (!Mapping.IsDisable())
                {
                    Function* Open = AddressOf(Mapping.Open);
                    Function* Closed = (Mapping.Open == Mapping.Closed) ? Open : AddressOf(Mapping.Closed);
                    Functions.push_back(OpenClosedFnPair{Open, Closed});
                }
            }

            // Replace ExternalMappingsGlobal variable with the generated table data.
            GlobalVariable* Replacement = CreateOpenToClosedFunctionTable(Functions, "");
            ExternalMappingsGlobal->replaceAllUsesWith(Replacement);
            ExternalMappingsGlobal->eraseFromParent();
            Replacement->setName(ExternalMappingsName);
        }
    }

    void ApplyMagicConstant(Function& F)
    {
        // Skip all functions that already have prefix data - some other pass in LLVM
        // has already used the same mechanism as we are trying to use, so we cannot!
        if (F.hasPrefixData())
        {
            return;
        }

        // Prefix data on declarations is pointless so skip them.
        if (F.isDeclaration())
        {
            return;
        }

        Function* const ClosedF = IFM.MapOpenToClosed(&F);

        if (NoMagicPrefixOpt)
        {
            // Magic prefix has been explicitly disabled.
            // This is usually done for a linux shared objects due to a
            // R_X86_64_64 relocation linker error, as the closed function
            // address prefixed onto the open function is absolute and lld
            // cannot handle these.
            // We still insert a zero 64-bit prefix, as there is potential
            // for a runtime update of this prefix and we do not want to
            // suddenly bloat the executable binaries.
            F.setPrefixData(Constant::getNullValue(Ty.Int64));
        }
        else if (ClosedF)
        {
            Constant* const ClosedFAsInt = ConstantExpr::getPtrToInt(ClosedF, Ty.Int64);
            // Windows' linker can't properly handle offsets and Linux can't handle relocating bare pointers
            // this allows both platforms to have the benefit of fast closed function lookup
            // The prefix references the closed variant, so linker ICF can only
            // fold opens whose closed variants also match (see DefeatTheDreadedICF).
            PrefixTiedToClosed.insert(&F);

            if (bIsTargetWindows)
            {
                // The top 16-bits of the pointer will be 0, so doing an add that only has
                // values in those bits means it behaves like an 'or' operation.
                Constant* const MagicPrefix = ConstantInt::get(Ty.Int64, ::AutoRTFM::Constants::MagicPrefix);
                Constant* const MagicWord = ConstantExpr::getAdd(ClosedFAsInt, MagicPrefix);

                // A hot-patcher such as Live++ redirects a function by writing a 5-byte jump into the bytes just
                // before its entry, and refuses any function whose preceding bytes are not padding. Hot-patchable
                // functions therefore get a word of int3 padding between the magic word and the entry, and the
                // runtime looks for the magic word at entry-16 when entry-8 holds that padding.
                if (IsHotPatchable(F))
                {
                    Constant* const Padding = ConstantDataArray::get(C,
                        ArrayRef<uint8_t>(::AutoRTFM::Constants::HotPatchPadding));
                    F.setPrefixData(ConstantStruct::getAnon(C, { MagicWord, Padding }, /* Packed */ true));
                }
                else
                {
                    F.setPrefixData(MagicWord);
                }
            }
            else
            {
                // For Linux, we calculate the offset from the open function to the closed function and then set
                // the corresponding magic prefix.  In the runtime, we will see PosOffsetMagicPrefix as set here
                // when the offset is positive.  When it's negative, we will see NegOffsetMagicPrefix as a result
                // of sign extension in the subtraction.  This is done because on Linux, storing the closed function
                // pointer directly results in it being unable to be relocated
                Constant* const PosOffsetMagicPrefix = ConstantInt::get(Ty.Int64, ::AutoRTFM::Constants::PosOffsetMagicPrefix);
                Constant* const FAsInt = ConstantExpr::getPtrToInt(&F, Ty.Int64);
                Constant* const Offset = ConstantExpr::getSub(ClosedFAsInt, FAsInt);
                F.setPrefixData(ConstantExpr::getAdd(PosOffsetMagicPrefix, Offset));
            }
        }
    }

    void Run()
    {
        DebugDumpTaggedFunctions(M, "pre-InstrumentationPass");

        CreateOpenToClosedTableType();
        ApplyTargetModeOverrides();

        if (AutoRTFMEnabled)
        {
            ResolveExternalMappings();
            CloneFunctions();
        }

        // This runs even without instrumentation, since it folds autortfm_is_closed()
        // and the context-status queries in open code.
        PostProcessAutoRTFMCalls();

        if (AutoRTFMEnabled)
        {
            InstrumentClosedFunctions();
            EmitLinkerMetadata();

            if (SanitizerEnabled)
            {
                RunOpenSanitizer();
            }

            // Before FinalizeModeMarkers, which strips the markers that tell
            // a clone's open regions apart from its closed code.
            EraseCoverageProbesInOpenRegions();

            FinalizeModeMarkers();

            // Last, so that the store the probe becomes is invisible to every
            // other phase. ClosedInstrumentationVisitor has already run, so the
            // store is never turned into an autortfm_record_write_1 and the mark
            // is therefore never rolled back by an abort, which is what we want:
            // entering a closed function proves the closed variant was needed
            // whether or not the transaction went on to commit. RunOpenSanitizer
            // has already run too, so the sanitizer never sees an open write it
            // would have to be taught to ignore.
            LowerCoverageProbes();
        }

        RemoveUnusedFunctionAndVarPrototypes();

        VerifyNoRemainingSyntheticFunctions();

        Verify("Instrumentation", M);

        DebugDumpTaggedFunctions(M, "post-InstrumentationPass", /* bStrip */ true);

        Reset();
    }

    // Creates the autortfm_open_to_closed_table struct type used by the global
    // registration table that InjectConstructor builds on the non-Windows path.
    void CreateOpenToClosedTableType()
    {
        SmallVector<Type*, 2> MemberTypes
        {
            Ty.Ptr, // Function table
            Ty.Ptr, // Prev
            Ty.Ptr, // Next
        };
        OpenToClosedTableType = StructType::create(C, MemberTypes, "autortfm_open_to_closed_table");
    }

    // Stamps modes that the target's runtime headers imply but no attribute carries.
    void ApplyTargetModeOverrides()
    {
        if (!bIsTargetWindows)
        {
            return;
        }

        for (const char* const Name : {"__local_stdio_printf_options", "__local_stdio_scanf_options"})
        {
            if (Function* const F = M.getFunction(Name))
            {
                SetMode(*F, autortfm_mode_internal);
            }
        }
    }

    // Applies the transactional instrumentation to every closed clone, then rewires
    // the call sites the visitor deferred because they would have changed the CFG
    // mid-walk.
    void InstrumentClosedFunctions()
    {
        ClosedInstrumentationVisitor Visitor
        {
            M,
            Import,
            DeferredCallsToProcess,
            IFM,
            GetTLI,
            VerifyOpt,
            StaticLinkageOpt,
            ErrorOnUnsupportedInstructionOpt,
            EnableRedirectionInstrumentation
        };

        for (Function* InstrumentedFunction : IFM.GatherInstrumentedClones(M))
        {
            ClosedInstrumentationVisitor::StoreMapType StoreMap = Visitor.Visit(*InstrumentedFunction);
            RemoveRedundantStoreRecordings(*InstrumentedFunction, StoreMap);
        }

        ProcessDeferredCalls();
        RemoveRedundantLookupCalls();
    }

    // Emits everything the linker and the runtime need in order to recover a closed
    // variant from its open function.
    void EmitLinkerMetadata()
    {
        for (Function& F : M.functions())
        {
            ApplyMagicConstant(F);
        }

        DefeatTheDreadedICF();
        InjectConstructor();
    }

    void RunOpenSanitizer()
    {
        OpenSanitizerVisitor Visitor{M, Import, GetTLI, VerifyOpt};

        for (Function& F : M.functions())
        {
            if (F.isDeclaration())
            {
                continue;
            }

            // Internal-mode functions must never have their writes instrumented
            // with autortfm_sanitizer_open_write. There are no brackets around
            // their bodies, so the suppression has to come from the visitor's
            // BaseMode. With BaseMode=internal, ComputeInstructionModes returns no
            // instructions for the body, because internal is not in
            // TargetModes={open, disable}. For any other function, use the
            // closed-clone-vs-open-variant rule.
            autortfm_mode BaseMode;
            if (GetStampedMode(F) == autortfm_mode_internal)
            {
                BaseMode = autortfm_mode_internal;
            }
            else
            {
                BaseMode = IFM.IsInstrumentedClone(&F)
                    ? autortfm_mode_enable : autortfm_mode_open;
            }

            Visitor.Visit(F, BaseMode);
        }
    }

    // Converts autortfm_begin_mode / autortfm_end_mode markers to runtime calls or
    // strips them. This must run after both ClosedInstrumentationVisitor and
    // OpenSanitizerVisitor so that ComputeInstructionModes() can use the markers to
    // determine per-instruction modes while the visitors are running. See
    // ConvertModeMarkers() for the full conversion rules.
    void FinalizeModeMarkers()
    {
        SmallVector<Function*, 16> MarkerFunctions = ConvertModeMarkers();

        CleanupDeadMarkerSlots(MarkerFunctions);
        SimplifyCFGForFunctions(MarkerFunctions);
    }

    // Erases the coverage probes that sit in an open, internal or disabled region
    // of an instrumented clone, such as a static-local initializer or the inlined
    // body of an open function. The body such a probe came from runs with the
    // transaction suspended, so it must not be recorded as having run closed.
    // The regions are found with the same mode markers, and the same walk, that
    // ClosedInstrumentationVisitor uses to leave them uninstrumented, so this has
    // to run before FinalizeModeMarkers strips the markers.
    void EraseCoverageProbesInOpenRegions()
    {
        Function* const Probe = M.getFunction(ImportedFunctions::Names::CoverageProbe);
        if (!Probe)
        {
            return;
        }

        DenseMap<Function*, InstructionModeSet> OpenRegions;

        for (CallBase* const Call : GetDirectCallers(*Probe))
        {
            Function* const Parent = Call->getFunction();

            // LowerCoverageProbes erases every probe outside an instrumented
            // clone.
            if (!IFM.IsInstrumentedClone(Parent))
            {
                continue;
            }

            auto [It, Inserted] = OpenRegions.try_emplace(Parent);
            if (Inserted)
            {
                It->second = ComputeInstructionModes(
                    *Parent, M, autortfm_mode_enable,
                    {autortfm_mode_open, autortfm_mode_internal,
                     autortfm_mode_disable});
            }

            if (It->second.Contains(Call))
            {
                Call->eraseFromParent();
            }
        }
    }

    // Turns the coverage probes the EarlyPass placed into the stores that
    // actually record execution, and removes every probe that does not describe
    // closed execution.
    //
    // By this point optimization has run, so a probe's position tells us where
    // its function's body ended up. A probe sitting in an instrumented clone
    // marks a body that runs transactionally, whether the clone is the function's
    // own or a caller that inlined it. EraseCoverageProbesInOpenRegions has
    // already removed the probes in the parts of a clone that run open. A probe
    // anywhere else describes an open, disabled, internal or trampoline body,
    // none of which answer the question, so it is discarded along with the open
    // half of every cloned pair.
    void LowerCoverageProbes()
    {
        Function* const Probe = M.getFunction(ImportedFunctions::Names::CoverageProbe);
        if (!Probe)
        {
            return;
        }

        GlobalVariable* const Bias = GetCoverageBias(M, Ty);

        for (CallBase* const Call : GetDirectCallers(*Probe))
        {
            Function* const Parent = Call->getFunction();

            if (IFM.IsInstrumentedClone(Parent))
            {
                IRBuilder<> Builder(Call);
                Value* const Flag = RelocateCoverageFlag(Builder, Call->getArgOperand(0), Bias);

                // Volatile so that no later pass, MachineSink in particular, can
                // move the store off the path its probe was on. A store that
                // sank past an early return would leave a function that really
                // did execute looking as though it never had, and under-reporting
                // is the one error that could make us drop instrumentation from
                // something that needs it.
                StoreInst* const Store = Builder.CreateStore(
                    ConstantInt::get(Ty.Int8, 0), Flag, /* isVolatile */ true);
                Store->setAlignment(Align(1));
            }

            Call->eraseFromParent();
        }

        // The loop above erased every direct call, and nothing else can
        // reference a marker this pass synthesized. Erasing a function that is
        // still used would malform the module, so report it instead.
        if (!Probe->use_empty())
        {
            Error{C} << ImportedFunctions::Names::CoverageProbe << " has "
                     << Probe->getNumUses() << " remaining use(s) after lowering";
            return;
        }

        Probe->eraseFromParent();
    }

    // Verifies that no autortfm_is_closed, autortfm_begin_mode, or
    // autortfm_end_mode calls or definitions remain after the InstrumentationPass.
    void VerifyNoRemainingSyntheticFunctions()
    {
        const char* Names[] = {
            ImportedFunctions::Names::IsClosed,
            ImportedFunctions::Names::BeginMode,
            ImportedFunctions::Names::EndMode,
            ImportedFunctions::Names::CoverageProbe,
        };

        for (const char* Name : Names)
        {
            Function* F = M.getFunction(Name);
            if (!F)
            {
                continue;
            }

            bool bErrored = false;
            for (User* U : F->users())
            {
                bErrored = true;
                Error{C} << "unexpected remaining use of " << Name;
                if (Instruction* I = dyn_cast<Instruction>(U))
                {
                    I->getFunction()->print(errs());
                }
                else
                {
                    U->print(errs());
                }
            }
            if (!bErrored)
            {
                // Even if there are no uses, we also want to error on any
                // remaining definitions of these functions, as they can cause
                // linker failures in LTO builds.
                Error{C} << "unexpected remaining definition of " << Name;
            }
        }
    }

    void RemoveRedundantStoreRecordings(Function& F, ClosedInstrumentationVisitor::StoreMapType& StoreMap)
    {
        if (F.isDeclaration())
        {
            return;
        }

        if (StoreMap.empty())
        {
            return;
        }

        DominatorTree DT(F);
        PostDominatorTree PDT(F);

        for (auto& Pair : StoreMap)
        {
            SmallVectorImpl<std::pair<uint64_t, CallInst*>>& SizeCallPairs = Pair.second;

            bool Modified;

            do
            {
                Modified = false;

                for (unsigned I = 0; I < SizeCallPairs.size(); I++)
                {
                    const uint64_t SizeI = SizeCallPairs[I].first;
                    CallInst* const CallI = SizeCallPairs[I].second;

                    if (!CallI)
                    {
                        continue;
                    }

                    for (unsigned K = 0; K < SizeCallPairs.size(); K++)
                    {
                        if (I == K)
                        {
                            continue;
                        }

                        const uint64_t SizeK = SizeCallPairs[K].first;
                        CallInst* const CallK = SizeCallPairs[K].second;

                        if (!CallK)
                        {
                            continue;
                        }

                        // We can only fold calls where I dominates K, otherwise we have a path
                        // to K that doesn't always have I on the control flow before it.
                        if (!DT.dominates(CallI, CallK))
                        {
                            continue;
                        }

                        if (SizeI >= SizeK)
                        {
                            // This branch is the easy case - for the given pointer value that
                            // I and K share, the size of the record-write at I is at least as
                            // big as the one at K, so we can just replace K with I.
                            Modified = true;

                            CallK->replaceAllUsesWith(CallI);
                            CallK->eraseFromParent();
                            SizeCallPairs[K] = std::make_pair(0, nullptr);
                        }
                        else
                        {
                            // Otherwise we have a record-write at K, that remember is dominated
                            // by I, that has a size that is greater than I. So we can only do
                            // our optimization in this case by checking if K post-dominates I,
                            // EG. that every path to the end of the function that calls I will
                            // always eventually call K.
                            if (!PDT.dominates(CallK, CallI))
                            {
                                continue;
                            }

                            // And since we have a post-dominance relation between I and K, we
                            // now need to move the call at K to where I is, and replace I with
                            // K. This is so that the larger record-write at K is performed.
                            Modified = true;

#if LLVM_VERSION_MAJOR >= 20
                            CallK->moveBefore(CallI->getIterator());
#else
                            CallK->moveBefore(CallI);
#endif
                            CallI->replaceAllUsesWith(CallK);
                            CallI->eraseFromParent();
                            SizeCallPairs[I] = std::make_pair(0, nullptr);
                            break;
                        }
                    }
                }
            } while (Modified);
        }
    }

    void RemoveRedundantLookupCalls()
    {
        for (auto& FunctionToLookupsPair : LookupCallsMap)
        {
            Function* F = FunctionToLookupsPair.first;

            DominatorTree DT(*F);

            for (auto& Pair : FunctionToLookupsPair.second)
            {
                // each Instruction here is a call to lookup F
                SmallVectorImpl<Instruction*>& LookupCallsForF = Pair.second;

                bool Modified = false;

                do
                {
                    Modified = false;

                    // Fold results where one dominates the other.
                    for (unsigned I = 0; I < LookupCallsForF.size(); I++)
                    {
                        if (!LookupCallsForF[I])
                        {
                            continue;
                        }

                        for (unsigned K = 0; K < LookupCallsForF.size(); K++)
                        {
                            if (I == K)
                            {
                                continue;
                            }

                            if (!LookupCallsForF[K])
                            {
                                continue;
                            }

                            if (DT.dominates(LookupCallsForF[I], LookupCallsForF[K]))
                            {
                                // if we get here then index I dominates index K, meaning
                                // every code path that brings you to K will always first
                                // bring you to I, and since both of these are a lookup
                                // of the same function, we can eliminate the K call and
                                // just reuse the previous one
                                Modified = true;

                                LookupCallsForF[K]->replaceAllUsesWith(LookupCallsForF[I]);
                                LookupCallsForF[K]->eraseFromParent();
                                LookupCallsForF[K] = nullptr;
                            }
                        }
                    }
                } while (Modified);
            }
        }

        LookupCallsMap.clear();
    }

    void FixupAddressableFunction(Function& F, Function* const NewF) const
    {
        // The address of the function matters (as we are taking the address
        // of it!), so make sure we record that on the original function we
        // are about to clone.
        F.setUnnamedAddr(GlobalValue::UnnamedAddr::None);
        NewF->setUnnamedAddr(GlobalValue::UnnamedAddr::None);
    }

    // Builds the body of the function Trampoline with the following pseudo-code:
    // T Trampoline(ARGS...)
    // {
    //   auto Handle = autortfm_begin_mode(autortfm_mode_open);
    //   auto Result = Target(ARGS...);
    //   autortfm_end_mode(Handle, autortfm_mode_open);
    //   return Result;
    // }
    //
    // The marker always uses autortfm_mode_open. The trampoline only needs to produce
    // maybe_throw() in closed context. Sanitizer disable/enable for AutoRTFMNoSanitize
    // functions is handled by direct calls emitted by EmitSanitizerCalls() in the
    // EarlyPass, not by markers.
    //
    // ConvertModeMarkers() converts this begin_mode(open)/end_mode pair to
    // maybe_throw() in the trampoline since the trampoline runs in closed context
    // (IFM.IsClosedFunction returns true for it).
    void BuildClosedToOpenTrampoline(Function& Trampoline, Function& Target)
    {
        BasicBlock* Block = BasicBlock::Create(C, "", &Trampoline);
        IRBuilder<> Builder(Block);
        SmallVector<Value*> Args;
        for (auto& Arg : Trampoline.args())
        {
            Args.push_back(&Arg);
        }

        // Always use autortfm_mode_open here - see comment above.
        CallInst* const Handle = Builder.CreateCall(
            Import.BeginMode(),
            { ConstantInt::get(Import.Ty.Int32, static_cast<int>(autortfm_mode_open)) });
        ForceFixupCall(Handle);

        CallInst* const Result = Builder.CreateCall(&Target, Args);
        ForceFixupCall(Result);

        Value* ModeArg = ConstantInt::get(Import.Ty.Int32, static_cast<int>(autortfm_mode_open));
        ForceFixupCall(Builder.CreateCall(Import.EndMode(), { Handle, ModeArg }));

        if (Result->getType()->isVoidTy())
        {
            Builder.CreateRetVoid();
        }
        else
        {
            Builder.CreateRet(Result);
        }
    }

    // Creates a closed-variant copy (including instructions) of all the module
    // functions that could be called from the closed.
    void CloneFunctions()
    {
        OpenOnlyBlocksCacheType OpenOnlyBlocksCache;
        DenseSet<Function*> Exclude = GatherNonTransactionalFunctions(M, OpenOnlyBlocksCache, IFM);

        // Open functions are not instrumented, but we do need to create a
        // trampoline function. Remove these from the exclude set.
        for (Function& F : M)
        {
            if (::AutoRTFM::IsOpen(GetStampedMode(F)))
            {
                Exclude.erase(&F);
            }
        }

        // We re-use a single value map for every function we process - thus
        // ensuring that expensive-to-resolve metadata is resolved once rather
        // than re-resolving again for every function.
        ValueToValueMapTy VMap;

        for (Function& F : M)
        {
            if (Exclude.contains(&F))
            {
                continue;
            }

            // TODO: check cannotDuplicate
            if (F.isDeclaration())
            {
                FixDeclaration(F);

                if (StaticLinkageOpt)
                {
                    Exclude.insert(DeclareStaticallyLinkedClosedFunction(F, VMap));
                }

                continue;
            }

            const autortfm_mode Mode = GetStampedMode(F);
            const bool bOpen = ::AutoRTFM::IsOpen(Mode);
            if (bOpen && F.getFunctionType()->isVarArg())
            {
                // We can't create a trampoline with varargs as we can't forward the arguments
                Error Err{F};
                Err << ((Mode == autortfm_mode_open) ? "AUTORTFM_OPEN" : "AUTORTFM_OPEN_NO_SANITIZE");
                Err << " cannot be used with with variadic functions";
                continue;
            }

            Function* const NewF = CopyFunctionSignature(F, VMap);

            Exclude.insert(NewF);

            if (bOpen)
            {
                BuildClosedToOpenTrampoline(*NewF, F);

                IFM.AddUninstrumentedMapping(&F, NewF);
            }
            else
            {
                IFM.AddInstrumentedClone(&F, NewF);
            }

            TrySkipGlobalRegister(&F);

            FixupAddressableFunction(F, NewF);
        }

        // The set of instrumented clones is fixed once the cloning loop above has
        // run; gather it once and reuse it for body cloning and the DSO-local fixup.
        const SmallVector<Function*, 16> InstrumentedClones = IFM.GatherInstrumentedClones(M);

        CloneInstrumentedFunctions(M, IFM, VMap, InstrumentedClones);

        // We have to override DSO local here, because `copyAttributesFrom` that
        // is called above in `CopyFunctionSignature` will rather annoyingly copy
        // more than just actual LLVM attributes.
        for (Function* const InstrumentedFunction : InstrumentedClones)
        {
            Function* const OriginalFunction = IFM.MapClosedToOpen(InstrumentedFunction);

			const bool bInternalLinkage = InstrumentedFunction->hasInternalLinkage();
			const bool bHiddenVisibility = InstrumentedFunction->hasHiddenVisibility();

            InstrumentedFunction->setDSOLocal(bInternalLinkage || bHiddenVisibility || OriginalFunction->isDSOLocal());
            InstrumentedFunction->setDLLStorageClass(GlobalValue::DefaultStorageClass);

            // If our functions haven't specified what they be compiled for, we compile them for
            // size to make our closed variants that bit smaller to save on binary size.
            if (!InstrumentedFunction->isDeclaration() &&
                !InstrumentedFunction->hasFnAttribute(Attribute::OptimizeNone) &&
                !InstrumentedFunction->hasFnAttribute(Attribute::OptimizeForDebugging) &&
                !InstrumentedFunction->hasFnAttribute(Attribute::MinSize))
            {
                InstrumentedFunction->addFnAttr(Attribute::OptimizeForSize);
            }
        }
    }

    // Declares the closed variant of a function this module only declares, so that
    // -autortfm-closed-static-linkage can bind closed call sites straight to the
    // `__RTFM.` symbol. There is no body to clone, so the linker resolves the symbol
    // against the translation unit that defines F or fails the link, which is the
    // diagnostic the option exists to provide.
    Function* DeclareStaticallyLinkedClosedFunction(Function& F, ValueToValueMapTy& VMap)
    {
        Function* const Closed = CopyFunctionSignature(F, VMap);

        // The closed variant is resolved from this link rather than imported from a DLL.
        Closed->setDLLStorageClass(GlobalValue::DefaultStorageClass);

        IFM.AddUninstrumentedMapping(&F, Closed);

        // The translation unit that defines F registers the pair, and referencing the
        // closed declaration from the table here would pin an unused undefined symbol
        // into the link for every function the module merely declares.
        OpenSkipsGlobalRegister.insert(&F);

        return Closed;
    }

    // Creates a new function with the same signature (type, arguments, linkage)
    // as Src, and inserts it immediately after Src into the module.
    // The new function will use Src's name prefixed with AutoRTFMPrefix.
    Function* CopyFunctionSignature(Function& Src, ValueToValueMapTy& VMap)
    {
        FunctionType* const SrcTy = Src.getFunctionType();
        FunctionType* const DstTy = NewFunctionType(SrcTy);

		// Linkage of the new (closed / trampoline) function:
		// - `internal` (static functions): must stay internal, it pairs with a
		//   per-TU open function.
		// - `available_externally` (e.g. some virtual function thunks): the open
		//   definition is not emitted by this TU, but the new function must be, so
		//   it cannot share the original's linkage; use internal.
		// - `linkonce_odr` / `weak_odr` (inline functions in headers, templates):
		//   the ODR guarantees all copies are semantically identical and the linker
		//   already deduplicates the open copies via comdat groups. Give the new
		//   function the same ODR linkage in its own comdat group (keyed on its
		//   __RTFM-prefixed name) so the linker also keeps a single closed clone
		//   instead of one internal copy per translation unit. References held by
		//   discarded copies (magic prefix data, the open-to-closed tables) rebind
		//   to the surviving copy by symbol name, exactly as they do for the open
		//   copies.
		const bool bUseInternalLinkage = Src.hasInternalLinkage() || Src.hasAvailableExternallyLinkage();
		const bool bUseODRLinkage = Src.hasLinkOnceODRLinkage() || Src.hasWeakODRLinkage();

		GlobalValue::LinkageTypes NewLinkage = GlobalValue::ExternalLinkage;
		if (bUseInternalLinkage)
		{
			NewLinkage = GlobalValue::InternalLinkage;
		}
		else if (bUseODRLinkage)
		{
			NewLinkage = Src.getLinkage();
		}

        Function* const NewF = Function::Create(DstTy,
			NewLinkage,
            Src.getAddressSpace(), AutoRTFMPrefix + Src.getName());
        Function& Dst = *NewF;

        // Copy all the attributes from the Src function.
        Dst.setAttributes(Src.getAttributes());

        if (bUseODRLinkage || (!bUseInternalLinkage && Src.hasComdat()))
        {
            MakeComdat(&Dst);
        }

        M.getFunctionList().insertAfter(Src.getIterator(), &Dst);

        for (unsigned Index = 0; Index < Src.arg_size(); Index++)
        {
            Argument* const Arg = Src.getArg(Index);
            Argument* const NewArg = Dst.getArg(Index);

            VMap[Arg] = NewArg;
            NewArg->setName(Arg->getName());
        }

#if LLVM_VERSION_MAJOR >= 19 && LLVM_VERSION_MAJOR < 21
        Dst.setIsNewDbgInfoFormat(Src.IsNewDbgInfoFormat);
#endif

        // Copy all attributes other than those stored in the AttributeList.  We need
        // to remap the parameter indices of the AttributeList.
        AttributeList NewAttrs = Dst.getAttributes();
        Dst.copyAttributesFrom(&Src);
        Dst.setAttributes(NewAttrs);

        const RemapFlags FuncGlobalRefFlags = RF_NoModuleLevelChanges;

        // Fix up the personality function that got copied over.
        if (Src.hasPersonalityFn())
        {
            Dst.setPersonalityFn(MapValue(Src.getPersonalityFn(), VMap, FuncGlobalRefFlags, /* TypeMapper */ nullptr, /* Materializer */ nullptr));
        }

        if (Src.hasPrefixData())
        {
            Dst.setPrefixData(MapValue(Src.getPrefixData(), VMap, FuncGlobalRefFlags, /* TypeMapper */ nullptr, /* Materializer */ nullptr));
        }

        if (Src.hasPrologueData())
        {
            Dst.setPrologueData(MapValue(Src.getPrologueData(), VMap, FuncGlobalRefFlags, /* TypeMapper */ nullptr, /* Materializer */ nullptr));
        }

        // Place the copied function into the same section, as the linker may require
        // the two functions to be in the same section for a relative magic prefix data.
        if (Src.hasSection())
        {
            Dst.setSection(Src.getSection());
        }

        SmallVector<AttributeSet, 4> NewArgAttrs(Dst.arg_size());
        AttributeList OldAttrs = Src.getAttributes();

        // Clone any argument attributes that are present in the VMap.
        for (const Argument& OldArg : Src.args())
        {
            if (Argument *NewArg = dyn_cast<Argument>(VMap[&OldArg]))
            {
                NewArgAttrs[NewArg->getArgNo()] = OldAttrs.getParamAttrs(OldArg.getArgNo());
            }
        }

        Dst.setAttributes(AttributeList::get(Dst.getContext(), OldAttrs.getFnAttrs(), OldAttrs.getRetAttrs(), NewArgAttrs));

		// ODR-linkage copies are given hidden visibility (after copyAttributesFrom,
		// which would otherwise overwrite it with the original's visibility). They
		// never need to be resolved across shared-object boundaries - each DSO
		// registers its own open-to-closed mappings - and they must be
		// non-preemptible so that the magic prefix data (the link-time constant
		// `closed - open` offset) remains computable when targeting PIC.
		if (bUseODRLinkage)
		{
			Dst.setVisibility(GlobalValue::HiddenVisibility);
			Dst.setDSOLocal(true);
		}

        return NewF;
    }

	using GlobalCacheMapType = DenseMap<Function*, Function*>;

    void ProcessDeferredCalls()
    {
        GlobalCacheMapType GlobalCacheMap;

        for (CallBase* const Call : DeferredCallsToProcess)
        {
			Function* const OpenFunction = GetCalledFunctionThroughAliases(Call);
            
            if (OpenFunction)
            {
                switch(GetStampedMode(*OpenFunction))
                {
                    case autortfm_mode_disable:
                        // Disabled-function validation is performed by the
                        // Clang frontend.
                        continue;
                    case autortfm_mode_internal:
                        // Internal API functions are always open and are directly
                        // called from both the open and closed, without trampolines.
                        continue;
                    default:
                        break;
                }

                if (Function* const ClosedFunction = IFM.MapOpenToClosed(OpenFunction))
                {
                    Call->setCalledFunction(ClosedFunction);
                    continue;
                }
            }

            CallClosedFunction(Call, GlobalCacheMap);
        }
    }

    GlobalVariable* MakeCachedLookupGlobalVar(Function* const OpenFunction)
    {
        // We need cached_var to be initialised to:
        //   - the closed clone's address when one is defined in another TU, OR
        //   - a sentinel value otherwise (so the lookup function below routes the call through
        //     autortfm_lookup_function(), which still has a chance to resolve runtime-registered
        //     functions like StdLib symbols / operator new before reporting missing-function).
        //
        // On platforms with first-class weak symbols (Linux ELF), we declare __RTFM.<name> with
        // ExternalWeakLinkage. If no closed clone exists, undefined-weak resolves to null at link
        // time and the lookup function compares cached_var against null.
        //
        // On Windows COFF, ExternalWeakLinkage is unusable for our purposes: LLVM's
        // WinCOFFObjectWriter::setWeakDefaultNames() rewrites each TU's auto-generated
        // .weak.<name>.default symbol to a unique-per-TU name (".weak.<name>.default.<some other
        // symbol in this TU>") to prevent absolute-zero default symbols from clashing across TUs.
        // That uniqueness then trips lld-link's checkAndSetWeakAlias(), which sees the same source
        // symbol weakly aliasing to different targets in different .objs and reports a duplicate
        // symbol error. So on Windows we keep the closed clone declaration as strong
        // ExternalLinkage and emit a /alternatename linker directive that redirects the symbol
        // to autortfm_llvm_missing_function if no real closed clone is linked in. The lookup
        // function then compares cached_var against autortfm_llvm_missing_function rather than null.
        //
        // CRITICAL: we set `unnamed_addr` on the closed clone declaration so that the IR optimizer
        // does not fold the icmp comparing cached_var against the sentinel under LTO. With strong
        // ExternalLinkage and no `unnamed_addr`, areGlobalsPotentiallyEqual() in ConstantFold.cpp
        // treats __RTFM.<name> as non-interposable (Windows) or unequal-to-null (any platform);
        // once $lookup.<name> is inlined under LTO, the comparison folds to a constant, the slow
        // path is DCE'd, and the lookup mechanism is silently bypassed. `unnamed_addr` makes
        // hasGlobalUnnamedAddr() return true, which puts the symbol in `isGlobalUnsafeForEquality`
        // and blocks the fold on both the global-vs-global and global-vs-null paths.
        Function* const ClosedFunction = Function::Create(
            OpenFunction->getFunctionType(),
            bIsTargetWindows ? GlobalValue::ExternalLinkage : GlobalValue::ExternalWeakLinkage,
            OpenFunction->getAddressSpace(),
            AutoRTFMPrefix + OpenFunction->getName());
        ClosedFunction->setDSOLocal(OpenFunction->isDSOLocal());
        ClosedFunction->setUnnamedAddr(GlobalValue::UnnamedAddr::Global);

        // Copy all the attributes from the original function.
        ClosedFunction->setAttributes(OpenFunction->getAttributes());

        M.getFunctionList().insertAfter(OpenFunction->getIterator(), ClosedFunction);

#if LLVM_VERSION_MAJOR >= 19 && LLVM_VERSION_MAJOR < 21
        ClosedFunction->setIsNewDbgInfoFormat(M.IsNewDbgInfoFormat);
#endif

        if (bIsTargetWindows)
        {
            auto *LinkerMetadata = M.getOrInsertNamedMetadata("llvm.linker.options");

            SmallString<512> Opt;
            Opt += "/alternatename:";
            Opt += AutoRTFMPrefix;
            Opt += OpenFunction->getName();
            Opt += "=autortfm_llvm_missing_function";
            LinkerMetadata->addOperand( MDNode::get(C, MDString::get(C, Opt)) );
        }

        GlobalVariable* const GV = new GlobalVariable(
            M,
            Ty.Ptr,
            false,
            GlobalValue::LinkOnceODRLinkage,
            nullptr,
            AutoRTFMPrefix + std::string("$cached_var.") + OpenFunction->getName());

        // Lookup helpers and caches are internal to each linked image. ODR
        // linkage coalesces static-link copies without exporting them dynamically.
        GV->setInitializer(ClosedFunction);
        GV->setVisibility(GlobalValue::HiddenVisibility);
        GV->setDSOLocal(true);
        MakeComdat(GV);

        return GV;
    }

    Value* CreateLookupCall(IRBuilder<>& Builder, CallBase* const Call)
    {
        Value* const OpenOperand = Call->getCalledOperand();

        // Only copy the funclet bundle from `Call` when the lookup call is
        // being inserted into the same function as `Call`. The lookup helper
        // functions (`__RTFM.$lookup.<name>` / `__RTFM.$lookup_and_call_slow.<name>`)
        // are freshly-created `linkonce_odr` functions with no funclet context;
        // copying a bundle from `Call` would reference a cleanuppad token from
        // another function and fail IR verification ("Referring to an
        // instruction in another function!"). `autortfm_lookup_function` is
        // declared nounwind, so no funclet bundle is required there.
        SmallVector<OperandBundleDef, 1> Bundles;
        if (Builder.GetInsertBlock() &&
            Builder.GetInsertBlock()->getParent() == Call->getFunction())
        {
            Bundles = CopyFuncletBundle(Call);
        }

        CallInst* const LookupCall = Builder.CreateCall(
            Import.LookupFunction(),
            { OpenOperand, llvm::AutoRTFM::MakeInstructionMessageString(*Call) },
            Bundles);
        ForceFixupCall(LookupCall);

        LookupCallsMap[LookupCall->getFunction()][OpenOperand].push_back(LookupCall);

        return LookupCall;
    }

    void CallClosedFunctionFast(CallBase* const Call, GlobalCacheMapType& GlobalCacheMap)
    {
		Function* const CalledF = GetCalledFunctionThroughAliases(Call);
        Check(CalledF);
        Check(!CalledF->isVarArg());

        FunctionType* const FTy = CalledF->getFunctionType();

        // If we have a known called function (EG. not a function pointer or
        // virtual function call), we use a weakly linked global variable as
        // an optimization by caching the result of the lookup call
        if (0 == GlobalCacheMap.count(CalledF))
        {
            GlobalVariable* const GV = MakeCachedLookupGlobalVar(CalledF);

            Function* const NewF = Function::Create(
                FTy,
                GlobalValue::LinkOnceODRLinkage,
                M.getDataLayout().getProgramAddressSpace(),
                AutoRTFMPrefix + std::string("$lookup_and_call.") + CalledF->getName(),
                &M);

            // Copy all the attributes from the original function.
            NewF->setAttributes(CalledF->getAttributes());

            MakeComdat(NewF);
            NewF->setUnnamedAddr(GlobalValue::UnnamedAddr::Global);
            NewF->setCallingConv(CalledF->getCallingConv());
            NewF->setVisibility(GlobalValue::HiddenVisibility);
            NewF->setDSOLocal(true);

#if LLVM_VERSION_MAJOR >= 19 && LLVM_VERSION_MAJOR < 21
            NewF->setIsNewDbgInfoFormat(M.IsNewDbgInfoFormat);
#endif

            auto AddDebugInfo = [&](Function* const F)
            {
                if (DISubprogram* const SP = Call->getFunction()->getSubprogram())
                {
                    DICompileUnit* const CU = SP->getUnit();
                    DIBuilder DB(M, true, CU);

                    DISubprogram* const NewSP = DB.createFunction(
                        SP->getFile(),
                        F->getName(),
                        F->getName(),
                        SP->getFile(),
                        0,
                        DB.createSubroutineType(DB.getOrCreateTypeArray({})),
                        0,
                        // Lie and say this method is a thunk so that we step through!
                        DINode::DIFlags::FlagThunk,
                        DISubprogram::SPFlagDefinition | DISubprogram::SPFlagOptimized);

                    DB.finalizeSubprogram(NewSP);
                    F->setSubprogram(NewSP);
                    DB.finalize();
                }
            };

            AddDebugInfo(NewF);
            SkipICFDefeating.insert(NewF);

            GlobalCacheMap[CalledF] = NewF;

            SmallVector<Value*, 8> Args;

            for (Argument& Arg : NewF->args())
            {
                Args.push_back(&Arg);
            }

            IRBuilder<> Builder(BasicBlock::Create(C, "", NewF));

            if (DISubprogram* const DIS = NewF->getSubprogram())
            {
                Builder.SetCurrentDebugLocation(DILocation::get(C, DIS->getLine(), 0, DIS->getNonLexicalBlockFileScope()));
            }
            
            BasicBlock* const MissingFuncBlock = BasicBlock::Create(C, "", NewF);
            BasicBlock* const FoundFuncBlock = BasicBlock::Create(C, "", NewF);

            Constant* const NullPointer = ConstantPointerNull::get(Ty.Ptr);
            Value* MissingFunc = Import.Missing().getCallee();

            Instruction* const GVLoad = Builder.CreateLoad(Ty.Ptr, GV);
            Value* const Cond = bIsTargetWindows ? Builder.CreateICmpEQ(GVLoad, MissingFunc) : Builder.CreateICmpEQ(GVLoad, NullPointer);

            Builder.CreateCondBr(Cond, MissingFuncBlock, FoundFuncBlock, MDBuilder(C).createBranchWeights(1, 2000));

            auto DoRet = [&](IRBuilder<>& Builder, Value* const V, ArrayRef<Value*> Args)
            {
                CallInst* const Call = Builder.CreateCall(FTy, V, Args);
                ForceFixupCall(Call, CalledF);
                Call->setTailCallKind(CallInst::TailCallKind::TCK_MustTail);

                if (Call->getType()->isVoidTy())
                {
                    Builder.CreateRetVoid();
                }
                else
                {
                    Builder.CreateRet(Call);
                }
            };

            Builder.SetInsertPoint(MissingFuncBlock);

            // We generate a pair of functions to handle lookup_and_call for non variadic argument functions.
            // This is super important because the call to do the lookup itself will incur register and stack
            // muddling penalties on a critically hot path in transactionalized code, and we want to only pay
            // that cost if we need to do the lookup. The trick here is that we can use a must-tail function
            // call to ensure that in the optimal case, where we have already cached the result of the lookup,
            // we pay no additional cost for retrieving the value and calling it. In pseudo-code it looks like:
            //
            // ```
            // Function* CachedFoo;
            // void _RTFM.$lookup_and_call_slow.Foo(ARGS)
            // {
            //     Function* Lookup = autortfm_lookup_function(&Foo);
            //     CachedFoo = Lookup;
            //     [tailcall] Lookup(ARGS);
            // }
            //
            // void RTFM.$lookup_and_call.Foo(ARGS)
            // {
            //     if [unlikely] (!CachedFoo)
            //     {
            //         [tailcall] RTFM$lookup_and_call_slow.Foo(ARGS)
            //     }
            //     else
            //     {
            //         [tailcall] CachedFoo(ARGS)
            //     }
            // }
            // ```

            Function* const SlowF = Function::Create(
                NewF->getFunctionType(),
                GlobalValue::LinkOnceODRLinkage,
                M.getDataLayout().getProgramAddressSpace(),
                AutoRTFMPrefix + std::string("$lookup_and_call_slow.") + CalledF->getName(),
                &M);

            // Copy all the attributes from the original function.
            SlowF->setAttributes(CalledF->getAttributes());

            MakeComdat(SlowF);
            SlowF->setUnnamedAddr(GlobalValue::UnnamedAddr::Global);
            SlowF->setCallingConv(NewF->getCallingConv());
            SlowF->setVisibility(GlobalValue::HiddenVisibility);
            SlowF->setDSOLocal(true);

#if LLVM_VERSION_MAJOR >= 19 && LLVM_VERSION_MAJOR < 21
            SlowF->setIsNewDbgInfoFormat(M.IsNewDbgInfoFormat);
#endif

            AddDebugInfo(SlowF);
            SkipICFDefeating.insert(SlowF);

            {
                SmallVector<Value*, 8> Args;

                for (Argument& Arg : SlowF->args())
                {
                    Args.push_back(&Arg);
                }

                IRBuilder<> Builder(BasicBlock::Create(C, "", SlowF));

                if (DISubprogram* const DIS = SlowF->getSubprogram())
                {
                    Builder.SetCurrentDebugLocation(DILocation::get(C, DIS->getLine(), 0, DIS->getNonLexicalBlockFileScope()));
                }

                Value* const NewFPtr = CreateLookupCall(Builder, Call);
                Builder.CreateStore(NewFPtr, GV);
                DoRet(Builder, NewFPtr, Args);
            }

            DoRet(Builder, SlowF, Args);

            Builder.SetInsertPoint(FoundFuncBlock);
            DoRet(Builder, GVLoad, Args);
        }

        Function* const LookupAndCallFunction = GlobalCacheMap[CalledF];
        Call->setCalledFunction(LookupAndCallFunction);
    }

    void CallClosedFunctionSlow(CallBase* const Call, GlobalCacheMapType& GlobalCacheMap)
    {
        Function* const CalledF = GetCalledFunctionThroughAliases(Call);
        Check(CalledF);

        // If we have a known called function (EG. not a function pointer or
        // virtual function call), we use a weakly linked global variable as
        // an optimization by caching the result of the lookup call
        if (0 == GlobalCacheMap.count(CalledF))
        {
            GlobalVariable* const GV = MakeCachedLookupGlobalVar(CalledF);

            FunctionType* const NewFTy = FunctionType::get(Ty.Ptr, {}, false);

            Function* const NewF = Function::Create(
                NewFTy,
                GlobalValue::LinkOnceODRLinkage,
                M.getDataLayout().getProgramAddressSpace(),
                AutoRTFMPrefix + std::string("$lookup.") + CalledF->getName(),
                &M);

            MakeComdat(NewF);
            NewF->setUnnamedAddr(GlobalValue::UnnamedAddr::Global);
            NewF->setCallingConv(AccessCC);
            NewF->setVisibility(GlobalValue::HiddenVisibility);
            NewF->setDSOLocal(true);

#if LLVM_VERSION_MAJOR >= 19 && LLVM_VERSION_MAJOR < 21
            NewF->setIsNewDbgInfoFormat(M.IsNewDbgInfoFormat);
#endif

            SkipICFDefeating.insert(NewF);

            GlobalCacheMap[CalledF] = NewF;

            SmallVector<Value*, 8> Args;

            for (Argument& Arg : NewF->args())
            {
                Args.push_back(&Arg);
            }

            IRBuilder<> Builder(BasicBlock::Create(C, "", NewF));
            
            BasicBlock* const MissingFuncBlock = BasicBlock::Create(C, "", NewF);
            BasicBlock* const FoundFuncBlock = BasicBlock::Create(C, "", NewF);

            Constant* const NullPointer = ConstantPointerNull::get(Ty.Ptr);
            Value* MissingFunc = Import.Missing().getCallee();

            Instruction* const GVLoad = Builder.CreateLoad(Ty.Ptr, GV);
            Value* const Cond = bIsTargetWindows ? Builder.CreateICmpEQ(GVLoad, MissingFunc) : Builder.CreateICmpEQ(GVLoad, NullPointer);

            Builder.CreateCondBr(Cond, MissingFuncBlock, FoundFuncBlock, MDBuilder(C).createBranchWeights(1, 2000));

            Builder.SetInsertPoint(MissingFuncBlock);

            Value* const NewFPtr = CreateLookupCall(Builder, Call);
            Builder.CreateStore(NewFPtr, GV);
            Builder.CreateRet(NewFPtr);

            Builder.SetInsertPoint(FoundFuncBlock);
            Builder.CreateRet(GVLoad);
        }

        SmallVector<OperandBundleDef, 1> Bundles = CopyFuncletBundle(Call);
        
        Function* const LookupFunction = GlobalCacheMap[CalledF];
        IRBuilder<> Builder(Call);
        CallInst* const LookupCall = Builder.CreateCall(LookupFunction, /* Args */ {}, Bundles);
        ForceFixupCall(LookupCall);
        Call->setCalledOperand(LookupCall);
    }

    // Generates the instructions to lookup the closed function for the open call instruction CI.
    // New instructions are inserted before CI.
    //
    // Params:
    // Call           - the call instruction to the open function.
    // GlobalCacheMap - a map of open-function to generated function that caches the result of the
    //                  function lookup. This map is lazily populated when the call is to a known
    //                  named function (e.g not a function pointer or virtual function).
    void CallClosedFunction(CallBase* const Call, GlobalCacheMapType& GlobalCacheMap)
    {
        Function* const CalledF = GetCalledFunctionThroughAliases(Call);

        if (!CalledF)
        {
            // Function pointer of virtual function call.
            IRBuilder<> Builder(Call);
            Value* const ClosedFunction = CreateLookupCall(Builder, Call);
            Call->setCalledOperand(ClosedFunction);
            return;
        }

        // Variadic arguments can't be forwarded, musttail can't be used with inalloca parameters.
        bool bCanUseFastCall = !bAlwaysCallSlow && !CalledF->isVarArg() && !Call->hasInAllocaArgument();

        if (bCanUseFastCall)
        {
            CallClosedFunctionFast(Call, GlobalCacheMap);
        }
        else
        {
            CallClosedFunctionSlow(Call, GlobalCacheMap);
        }
    }

    // Converts autortfm_begin_mode / autortfm_end_mode markers to runtime calls or strips them.
    //
    // These markers are emitted by the EarlyPass around call sites to non-default-mode
    // functions. They survive inlining so that the InstrumentationPass can determine
    // per-instruction modes (via ComputeInstructionModes) after optimisation. Once the
    // instrumentation visitors have consumed the markers for skip-set computation, this
    // method converts them to the appropriate runtime calls.
    //
    // begin_mode(M) conversion:
    //   strip (RAUW with poison)
    //
    // end_mode(h, M) conversion:
    //   MaybeThrow = bIsClosedContext AND IsOpen(M) AND no remaining open entry on the stack
    //   MaybeThrow: maybe_throw()
    //   otherwise: strip
    //
    // bIsClosedContext is true for closed clones and trampolines (IFM.IsClosedFunction).
    // maybe_throw() is only emitted in closed context because open/enabled functions have no
    // transaction to propagate an abort to.
    //
    // Sanitizer disable/enable is handled separately by direct calls emitted in the
    // EarlyPass (EmitSanitizerCalls), not by mode markers.
    // Creates a cleanup basic block that calls end_mode for each (handle, mode)
    // pair, then chains to UnwindDest (or unwinds to caller if null).
    // Handles both WinEH (cleanuppad + cleanupret) and Itanium (landingpad + resume).
    BasicBlock* CreateEndModeCleanupBlock(
        Function& F, StringRef Name,
        ArrayRef<std::pair<Value*, Value*>> EndModePairs,
        BasicBlock* UnwindDest, DebugLoc DL)
    {
        Triple TT(M.getTargetTriple());
        BasicBlock* CleanupBB = BasicBlock::Create(C, Name, &F);
        IRBuilder<> Builder(CleanupBB);
        Builder.SetCurrentDebugLocation(DL);

        if (TT.isOSWindows())
        {
            CleanupPadInst* Pad = Builder.CreateCleanupPad(
                ConstantTokenNone::get(C), {});
            for (auto& [Handle, ModeArg] : EndModePairs)
            {
                ForceFixupCall(Builder.CreateCall(
                    Import.EndMode(), { Handle, ModeArg },
                    { OperandBundleDef("funclet", Pad) }));
            }
            Builder.CreateCleanupRet(Pad, UnwindDest);
        }
        else
        {
            Type* ExTy = StructType::get(Import.Ty.Ptr, Import.Ty.Int32);
            LandingPadInst* LP = Builder.CreateLandingPad(ExTy, 0);
            LP->setCleanup(true);
            for (auto& [Handle, ModeArg] : EndModePairs)
            {
                ForceFixupCall(Builder.CreateCall(
                    Import.EndMode(), { Handle, ModeArg }));
            }
            Builder.CreateResume(LP);
        }

        return CleanupBB;
    }

    SmallVector<Function*, 16> ConvertModeMarkers()
    {
        Function* const BeginModeF = M.getFunction(ImportedFunctions::Names::BeginMode);
        if (!BeginModeF)
        {
            return {};
        }
        Function* const EndModeF = M.getFunction(ImportedFunctions::Names::EndMode);

        enum MarkerAction : unsigned
        {
            None             = 0,
            MaybeThrow       = 1 << 0,
        };

        // Use SmallVector (not DenseMap) so that actions are applied in program
        // order.  DenseMap iteration order is non-deterministic and would produce
        // non-deterministic IR when two end_mode calls from separate markers land
        // in the same basic block.
        SmallVector<std::pair<CallBase*, unsigned>, 32> BeginActions;
        SmallVector<std::pair<CallBase*, unsigned>, 32> EndActions;

        // Collect the set of functions that contain begin_mode calls.
        SmallVector<Function*, 16> FunctionsWithMarkers;
        {
            SmallPtrSet<Function*, 16> Seen;
            for (CallBase* const CB : GetDirectCallers(*BeginModeF))
            {
                if (Seen.insert(CB->getFunction()).second)
                {
                    FunctionsWithMarkers.push_back(CB->getFunction());
                }
            }
        }

        // Process "autortfm.end_modes" operand bundles on calls that were
        // originally musttail. If the call is still musttail, strip the
        // bundle (the function exits via tail call, no end_modes needed).
        // If the call is no longer musttail (decayed after inlining of the
        // containing function), emit end_mode calls from the bundle data
        // so the walker processes them normally.
        for (Function* const F : FunctionsWithMarkers)
        {
            for (BasicBlock& BB : *F)
            {
                for (Instruction& I : make_early_inc_range(BB))
                {
                    auto* CB = dyn_cast<CallBase>(&I);
                    if (!CB)
                    {
                        continue;
                    }
                    auto Bundle = CB->getOperandBundle("autortfm.end_modes");
                    if (!Bundle)
                    {
                        continue;
                    }

                    // musttail is only valid on CallInst, never InvokeInst.
                    // If this is an InvokeInst, or a CallInst without musttail,
                    // the musttail decayed and we need to emit end_mode calls.
                    bool bStillMustTail = false;
                    if (auto* CI = dyn_cast<CallInst>(CB))
                    {
                        bStillMustTail = CI->isMustTailCall();
                    }

                    if (!bStillMustTail)
                    {
                        // musttail decayed: emit end_mode calls in reverse
                        // order (innermost first).
                        ArrayRef<Use> BundleArgs = Bundle->Inputs;
                        SmallVector<std::pair<Value*, Value*>, 4> EndModePairs;
                        for (int i = static_cast<int>(BundleArgs.size()) - 2; i >= 0; i -= 2)
                        {
                            EndModePairs.push_back({ BundleArgs[i], BundleArgs[i + 1] });
                        }

                        if (auto* II = dyn_cast<InvokeInst>(CB))
                        {
                            // Normal path: create a new block for end_mode
                            // calls that branches to the original normal dest.
                            // We can't insert directly into the normal dest
                            // because it may be shared with other predecessors.
                            BasicBlock* OrigNormalDest = II->getNormalDest();
                            BasicBlock* OrigUnwindDest = II->getUnwindDest();
                            BasicBlock* InvokeBB = II->getParent();

                            BasicBlock* NormalBB = BasicBlock::Create(
                                C, "autortfm_musttail_normal", F, OrigNormalDest);
                            IRBuilder<> NormalBuilder(NormalBB);
                            NormalBuilder.SetCurrentDebugLocation(CB->getDebugLoc());
                            for (auto& [Handle, ModeArg] : EndModePairs)
                            {
                                ForceFixupCall(NormalBuilder.CreateCall(
                                    Import.EndMode(), { Handle, ModeArg }));
                            }
                            NormalBuilder.CreateBr(OrigNormalDest);
                            II->setNormalDest(NormalBB);

                            // The predecessor of OrigNormalDest changed from
                            // InvokeBB to NormalBB. Update PHI nodes.
                            OrigNormalDest->replacePhiUsesWith(InvokeBB, NormalBB);

                            // Unwind path: create a chained cleanup block
                            // that calls end_mode then chains to the original
                            // unwind destination.
                            BasicBlock* CleanupBB = CreateEndModeCleanupBlock(
                                *F, "autortfm_musttail_cleanup",
                                EndModePairs,
                                OrigUnwindDest,
                                CB->getDebugLoc());
                            II->setUnwindDest(CleanupBB);

                            // Update PHI nodes in OrigUnwindDest.
                            // WinEH: cleanupret chains to OrigUnwindDest, so
                            //   the predecessor changes from InvokeBB to CleanupBB.
                            // Itanium: cleanup resumes (no successor), so
                            //   InvokeBB is simply removed as a predecessor.
                            if (bIsTargetWindows)
                            {
                                OrigUnwindDest->replacePhiUsesWith(InvokeBB, CleanupBB);
                            }
                            else
                            {
                                OrigUnwindDest->removePredecessor(InvokeBB, /*DontDeleteUselessPHIs=*/true);
                            }
                        }
                        else
                        {
                            // CallInst: insert end_mode directly after.
                            IRBuilder<> Builder(CB->getNextNode());
                            Builder.SetCurrentDebugLocation(CB->getDebugLoc());
                            for (auto& [Handle, ModeArg] : EndModePairs)
                            {
                                ForceFixupCall(Builder.CreateCall(
                                    Import.EndMode(), { Handle, ModeArg }));
                            }
                        }
                    }

                    // Strip the bundle by recreating the call/invoke without it.
                    SmallVector<OperandBundleDef, 2> Bundles;
                    for (unsigned Idx = 0; Idx < CB->getNumOperandBundles(); ++Idx)
                    {
                        auto OB = CB->getOperandBundleAt(Idx);
                        if (OB.getTagName() != "autortfm.end_modes")
                        {
                            Bundles.emplace_back(OB);
                        }
                    }
                    Instruction* NewCB = CallBase::Create(CB, Bundles, CB->getIterator());
                    if (auto* CI = dyn_cast<CallInst>(NewCB))
                    {
                        CI->setTailCallKind(cast<CallInst>(CB)->getTailCallKind());
                    }
                    CB->replaceAllUsesWith(NewCB);
                    CB->eraseFromParent();
                }
            }
        }

        // For each function, walk in RPO and compute the mode stack at each
        // begin_mode / end_mode to determine the required conversion action.
        //
        // All functions are processed uniformly. The bIsClosedContext flag (derived
        // from IFM.IsClosedFunction) gates maybe_throw() so it is never emitted in
        // functions that run in open/enabled context.
        //
        // Sanitizer disable/enable is handled separately by direct calls emitted in
        // the EarlyPass (EmitSanitizerCalls). Markers only handle mode tracking and
        // maybe_throw.
        struct ConvertVisitor
        {
            bool bIsClosedContext;
            SmallVector<std::pair<CallBase*, unsigned>, 32>& BeginActions;
            SmallVector<std::pair<CallBase*, unsigned>, 32>& EndActions;

            void OnInstruction(Instruction&, const ModeStack&) {}

            void OnBeginMode(CallBase* CB, autortfm_mode Mode, const ModeStack& PrePushStack)
            {
                BeginActions.push_back({CB, None});
            }

            void OnEndMode(CallBase* CB, autortfm_mode EndModeValue, const ModeStack& PostPopStack)
            {
                bool bStillInAnyOpen = false;
                for (const ModeStackEntry& E : PostPopStack)
                {
                    if (::AutoRTFM::IsOpen(E.Mode))
                    {
                        bStillInAnyOpen = true;
                        break;
                    }
                }

                unsigned Action = None;
                if (bIsClosedContext && ::AutoRTFM::IsOpen(EndModeValue) && !bStillInAnyOpen)
                {
                    Action |= MaybeThrow;
                }
                EndActions.push_back({CB, Action});
            }

            void OnCall(CallBase*, const ModeStack&) {}
        };

        for (Function* const F : FunctionsWithMarkers)
        {
            bool const bIsClosedContext = IFM.IsClosedFunction(F);

            ConvertVisitor V{bIsClosedContext, BeginActions, EndActions};
            WalkModeStack(*F, BeginModeF, EndModeF, V);
        }

        // Apply begin_mode conversions.
        for (auto& [CB, Action] : BeginActions)
        {
            IRBuilder<> Builder(CB);
            // Strip: just RAUW and erase.
            CB->replaceAllUsesWith(PoisonValue::get(CB->getType()));
            CB->eraseFromParent();
        }

        // Apply end_mode conversions.
        for (auto& [CB, Action] : EndActions)
        {
            IRBuilder<> Builder(CB);

            if (Action & MaybeThrow)
            {
                SmallVector<OperandBundleDef, 1> Bundles = CopyFuncletBundle(CB);
                ForceFixupCall(Builder.CreateCall(
                    Import.MaybeThrow(), {}, Bundles));
            }
            CB->eraseFromParent();
        }

        return FunctionsWithMarkers;
    }

    // Clean up the dead alloca / poison-store / unused-load chains that
    // ConvertModeMarkers leaves behind when it strips begin_mode/end_mode.
    //
    // Clang's frontend emits each call-site / static-init marker pair as:
    //   %handle = call ptr @autortfm_begin_mode(i32 mode)
    //   %slot   = alloca ptr                 ; threading slot for EH unwind
    //   store ptr %handle, ptr %slot
    //   ... user call ...
    //   %loaded = load ptr, ptr %slot
    //   call void @autortfm_end_mode(ptr %loaded, i32 mode)
    //
    // ConvertModeMarkers RAUWs %handle to PoisonValue and erases the two
    // marker calls. The remaining `alloca` / `store poison, slot` /
    // `load slot -> unused` triple is dead code: storing a poison value
    // into a slot that is only read by a dead load whose result is
    // unused. Functionally harmless but ugly in shipping IR and a
    // confusing thing for users to find by accident in -O0 builds.
    //
    // We deliberately keep this targeted (only erase allocas whose
    // every user is a poison store or unused load) rather than running
    // mem2reg / DCE / SROA, both because we only want to touch slots
    // we know we emitted, and because -O0 users do not expect the
    // AutoRTFM passes to promote allocas in unrelated user code.
    void CleanupDeadMarkerSlots(ArrayRef<Function*> Functions)
    {
        for (Function* const F : Functions)
        {
            SmallVector<AllocaInst*, 8> DeadAllocas;
            for (BasicBlock& BB : *F)
            {
                for (Instruction& I : BB)
                {
                    auto* AI = dyn_cast<AllocaInst>(&I);
                    if (!AI)
                    {
                        continue;
                    }
                    bool AllUsersDead = true;
                    for (User* const U : AI->users())
                    {
                        if (auto* const SI = dyn_cast<StoreInst>(U))
                        {
                            if (SI->getPointerOperand() != AI ||
                                !isa<PoisonValue>(SI->getValueOperand()))
                            {
                                AllUsersDead = false;
                                break;
                            }
                            continue;
                        }
                        if (auto* const LI = dyn_cast<LoadInst>(U))
                        {
                            if (LI->getPointerOperand() != AI ||
                                !LI->use_empty())
                            {
                                AllUsersDead = false;
                                break;
                            }
                            continue;
                        }
                        AllUsersDead = false;
                        break;
                    }
                    if (AllUsersDead)
                    {
                        DeadAllocas.push_back(AI);
                    }
                }
            }
            for (AllocaInst* const AI : DeadAllocas)
            {
                SmallVector<Instruction*, 4> Users;
                for (User* const U : AI->users())
                {
                    Users.push_back(cast<Instruction>(U));
                }
                for (Instruction* const I : Users)
                {
                    I->eraseFromParent();
                }
                AI->eraseFromParent();
            }
        }
    }

    // Clean up trivial control flow left behind by ConvertModeMarkers.
    // When begin_mode/end_mode calls are stripped, they can leave chains
    // of unconditional branches through blocks with dead PHI nodes.
    // SimplifyCFG folds these away to avoid code bloat.
    void SimplifyCFGForFunctions(ArrayRef<Function*> Functions)
    {
        if (Functions.empty())
        {
            return;
        }

        PassBuilder PB;

        LoopAnalysisManager LAM;
        PB.registerLoopAnalyses(LAM);

        FunctionAnalysisManager FAM;
        PB.registerFunctionAnalyses(FAM);

        CGSCCAnalysisManager CGAM;
        PB.registerCGSCCAnalyses(CGAM);

        ModuleAnalysisManager MAM;
        PB.registerModuleAnalyses(MAM);

        PB.crossRegisterProxies(LAM, FAM, CGAM, MAM);

        FunctionPassManager FPM;
        if (auto Err = PB.parsePassPipeline(FPM, "simplifycfg"))
        {
            llvm::errs() << "AutoRTFM: failed to parse simplifycfg pass pipeline\n";
            return;
        }

        for (Function* F : Functions)
        {
            FPM.run(*F, FAM);
            EliminateUnreachableBlocks(*F);
        }
    }

    // Performs the following transformations, then runs further LLVM optimisation passes
    // on the simplified code:
    // * Replaces autortfm_is_closed() with a constant true/false per function.
    // * Converts autortfm_begin_mode / autortfm_end_mode markers to runtime calls or strips
    //   them (see ConvertModeMarkers()).
    // * Replaces autortfm_get_context_status() with autortfm_status_on_track in closed functions.
    // * Replaces autortfm_lookup_function() and function-pointer calls with direct calls to
    //   the closed function, if known.
    // * Inlines autortfm_open() calls directly to the open function.
    void PostProcessAutoRTFMCalls()
    {
        DenseSet<Function*> FunctionsToFurtherOptimize;

        // Lazily-populated skip sets for closed clones. Used to detect calls
        // inside inlined open regions that should NOT be constant-folded as if
        // they were in closed context. Shared across all intrinsic replacements.
        DenseMap<Function*, InstructionModeSet> SkipSets;

        // Returns true if the instruction is NOT in instrumented (closed) code.
        // For non-instrumented functions (not closed clones), all code is
        // uninstrumented. For closed clones, checks whether the instruction is
        // inside an inlined open/disabled region (from mode markers).
        auto IsUninstrumented = [&](Function* Parent, Instruction* I) -> bool
        {
            if (!IFM.IsInstrumentedClone(Parent))
            {
                return true;
            }
            auto [It, Inserted] = SkipSets.try_emplace(Parent);
            if (Inserted)
            {
                It->second = ComputeInstructionModes(
                    *Parent, M, autortfm_mode_enable,
                    {autortfm_mode_open, autortfm_mode_internal,
                     autortfm_mode_disable});
            }
            return It->second.Contains(I);
        };

        if (Function* const IsClosedF = M.getFunction(ImportedFunctions::Names::IsClosed))
        {
            SmallVector<CallBase*, 8> ToReplaceWithTrue;
            SmallVector<CallBase*, 8> ToReplaceWithFalse;

            for (CallBase* const CI : GetDirectCallers(*IsClosedF))
            {
                Function* const Parent = CI->getFunction();

                if (IsUninstrumented(Parent, CI))
                {
                    ToReplaceWithFalse.push_back(CI);
                }
                else
                {
                    ToReplaceWithTrue.push_back(CI);
                }

                FunctionsToFurtherOptimize.insert(Parent);
            }

            Constant* const True = Constant::getAllOnesValue(Ty.Int1);

            for (CallBase* const CI : ToReplaceWithTrue)
            {
                CI->replaceAllUsesWith(True);
                CI->eraseFromParent();
            }

            Constant* const False = Constant::getNullValue(Ty.Int1);

            for (CallBase* const CI : ToReplaceWithFalse)
            {
                CI->replaceAllUsesWith(False);
                CI->eraseFromParent();
            }
        }

        SmallVector<CallBase*, 8> ToInlines;
        DenseSet<Function*> FunctionsInliningInto;

        // This must be run after the processor for autortfm_is_closed, as that
        // relies on knowing the closed/open state of the function it is.
        if (Function* const OpenF = M.getFunction(ImportedFunctions::Names::Open))
        {
            SmallVector<Instruction*, 8> ToRemoves;

            for (CallBase* const Call : GetDirectCallers(*OpenF))
            {
                // Skip (don't inline) calls to open from closed code.
                if (IFM.IsInstrumentedClone(Call->getFunction()))
                {
                    continue;
                }

                Function* const LambdaF = dyn_cast<Function>(Call->getArgOperand(0));

                // Skip if we don't have an actual function for the lambda (it could
                // for instance be a pointer value instead).
                if (!LambdaF)
                {
                    continue;
                }

                Check(OpenF->getReturnType() == LambdaF->getReturnType());

                IRBuilder<> Builder(Call);
                CallBase* NewCall = nullptr;
                if (InvokeInst* Invoke = dyn_cast<InvokeInst>(Call))
                {
                    NewCall = Builder.CreateInvoke(LambdaF, Invoke->getNormalDest(), Invoke->getUnwindDest(), { Invoke->getArgOperand(1) });
                }
                else
                {
                    NewCall = Builder.CreateCall(LambdaF, Call->getArgOperand(1));
                }
                ForceFixupCall(NewCall);

                Call->replaceAllUsesWith(NewCall);

                // We only want to do the inlining if what we are calling is local
                // to the CU (likely a lambda). This is overwhelmingly likely the
                // case, but if we didn't check this then we could accidentally
                // cause code size bloat by always inlining symbols that are
                // preserved.
                if (!LambdaF->isDeclaration())
                {
                    // We cannot just inline the new call now (to fold away the
                    // lambda entirely) because there could be another open call
                    // within the body of the lambda which we would then miss.
                    // Instead remember to inline the new calls afterwards.
                    ToInlines.push_back(NewCall);

                    // Also remember that we are inlining into the parent of our new
                    // call, as we want to ensure ordering.
                    FunctionsInliningInto.insert(NewCall->getFunction());
                }

                // We cannot just remove the call now, as the user list would mess
                // up. The canonical way to deal with this is to just remember to
                // delete it afterwards.
                ToRemoves.push_back(Call);
            }

            // Need to remove the calls before we try inline things, otherwise we'll
            // accidentally clone a call that we'd then forget to delete!
            for (Instruction* const I : ToRemoves)
            {
                I->eraseFromParent();
            }

            ToRemoves.clear();
        }

        if (Function* const LookupF = M.getFunction(ImportedFunctions::Names::LookupFunction))
        {
            DenseMap<CallBase*, Function*> ToReplaceMap;

            for (CallBase* const CI : GetDirectCallers(*LookupF))
            {
                if (IFM.IsInstrumentedClone(CI->getFunction()))
                {
                    // if the lookup call is within an instrumented function, let's do the lookup now and
                    // hand back the instrumented pointer

                    // get the function being looked up...
                    Function* const OpenFunctionArg = dyn_cast<Function>(CI->getArgOperand(0));

                    if (OpenFunctionArg)
                    {
                        Function* const ClosedFunctionArg = IFM.MapOpenToClosed(OpenFunctionArg);

                        if (ClosedFunctionArg)
                        {
                            ToReplaceMap[CI] = ClosedFunctionArg;
                            FunctionsToFurtherOptimize.insert(CI->getFunction());
                        }
                    }
                }
                else
                {
                    // if the lookup is within an uninstrumented function, do we need to do anything?
                    continue;
                }
            }

            for (const auto& Pair : ToReplaceMap)
            {
                // replace!
                Pair.first->replaceAllUsesWith(Pair.second);
                Pair.first->eraseFromParent();
            }
        }

        while (true)
        {
            SmallVector<Function*, 8> Worklist;

            for (size_t Index = 0; Index < ToInlines.size();)
            {
                CallBase* const Call = ToInlines[Index];

                Function* const CalledF = Call->getCalledFunction();

                // Skip trying to inline calls to functions where we are still
                // to inline into that function (solves the case where
                // A -> B -> C could inline B -> A, and then miss inlining
                // C -> B later!).
                if (FunctionsInliningInto.contains(CalledF))
                {
                    Index++;
                    continue;
                }

                ToInlines[Index] = ToInlines.back();
                ToInlines.pop_back();

                Function* const Parent = Call->getFunction();

                InlineFunctionInfo Info;

                if (InlineFunction(*Call, Info).isSuccess())
                {
                    FunctionsToFurtherOptimize.insert(Parent);
                }

                // We add to the list the parent of our call, because as we are
                // inlining into it during this loop iteration, it means that
                // the next loop iteration can now consider the parent of our
                // call as a valid candidate for inlining (if we had a set of
                // nested open calls across functions).
                Worklist.push_back(Parent);
            }

            // Now for all the functions we have inlined into, update that we
            // are no longer due to inline into that function to let any callers
            // of the function proceed on the next loop iteration.
            for (Function* const F : Worklist)
            {
                FunctionsInliningInto.erase(F);
            }

            if (Worklist.empty())
            {
                break;
            }
        }

        // This must be run after the autortfm_open processing and then inlining
        // above, because we can benefit from open functions being folded into
        // closed parents, thus helping us deduce the constant nature of this
        // builtin.

        if (Function* const IsContextStatusF = M.getFunction(ImportedFunctions::Names::IsContextStatus))
        {
            SmallVector<CallBase*, 8> ToReplace;

            for (CallBase* const CI : GetDirectCallers(*IsContextStatusF))
            {
                Function* const Parent = CI->getFunction();

                // Skip calls in uninstrumented code (open functions and inlined
                // open regions in closed clones) -- context status depends on
                // runtime state. Also skip calls with unexpected argument count.
                if (IsUninstrumented(Parent, CI) || CI->arg_size() != 1)
                {
                    continue;
                }

                // We can only constant fold autortfm_is_context_status(autortfm_status_on_track)
                // into true.
                if (auto *Constant = dyn_cast_or_null<ConstantInt>(CI->getOperand(0));
                    !Constant || !Constant->equalsInt(autortfm_status_on_track))
                {
                    continue;
                }

                ToReplace.push_back(CI);
                FunctionsToFurtherOptimize.insert(Parent);
            }

            Constant* const True = Constant::getAllOnesValue(Ty.Int1);

            for (CallBase* const CI : ToReplace)
            {
                CI->replaceAllUsesWith(True);
                CI->eraseFromParent();
            }
        }

        if (Function* const GetContextStatusF = M.getFunction(ImportedFunctions::Names::GetContextStatus))
        {
            SmallVector<CallBase*, 8> ToReplace;

            for (CallBase* const CI : GetDirectCallers(*GetContextStatusF))
            {
                Function* const Parent = CI->getFunction();

                // Skip calls in uninstrumented code (open functions and inlined
                // open regions in closed clones) -- context status depends on
                // runtime state.
                if (IsUninstrumented(Parent, CI))
                {
                    continue;
                }

                ToReplace.push_back(CI);
                FunctionsToFurtherOptimize.insert(Parent);
            }

            Constant* const OnTrack = ConstantInt::get(Ty.Int32, autortfm_status_on_track);

            for (CallBase* const CI : ToReplace)
            {
                CI->replaceAllUsesWith(OnTrack);
                CI->eraseFromParent();
            }
        }

        for (Function* const F : FunctionsToFurtherOptimize)
        {
            // First check whether F is an open function and dead, and if so we
            // can remove it instead.
            if (!IFM.IsInstrumentedClone(F) &&
                F->user_empty() &&
                (F->hasPrivateLinkage() || F->hasInternalLinkage()))
            {
                // Remove the now-dead open function from the module and our
                // bookkeeping, so we don't try to AutoRTFM-register a function
                // we just erased.
                DeleteFunction(*F);
                continue;
            }

            // We want to run some subset of the pass manager here just to give us
            // a post RTFMification cleanup of the code for performance reasons.
            PassBuilder PB;

            LoopAnalysisManager LAM;
            PB.registerLoopAnalyses(LAM);

            FunctionAnalysisManager FAM;
            PB.registerFunctionAnalyses(FAM);

            CGSCCAnalysisManager CGAM;
            PB.registerCGSCCAnalyses(CGAM);

            ModuleAnalysisManager MAM;
            PB.registerModuleAnalyses(MAM);

            PB.crossRegisterProxies(LAM, FAM, CGAM, MAM);

            FunctionPassManager FPM = PB.buildFunctionSimplificationPipeline(
                OptimizationLevel::O1,
                ThinOrFullLTOPhase::None);

            FPM.run(*F, FAM);

			EliminateUnreachableBlocks(*F);
        }
    }

    // Removes any unused function and var prototypes
    void RemoveUnusedFunctionAndVarPrototypes()
    {
        // Erase dead function prototypes.
        for (Function &F : llvm::make_early_inc_range(M))
        {
            // Function must be a prototype and unused.
            if (F.isDeclaration() && F.use_empty())
            {
                DeleteFunction(F);
            }
        }
        // Erase dead global var prototypes.
        for (GlobalVariable &GV : llvm::make_early_inc_range(M.globals()))
        {
            // Global must be a prototype and unused.
            if (GV.isDeclaration() && GV.use_empty())
            {
                GV.eraseFromParent();
            }
        }
    }

    // ASan's use-after-return support moves address-taken locals to a heap
    // "fake stack", but the AutoRTFM runtime needs them on the thread stack
    // (it tracks per-transaction stack ranges, and FContext::Transact asserts
    // this). ASan skips the fake stack for functions containing inline asm
    // (FunctionStackPoisoner: `DoStackMalloc &= !HasInlineAsm`), which the
    // ICF-defeat asm used to provide. Where that asm is no longer emitted,
    // insert an empty asm instead: it emits no code and is identical in every
    // function, so linker ICF still folds as intended. Instrumented clones
    // never had the defeat asm, so they keep using the fake stack.
    // (#jira SOL-9807).
    void SuppressAsanFakeStack(Function& F)
    {
        if (!F.hasFnAttribute(Attribute::SanitizeAddress))
        {
            return;
        }

        FunctionType* const FTy = FunctionType::get(Ty.Void, /*isVarArg=*/false);
        InlineAsm* const IA = InlineAsm::get(FTy, "", "", /*hasSideEffects=*/true);
        IRBuilder<> Builder(&*F.getEntryBlock().getFirstNonPHIOrDbgOrLifetime());
        Builder.CreateCall(FTy, IA);
    }

    // Identical Code Folding (ICF) can mess with the open -> closed mapping of functions
    // because we could have two identical open functions that map to two different closed
    // ones, and ICF would then fold the open ones together and wrongly map both to one of
    // the closed functions.
    void DefeatTheDreadedICF()
    {
        // Apply the Identical Code Folding (ICF) beater to certain uninstrumented functions:
        //
        // We have some situations where we have functions (particularly in the
        // AutoRTFM runtime) where we implement a custom transactional variant
        // in C++.
        //
        // For example:
        //     extern "C" UE_AUTORTFM_AUTORTFM("RTFM_autortfm_on_abort")
        //     void autortfm_on_abort(void (*Work)(void*), void* Arg) { }
        //
        // This is used to register an on-abort handler. The default implementation
        // is a no-op, so that non-transactional code does nothing if it calls this.
        // But if transactional code calls it, we have a separate implementation
        // (RTFM_autortfm_on_abort) that calls into the runtime and registers
        // the handler.
        //
        // This asymmetry can interact in a bad way with the optimizer. Consider
        // these two AutoRTFM runtime functions:
        //
        //     extern "C" UE_AUTORTFM_AUTORTFM("RTFM_autortfm_on_abort")
        //     void autortfm_on_abort(void (*Work)(void*), void* Arg) { }
        //
        //     UE_AUTORTFM_AUTORTFM("RTFM_OnAbort")
        //     void OnAbort(TFunction<void()> && Work) { }
        //
        // Note that both of these functions have an empty body, so the uninstrumented
        // versions both compile down to a function with a single 'ret' in the body.
        // The linker will happily deduplicate these functions, and that's when it
        // causes trouble for us. At runtime, we may call autortfm_lookup_function
        // to translate an uninstrumented function pointer to an instrumented one.
        // In the case above, we want to translate:
        //     autortfm_on_abort --> RTFM_autortfm_on_abort
        //     OnAbort           --> RTFM_OnAbort
        //
        // However, after the linker deduplicates these uninstrumented functions,
        // their function pointers collapse to be the same value. So there is no way
        // for us to correctly do this lookup at runtime since the uninstrumented
        // functions are indistinguishable.
        //
        // That's where the code below comes in handy. It looks for functions that
        // are defined with the UE_AUTORTFM_AUTORTFM attribute (which redirects the
        // transactional variant to a specific implementation, rather than running
        // our usual instrumentation) and inserts a unique "no-op" at the top of the
        // function body, ensuring that the function body is unique and cannot
        // deduplicate with any other function.

        // Consider every function that's in the module
        for (Function& F : M.functions())
        {
            if (F.isDeclaration())
            {
                continue;
            }

            // Instrumented clones already have unique instrumented bodies, and
            // the synthesized lookup wrappers were explicitly flagged; neither
            // should be folded away by ICF.
            if (IFM.IsInstrumentedClone(&F) || SkipICFDefeating.contains(&F))
            {
                continue;
            }

            // No closed mapping: folding is harmless, lookups miss either way.
            Function* const ClosedF = IFM.MapOpenToClosed(&F);
            if (ClosedF == nullptr)
            {
                SuppressAsanFakeStack(F);
                continue;
            }

            // The magic prefix references the closed variant, so two opens can
            // only fold if their closed variants also fold - the mapping stays
            // correct. The unique asm is only needed when a closed mapping has
            // no such tie: -autortfm-no-magic-prefix modules and functions
            // whose prefix data was already taken.
            if (PrefixTiedToClosed.contains(&F))
            {
                SuppressAsanFakeStack(F);
                continue;
            }

            // To defeat the dreaded Identical Code Folding (ICF) logic in the
            // linker, we inject a 'fun' unique ASM sequence at the start of the
            // function, using a hash of the function name to create a unique
            // constant to keep ICF at bay.
            FunctionType* const FTy = FunctionType::get(Ty.Void, Ty.Int32, false);

            using WorkType = std::tuple<const char*, const char*, size_t>;
            SmallVector<WorkType> Worklist;

            // Use a fibonacci hash to reduce the 64-bit hash to 32-bit.
            const uint32_t Fibonacci = static_cast<uint32_t>((std::hash<std::string>{}(F.getName().str()) * 0x9E3779B97F4A7C15) >> 32);

            if (Triple(M.getTargetTriple()).isX86())
            {
                // X64: mov a 32b immediate to the 32b register EAX.
                //      This zeroes the upper 32b of RAX to ensure no
                //      unintentional data dependencies.
                const char* AsmString = "mov $0, %eax";
                const char* ConstraintsString = "i,~{rax},~{dirflag},~{fpsr},~{flags}";
                Worklist.push_back(std::make_tuple(AsmString, ConstraintsString, Fibonacci));
            }
            else if (Triple(M.getTargetTriple()).isAArch64())
            {
                // AARCH64: move a 32b immediate into 32b x9, 16b at a time
                //          the first mov is a 'movz' to zero the upper 16b
                //          to eliminate any possible data dependencies. The
                //          second is a 'movk lsl16' which is 'move with
                //          keep and shift left 16' which keeps the lower 16b
                //          intact
                const char* ConstraintsString = "i,~{x9}";
                Worklist.push_back(std::make_tuple("movz x9, $0", ConstraintsString, Fibonacci & 0xffff));
                Worklist.push_back(std::make_tuple("movk x9, $0, lsl 16", ConstraintsString, Fibonacci >> 16));
            }
            else
            {
                llvm_unreachable("Unhandled target platform!");
            }

            IRBuilder<> Builder(&*F.getEntryBlock().getFirstNonPHIOrDbgOrLifetime());

            for (const WorkType& Work : Worklist)
            {
                const char* AsmString = std::get<0>(Work);
                const char* ConstraintsString = std::get<1>(Work);
                const size_t Hash = std::get<2>(Work);

                Value* const IA = InlineAsm::get(FTy, AsmString, ConstraintsString, true);
                Builder.CreateCall(FTy, IA, ConstantInt::get(Ty.Int32, Hash), "");
            }
        }
    }

    // Inject a global constructor that'll:
    // - perform an ABI check between the compiler and runtime to ensure they match
    // - register any open -> closed functions in the function lookup map
    void InjectConstructor()
    {
        Function* const ABIFunc = Function::Create(
            FunctionType::get(Ty.Void, /*isVarArg=*/false),
            GlobalValue::LinkOnceODRLinkage,
            M.getDataLayout().getProgramAddressSpace(),
            AutoRTFMPrefix + std::string("$abi"), &M);

        ABIFunc->setCallingConv(AccessCC);

        ABIFunc->addFnAttr(Attribute::MinSize);

        MakeComdat(ABIFunc);

        {
            IRBuilder<> Builder(BasicBlock::Create(C, "", ABIFunc));

            StructType* const FConstantsType = StructType::get(Ty.Int32, Ty.Int32, Ty.Int32);

            Value* const RuntimeConstants = Builder.CreateAlloca(FConstantsType);

            unsigned Next = 0;
            Builder.CreateStore(ConstantInt::get(Ty.Int32, ::AutoRTFM::Constants::Major), Builder.CreateStructGEP(FConstantsType, RuntimeConstants, Next++));
            Builder.CreateStore(ConstantInt::get(Ty.Int32, ::AutoRTFM::Constants::Minor), Builder.CreateStructGEP(FConstantsType, RuntimeConstants, Next++));
            Builder.CreateStore(ConstantInt::get(Ty.Int32, ::AutoRTFM::Constants::Patch), Builder.CreateStructGEP(FConstantsType, RuntimeConstants, Next++));

            const uint64_t StructSize = M.getDataLayout().getStructLayout(FConstantsType)->getSizeInBytes();

            CallInst* const CI = Builder.CreateCall(Import.CheckABI(), { Builder.CreateBitCast(RuntimeConstants, Ty.Ptr), ConstantInt::get(Ty.IntPtr, StructSize) });
            ForceFixupCall(CI);

            Builder.CreateRetVoid();
        }

        // Create a global constructor that'll:
        // - register all the AutoRTFM redirects
        // - register the ABI checking function
        Function* const Ctor = Function::Create(
            FunctionType::get(Ty.Void, /*isVarArg=*/false),
            GlobalValue::InternalLinkage,
            M.getDataLayout().getProgramAddressSpace(),
            AutoRTFMPrefix + std::string("$ctor"), &M);

        Ctor->setUWTableKind(UWTableKind::Default);
        Ctor->addFnAttr(Attribute::MinSize);
#if LLVM_VERSION_MAJOR >= 19 && LLVM_VERSION_MAJOR < 21
        Ctor->setIsNewDbgInfoFormat(M.IsNewDbgInfoFormat);
#endif

        IRBuilder<> Builder(BasicBlock::Create(C, "", Ctor));

        ForceFixupCall(Builder.CreateCall(ABIFunc));

        // Register the open -> closed functions that require global mapping.
        // This is skipped for Windows, as the combination of prefix data and
        // custom linker Comdat::Any handling means that the runtime can
        // map all AutoRTFM-enabled open functions to their closed variant.
        if (!bIsTargetWindows)
        {
            SmallVector<OpenClosedFnPair, 32> GlobalRegisterMappings;

            for (Function& OpenFn : M.functions())
            {
                if (!OpenSkipsGlobalRegister.contains(&OpenFn))
                {
                    if (Function* const ClosedFn = IFM.MapOpenToClosed(&OpenFn))
                    {
                        GlobalRegisterMappings.push_back(OpenClosedFnPair{ &OpenFn, ClosedFn });
                    }
                }
            }

            for (GlobalAlias& Alias : M.aliases())
            {
                Function* const OpenFn = dyn_cast<Function>(Alias.getAliasee());

                if (!OpenFn)
                {
                    continue;
                }

                if (Function* const ClosedFn = IFM.MapOpenToClosed(OpenFn))
                {
                    GlobalRegisterMappings.push_back(OpenClosedFnPair{ &Alias, ClosedFn });
                }
            }

            if (!GlobalRegisterMappings.empty())
            {
                GlobalValue* Table = CreateOpenToClosedFunctionTable(GlobalRegisterMappings, "autortfm_open_to_closed_table");
                ForceFixupCall(Builder.CreateCall(Import.Register(), { Table }));
            }
        }

        Builder.CreateRetVoid();

        Ctor->setSection(
            Triple(M.getTargetTriple()).getObjectFormat() == Triple::MachO
            ? "__TEXT,__StaticInit,regular,pure_instructions"
            : ".text.startup");
        appendToGlobalCtors(M, Ctor, 0);
    }

    // Returns a global variable holding a populated autortfm_function_table.
    // This is non-constant so that the linked list of tables can be formed at
    // static initialization time without heap allocations, by chaining together
    // the table's Prev & Next pointers.
    GlobalVariable* CreateOpenToClosedFunctionTable(const SmallVectorImpl<OpenClosedFnPair>& Functions, StringRef Name)
    {
        GlobalVariable* Mappings = CreateOpenToClosedFunctionTableMappings(Functions);
        if (!Mappings)
        {
            return nullptr;
        }

        SmallVector<Constant*, 4> Members
        {
            Mappings,
            ConstantPointerNull::get(Ty.Ptr),
            ConstantPointerNull::get(Ty.Ptr),
        };

        Constant* Initializer = ConstantStruct::get(OpenToClosedTableType, Members);
        
        return new GlobalVariable(
                    /* Module */ M, 
                    /* Type */ OpenToClosedTableType,
                    /* isConstant */ false,
                    /* Linkage */ GlobalValue::PrivateLinkage,
                    /* Initializer */ Initializer,
                    /* Name */ Name);
    }

    // Returns a global constant variable holding a contiguous, null-terminated
    // array of the open to closed function pointer pairs in Functions.
    // Example:
    //   struct autortfm_open_to_closed_mapping
    //   {
    //       void* Open;
    //       void* Closed;
    //   };
    //   static autortfm_open_to_closed_mapping* autortfm_open_to_closed_mappings[] = {
    //       {OpenFnA, ClosedFnA},
    //       {OpenFnB, ClosedFnB},
    //       ...
    //       {OpenFnZ, ClosedFnZ},
    //       {nullptr, nullptr},
    //   };

    GlobalVariable* CreateOpenToClosedFunctionTableMappings(const SmallVectorImpl<OpenClosedFnPair>& Functions)
    {
        SmallVector<Constant*, 32> Data;
        for (const OpenClosedFnPair& Fns : Functions)
        {
            Data.push_back(Fns.Open);
            Data.push_back(Fns.Closed);
        }

        // Add the terminator.
        Data.push_back(ConstantPointerNull::get(Ty.Ptr));
        Data.push_back(ConstantPointerNull::get(Ty.Ptr));

        Constant* Table = ConstantArray::get(ArrayType::get(Ty.Ptr, Data.size()), Data);

        return new GlobalVariable(
                    /* Module */ M, 
                    /* Type */ Table->getType(),
                    /* isConstant */ true,
                    /* Linkage */ GlobalValue::PrivateLinkage,
                    /* Initializer */ Table,
                    /* Name */ "autortfm_open_to_closed_mappings");
    }

    void FixDeclaration(Function& F)
    {
        // This fixes the fact that llvm will add declarations of dllimport functions without using dllimport.

        if (!bIsTargetWindows)
        {
            return;
        }

        if (F.getName() == "puts")
        {
            F.setDLLStorageClass(GlobalValue::DLLImportStorageClass);
        }
    }

    FunctionType* NewFunctionType(FunctionType* FTy)
    {
        SmallVector<Type*, 8> ArgTypes;

        for (Type* ArgType : FTy->params())
        {
            ArgTypes.push_back(ArgType);
        }

        return FunctionType::get(FTy->getReturnType(), ArgTypes, FTy->isVarArg());
    }

    // Decide whether Open can skip the global open->closed registration table
    // (consumed on the non-Windows path in InjectConstructor). MUST run while
    // Open's users and prefix data are still in their pre-instrumentation state
    // i.e. during CloneFunctions, before bodies are cloned and before
    // ApplyMagicConstant adds prefix data, because it inspects both.
    void TrySkipGlobalRegister(Function* const Open)
    {
        // First check that we can use magic prefixes and that the function
        // doesn't already have prefix data - in theory some other random LLVM
        // pass could be trying to use the same mechanism as us!
        if (!NoMagicPrefixOpt && !Open->hasPrefixData())
        {
            // Weak functions can be compiled in modules that have AutoRTFM
            // enabled, and those without. And during linking only one of the
            // definitions survives. Thus it is not safe to skip doing the
            // register. We can only skip this for symbols that are internal
            // to the linkage unit - the linker will mess up our prefix data
            // for shared objects in particular (#jira SOL-9010).
            if (!Open->isWeakForLinker() && Open->isDSOLocal())
            {
                OpenSkipsGlobalRegister.insert(Open);
                return;
            }
        }

        // Otherwise lets go through the users of the function, if they are all
        // calls then we don't need the global register either (it isn't being
        // used as a vfunc / func pointer). We can skip doing the register for
        // private and internal linkage symbols because we know that they are
        // only for our module, and so if we aren't taking their addresses then
        // we cannot need to do the lookup.
        if (Open->hasPrivateLinkage() || Open->hasInternalLinkage())
        {
            for (User* const U : Open->users())
            {
                CallBase* const Call = dyn_cast<CallBase>(U);

                // If we don't have a call, bail cause the address might be taken.
                if (!Call)
                {
                    return;
                }

                // If we have a call where the called function isn't us, it means
                // the address of our function is being taken so bail.
                if (Call->getCalledFunction() != Open)
                {
                    return;
                }

                // Keep going through the users...
            }

            OpenSkipsGlobalRegister.insert(Open);
            return;
        }
    }

    // Deletes F from the module and scrubs it from our per-function bookkeeping
    // (the open<->closed map and the register-skip set), so a later step can't
    // register or otherwise reference a function we just erased.
    void DeleteFunction(Function& F)
    {
        IFM.EraseFunction(&F);
        OpenSkipsGlobalRegister.erase(&F);
        F.eraseFromParent();
    }

    // Clears out any big data items in the pass.
    void Reset()
    {
        IFM.Clear();
        OpenSkipsGlobalRegister.clear();
        SkipICFDefeating.clear();
        PrefixTiedToClosed.clear();
        DeferredCallsToProcess.clear();
        Import.Clear();
	}

    Module& M;
    function_ref<TargetLibraryInfo& (Function&)> GetTLI;
    LLVMContext& C;
    const DataLayout& DL;
    std::shared_ptr<FExternalMappings> ExternalMappings;
    BasicTypes Ty{M};
    ImportedFunctions Import{M};
    InstrumentedFunctionMap IFM{VerifyOpt};

    // Open functions that can skip the global open->closed registration table
    // (see TrySkipGlobalRegister / InjectConstructor).
    DenseSet<Function*> OpenSkipsGlobalRegister;

    // Synthesized lookup wrappers (created during deferred-call processing) that
    // must not be folded by linker ICF. Orthogonal to the open<->closed map.
    DenseSet<Function*> SkipICFDefeating;

    // Open functions whose magic prefix references their closed variant, so
    // they don't need the unique-asm ICF defeat (see DefeatTheDreadedICF).
    DenseSet<Function*> PrefixTiedToClosed;

    const bool AutoRTFMEnabled;
    const bool SanitizerEnabled;

    const bool bIsTargetWindows = Triple(M.getTargetTriple()).isOSWindows();

    StructType* OpenToClosedTableType;

    SmallVector<CallBase*, 32> DeferredCallsToProcess;
    DenseMap<Function*, DenseMap<Value*, SmallVector<Instruction*, 8>>> LookupCallsMap;

    const CallingConv::ID AccessCC = CallingConv::PreserveMost;
};

} // anonymous namespace

PreservedAnalyses EarlyPass::run(Module& M, ModuleAnalysisManager& MAM)
{
    bool const Sanitizer = SanitizerEnabled || ForceSanitizerEnabledOpt;
    AutoRTFMEarlyPassImpl Impl(M, ExternalMappings, AutoRTFMEnabled, CXXExceptions, Sanitizer);
    Impl.Run();
    return PreservedAnalyses::none();
}

PreservedAnalyses InstrumentationPass::run(Module& M, ModuleAnalysisManager& MAM)
{
    FunctionAnalysisManager& FAM = MAM.getResult<FunctionAnalysisManagerModuleProxy>(M).getManager();
    auto GetTLI = [&FAM](Function& F) -> TargetLibraryInfo&
    {
        return FAM.getResult<TargetLibraryAnalysis>(F);
    };

    bool const Sanitizer = SanitizerEnabled || ForceSanitizerEnabledOpt;
    AutoRTFMInstrumentationPassImpl Impl(M, GetTLI, ExternalMappings, AutoRTFMEnabled, Sanitizer);
    Impl.Run();
    return PreservedAnalyses::none();
}

#if ENABLE_DEBUG
#pragma clang optimize on
#endif

} // namespace llvm::AutoRTFM
