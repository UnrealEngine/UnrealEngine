// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OpenSanitizerVisitor.h"

#include "ForceFixupCall.h"
#include "Utils.h"

#include "AutoRTFM/Constants.h"

#include "llvm/ADT/PostOrderIterator.h"
#include "llvm/Analysis/MemoryBuiltins.h"
#include "llvm/Analysis/ValueTracking.h"
#include "llvm/IR/CFG.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/EHPersonalities.h"
#include "llvm/IR/InlineAsm.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/IntrinsicsAArch64.h"
#include "llvm/IR/IntrinsicsX86.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/Module.h"

#define Check(Condition) if (LLVM_UNLIKELY(bChecksEnabled) && LLVM_UNLIKELY(!(Condition))) { llvm::errs() << __FILE__ << ":" << __LINE__ << ": Check '" << #Condition << "' failed!\n"; llvm::errs().flush(); abort(); }

namespace llvm::AutoRTFM
{

OpenSanitizerVisitor::OpenSanitizerVisitor(
		Module& M,
		ImportedFunctions& Import,
		GetTLIFn GetTLI,
		bool bChecksEnabled)
	: Import{Import}
	, GetTLI{GetTLI}
	, bChecksEnabled(bChecksEnabled)
	, M{M}
	, C{M.getContext()}
	, DL{M.getDataLayout()}
{
}

SmallVector<OperandBundleDef, 1> OpenSanitizerVisitor::GetFuncletBundle(Instruction& I)
{
	SmallVector<OperandBundleDef, 1> Bundles;
	auto It = BlockColors.find(I.getParent());
	if (It != BlockColors.end())
	{
		for (BasicBlock* Color : It->second)
		{
			if (auto* Pad = dyn_cast<FuncletPadInst>(&*Color->getFirstNonPHIIt()))
			{
				Bundles.emplace_back("funclet", Pad);
				break;
			}
		}
	}
	return Bundles;
}

void OpenSanitizerVisitor::Visit(Function& F, autortfm_mode BaseMode)
{
	InstructionsToInstrument = ComputeInstructionModes(
	    F, M, BaseMode,
	    {autortfm_mode_open, autortfm_mode_disable});

	// Build InnermostBracket / SanitizerDisables / BracketPairs and
	// pre-mark UsedBrackets for any non-no_sanitize call or candidate
	// store/atomic seen inside a bracket. After this, the visitor walk
	// only needs to mark brackets via the InnermostBracket map and
	// dispatch instrumentation outside brackets.
	PrepareBrackets(F);

	if (!InstructionsToInstrument.Empty())
	{
		if (F.hasPersonalityFn())
		{
			BlockColors = colorEHFunclets(F);
		}
		visit(F);
		BlockColors.clear();
	}

	EraseUnusedBrackets();

	InstructionsToInstrument = {};
	InnermostBracket.clear();
	SanitizerDisables.clear();
	BracketPairs.clear();
	UsedBrackets.clear();
}

void OpenSanitizerVisitor::PrepareBrackets(Function& F)
{
	Function* const DisableF = M.getFunction(ImportedFunctions::Names::DisableSanitizer);
	if (!DisableF)
	{
		return;
	}

	// Cheap pre-check: any disable_sanitizer call in F at all?
	bool HasAny = false;
	for (User* const U : DisableF->users())
	{
		if (auto* CB = dyn_cast<CallBase>(U))
		{
			if (CB->getCalledFunction() == DisableF && CB->getFunction() == &F)
			{
				HasAny = true;
				break;
			}
		}
	}
	if (!HasAny)
	{
		return;
	}

	Function* const EnableF = M.getFunction(ImportedFunctions::Names::EnableSanitizer);

	// Walk basic blocks in reverse post-order, tracking the per-BB
	// entry stack of innermost-first disable_sanitizer calls. The
	// stack model assumes structurally-paired brackets: each
	// disable_sanitizer pushes, each enable_sanitizer pops. This
	// holds for the brackets EmitSanitizerCalls() emits (entry +
	// matching exit-terminator pairs) and for inlined copies. The
	// optimizer's tail-merging may collapse multiple enable calls
	// into one whose handle argument is a phi over several
	// disable_sanitizer values; in that case the strict 1:1 pairing
	// breaks down. We catch this below by checking each disable's
	// handle uses, and conservatively pin the bracket as live so
	// EraseUnusedBrackets does not produce dangling enables.
	DenseMap<const BasicBlock*, SmallVector<CallBase*, 4>> EntryStacks;
	EntryStacks.try_emplace(&F.getEntryBlock(), SmallVector<CallBase*, 4>{});

	ReversePostOrderTraversal<Function*> RPOT(&F);
	for (BasicBlock* BB : RPOT)
	{
		auto It = EntryStacks.find(BB);
		if (It == EntryStacks.end())
		{
			continue;
		}
		SmallVector<CallBase*, 4> Stack = It->second;

		for (Instruction& I : *BB)
		{
			// Record bracket containment for any instruction whose
			// stack-on-entry is non-empty. This includes the
			// enable_sanitizer call itself (it is the last instruction
			// inside its bracket); the disable_sanitizer call is
			// recorded only if it sits inside an outer bracket.
			if (!Stack.empty())
			{
				InnermostBracket[&I] = Stack.back();
			}

			if (auto* const CB = dyn_cast<CallBase>(&I))
			{
				Function* const Direct = CB->getCalledFunction();
				if (Direct == DisableF)
				{
					SanitizerDisables.push_back(CB);
					Stack.push_back(CB);
					continue;
				}
				if (EnableF && Direct == EnableF)
				{
					if (!Stack.empty())
					{
						BracketPairs.emplace_back(Stack.back(), CB);
						Stack.pop_back();
					}
					continue;
				}

				// Non-bracket call. The bracket exists at runtime to
				// turn dynamically-executed autortfm_sanitizer_open_write
				// calls into no-ops. A call inside the bracket only
				// requires that suspension if the callee body might
				// dynamically execute autortfm_sanitizer_open_write
				// calls that we did not statically suppress here.
				//
				//   - Intrinsic calls (memcpy/memset, atomic
				//     intrinsics, masked stores, etc.) lower to
				//     hardware instructions or libc functions; their
				//     runtime execution does not contain
				//     autortfm_sanitizer_open_write. The visitor
				//     handles their static instrumentation directly,
				//     and that is suppressed when they sit inside a
				//     bracket (see visit(Instruction&)).
				//   - Calls to AutoRTFMNoSanitize callees carry their
				//     own EmitSanitizerCalls bracket around their
				//     body, so dynamic suspension is already handled
				//     by the callee. The outer bracket adds no
				//     behavior.
				//   - Calls to internal-mode callees do not carry
				//     brackets (EmitSanitizerCalls skips internal-mode
				//     bodies; see its comment for the rationale), but
				//     their bodies are visited with BaseMode=internal
				//     so they emit no autortfm_sanitizer_open_write
				//     calls in the first place. The outer bracket
				//     therefore has nothing to suspend at runtime for
				//     these calls.
				//   - Anything else (direct non-no_sanitize /
				//     non-internal callee, or indirect call with
				//     unknown callee): the body may execute
				//     autortfm_sanitizer_open_write, so we must keep
				//     the bracket to suspend at runtime.
				//
				// Only the innermost active disable is marked used so
				// that outer brackets whose interior is fully covered
				// by a nested inner bracket get elided as redundant.
				if (!Stack.empty() && CB->getIntrinsicID() == Intrinsic::not_intrinsic)
				{
					Function* const Callee = GetCalledFunctionThroughAliases(CB);
					if (!Callee
					    || (!HasNoSanitize(*Callee)
					        && GetStampedMode(*Callee) != autortfm_mode_internal))
					{
						UsedBrackets.insert(Stack.back());
					}
				}
			}
		}

		for (BasicBlock* Succ : successors(BB))
		{
			EntryStacks.try_emplace(Succ, Stack);
		}
	}

	// Defensive check: the stack-based pairing above assumes each
	// disable_sanitizer's handle is consumed exactly once, by a direct
	// enable_sanitizer call on the same path. Any other use pattern
	// (a phi over several handle producers, the handle stored to
	// memory, an enable_sanitizer that closes a different disable on
	// some control-flow path, etc.) means the BracketPairs we built
	// may not cover every (disable, enable) edge. If we erased such a
	// disable, RAUW-with-undef would leak undef into a phi or live
	// enable_sanitizer call, breaking the runtime depth counter. Pin
	// the bracket as live whenever the handle has any non-direct-
	// enable use.
	for (CallBase* const D : SanitizerDisables)
	{
		if (UsedBrackets.count(D))
		{
			continue;
		}
		bool HandleEscapes = false;
		for (User* const U : D->users())
		{
			auto* const UseCB = dyn_cast<CallBase>(U);
			if (!UseCB
			    || UseCB->getCalledFunction() != EnableF
			    || UseCB->arg_size() < 1
			    || UseCB->getArgOperand(0) != D)
			{
				HandleEscapes = true;
				break;
			}
		}
		if (HandleEscapes)
		{
			UsedBrackets.insert(D);
		}
	}

	// Same idea, the other direction: an enable_sanitizer whose
	// handle argument is not a direct disable_sanitizer call
	// (typically a phi over several handles after tail-merging) does
	// not appear in BracketPairs, so EraseUnusedBrackets cannot pair
	// it with any disable. Pin every disable that feeds such an
	// enable as live.
	if (EnableF)
	{
		for (User* const U : EnableF->users())
		{
			auto* const E = dyn_cast<CallBase>(U);
			if (!E || E->getCalledFunction() != EnableF || E->getFunction() != &F)
			{
				continue;
			}
			if (E->arg_size() < 1)
			{
				continue;
			}
			Value* const Handle = E->getArgOperand(0);
			if (auto* const D = dyn_cast<CallBase>(Handle))
			{
				if (D->getCalledFunction() == DisableF)
				{
					continue; // direct, structural pair
				}
			}
			// Indirect handle (phi, select, load, undef, ...). Pin
			// every disable that feeds into it.
			SmallVector<Value*, 4> Worklist{Handle};
			DenseSet<Value*> Seen;
			while (!Worklist.empty())
			{
				Value* const V = Worklist.pop_back_val();
				if (!Seen.insert(V).second)
				{
					continue;
				}
				if (auto* const D = dyn_cast<CallBase>(V))
				{
					if (D->getCalledFunction() == DisableF)
					{
						UsedBrackets.insert(D);
					}
					continue;
				}
				if (auto* const Phi = dyn_cast<PHINode>(V))
				{
					for (Value* const In : Phi->incoming_values())
					{
						Worklist.push_back(In);
					}
					continue;
				}
				if (auto* const Sel = dyn_cast<SelectInst>(V))
				{
					Worklist.push_back(Sel->getTrueValue());
					Worklist.push_back(Sel->getFalseValue());
					continue;
				}
				// Anything else (load, bitcast, undef, etc.) — be
				// conservative: pin every disable in the function.
				for (CallBase* const D : SanitizerDisables)
				{
					UsedBrackets.insert(D);
				}
				break;
			}
		}
	}
}

void OpenSanitizerVisitor::EraseUnusedBrackets()
{
	if (SanitizerDisables.empty())
	{
		return;
	}

	SmallVector<CallBase*, 16> ToErase;
	for (CallBase* D : SanitizerDisables)
	{
		if (!UsedBrackets.count(D))
		{
			ToErase.push_back(D);
		}
	}
	for (auto& Pair : BracketPairs)
	{
		if (!UsedBrackets.count(Pair.first))
		{
			ToErase.push_back(Pair.second);
		}
	}
	for (CallBase* CB : ToErase)
	{
		if (!CB->getType()->isVoidTy())
		{
			CB->replaceAllUsesWith(UndefValue::get(CB->getType()));
		}
	}
	for (CallBase* CB : ToErase)
	{
		CB->eraseFromParent();
	}
}

// We need to forward these to the base class (our actual override of the BB
// visitor stops these looking available to the compiler otherwise).
void OpenSanitizerVisitor::visit(Module& M)
{
	InstVisitor<OpenSanitizerVisitor>::visit(M);
}

void OpenSanitizerVisitor::visit(Function& F)
{
	InstVisitor<OpenSanitizerVisitor>::visit(F);
}

void OpenSanitizerVisitor::visit(Instruction& I)
{
	// Suppress instrumentation when I is inside a sanitizer-suspended
	// region: PrepareBrackets has already pre-marked the enclosing
	// disable as "used" if I is a candidate write at a sanitizer-relevant
	// mode, so no further bookkeeping is needed here.
	if (InstructionsToInstrument.Contains(&I) && !InnermostBracket.count(&I))
	{
		InstVisitor<OpenSanitizerVisitor>::visit(I);
	}
}

// We need to overload this variant because we need to be able to skip
// visiting certain basic blocks that are to be left open!
void OpenSanitizerVisitor::visit(BasicBlock& BB)
{
	InstVisitor<OpenSanitizerVisitor>::visit(BB);
}

void OpenSanitizerVisitor::emitWriteCall(Instruction& StoreInst, Value* Pointer, uint64_t Size)
{
	IRBuilder<> Builder(&StoreInst);
	emitWriteCall(StoreInst, Pointer, Builder.getIntN(Ty.IntPtr->getBitWidth(), Size));
}

void OpenSanitizerVisitor::emitWriteCall(Instruction& StoreInst, Value* Pointer, Value* Size)
{
	if (dyn_cast<PointerType>(Pointer->getType())->getAddressSpace() != 0)
	{
		return;
	}

	// Skip any stores to function local allocas or newly allocated heap memory.
	if (findAllocaForValue(Pointer) || IsFromAllocationFn(Pointer, GetTLI))
	{
		return;
	}

	// Writes made by the compiler's own instrumentation happen in both open and
	// closed code by design and are never rolled back, so they are not a
	// mixed-write hazard.
	if (IsInstrumentationWrite(StoreInst, Pointer))
	{
		return;
	}

	IRBuilder<> Builder(&StoreInst);

	Value* const RawPointer = Builder.CreateBitCast(Pointer, Ty.Ptr);

	CallInst* CI = Builder.CreateCall(Import.SanitizerOpenWrite(), { RawPointer, Size }, GetFuncletBundle(StoreInst));

	ForceFixupCall(CI);
}

void OpenSanitizerVisitor::visitStoreInst(StoreInst& I)
{
	uint64_t Size = DL.getTypeStoreSize(I.getValueOperand()->getType());
	emitWriteCall(I, I.getPointerOperand(), Size);
}

void OpenSanitizerVisitor::visitAtomicCmpXchgInst(AtomicCmpXchgInst& I)
{
	uint64_t Size = DL.getTypeStoreSize(I.getNewValOperand()->getType());
	emitWriteCall(I, I.getPointerOperand(), Size);
}

void OpenSanitizerVisitor::visitAtomicRMWInst(AtomicRMWInst& I)
{
	uint64_t Size = DL.getTypeStoreSize(I.getValOperand()->getType());
	emitWriteCall(I, I.getPointerOperand(), Size);
}

void OpenSanitizerVisitor::visitMemIntrinsic(MemIntrinsic& I)
{
	Value* const Dest = I.getDest();

	// Skip any stores to function local allocas or newly allocated heap memory.
	if (findAllocaForValue(Dest) || IsFromAllocationFn(Dest, GetTLI))
	{
		return;
	}

	IRBuilder<> Builder(&I);

	Value* const Size = Builder.CreateIntCast(I.getArgOperand(2), Ty.IntPtr, false);

	emitWriteCall(I, Dest, Size);
}

void OpenSanitizerVisitor::visitIntrinsicInst(IntrinsicInst& I)
{
	IntrinsicInstWrites Writes = WritesForIntrinsicInst(I, GetTLI);

	if (std::holds_alternative<DoesNotWrite>(Writes) ||
		std::holds_alternative<UninterestingWrite>(Writes) ||
		std::holds_alternative<DisallowedAtomicWrite>(Writes) ||
		std::holds_alternative<UnsupportedWrite>(Writes))
	{
		return;
	}

	if (FixedSizeWrite* Write = std::get_if<FixedSizeWrite>(&Writes))
	{
		emitWriteCall(I, Write->Pointer, Write->Size);
		return;
	}

	if (std::holds_alternative<MaskedWrite>(Writes))
	{
		return; // TODO(SOL-8801): Handle masked writes.
	}

	llvm_unreachable("unhandled IntrinsicInstWrites variant");
}

} // namespace llvm
