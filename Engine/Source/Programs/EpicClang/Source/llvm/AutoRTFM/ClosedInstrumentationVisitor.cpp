// Copyright Epic Games, Inc. All Rights Reserved.

#include "ClosedInstrumentationVisitor.h"

#include "Diagnostics.h"
#include "ForceFixupCall.h"
#include "InstrumentedFunctionMap.h"
#include "Utils.h"

#include "llvm/ADT/BitVector.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/PostOrderIterator.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/Analysis/MemoryBuiltins.h"
#include "llvm/Config/llvm-config.h"
#include "llvm/EpicTSAN/CustomMemoryInstrumentation.h"
#include "llvm/IR/DebugLoc.h"
#include "llvm/Analysis/ValueTracking.h"
#include "llvm/IR/CFG.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/EHPersonalities.h"
#include "llvm/IR/InlineAsm.h"
#include "llvm/IR/InstIterator.h"
#include "llvm/IR/IRBuilder.h"

#include <variant>

static constexpr bool bVerboseErrors = false;

#define Check(Condition) if (LLVM_UNLIKELY(bChecksEnabled) && LLVM_UNLIKELY(!(Condition))) { llvm::errs() << __FILE__ << ":" << __LINE__ << ": Check '" << #Condition << "' failed!\n"; llvm::errs().flush(); abort(); }

namespace llvm::AutoRTFM
{

ClosedInstrumentationVisitor::ClosedInstrumentationVisitor(
		Module& M,
		ImportedFunctions& Import,
		SmallVector<CallBase*, 32>& DeferredCallsToProcess,
		const InstrumentedFunctionMap& IFM,
		GetTLIFn GetTLI,
		bool bChecksEnabled,
		bool bStaticLinkage,
		bool bErrorOnUnsupportedInstruction,
		bool bEnableRedirectionInstrumentation)
	: Import{Import}
	, DeferredCallsToProcess{DeferredCallsToProcess}
	, IFM{IFM}
	, GetTLI{GetTLI}
	, bChecksEnabled(bChecksEnabled)
	, bStaticLinkage{bStaticLinkage}
	, bErrorOnUnsupportedInstruction{bErrorOnUnsupportedInstruction}
	, bEnableRedirectionInstrumentation{bEnableRedirectionInstrumentation}
	, M{M}
	, C{M.getContext()}
	, DL{M.getDataLayout()}
{
}

ClosedInstrumentationVisitor::StoreMapType ClosedInstrumentationVisitor::Visit(Function& F)
{
	Check(StoreMap.empty())

	// Compute the set of instructions inside non-enable mode regions that
	// should not be instrumented (write recording, call redirection, etc.).
	// Base mode is enable: instructions outside any markers are closed code
	// and should be instrumented normally.
	SkipInstructions = ComputeInstructionModes(
	    F, M, autortfm_mode_enable,
	    {autortfm_mode_open, autortfm_mode_internal, autortfm_mode_disable});

	// Compute WinEH funclet coloring so that runtime calls inserted inside
	// funclets carry the required "funclet" operand bundle.
	if (F.hasPersonalityFn())
	{
		BlockColors = colorEHFunclets(F);
	}

	visit(F);

	SkipInstructions = {};
	BlockColors.clear();

	StoreMapType Ret;
	std::swap(Ret, StoreMap);
	return Ret;
}

void ClosedInstrumentationVisitor::VisitMemoryIntrinsics(Function& F)
{
	SkipInstructions = ComputeInstructionModes(
	    F, M, autortfm_mode_enable,
	    {autortfm_mode_open, autortfm_mode_internal, autortfm_mode_disable});

	if (F.hasPersonalityFn())
	{
		BlockColors = colorEHFunclets(F);
	}

	SmallVector<MemIntrinsic*, 8> Intrinsics;
	for (Instruction& I : instructions(F))
	{
		if (MemIntrinsic* const MI = dyn_cast<MemIntrinsic>(&I); MI && !SkipInstructions.Contains(MI) && !MI->getMetadata(RecordedMetadataName))
		{
			Intrinsics.push_back(MI);
		}
	}

	for (MemIntrinsic* const MI : Intrinsics)
	{
		if (MemSetInst* const MS = dyn_cast<MemSetInst>(MI))
		{
			visitMemSetInst(*MS);
		}
		else if (MemCpyInst* const MC = dyn_cast<MemCpyInst>(MI))
		{
			visitMemCpyInst(*MC);
		}
		else if (MemMoveInst* const MM = dyn_cast<MemMoveInst>(MI))
		{
			visitMemMoveInst(*MM);
		}
	}

	SkipInstructions = {};
	BlockColors.clear();
}

bool ClosedInstrumentationVisitor::IsLocalOrFresh(Value* const Pointer, const Function& F)
{
	// A coroutine that has not been split yet keeps the locals that live across
	// a suspend point in allocas, which splitting moves into the coroutine frame
	// on the heap, so its allocas are not known to be stack memory. An allocation
	// it made is not known to be fresh either, because the coroutine may suspend
	// after making it and resume in a later transaction, which did not allocate
	// it and must record its writes.
	if (F.hasFnAttribute(Attribute::PresplitCoroutine))
	{
		return false;
	}

	return IsFromAllocationFn(Pointer, GetTLI) || findAllocaForValue(Pointer) != nullptr;
}

SmallVector<OperandBundleDef, 1> ClosedInstrumentationVisitor::GetFuncletBundle(Instruction& I)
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

// We need to forward these to the base class (our actual override of the BB
// visitor stops these looking available to the compiler otherwise).
void ClosedInstrumentationVisitor::visit(Module& M)
{
	InstVisitor<ClosedInstrumentationVisitor>::visit(M);
}

void ClosedInstrumentationVisitor::visit(Function& F)
{
	InstVisitor<ClosedInstrumentationVisitor>::visit(F);
	processDeferredLoadsStores();
}

void ClosedInstrumentationVisitor::visit(Instruction& I)
{
	// Skip instructions inside non-enable mode regions -- they were inlined
	// from a function that should not be closed-instrumented.
	if (SkipInstructions.Contains(&I))
	{
		return;
	}
	InstVisitor<ClosedInstrumentationVisitor>::visit(I);
}

// We need to overload this variant because we need to be able to skip
// visiting certain basic blocks that are to be left open!
void ClosedInstrumentationVisitor::visit(BasicBlock& BB)
{
	InstVisitor<ClosedInstrumentationVisitor>::visit(BB);
}

void ClosedInstrumentationVisitor::emitRecordWriteCall(Instruction& StoreInst, Value* Pointer, uint64_t Size)
{
	if (dyn_cast<PointerType>(Pointer->getType())->getAddressSpace() != 0)
	{
		UnsupportedInstruction(StoreInst, Import.Fail(), "non-zero address space");
		return;
	}

	// Skip any stores to function local allocas or newly allocated heap memory.
	if (IsLocalOrFresh(Pointer, *StoreInst.getFunction()))
	{
		return;
	}

	// Writes made by the compiler's own instrumentation are neither recorded nor
	// rolled back: a coverage counter must keep counting the part of an
	// execution a transaction later aborts.
	if (IsInstrumentationWrite(StoreInst, Pointer))
	{
		return;
	}

	IRBuilder<> Builder(&StoreInst);
	SmallVector<OperandBundleDef, 1> Bundles = GetFuncletBundle(StoreInst);

	Value* const RawPointer = Builder.CreateBitCast(Pointer, Ty.Ptr);

	CallInst* CI = nullptr;

	if (FunctionCallee WriteFast = RecordWriteFastFunction(Size))
	{
		CI = Builder.CreateCall(WriteFast, { RawPointer }, Bundles);
	}
	else
	{
		CI = Builder.CreateCall(Import.RecordWrite(), { RawPointer, Builder.getIntN(Ty.IntPtr->getBitWidth(), Size) }, Bundles);
	}

	ForceFixupCall(CI);

	StoreMap[Pointer].push_back(std::make_pair(Size, CI));
}

void ClosedInstrumentationVisitor::processDeferredLoadsStores()
{
	// we defer processing loads and stores because some of the
	// kinds of instrumentation can insert basic blocks which
	// messes up the visitor iteration
	DenseSet<LoadInst*> LoadsWithWillWriteHint;

	if (bEnableRedirectionInstrumentation)
	{
		// Compute will_write_hint for each LoadInst before any CFG transformations.
		// A load gets the hint if all control flow paths from the load unconditionally
		// reach a store to the same pointer before exiting the function.

		// Pre-pass approach: backward dataflow over all stored-to values at once.
		// For each BasicBlock we maintain a BitVector where bit i is set iff every
		// path from that block to the function exit stores StoredValues[i].
		// Cost: O(S * (B + E)) pre-pass, then O(1) per load lookup.
		if (!DeferredLoadsToProcess.empty() && !DeferredStoresToProcess.empty())
		{
			// Step 1: assign a dense index to each distinct stored-to pointer.
			SmallVector<Value*, 16> StoredValues;
			DenseMap<Value*, unsigned> ValueIndex;

			for (StoreInst* const SI : DeferredStoresToProcess)
			{
				Value* const Ptr = SI->getPointerOperand()->stripPointerCasts();
				if (ValueIndex.try_emplace(Ptr, (unsigned)StoredValues.size()).second)
				{
					StoredValues.push_back(Ptr);
				}
			}

			const unsigned S = (unsigned)StoredValues.size();
			Function* const F = DeferredStoresToProcess.front()->getFunction();

			// Step 2: for each block, build a Gen bitset: bit i is set if this
			// block contains any store to StoredValues[i].
			DenseMap<BasicBlock*, BitVector> Gen;
			DenseMap<BasicBlock*, BitVector> WillStore;

			for (BasicBlock& BB : *F)
			{
				Gen.try_emplace(&BB, S, false);
				WillStore.try_emplace(&BB, S, false);
			}

			for (StoreInst* const SI : DeferredStoresToProcess)
			{
				Gen[SI->getParent()].set(ValueIndex[SI->getPointerOperand()->stripPointerCasts()]);
			}

			// Step 3: backward dataflow.
			//
			//   WillStore[B] = Gen[B] | (Meet over successors S of WillStore[S])
			//
			// where Meet is bitwise AND (must store on ALL paths). The identity
			// element for AND is all-ones, so a block with no successors (exit
			// block) gets only its own Gen contribution.
			//
			// We iterate in post-order (successors before predecessors for
			// non-back edges) and repeat until no bits change. For reducible
			// CFGs this converges quickly; the loop is correct for all CFGs
			// since bits only ever go 0->1 (monotone lattice).
			bool bMadeProgress = false;
			do
			{
				bMadeProgress = false;

				for (BasicBlock* BB : post_order(&F->getEntryBlock()))
				{
					BitVector New = Gen[BB];

					const auto Succs = successors(BB);
					if (Succs.begin() != Succs.end())
					{
						BitVector Meet(S, true);  // identity for AND
						for (BasicBlock* Succ : Succs)
						{
							Meet &= WillStore[Succ];
						}
						New |= Meet;
					}

					if (New != WillStore[BB])
					{
						WillStore[BB] = New;
						bMadeProgress = true;
					}
				}
			} while (bMadeProgress);

			// Step 4: a load gets the hint if its block's WillStore bit is set
			// for the pointer it loads from.
			for (LoadInst* const LI : DeferredLoadsToProcess)
			{
				Value* const Ptr = LI->getPointerOperand()->stripPointerCasts();
				const auto It = ValueIndex.find(Ptr);
				if (It != ValueIndex.end() && WillStore[LI->getParent()].test(It->second))
				{
					LoadsWithWillWriteHint.insert(LI);
				}
			}
		}
	}

	for (LoadInst* const LI : DeferredLoadsToProcess)
	{
		uint32_t AddressSpace = LI->getPointerAddressSpace();

		Type* const ValueType = LI->getType();
		uint64_t ValueSize = DL.getTypeStoreSize(ValueType);
		bool bWillWriteHint = LoadsWithWillWriteHint.count(LI) > 0;

		SmallVector<OperandBundleDef, 1> Bundles = GetFuncletBundle(*LI);
		auto BuildRedirectedLoadCall = [this, ValueType, ValueSize, AddressSpace, bWillWriteHint, &Bundles](IRBuilder<>& Builder, Value* SrcAddressOperand) -> Value*
		{
			CallInst* RedirectedLoadCall = nullptr;
			Value* RedirectedLoadedValue = nullptr;
			Value* WillWriteHintValue = ConstantInt::get(Ty.Int1, bWillWriteHint);

			if (FunctionCallee FastRedirectedLoad = GetFastRedirectedLoadFunctionForSize(ValueSize))
			{
				RedirectedLoadCall = Builder.CreateCall(FastRedirectedLoad, { ConstantInt::get(Ty.Int32, AddressSpace), SrcAddressOperand, WillWriteHintValue }, Bundles);

				// bitcast the returned int to the original type
				IntegerType* const FastRedirectedLoadType = IntegerType::get(C, ValueSize * 8);
				if (FastRedirectedLoadType == ValueType)
				{
					RedirectedLoadedValue = RedirectedLoadCall;
				}
				else if (ValueType->isPointerTy())
				{
					RedirectedLoadedValue = Builder.CreateIntToPtr(RedirectedLoadCall, ValueType);
				}
				else if (ValueType->isIntegerTy() && (ValueSize < 8))
				{
					RedirectedLoadedValue = Builder.CreateTrunc(RedirectedLoadCall, ValueType);
				}
				else
				{
					RedirectedLoadedValue = Builder.CreateBitCast(RedirectedLoadCall, ValueType);
				}
			}
			else
			{
				// we need to set up an alloca that the function can copy the loaded data into
				AllocaInst* const TempAlloca = Builder.CreateAlloca(ValueType, nullptr, "redirected_load_tmp");

				RedirectedLoadCall = Builder.CreateCall(Import.RedirectedLoad(), { ConstantInt::get(Ty.Int32, AddressSpace), TempAlloca, ConstantInt::get(Ty.Int64, ValueSize), SrcAddressOperand, WillWriteHintValue }, Bundles);
				RedirectedLoadedValue = Builder.CreateLoad(ValueType, TempAlloca, "redirected_load");
			}

			ForceFixupCall(RedirectedLoadCall);

			return RedirectedLoadedValue;
		};

		if (AddressSpace == 0)
		{
			// Atomics loads are not allowed.
			if (LI->isAtomic())
			{
				// But we allow them if they are for static local delayed initializers.
				// if (0 == StaticLocalInitializerSafeAtomicPointers.count(LI->getPointerOperand()))
				{
					// TODO: Re-enable this fail once we work out the fallout (#JIRA SOL-5884)
					// Fail(LI);
				}
			}

			if (bEnableRedirectionInstrumentation)
			{
				BasicBlock* const Block = LI->getParent();

				// redirect pointers 'less than zero'
				// the original load instruction gets moved to the LoadOkBlock
				BasicBlock* LoadOkBlock = Block->splitBasicBlock(LI, ".load_ok_block");
#if LLVM_VERSION_MAJOR >= 22
				BasicBlock* MergeBlock = LoadOkBlock->splitBasicBlock(LI->getNextNode(), ".load_merge_block");
#else
				BasicBlock* MergeBlock = LoadOkBlock->splitBasicBlock(LI->getNextNonDebugInstruction(), ".load_merge_block");
#endif

				BasicBlock* LoadRedirectBlock = BasicBlock::Create(C, ".load_redirect_block", LI->getFunction());
				LoadRedirectBlock->moveBefore(MergeBlock);

				// start at the original block which is now terminated just before 
				// where the original load instruction was
				IRBuilder<> Builder(Block->getTerminator());
				Value* const SrcPointerOperand = LI->getPointerOperand();
				// cast the pointer to an int and do a signed compare against zero
				Value* const SrcAddressOperand = Builder.CreatePtrToInt(SrcPointerOperand, Ty.IntPtr);
				Value* const PtrLessThanZero = Builder.CreateICmpSLT(SrcAddressOperand, Constant::getNullValue(Ty.IntPtr));
				// pointers with the high bit set get redirected
				Builder.CreateCondBr(PtrLessThanZero, LoadRedirectBlock, LoadOkBlock);
				// we just inserted a CondBr into Block, so remove the unconditional branch that splitBasicBlock created
				Block->getTerminator()->eraseFromParent();

				Builder.SetInsertPoint(MergeBlock->getFirstNonPHIIt());

				PHINode* const PointerPHI = Builder.CreatePHI(LI->getType(), 2, ".load_select");

				// need to replace the previous uses of the load with this PHI, but do it
				// before we add the LI as an incoming value otherwise the PHI itself would be a user
				LI->replaceAllUsesWith(PointerPHI);

				PointerPHI->addIncoming(LI, LoadOkBlock);

				Builder.SetInsertPoint(LoadRedirectBlock);

				// call the redirected load handler then branch to the merge block
				Value* RedirectedLoadedValue = BuildRedirectedLoadCall(Builder, SrcAddressOperand);
				Builder.CreateBr(MergeBlock);
					
				PointerPHI->addIncoming(RedirectedLoadedValue, LoadRedirectBlock);
			}
		}
		else
		{
			// this replaces the LI unconditionally with a call to the redirect handler, when the pointer
			// is explicitly marked up with an AddressSpace in the type system
			IRBuilder<> Builder(LI);

			Value* const SrcPointerOperand = LI->getPointerOperand();
			Value* const SrcAddressOperand = Builder.CreatePtrToInt(SrcPointerOperand, Ty.IntPtr);

			Value* RedirectedLoadedValue = BuildRedirectedLoadCall(Builder, SrcAddressOperand);

			LI->replaceAllUsesWith(RedirectedLoadedValue);
			LI->eraseFromParent();
		}
	}

	for (StoreInst* const SI : DeferredStoresToProcess)
	{
		uint32_t AddressSpace = SI->getPointerAddressSpace();

		Value* const ValueOperand = SI->getValueOperand();
		Type* const ValueType = ValueOperand->getType();
		uint64_t ValueSize = DL.getTypeStoreSize(ValueType);

		SmallVector<OperandBundleDef, 1> StoreBundles = GetFuncletBundle(*SI);
		auto BuildRedirectedStoreCall = [this, ValueOperand, AddressSpace, &StoreBundles](IRBuilder<>& Builder, Value* DstAddressOperand) -> CallInst*
		{
			Type* const ValueType = ValueOperand->getType();
			uint64_t ValueSize = DL.getTypeStoreSize(ValueType);

			CallInst* RedirectedStoreCall = nullptr;

			if (FunctionCallee FastRedirectedStore = GetFastRedirectedStoreFunctionForSize(ValueSize))
			{
				// bitcast the value to the proper sized int
				IntegerType* const IntType = IntegerType::get(C, ValueSize * 8);
				Value* IntValue = nullptr;

				if (ValueType == IntType)
				{
					IntValue = ValueOperand;
				}
				else if (ValueType->isIntegerTy() && (ValueSize < 8))
				{
					IntValue = Builder.CreateZExt(ValueOperand, IntType);
				}
				else
				{
					IntValue =
						ValueType->isPointerTy() ?
						Builder.CreatePtrToInt(ValueOperand, IntType) :
						Builder.CreateBitCast(ValueOperand, IntType);
				}

				RedirectedStoreCall = Builder.CreateCall(FastRedirectedStore, { ConstantInt::get(Ty.Int32, AddressSpace), DstAddressOperand, IntValue }, StoreBundles);
			}
			else
			{
				// first we need to store the value into a temp alloca (so we can pass the address to the function)
				AllocaInst* const TempAlloca = Builder.CreateAlloca(ValueType, nullptr, "redirected_store_tmp");
				Builder.CreateStore(ValueOperand, TempAlloca);
				RedirectedStoreCall = Builder.CreateCall(Import.RedirectedStore(), { ConstantInt::get(Ty.Int32, AddressSpace), DstAddressOperand, ConstantInt::get(Ty.Int64, ValueSize), TempAlloca }, StoreBundles);
			}

			ForceFixupCall(RedirectedStoreCall);

			return RedirectedStoreCall;
		};

		if (AddressSpace == 0)
		{
			if (SI->isAtomic())
			{
				// TODO: Re-enable this fail once we work out the fallout (#JIRA SOL-5884)
				// Fail(SI);
			}

			if (bEnableRedirectionInstrumentation)
			{
				BasicBlock* const Block = SI->getParent();

				// if redirection instrumentation is turned on, then every store needs to be evaluated. we
				// say that pointers that compare 'less than zero' are meant to get redirected
				BasicBlock* StoreOkBlock = Block->splitBasicBlock(SI, ".store_ok_block");
#if LLVM_VERSION_MAJOR >= 22
				BasicBlock* MergeBlock = StoreOkBlock->splitBasicBlock(SI->getNextNode(), ".store_merge_block");
#else
				BasicBlock* MergeBlock = StoreOkBlock->splitBasicBlock(SI->getNextNonDebugInstruction(), ".store_merge_block");
#endif

				BasicBlock* StoreRedirectBlock = BasicBlock::Create(C, ".store_redirect_block", SI->getFunction());
				StoreRedirectBlock->moveBefore(MergeBlock);

				IRBuilder<> Builder(Block->getTerminator());
				Value* const DstPointerOperand = SI->getPointerOperand();
				Value* const DstAddressOperand = Builder.CreatePtrToInt(DstPointerOperand, Ty.IntPtr);
				Value* const PtrLessThanZero = Builder.CreateICmpSLT(DstAddressOperand, Constant::getNullValue(Ty.IntPtr));
				Builder.CreateCondBr(PtrLessThanZero, StoreRedirectBlock, StoreOkBlock);
				Block->getTerminator()->eraseFromParent();

				Builder.SetInsertPoint(StoreRedirectBlock);

				BuildRedirectedStoreCall(Builder, DstAddressOperand);

				Builder.CreateBr(MergeBlock);
				emitRecordWriteCall(*SI, SI->getPointerOperand(), ValueSize);
			}
			else
			{
				emitRecordWriteCall(*SI, SI->getPointerOperand(), ValueSize);
			}
		}
		else
		{
			IRBuilder<> Builder(SI);

			// handle separate addrspace, we need to replace the StoreInst 
			// and not add a 'record write' call
			Value* const DstPointerOperand = SI->getPointerOperand();
			Value* const DstAddressOperand = Builder.CreatePtrToInt(DstPointerOperand, Ty.IntPtr);

			BuildRedirectedStoreCall(Builder, DstAddressOperand);
			SI->eraseFromParent();
		}
	}

	DeferredLoadsToProcess.clear();
	DeferredStoresToProcess.clear();
}

void ClosedInstrumentationVisitor::visitLoadInst(LoadInst& LI)
{
	DeferredLoadsToProcess.push_back(&LI);
}

void ClosedInstrumentationVisitor::visitStoreInst(StoreInst& SI)
{
	DeferredStoresToProcess.push_back(&SI);
}

void ClosedInstrumentationVisitor::visitAtomicCmpXchgInst(AtomicCmpXchgInst& I)
{
	if (!IsInstrumentationWrite(I, I.getPointerOperand()))
	{
		UnsupportedInstruction(I, Import.AtomicHazard(), "atomic exchange is not transactionally safe");
	}
}

void ClosedInstrumentationVisitor::visitAtomicRMWInst(AtomicRMWInst& I)
{
	if (!IsInstrumentationWrite(I, I.getPointerOperand()))
	{
		UnsupportedInstruction(I, Import.AtomicHazard(), "atomic read-modify-write is not transactionally safe");
	}
}

void ClosedInstrumentationVisitor::visitCallBrInst(CallBrInst& I) 
{ 
	UnsupportedInstruction(I, Import.Fail(), "call-branch instruction is unimplemented"); 
}

void ClosedInstrumentationVisitor::replaceMemInst(FunctionCallee MemstuffFunction, MemIntrinsic& I)
{
	Value* const Dest = I.getDest();

	// The runtime's equivalent records the destination and then writes it, so
	// for a constant, non-zero size the same recording can be made here instead,
	// keeping the intrinsic.
	if (bKeepConstantSizeMemoryIntrinsics && !bEnableRedirectionInstrumentation)
	{
		if (ConstantInt* const Length = dyn_cast<ConstantInt>(I.getLength()); Length && !Length->isZero())
		{
			emitRecordWriteCall(I, Dest, Length->getZExtValue());
			I.setMetadata(RecordedMetadataName, MDNode::get(C, {}));
			return;
		}
	}

	// if the destination is to a local alloca or is transactional 'new' 
	// memory, we don't need to instrument it
	const bool bDestIsInstrumented = !IsLocalOrFresh(Dest, *I.getFunction());

	if (!bDestIsInstrumented)
	{
		// with one caveat: if redirection instrumentation is enabled, the source might need redirection
		bool bSrcIsInstrumented = false;

		if (bEnableRedirectionInstrumentation)
		{
			if (MemTransferInst* MTI = dyn_cast<MemTransferInst>(&I))
			{
				Value* const Src = MTI->getSource();
				bSrcIsInstrumented = !IsLocalOrFresh(Src, *I.getFunction());
			}
		}

		if (!bSrcIsInstrumented)
		{
			return;
		}
	}

	IRBuilder<> Builder(&I);
	SmallVector<OperandBundleDef, 1> Bundles = GetFuncletBundle(I);

	Value* const Size = Builder.CreateIntCast(I.getArgOperand(2), Ty.IntPtr, false);

	CallInst* const NewCI = Builder.CreateCall(MemstuffFunction,
		{ I.getArgOperand(0), I.getArgOperand(1), Size }, Bundles);
	ForceFixupCall(NewCI);
	I.replaceAllUsesWith(NewCI);
	I.eraseFromParent();
}

void ClosedInstrumentationVisitor::visitMemSetInst(MemSetInst& I)
{
	if (bEnableRedirectionInstrumentation)
	{
		replaceMemInst(Import.MemsetRedirectable(), I);
	}
	else
	{
		replaceMemInst(Import.Memset(), I);
	}
}

void ClosedInstrumentationVisitor::visitMemCpyInst(MemCpyInst& I)
{
	if (bEnableRedirectionInstrumentation)
	{
		replaceMemInst(Import.MemcpyRedirectable(), I);
	}
	else
	{
		replaceMemInst(Import.Memcpy(), I);
	}
}

void ClosedInstrumentationVisitor::visitMemMoveInst(MemMoveInst& I)
{
	if (bEnableRedirectionInstrumentation)
	{
		replaceMemInst(Import.MemmoveRedirectable(), I);
	}
	else
	{
		replaceMemInst(Import.Memmove(), I);
	}
}

void ClosedInstrumentationVisitor::visitIntrinsicInst(IntrinsicInst& I)
{
	IntrinsicInstWrites Writes = WritesForIntrinsicInst(I, GetTLI);

	if (std::holds_alternative<DoesNotWrite>(Writes) ||
		std::holds_alternative<UninterestingWrite>(Writes))
	{
		return;
	}

	if (FixedSizeWrite* Write = std::get_if<FixedSizeWrite>(&Writes))
	{
		emitRecordWriteCall(I, Write->Pointer, Write->Size);
		return;
	}

	if (MaskedWrite* Write = std::get_if<MaskedWrite>(&Writes))
	{
		IRBuilder<> Builder(&I);
		CallInst* CI = Builder.CreateCall(
			Import.RecordMaskedWrite(),
			{
				Write->Pointer,
				Write->Mask,
				Write->NumMaskBits,
				Write->ValueSizeBytes
			},
			GetFuncletBundle(I));
		ForceFixupCall(CI);
		return;
	}

	if (std::holds_alternative<DisallowedAtomicWrite>(Writes))
	{
		UnsupportedInstruction(I, Import.AtomicHazard(), "disallowed atomic write");
		return;
	}

	if (UnsupportedWrite* Unsupported = std::get_if<UnsupportedWrite>(&Writes))
	{
		UnsupportedInstruction(I, Import.Fail(), Unsupported->Reason);
		return;
	}

	llvm_unreachable("unhandled IntrinsicInstWrites variant");
}

void ClosedInstrumentationVisitor::visitCallBase(CallBase& Call)
{
	if (InlineAsm* const IA = dyn_cast<InlineAsm>(Call.getCalledOperand()))
	{
		// We want to allow some specific cases here:
		const bool AllowedAsm = StringSwitch<bool>(IA->getAsmString())
			.Case("", true)
			.Case("nop", true)
			.StartsWith("prfm", true) // arm64 prefetch
			.StartsWith("mrs", true) // arm64 read system register
			.Default(false);

		if (!AllowedAsm)
		{
			UnsupportedInstruction(Call, Import.Fail(), "unsupported inline assembly");
		}

		return;
	}

	if (Function* const CalledF = Call.getCalledFunction())
	{
		if (CustomMemoryInstrumentationPass::isInstrumentedAtomicRMW(*CalledF))
		{
			UnsupportedInstruction(Call, Import.AtomicHazard(), "atomic operation is not transactionally safe");
			return;
		}

		// TODO(SOL-5884): We record writes for atomic stores without EpicTSAN, so
		// we need to mimic this (questionable) behavior here.
		if (CustomMemoryInstrumentationPass::isInstrumentedAtomicStore(*CalledF))
		{
			IRBuilder<> Builder(&Call);

			Value* const Ptr = Call.getArgOperand(0);
			Value* const Value = Call.getArgOperand(1);
			uint64_t const SizeInBytes = DL.getTypeStoreSize(Value->getType());
			llvm::Constant* const Size = llvm::ConstantInt::get(llvm::Type::getInt64Ty(C), SizeInBytes);
			CallInst* const RecordWriteCI = Builder.CreateCall(Import.RecordWrite(), { Ptr, Size }, GetFuncletBundle(Call));
			ForceFixupCall(RecordWriteCI);
			return;
		}

		const StringRef Name = CalledF->getName();

		// begin_mode markers are handled by ConvertModeMarkers later.
		// Disabled-code detection is now performed by the EarlyPass
		// (ValidateDisabledCalls) before optimisation, so begin_mode(disable)
		// should never reach here unshielded.
		// begin_mode(NO_AUTORTFM) is stripped by ConvertModeMarkers.
		if (Name == ImportedFunctions::Names::BeginMode)
		{
			return;
		}

		// We can skip transforming certain functions entirely!
		if (StringSwitch<bool>(Name)
			.Case(ImportedFunctions::Names::EndMode, true)
			.Case(ImportedFunctions::Names::IsClosed, true)
			.Case(ImportedFunctions::Names::Unreachable, true)
			.Case("__sanitizer_annotate_contiguous_container", true)
			.Case("__asan_addr_is_in_fake_stack", true)
			.Case("__asan_address_is_poisoned", true)
			.Case("__asan_after_dynamic_init", true)
			.Case("__asan_alloca_poison", true)
			.Case("__asan_allocas_unpoison", true)
			.Case("__asan_before_dynamic_init", true)
			.Case("__asan_describe_address", true)
			.Case("__asan_stack_malloc", true)
			.StartsWith("__asan_report_load", true)
			.StartsWith("__asan_report_store", true)
			.StartsWith("__asan_set_shadow", true)
			.Default(false))
		{
			return;
		}

		// For these asan functions, we can just inject a record write just
		// before the function is invoked.
		if (StringSwitch<bool>(Name)
			.Case("__asan_memmove", true)
			.Case("__asan_memcpy", true)
			.Case("__asan_memset", true)
			.Default(false))
		{
			IRBuilder<> Builder(&Call);

			CallInst* const RecordWriteCI = Builder.CreateCall(Import.RecordWrite(), { Call.getArgOperand(0), Call.getArgOperand(2) }, GetFuncletBundle(Call));
			ForceFixupCall(RecordWriteCI);

			return;
		}

		if (CalledF->doesNotAccessMemory() || CalledF->onlyReadsMemory())
		{
			return;
		}

		Check(!CalledF->isIntrinsic());
	}

	// We are going to mess with the CFG, and we cannot do that within the
	// IRVisitor so just defer the call to process after we are done with
	// the visit over the IR.
	DeferredCallsToProcess.push_back(&Call);
}

FunctionCallee ClosedInstrumentationVisitor::RecordWriteFastFunction(uint64_t Size)
{
	switch (Size)
	{
	case 8: return Import.RecordWrite8();
	case 4: return Import.RecordWrite4();
	case 2: return Import.RecordWrite2();
	case 1: return Import.RecordWrite1();
	}
	return {};
}

FunctionCallee ClosedInstrumentationVisitor::GetFastRedirectedLoadFunctionForSize(uint64_t Size)
{
	switch(Size)
	{
	case 8: return Import.RedirectedLoad8();
	case 4: return Import.RedirectedLoad4();
	case 2: return Import.RedirectedLoad2();
	case 1: return Import.RedirectedLoad1();
	}

	return {};
}

FunctionCallee ClosedInstrumentationVisitor::GetFastRedirectedStoreFunctionForSize(uint64_t Size)
{
	switch(Size)
	{
	case 8: return Import.RedirectedStore8();
	case 4: return Import.RedirectedStore4();
	case 2: return Import.RedirectedStore2();
	case 1: return Import.RedirectedStore1();
	}

	return {};
}

void ClosedInstrumentationVisitor::UnsupportedInstruction(Instruction& I, FunctionCallee FailFunction, std::string_view Reason /* = {} */)
{
	if (bErrorOnUnsupportedInstruction || bStaticLinkage)
	{
		{
			Error Err{I};
			Err << "AutoRTFM cannot handle instruction " << I.getOpcodeName();
			if (!Reason.empty())
			{
				Err << " (" << Reason << ")";
			}
		}

		if (Function* F = I.getFunction())
		{
			if (!FunctionsErrored.insert(F).second)
			{
				return; // Already reported an error for this function.
			}

			if (Function* Open = IFM.MapClosedToOpen(F))
			{
				F = Open;
			}

			if (DebugLoc Location = I.getDebugLoc())
			{
				for (DebugLoc InlinedAt = Location.getInlinedAt(); InlinedAt; InlinedAt = InlinedAt.getInlinedAt())
				{
					Note{C, InlinedAt} << "function inlined here";
				}
			}

			StringRef Name = F->getName();
			if (auto Demangled = Demangle(Name))
			{
				Note{*F} << "demangled function name: '" << Demangled << "'";
				Note{*F} << "mangled function name:   '" << Name << "'\n";
			}
			else
			{
				Note{*F} << "function name: '" << Name << "'\n";
			}
		}

		// The error diagnostic will fail compilation, so don't bother
		// emitting the runtime failure.
		return;
	}

	IRBuilder<> Builder(&I);
	Builder.SetCurrentDebugLocation(I.getDebugLoc());

	Value* ErrorString = nullptr;
	if (bVerboseErrors)
	{
		ErrorString = llvm::AutoRTFM::MakeInstructionMessageString(I, "cannot handle instruction ");
	}
	else
	{
		ErrorString = ConstantPointerNull::get(Ty.Ptr);
	}

	CallInst* const CI = Builder.CreateCall(FailFunction, { ErrorString }, GetFuncletBundle(I));
	ForceFixupCall(CI);
}

} // namespace llvm
