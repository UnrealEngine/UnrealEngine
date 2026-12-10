// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ImportedFunctions.h"
#include "Utils.h"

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

class OpenSanitizerVisitor : public InstVisitor<OpenSanitizerVisitor>
{
public:
	OpenSanitizerVisitor(
			Module& M,
			ImportedFunctions& Import,
			function_ref<const TargetLibraryInfo& (Function&)> GetTLI,
			bool bChecksEnabled);


	// Visit a function and instrument writes with autortfm_sanitizer_open_write.
	// BaseMode is the effective mode for instructions outside any marker region
	// (autortfm_mode_open for uninstrumented function variants,
	// autortfm_mode_enable for closed clones).
	//
	// Pre-walks F to determine bracket containment, instruments writes outside
	// brackets via the InstVisitor dispatch, marks brackets as used when their
	// interior contains a candidate write or a non-no_sanitize call, and
	// finally erases any disable_sanitizer / enable_sanitizer pair whose
	// interior was never marked used.
	void Visit(Function& F, autortfm_mode BaseMode);

private:
	ImportedFunctions& Import;
	function_ref<const TargetLibraryInfo& (Function&)> GetTLI;
	bool const bChecksEnabled;
	BasicTypes& Ty{Import.Ty};
	Module& M;
	LLVMContext& C;
	const DataLayout& DL;
	// Instructions whose effective mode is in the sanitizer-relevant set
	// (open / disable), considering the base mode for instructions outside
	// markers.
	InstructionModeSet InstructionsToInstrument;
	// Maps each instruction inside an autortfm_disable_sanitizer /
	// autortfm_enable_sanitizer bracket to the innermost
	// disable_sanitizer call that opens that bracket. Built by
	// PrepareBrackets and consulted by visit() to suppress
	// instrumentation. Membership in this map (regardless of value) means
	// "the instruction is inside a sanitizer-suspended region".
	DenseMap<Instruction*, CallBase*> InnermostBracket;
	// All autortfm_disable_sanitizer call sites in F, collected in
	// program order during PrepareBrackets.
	SmallVector<CallBase*, 4> SanitizerDisables;
	// Each (disable, enable) pair recorded when PrepareBrackets pops a
	// disable from the bracket-tracking stack on encountering an
	// enable_sanitizer call. A single disable may appear in multiple
	// pairs when control-flow divergence reaches different enables.
	SmallVector<std::pair<CallBase*, CallBase*>, 4> BracketPairs;
	// Disables whose bracket interior contained a sanitizer-relevant
	// store/atomic or a non-no_sanitize call. Populated incrementally
	// during PrepareBrackets and the visitor walk; consulted by
	// EraseUnusedBrackets to skip live brackets.
	DenseSet<CallBase*> UsedBrackets;
	// WinEH funclet coloring for funclet bundle propagation.
	DenseMap<BasicBlock*, ColorVector> BlockColors;
	SmallVector<OperandBundleDef, 1> GetFuncletBundle(Instruction& I);

	// Make the visit() functions visible to the CRTP base class.
	friend class InstVisitor<OpenSanitizerVisitor>;

	// We need to forward these to the base class (our actual override of the BB
	// visitor stops these looking available to the compiler otherwise).
	void visit(Module& M);
	void visit(Function& F);
	void visit(Instruction& I);

	// We need to overload this variant because we need to be able to skip
	// visiting certain basic blocks that are to be left open!
	void visit(BasicBlock& BB);

	// Single RPOT pass over F that builds InnermostBracket, collects
	// SanitizerDisables and BracketPairs, and pre-populates UsedBrackets
	// for any non-no_sanitize call or instrumentable store/atomic
	// encountered inside a bracket.
	void PrepareBrackets(Function& F);

	// Erases each (disable, enable) bracket pair whose disable is not in
	// UsedBrackets. A single disable may appear in multiple pairs (one
	// per enable that closes it on a different control-flow path); all
	// such enables are erased together with the disable.
	void EraseUnusedBrackets();

	void emitWriteCall(Instruction& StoreInst, Value* PointerOperand, uint64_t Size);
	void emitWriteCall(Instruction& StoreInst, Value* PointerOperand, Value* Size);

	void visitStoreInst(StoreInst& SI);

	bool visitMaskedStoreInst(IntrinsicInst& MaskedStoreInst);

	void visitAtomicCmpXchgInst(AtomicCmpXchgInst& I);
	void visitAtomicRMWInst(AtomicRMWInst& I);

	void visitMemIntrinsic(MemIntrinsic& I);
	void visitIntrinsicInst(IntrinsicInst& I);
};

} // namespace llvm::AutoRTFM
