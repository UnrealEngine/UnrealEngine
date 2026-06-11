// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ImportedFunctions.h"
#include "Utils.h"

#include "llvm/ADT/DenseMap.h"
#include "llvm/IR/EHPersonalities.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/IR/InstVisitor.h"

#include <cstdint>

// Forward declarations
namespace llvm {
class BasicBlock;
class CallBase;
class Function;
class Instruction;
class LLVMContext;
class Module;
class TargetLibraryInfo;
}

namespace llvm::AutoRTFM {

class InstrumentedFunctionMap;

class ClosedInstrumentationVisitor : public InstVisitor<ClosedInstrumentationVisitor>
{
public:
	ClosedInstrumentationVisitor(
			Module& M,
			ImportedFunctions& Import,
			SmallVector<CallBase*, 32>& DeferredCallsToProcess,
			const InstrumentedFunctionMap& IFM,
			GetTLIFn GetTLI,
			bool bChecksEnabled,
			bool bStaticLinkage,
			bool bErrorOnUnsupportedInstruction,
			bool bEnableRedirectionInstrumentation
		);

	using StoreMapType = DenseMap<Value*, SmallVector<std::pair<uint64_t, CallInst*>, 8>>;

	StoreMapType Visit(Function& F);

private:
	ImportedFunctions& Import;
	SmallVector<CallBase*, 32>& DeferredCallsToProcess;
	const InstrumentedFunctionMap& IFM;
	GetTLIFn GetTLI;
	bool const bChecksEnabled;
	bool const bStaticLinkage;
	bool const bErrorOnUnsupportedInstruction;
	bool const bEnableRedirectionInstrumentation;
	BasicTypes& Ty{Import.Ty};
	Module& M;
	LLVMContext& C;
	const DataLayout& DL;
    DenseSet<Function*> FunctionsErrored;
	StoreMapType StoreMap;
	// Instructions inside open/internal/disable mode regions that should not be
	// instrumented. Populated by ComputeInstructionModes() at the start of each
	// Visit() call.
	InstructionModeSet SkipInstructions;
	SmallVector<LoadInst*, 32> DeferredLoadsToProcess;
	SmallVector<StoreInst*, 32> DeferredStoresToProcess;
	// WinEH funclet coloring. Maps basic blocks to their enclosing funclet
	// pads. Computed once per Visit() call for functions with a personality.
	DenseMap<BasicBlock*, ColorVector> BlockColors;

	// Returns the funclet operand bundle for an instruction inside a WinEH
	// funclet, or an empty list if not inside one.
	SmallVector<OperandBundleDef, 1> GetFuncletBundle(Instruction& I);

	// Make the visit() functions visible to the CRTP base class.
	friend class InstVisitor<ClosedInstrumentationVisitor>;

	// We need to forward these to the base class (our actual override of the BB
	// visitor stops these looking available to the compiler otherwise).
	void visit(Module& M);
	void visit(Function& F);
	void visit(Instruction& I);

	// We need to overload this variant because we need to be able to skip
	// visiting certain basic blocks that are to be left open!
	void visit(BasicBlock& BB);

	void emitRecordWriteCall(Instruction& StoreInst, Value* Pointer, uint64_t Size);
	void processDeferredLoadsStores();

	void visitLoadInst(LoadInst& LI);

	void visitStoreInst(StoreInst& SI);

	void visitAtomicCmpXchgInst(AtomicCmpXchgInst& I);
	void visitAtomicRMWInst(AtomicRMWInst& I);
	void visitCallBrInst(CallBrInst& I);

	void replaceMemInst(FunctionCallee MemstuffFunction, MemIntrinsic& I);

	void visitMemSetInst(MemSetInst& I);
	void visitMemCpyInst(MemCpyInst& I);
	void visitMemMoveInst(MemMoveInst& I);

	void visitMemSetInlineInst(MemSetInlineInst& I);
	void visitMemCpyInlineInst(MemCpyInlineInst& I);

	void visitIntrinsicInst(IntrinsicInst& I);

	void visitCallBase(CallBase& Call);

	FunctionCallee RecordWriteFastFunction(uint64_t Size);

	FunctionCallee GetFastRedirectedLoadFunctionForSize(uint64_t ValueSize);

	FunctionCallee GetFastRedirectedStoreFunctionForSize(uint64_t ValueSize);

	void UnsupportedInstruction(Instruction& I, FunctionCallee FailFunction, std::string_view Reason = {});
};

} // namespace llvm::AutoRTFM
