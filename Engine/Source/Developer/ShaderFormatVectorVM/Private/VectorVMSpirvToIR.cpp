// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Phase 2 of the VectorVM SPIR-V translator (see VectorVMSpirvTranslator.h). Parses a SPIR-V binary module and builds a
// scalar FIrModule (IR graph).
//
// No fusion, folding, or register allocation is performed here. Those passes live in VectorVMIRPasses.cpp (Phase 3) and
// VectorVMIRCodegen.cpp (Phases 4-5).

#include "VectorVMCbufferLayout.h"
#include "VectorVMIR.h"
#include "VectorVMSpirvLowerOps.h"
#include "ShaderFormatVectorVM.h"
#include "VectorVM.h"
#include "Containers/Map.h"

#include "SpirvCommon.h"

DEFINE_LOG_CATEGORY_STATIC(LogVVMSpirvToIR, Log, All);

THIRD_PARTY_INCLUDES_START
#include "spirv/unified1/GLSL.std.450.h"
THIRD_PARTY_INCLUDES_END

// ---------------------------------------------------------------------------
// Internal structures
// ---------------------------------------------------------------------------

namespace
{

struct FSpvInstr
{
	SpvOp    Op        = SpvOpNop;
	uint32   TypeId    = 0;
	uint32   ResultId  = 0;
	TArray<uint32> Operands;
	uint32   WordOffset = 0;
};

enum class ESpvScalarKind : uint8
{
	Float, Int, Bool, Void, Unknown,
};

struct FSpvTypeInfo
{
	ESpvScalarKind Kind       = ESpvScalarKind::Unknown;
	uint32         Width      = 0;
	bool           bSigned    = true;
	uint32         VecCount   = 1;
	uint32         ElemTypeId = 0;
};

enum class EVVMIntrinsicKind : uint8
{
	Unknown,
	InputDataFloat, InputDataInt, InputDataHalf,
	InputDataNoAdvanceFloat, InputDataNoAdvanceInt, InputDataNoAdvanceHalf,
	OutputDataFloat, OutputDataInt, OutputDataHalf,
	ExecIndex, ExecIndexf,
	AcquireIndex, AcquireID, UpdateID,
	EnterStatScope, ExitStatScope,
	Rand, ModuloFunc, NoiseFunc,
	ExternalFunc,
};

struct FSpvFuncInfo
{
	FString            Name;
	EVVMIntrinsicKind  IntrinsicKind  = EVVMIntrinsicKind::Unknown;
	bool               bHasBody       = false;
	bool               bImpureCall    = false;
	int32              FirstInstrIdx  = INDEX_NONE;
	int32              LastInstrIdx   = INDEX_NONE;
	TArray<uint32>     ParamTypeIds;
	TArray<FString>    ParamNames;
	/** Per parameter: whether the body stores through it (directly or via an access chain), i.e. it is an out parameter. */
	TArray<bool>       ParamWritten;
};

struct FSpvConstInfo
{
	uint32 TypeId    = 0;
	uint32 RawValue  = 0;
};

struct FSpvVarInfo
{
	uint32 PointeeTypeId  = 0;
	uint32 CurrentValueId = 0;
};

// ---------------------------------------------------------------------------
// SPIR-V binary helpers
// ---------------------------------------------------------------------------

bool ParseSpirvBinary(TArrayView<const uint32> Words, TArray<FSpvInstr>& OutInstrs, FString& OutError)
{
	if (Words.Num() < 5)
	{
		OutError = TEXT("SPIR-V binary too short");
		return false;
	}
	if (Words[0] != SpvMagicNumber)
	{
		OutError = FString::Printf(TEXT("Invalid SPIR-V magic 0x%08X"), Words[0]);
		return false;
	}
	if (Words[4] != 0)
	{
		OutError = TEXT("Malformed SPIR-V: reserved header word[4] non-zero");
		return false;
	}

	auto HasResultTypeAndId = [](SpvOp Op) -> bool
	{
		switch (Op)
		{
		case SpvOpUndef: case SpvOpConstant: case SpvOpConstantTrue: case SpvOpConstantFalse:
		case SpvOpConstantComposite: case SpvOpConstantNull: case SpvOpVariable:
		case SpvOpLoad: case SpvOpAccessChain: case SpvOpInBoundsAccessChain:
		case SpvOpFunctionCall:
		case SpvOpFAdd: case SpvOpFSub: case SpvOpFMul: case SpvOpFDiv:
		case SpvOpFNegate: case SpvOpFRem: case SpvOpFMod:
		case SpvOpIAdd: case SpvOpISub: case SpvOpIMul: case SpvOpSNegate:
		case SpvOpSDiv: case SpvOpUDiv: case SpvOpSRem: case SpvOpSMod: case SpvOpUMod:
		case SpvOpShiftLeftLogical: case SpvOpShiftRightArithmetic: case SpvOpShiftRightLogical:
		case SpvOpBitwiseOr: case SpvOpBitwiseXor: case SpvOpBitwiseAnd: case SpvOpNot:
		case SpvOpLogicalAnd: case SpvOpLogicalOr: case SpvOpLogicalNot:
		case SpvOpLogicalEqual: case SpvOpLogicalNotEqual:
		case SpvOpIEqual: case SpvOpINotEqual:
		case SpvOpSLessThan: case SpvOpSLessThanEqual: case SpvOpSGreaterThan: case SpvOpSGreaterThanEqual:
		case SpvOpULessThan: case SpvOpULessThanEqual: case SpvOpUGreaterThan: case SpvOpUGreaterThanEqual:
		case SpvOpFOrdEqual: case SpvOpFOrdNotEqual:
		case SpvOpFOrdLessThan: case SpvOpFOrdLessThanEqual:
		case SpvOpFOrdGreaterThan: case SpvOpFOrdGreaterThanEqual:
		case SpvOpFUnordEqual: case SpvOpFUnordNotEqual:
		case SpvOpFUnordLessThan: case SpvOpFUnordLessThanEqual:
		case SpvOpFUnordGreaterThan: case SpvOpFUnordGreaterThanEqual:
		case SpvOpSelect:
		case SpvOpConvertFToS: case SpvOpConvertFToU: case SpvOpConvertSToF: case SpvOpConvertUToF:
		case SpvOpFConvert: case SpvOpSConvert: case SpvOpUConvert:
		case SpvOpSatConvertSToU: case SpvOpSatConvertUToS: case SpvOpQuantizeToF16:
		case SpvOpBitcast:
		case SpvOpAny: case SpvOpAll:
		case SpvOpIsNan: case SpvOpIsInf: case SpvOpIsFinite: case SpvOpIsNormal: case SpvOpSignBitSet:
		case SpvOpLessOrGreater: case SpvOpOrdered: case SpvOpUnordered:
		case SpvOpBitFieldInsert: case SpvOpBitFieldSExtract: case SpvOpBitFieldUExtract:
		case SpvOpBitReverse: case SpvOpBitCount:
		case SpvOpVectorInsertDynamic: case SpvOpOuterProduct:
		case SpvOpCompositeExtract: case SpvOpCompositeConstruct: case SpvOpCompositeInsert:
		case SpvOpVectorExtractDynamic: case SpvOpVectorShuffle:
		case SpvOpDot: case SpvOpVectorTimesScalar: case SpvOpMatrixTimesScalar:
		case SpvOpTranspose: case SpvOpVectorTimesMatrix: case SpvOpMatrixTimesVector:
		case SpvOpMatrixTimesMatrix:
		case SpvOpExtInst:
		case SpvOpFunction: case SpvOpFunctionParameter:
		case SpvOpPhi: case SpvOpCopyObject:
			return true;
		default:
			return false;
		}
	};

	auto HasResultIdOnly = [](SpvOp Op) -> bool
	{
		switch (Op)
		{
		case SpvOpTypeVoid: case SpvOpTypeBool: case SpvOpTypeInt: case SpvOpTypeFloat:
		case SpvOpTypeVector: case SpvOpTypeMatrix: case SpvOpTypeArray:
		case SpvOpTypeRuntimeArray: case SpvOpTypeStruct:
		case SpvOpTypePointer: case SpvOpTypeFunction:
		case SpvOpExtInstImport: case SpvOpLabel:
			return true;
		default:
			return false;
		}
	};

	const FSpirvConstIterator End(Words.GetData() + Words.Num());
	for (FSpirvConstIterator It(Words.GetData(), true); It != End; ++It)
	{
		const SpvOp   Op        = It.Opcode();
		const uint32  WordCount = It.WordCount();

		if (WordCount == 0 || *It + WordCount > Words.GetData() + Words.Num())
		{
			OutError = FString::Printf(TEXT("Malformed SPIR-V at word %u"), (uint32)(*It - Words.GetData()));
			return false;
		}

		FSpvInstr& Instr   = OutInstrs.AddDefaulted_GetRef();
		Instr.Op           = Op;
		Instr.WordOffset   = (uint32)(*It - Words.GetData());
		int32 ExtraStart   = 1;

		if (HasResultTypeAndId(Op))
		{
			if (WordCount < 3)
			{
				OutError = TEXT("Instruction missing type/id");
				return false;
			}
			Instr.TypeId   = It.Operand(1);
			Instr.ResultId = It.Operand(2);
			ExtraStart     = 3;
		}
		else if (HasResultIdOnly(Op))
		{
			if (WordCount < 2)
			{
				OutError = TEXT("Instruction missing result id");
				return false;
			}
			Instr.ResultId = It.Operand(1);
			ExtraStart     = 2;
		}

		for (uint32 w = ExtraStart; w < WordCount; ++w)
		{
			Instr.Operands.Add(It.Operand(w));
		}
	}
	return true;
}

FString ReadSpvString(const uint32* Words, int32 /*NumWords*/)
{
	return FString(ANSI_TO_TCHAR(reinterpret_cast<const ANSICHAR*>(Words)));
}

// Returns the number of component-wise source args for a GLSLstd450 ExtInst op, or INDEX_NONE if the op is
// cross-component or not handled by ScalarizePrePass.
int32 GetGlslExtInstArgCount(uint32 ExtOp)
{
	switch (ExtOp)
	{
	case GLSLstd450Round: case GLSLstd450RoundEven: case GLSLstd450Trunc:
	case GLSLstd450FAbs:  case GLSLstd450SAbs:
	case GLSLstd450FSign: case GLSLstd450SSign:
	case GLSLstd450Floor: case GLSLstd450Ceil:  case GLSLstd450Fract:
	case GLSLstd450Radians: case GLSLstd450Degrees:
	case GLSLstd450Sin:  case GLSLstd450Cos:  case GLSLstd450Tan:
	case GLSLstd450Asin: case GLSLstd450Acos: case GLSLstd450Atan:
	case GLSLstd450Sinh: case GLSLstd450Cosh: case GLSLstd450Tanh:
	case GLSLstd450Asinh: case GLSLstd450Acosh: case GLSLstd450Atanh:
	case GLSLstd450Exp:  case GLSLstd450Log:  case GLSLstd450Exp2: case GLSLstd450Log2:
	case GLSLstd450Sqrt: case GLSLstd450InverseSqrt:
		return 1;
	case GLSLstd450Atan2: case GLSLstd450Pow:
	case GLSLstd450FMin: case GLSLstd450UMin: case GLSLstd450SMin:
	case GLSLstd450FMax: case GLSLstd450UMax: case GLSLstd450SMax:
	case GLSLstd450Step:
	case GLSLstd450NMin: case GLSLstd450NMax:
		return 2;
	case GLSLstd450FClamp: case GLSLstd450UClamp: case GLSLstd450SClamp:
	case GLSLstd450FMix:
	case GLSLstd450SmoothStep:
	case GLSLstd450Fma:
	case GLSLstd450NClamp:
		return 3;
	default:
		return INDEX_NONE;
	}
}

// ---------------------------------------------------------------------------
// FIrNodeRef - lightweight reference to one output of an FIrNode
// ---------------------------------------------------------------------------

struct FIrNodeRef
{
	FIrNode* Node      = nullptr;
	uint8    OutputIdx = 0;

	bool IsValid() const
	{
		return Node != nullptr;
	}
};

// ---------------------------------------------------------------------------
// FSpirvToIrTranslator
// ---------------------------------------------------------------------------

class FSpirvToIrTranslator
{
public:
	FSpirvToIrTranslator(
	    TArrayView<const uint32>            InSpirv,
	    const FShaderCompilerInput&         InInput,
	    FIrModule&                          InModule,
	    FString&                            InOutErrors,
	    const TArray<TPair<FString,uint32>>* InDeclaredCbufferLayout,
	    const TMap<FString,uint32>*          InDeclaredMemberCStructOffsets
	)
	    : SpirvWords(InSpirv)
	    , Input(InInput)
	    , Module(InModule)
	    , OutErrors(InOutErrors)
	    , DeclaredCbufferLayout(InDeclaredCbufferLayout)
	    , DeclaredMemberCStructOffsets(InDeclaredMemberCStructOffsets)
	{
	}

	bool Run();

private:
	// ---- inputs ----
	TArrayView<const uint32>             SpirvWords;
	const FShaderCompilerInput&          Input;
	FIrModule&                           Module;
	FString&                             OutErrors;
	const TArray<TPair<FString,uint32>>* DeclaredCbufferLayout          = nullptr;
	const TMap<FString,uint32>*          DeclaredMemberCStructOffsets    = nullptr;

	// ---- SPIR-V parsing tables ----
	TArray<FSpvInstr>                    Instrs;
	TMap<uint32, FSpvTypeInfo>           Types;
	TMap<uint32, FSpvConstInfo>          Constants;
	TMap<uint32, FSpvFuncInfo>           Functions;
	TMap<uint32, FString>                Names;
	TMap<uint32, FSpvVarInfo>            Variables;
	TSet<uint32>                         UniformVarIds;
	TMap<uint32, uint32>                 UniformVarTypeIds;
	TMap<FString, int32>                 UniformMemberConstIdx;          // key -> byte offset
	TMap<FString, uint32>                UniformMemberMatrixStrideIdx;

	TMap<uint32, TArray<uint32>>         StructMemberTypes;
	TMap<uint32, TMap<uint32,uint32>>    StructMemberByteOffsets;
	TMap<uint32, TMap<uint32,FString>>   StructMemberNames;
	TMap<uint32, TMap<uint32,uint32>>    StructMemberMatrixStride;
	TMap<uint32, uint32>                 SpirvIdMatrixStride;
	TMap<uint32, uint32>                 UniformVarBaseOffsets;
	uint32                               CbufferTotalSizeBytes = 0;

	TMap<uint32, TArray<uint32>>         ConstantComposites;
	TMap<uint32, uint32>                 VectorComponentsInnerSize;      // for matrix composite-extract
	uint32                               GlslExtSetId  = 0;
	uint32                               EntryFuncId   = 0;

	// ---- IR build state ----
	TMap<uint32, FIrNodeRef>             SpvScalars;     // SpvId -> scalar IR node ref
	TMap<uint32, TArray<FIrNodeRef>>     SpvVecs;        // SpvId -> vector of scalar IR node refs
	// For matrix results: flat column-major storage in SpvVecs, NumRows tracked here so OpCompositeExtract[col][row]
	// can compute flatIdx = col * NumRows + row.
	TMap<uint32, uint32>                 MatrixInnerSizes; // matId -> NumRows
	TMap<int32,  FIrNode*>               CbufferNodeByOffset; // byte offset -> CbufferLoad node (module-level)
	FIrBlock*                            CurrentBlock    = nullptr;
	FIrFunction*                         CurrentFunction = nullptr;

	// ---- Control flow / phi state ----
	// VectorVM has no branches: every block executes, and an OpPhi becomes a select chain on the conditions under which
	// each incoming edge is taken. Those conditions are computed relative to the selection header that dominates the
	// phi's block, since the phi's value only matters when that header executes.
	struct FSpvBlockCfg
	{
		TArray<uint32> Preds;
		SpvOp          TermOp = SpvOpNop;
		TArray<uint32> TermOperands;
	};
	/** Condition for a block or edge; an invalid Ref means always taken. */
	struct FPathPred
	{
		FIrNodeRef Ref;
		bool       bNegated = false;

		bool IsAlwaysTrue() const
		{
			return !Ref.IsValid();
		}
	};
	TMap<uint32, FSpvBlockCfg> BlockCfg;          // block label -> predecessors and terminator
	TMap<uint32, uint32>       MergeToHeader;     // OpSelectionMerge target -> header block label
	TMap<uint64, FPathPred>    BlockPredCache;    // (block << 32 | header) -> predicate
	TMap<uint64, FPathPred>    TermPredCache;     // (from << 32 | to) -> terminator predicate
	TSet<uint32>               BlockPredInProgress;
	TMap<uint32, bool>         BlockAlwaysRuns;   // block label -> runs on every path through the entry function
	uint32                     EntryBlockLabelId   = 0;
	uint32                     CurrentBlockLabelId = 0;

	// ---- Scalarization pre-pass state ----
	TMap<uint32, TArray<uint32>>         ScalarComponentIds; // vecId -> [comp0Id, comp1Id, ...]
	TMap<uint32, TPair<uint32,uint32>>   ScalarCompParent;   // compId -> (vecId, compIdx)
	// Populated in ScalarizePrePass from the FULL instruction stream (before global declarations are stripped). Used by
	// LookupMatrixDims / LookupVecCount to resolve global constants (e.g. OpConstantComposite of a matrix type) whose
	// definitions are no longer in Instrs.
	TMap<uint32, uint32>                 AllSpvIdTypes;      // SpvId -> TypeId (all instructions)

	// ---- Helpers ----
	bool           Fail(const TCHAR* Fmt, ...);
	EIrScalarKind  ToIrKind(ESpvScalarKind K) const;
	ESpvScalarKind GetTypeKind(uint32 TypeId) const;
	uint32         GetVecCount(uint32 TypeId) const;
	void           AppendToBlock(FIrNode* Node);
	FIrNode*       GetOrMakeCbufferLoad(EIrScalarKind Kind, int32 ByteOffset);
	bool           ResolveScalar(uint32 SpvId, FIrNodeRef& Out, const TCHAR* Context);
	bool           ResolveVecComponent(uint32 SpvId, uint32 CompIdx, FIrNodeRef& Out, const TCHAR* Context);
	bool           GetConstUInt(const TArray<uint32>& Args, int32 ArgIdx, uint32& OutVal, const TCHAR* ErrCtx);
	FIrNode*       EmitNode(EVvmIrOp Op, EIrScalarKind Kind, uint32 SpvId, bool bAlwaysLive, TArrayView<const FIrNodeRef> Inputs);
	FIrNode*       EmitNode(EVvmIrOp Op, EIrScalarKind Kind, uint32 SpvId, bool bAlwaysLive);

	// Lazy-populates SpvVecs[CompositeId] from ScalarComponentIds or ConstantComposites so OpCompositeExtract can find
	// the components.
	bool EnsureVecComponents(uint32 CompositeId);

	// Look up the vector width of SpvId by scanning Instrs for its TypeId. Returns 1 if SpvId is scalar or not found.
	uint32 LookupVecCount(uint32 SpvId) const;

	// Look up matrix dimensions of SpvId by scanning Instrs for its TypeId. Sets OutCols and OutRows; returns false if
	// not found.
	bool LookupMatrixDims(uint32 SpvId, uint32& OutCols, uint32& OutRows) const;

	// Struct, vector and matrix values are stored in SpvVecs as one flat list of scalars (struct members in order,
	// matrices column-major). These map a type and an index path onto that list.
	uint32 GetFlatWidth(uint32 TypeId) const;
	uint32 GetPointeeTypeId(uint32 PtrOrVarId) const;
	/**
	 * Walks Indices (struct member / vector component / matrix column) from TypeId and returns the flat offset and the
	 * type reached. Returns false if a step is not over a known struct, vector or matrix type.
	 */
	bool WalkFlatIndices(uint32 TypeId, TArrayView<const uint32> Indices, uint32& OutOffset, uint32& OutTypeId) const;
	/** Scalar kind of flat component FlatIdx of TypeId (struct members can differ in kind). Unknown if out of range. */
	ESpvScalarKind GetFlatLeafKind(uint32 TypeId, uint32 FlatIdx) const;
	/** Registers ResultId as the Width-component slice of Flat starting at Offset (a scalar when Width is 1). */
	bool AddFlatSlice(uint32 ResultId, const TArray<FIrNodeRef>& Flat, uint32 Offset, uint32 TypeId, const TCHAR* Context);
	/** Appends one zero literal per flat component of TypeId, each with its scalar's kind (struct members can differ). */
	void AppendZeroFlat(uint32 TypeId, TArray<FIrNodeRef>& OutFlat);
	/**
	 * Rows per column of matrix value SpvId, or 0 if it is not a matrix. Producers record it in MatrixInnerSizes;
	 * values whose producer does not (OpPhi, for one) fall back to their SPIR-V type.
	 */
	uint32 GetMatrixNumRows(uint32 SpvId) const;

	// ---- Control flow predicates for OpPhi ----
	void       BuildControlFlowGraph();
	bool       PostDominates(uint32 BlockId, uint32 HeaderId) const;
	bool       IsSideEffectingCall(const FSpvFuncInfo& Func) const;
	bool       GetBlockPred(uint32 BlockId, uint32 HeaderId, FPathPred& Out);
	bool       GetEdgePred(uint32 FromId, uint32 ToId, uint32 HeaderId, FPathPred& Out);
	bool       GetTerminatorPred(uint32 FromId, uint32 ToId, FPathPred& Out);
	FIrNodeRef MaterializePred(const FPathPred& Pred);
	FPathPred  AndPred(const FPathPred& A, const FPathPred& B);
	FPathPred  OrPred(const FPathPred& A, const FPathPred& B);

	// ---- Passes ----
	EVVMIntrinsicKind ClassifyFunction(const FString& Name) const;
	bool              BuildModuleTables();
	bool              BuildCbufferLayout();
	void              ScalarizePrePass();

	// ---- Per-instruction handlers ----
	bool ProcessInstr(const FSpvInstr& Instr);
	bool HandleIntrinsicCall(const FSpvInstr& Instr, FSpvFuncInfo& Func);
	bool HandleExternalCall(const FSpvInstr& Instr, FSpvFuncInfo& Func);
	bool HandleExtInst(const FSpvInstr& Instr);

	FString IdStr(uint32 Id) const
	{
		if (const FString* N = Names.Find(Id))
		{
			return FString::Printf(TEXT("%%%s(%u)"), **N, Id);
		}
		return FString::Printf(TEXT("%%%u"), Id);
	}
};

// ---------------------------------------------------------------------------
// FSpirvToIrTranslator - helpers
// ---------------------------------------------------------------------------

bool FSpirvToIrTranslator::Fail(const TCHAR* Fmt, ...)
{
	va_list Args;
	va_start(Args, Fmt);
	TCHAR Buffer[2048];
	FCString::GetVarArgs(Buffer, UE_ARRAY_COUNT(Buffer), Fmt, Args);
	va_end(Args);
	OutErrors = Buffer;
	UE_LOGF(LogVVMSpirvToIR, Error, "%ls", *OutErrors);
	return false;
}

EIrScalarKind FSpirvToIrTranslator::ToIrKind(ESpvScalarKind K) const
{
	switch (K)
	{
	case ESpvScalarKind::Float: return EIrScalarKind::Float;
	case ESpvScalarKind::Int:   return EIrScalarKind::Int;
	case ESpvScalarKind::Bool:  return EIrScalarKind::Int;   // VVM treats bool as int32
	default:                    return EIrScalarKind::Void;
	}
}

ESpvScalarKind FSpirvToIrTranslator::GetTypeKind(uint32 TypeId) const
{
	if (const FSpvTypeInfo* T = Types.Find(TypeId))
	{
		if (T->Kind == ESpvScalarKind::Unknown && T->ElemTypeId != 0)
		{
			return GetTypeKind(T->ElemTypeId);
		}
		return T->Kind;
	}
	return ESpvScalarKind::Unknown;
}

uint32 FSpirvToIrTranslator::GetVecCount(uint32 TypeId) const
{
	if (const FSpvTypeInfo* T = Types.Find(TypeId))
	{
		if (T->Kind == ESpvScalarKind::Unknown && T->ElemTypeId != 0)
		{
			return GetVecCount(T->ElemTypeId);
		}
		return T->VecCount;
	}
	return 1;
}

void FSpirvToIrTranslator::AppendToBlock(FIrNode* Node)
{
	check(CurrentBlock != nullptr);
	Node->Block    = CurrentBlock;
	Node->BlockPos = CurrentBlock->Nodes.Num();
	CurrentBlock->Nodes.Add(Node);
}

FIrNode* FSpirvToIrTranslator::GetOrMakeCbufferLoad(EIrScalarKind Kind, int32 ByteOffset)
{
	if (FIrNode** Existing = CbufferNodeByOffset.Find(ByteOffset))
	{
		return *Existing;
	}
	FIrNode* Node = Module.MakeNode(EVvmIrOp::CbufferLoad, Kind, 0, false);
	Node->Payload.CbufferLoad.ByteOffset = ByteOffset;
	// NOT appended to any block - module-level singleton.
	CbufferNodeByOffset.Add(ByteOffset, Node);
	return Node;
}

bool FSpirvToIrTranslator::ResolveScalar(uint32 SpvId, FIrNodeRef& Out, const TCHAR* Context)
{
	if (FIrNodeRef* Found = SpvScalars.Find(SpvId))
	{
		Out = *Found;
		return true;
	}
	if (TArray<FIrNodeRef>* Comps = SpvVecs.Find(SpvId))
	{
		if (Comps->Num() == 1)
		{
			Out = (*Comps)[0];
			return true;
		}
		if (Comps->Num() > 1)
		{
			return Fail(TEXT("%s: SpvId=%s is a %d-component vector where a scalar is required"), Context, *IdStr(SpvId), Comps->Num());
		}
	}
	if (const FSpvConstInfo* C = Constants.Find(SpvId))
	{
		const ESpvScalarKind SpvKind = GetTypeKind(C->TypeId);
		// Preserve Bool kind so the constant table and assembly emit "True"/"False".
		const EIrScalarKind IrKind = (SpvKind == ESpvScalarKind::Bool)
			? EIrScalarKind::Bool
			: ToIrKind(SpvKind);
		Out = {Module.MakeLiteral(IrKind, C->RawValue), 0};
		return true;
	}
	// Trace through OpVariable pointer: look up the last value stored to this variable.
	if (const FSpvVarInfo* V = Variables.Find(SpvId))
	{
		if (V->CurrentValueId != 0 && V->CurrentValueId != SpvId)
		{
			return ResolveScalar(V->CurrentValueId, Out, Context);
		}
		// Uniform (cbuffer) variable - no stores tracked; generate a scalar CbufferLoad.
		if (UniformVarIds.Contains(SpvId))
		{
			if (const uint32* BaseOff = UniformVarBaseOffsets.Find(SpvId))
			{
				const EIrScalarKind IrK = ToIrKind(GetTypeKind(V->PointeeTypeId));
				Out = {GetOrMakeCbufferLoad(IrK, (int32)*BaseOff), 0};
				SpvScalars.Add(SpvId, Out);
				return true;
			}
		}
	}
	return Fail(TEXT("%s: cannot resolve SpvId=%s"), Context, *IdStr(SpvId));
}

bool FSpirvToIrTranslator::ResolveVecComponent(uint32 SpvId, uint32 CompIdx, FIrNodeRef& Out, const TCHAR* Context)
{
	if (FIrNodeRef* Found = SpvScalars.Find(SpvId))
	{
		Out = *Found;  // scalar -> broadcast
		return true;
	}
	// Lazily populate SpvVecs from ScalarComponentIds or ConstantComposites if needed.
	EnsureVecComponents(SpvId);
	if (TArray<FIrNodeRef>* Comps = SpvVecs.Find(SpvId))
	{
		if (Comps->IsValidIndex((int32)CompIdx))
		{
			Out = (*Comps)[CompIdx];
		}
		else if (!Comps->IsEmpty())
		{
			Out = (*Comps)[0];
		}
		else
		{
			return Fail(TEXT("%s: empty vec for SpvId=%u"), Context, SpvId);
		}
		return true;
	}
	if (const TArray<uint32>* Constituents = ConstantComposites.Find(SpvId))
	{
		const uint32 Idx = FMath::Min(CompIdx, (uint32)Constituents->Num() - 1);
		return ResolveScalar((*Constituents)[Idx], Out, Context);
	}
	if (const FSpvConstInfo* C = Constants.Find(SpvId))
	{
		const ESpvScalarKind SpvKind = GetTypeKind(C->TypeId);
		const EIrScalarKind IrKind = (SpvKind == ESpvScalarKind::Bool)
			? EIrScalarKind::Bool
			: ToIrKind(SpvKind);
		Out = {Module.MakeLiteral(IrKind, C->RawValue), 0};
		return true;
	}
	return Fail(TEXT("%s: cannot resolve component %u of SpvId=%s"), Context, CompIdx, *IdStr(SpvId));
}

bool FSpirvToIrTranslator::GetConstUInt(const TArray<uint32>& Args, int32 ArgIdx, uint32& OutVal, const TCHAR* ErrCtx)
{
	if (!Args.IsValidIndex(ArgIdx))
	{
		return Fail(TEXT("%s: too few args (need index %d)"), ErrCtx, ArgIdx);
	}

	uint32 SpvId = Args[ArgIdx];

	if (const FSpvConstInfo* C = Constants.Find(SpvId))
	{
		OutVal = C->RawValue;
		return true;
	}

	// Trace through OpLoad / OpVariable -> OpStore
	uint32 PtrId = 0;
	for (const FSpvInstr& SI : Instrs)
	{
		if (SI.ResultId != SpvId)
		{
			continue;
		}
		if (SI.Op == SpvOpLoad && SI.Operands.Num() >= 1)
		{
			PtrId = SI.Operands[0];
			break;
		}
		if (SI.Op == SpvOpVariable)
		{
			PtrId = SpvId;
			break;
		}
		break;
	}
	if (PtrId != 0)
	{
		// This scan ignores program order, so it is only exact when the variable is written once.
		uint32 StoredId = 0;
		int32 NumStores = 0;
		for (const FSpvInstr& SI : Instrs)
		{
			if (SI.Op == SpvOpStore && SI.Operands.Num() >= 2 && SI.Operands[0] == PtrId)
			{
				StoredId = SI.Operands[1];
				++NumStores;
			}
		}
		if (NumStores == 1)
		{
			if (const FSpvConstInfo* C = Constants.Find(StoredId))
			{
				OutVal = C->RawValue;
				return true;
			}
		}
	}

	return Fail(TEXT("%s: arg[%d] (SpvId=%u) must be a compile-time constant"), ErrCtx, ArgIdx, SpvId);
}

FIrNode* FSpirvToIrTranslator::EmitNode(EVvmIrOp Op, EIrScalarKind Kind, uint32 SpvId, bool bAlwaysLive, TArrayView<const FIrNodeRef> Inputs)
{
	FIrNode* Node = Module.MakeNode(Op, Kind, SpvId, bAlwaysLive);
	Node->Inputs.SetNum(Inputs.Num());
	for (int32 i = 0; i < Inputs.Num(); ++i)
	{
		Module.Connect(Inputs[i].Node, Inputs[i].OutputIdx, Node, (uint8)i);
	}
	AppendToBlock(Node);
	return Node;
}

FIrNode* FSpirvToIrTranslator::EmitNode(EVvmIrOp Op, EIrScalarKind Kind, uint32 SpvId, bool bAlwaysLive)
{
	return EmitNode(Op, Kind, SpvId, bAlwaysLive, {});
}

bool FSpirvToIrTranslator::EnsureVecComponents(uint32 CompositeId)
{
	if (SpvVecs.Contains(CompositeId))
	{
		return true;
	}

	if (const TArray<uint32>* ScalarComps = ScalarComponentIds.Find(CompositeId))
	{
		TArray<FIrNodeRef>& Comps = SpvVecs.Add(CompositeId);
		for (uint32 CompId : *ScalarComps)
		{
			FIrNodeRef Ref;
			if (!ResolveScalar(CompId, Ref, TEXT("EnsureVecComponents")))
			{
				return false;
			}
			Comps.Add(Ref);
		}
		return true;
	}

	if (const TArray<uint32>* Constituents = ConstantComposites.Find(CompositeId))
	{
		TArray<FIrNodeRef>& Comps = SpvVecs.Add(CompositeId);
		for (uint32 ConstId : *Constituents)
		{
			if (const TArray<uint32>* SubConsts = ConstantComposites.Find(ConstId))
			{
				for (uint32 RowId : *SubConsts)
				{
					FIrNodeRef Ref;
					if (!ResolveScalar(RowId, Ref, TEXT("EnsureVecComponents.Row")))
					{
						return false;
					}
					Comps.Add(Ref);
				}
			}
			else
			{
				FIrNodeRef Ref;
				if (!ResolveScalar(ConstId, Ref, TEXT("EnsureVecComponents.Const")))
				{
					return false;
				}
				Comps.Add(Ref);
			}
		}
		return true;
	}

	// OpConstantNull or OpUndef of a composite type: one zero literal per flat component. OpCompositeInsert chains
	// often start from an undefined vector, matrix or struct.
	if (const FSpvConstInfo* C = Constants.Find(CompositeId))
	{
		if (GetFlatWidth(C->TypeId) > 1)
		{
			TArray<FIrNodeRef> Comps;
			AppendZeroFlat(C->TypeId, Comps);
			const FSpvTypeInfo* T = Types.Find(C->TypeId);
			const FSpvTypeInfo* ColType = T != nullptr ? Types.Find(T->ElemTypeId) : nullptr;
			if (ColType != nullptr && ColType->VecCount > 1)
			{
				MatrixInnerSizes.Add(CompositeId, ColType->VecCount);
			}
			SpvVecs.Add(CompositeId, MoveTemp(Comps));
			return true;
		}
	}

	return false; // caller must check
}

uint32 FSpirvToIrTranslator::LookupVecCount(uint32 SpvId) const
{
	for (const FSpvInstr& SI : Instrs)
	{
		if (SI.ResultId == SpvId && SI.TypeId != 0)
		{
			return GetVecCount(SI.TypeId);
		}
	}
	// Fallback: global declarations (e.g. OpConstantComposite) are stripped from Instrs after ScalarizePrePass -
	// resolve via AllSpvIdTypes which covers all instructions.
	if (const uint32* TypeId = AllSpvIdTypes.Find(SpvId))
	{
		return GetVecCount(*TypeId);
	}
	return 1;
}

bool FSpirvToIrTranslator::LookupMatrixDims(uint32 SpvId, uint32& OutCols, uint32& OutRows) const
{
	auto TryFromTypeId = [&](uint32 TypeId) -> bool
	{
		const FSpvTypeInfo* MatType = Types.Find(TypeId);
		if (!MatType)
		{
			return false;
		}
		OutCols = MatType->VecCount;
		const FSpvTypeInfo* ColType = Types.Find(MatType->ElemTypeId);
		OutRows = ColType ? ColType->VecCount : OutCols;
		return OutCols > 0 && OutRows > 0;
	};

	for (const FSpvInstr& SI : Instrs)
	{
		if (SI.ResultId == SpvId && SI.TypeId != 0)
		{
			return TryFromTypeId(SI.TypeId);
		}
	}
	// Fallback: global declarations (e.g. OpConstantComposite of a matrix type) are stripped from Instrs after
	// ScalarizePrePass - resolve via AllSpvIdTypes.
	if (const uint32* TypeId = AllSpvIdTypes.Find(SpvId))
	{
		return TryFromTypeId(*TypeId);
	}
	return false;
}

uint32 FSpirvToIrTranslator::GetFlatWidth(uint32 TypeId) const
{
	if (const TArray<uint32>* Members = StructMemberTypes.Find(TypeId))
	{
		uint32 Width = 0;
		for (uint32 MemberTypeId : *Members)
		{
			Width += GetFlatWidth(MemberTypeId);
		}
		return Width;
	}
	if (const FSpvTypeInfo* T = Types.Find(TypeId))
	{
		if (T->Kind == ESpvScalarKind::Unknown && T->ElemTypeId != 0)
		{
			return GetFlatWidth(T->ElemTypeId);
		}
		if (T->VecCount > 1 && T->ElemTypeId != 0)
		{
			return T->VecCount * GetFlatWidth(T->ElemTypeId);
		}
	}
	return 1;
}

ESpvScalarKind FSpirvToIrTranslator::GetFlatLeafKind(uint32 TypeId, uint32 FlatIdx) const
{
	if (const TArray<uint32>* Members = StructMemberTypes.Find(TypeId))
	{
		for (uint32 MemberTypeId : *Members)
		{
			const uint32 MemberWidth = GetFlatWidth(MemberTypeId);
			if (FlatIdx < MemberWidth)
			{
				return GetFlatLeafKind(MemberTypeId, FlatIdx);
			}
			FlatIdx -= MemberWidth;
		}
		return ESpvScalarKind::Unknown;
	}
	return FlatIdx < GetFlatWidth(TypeId) ? GetTypeKind(TypeId) : ESpvScalarKind::Unknown;
}

uint32 FSpirvToIrTranslator::GetPointeeTypeId(uint32 PtrOrVarId) const
{
	if (const FSpvVarInfo* V = Variables.Find(PtrOrVarId))
	{
		if (V->PointeeTypeId != 0)
		{
			return V->PointeeTypeId;
		}
	}
	if (const uint32* PtrTypeId = AllSpvIdTypes.Find(PtrOrVarId))
	{
		if (const FSpvTypeInfo* PtrType = Types.Find(*PtrTypeId))
		{
			if (PtrType->Kind == ESpvScalarKind::Unknown)
			{
				return PtrType->ElemTypeId;
			}
		}
	}
	return 0;
}

bool FSpirvToIrTranslator::WalkFlatIndices(uint32 TypeId, TArrayView<const uint32> Indices, uint32& OutOffset, uint32& OutTypeId) const
{
	OutOffset = 0;
	for (uint32 Index : Indices)
	{
		if (const TArray<uint32>* Members = StructMemberTypes.Find(TypeId))
		{
			if (!Members->IsValidIndex((int32)Index))
			{
				return false;
			}
			for (uint32 m = 0; m < Index; ++m)
			{
				OutOffset += GetFlatWidth((*Members)[(int32)m]);
			}
			TypeId = (*Members)[(int32)Index];
			continue;
		}
		const FSpvTypeInfo* T = Types.Find(TypeId);
		if (T == nullptr || T->VecCount <= 1 || T->ElemTypeId == 0 || Index >= T->VecCount)
		{
			return false;
		}
		OutOffset += Index * GetFlatWidth(T->ElemTypeId);
		TypeId = T->ElemTypeId;
	}
	OutTypeId = TypeId;
	return true;
}

bool FSpirvToIrTranslator::AddFlatSlice(uint32 ResultId, const TArray<FIrNodeRef>& Flat, uint32 Offset, uint32 TypeId, const TCHAR* Context)
{
	const uint32 Width = GetFlatWidth(TypeId);
	if (Offset + Width > (uint32)Flat.Num())
	{
		return Fail(TEXT("%s: components [%u, %u) are outside the %d-component value"), Context, Offset, Offset + Width, Flat.Num());
	}
	if (Width == 1)
	{
		SpvScalars.Add(ResultId, Flat[(int32)Offset]);
		return true;
	}

	TArray<FIrNodeRef> Slice(Flat.GetData() + Offset, (int32)Width);
	uint32 NumCols = 0;
	uint32 NumRows = 0;
	if (const FSpvTypeInfo* T = Types.Find(TypeId))
	{
		const FSpvTypeInfo* ColType = Types.Find(T->ElemTypeId);
		if (ColType && ColType->VecCount > 1)
		{
			NumCols = T->VecCount;
			NumRows = ColType->VecCount;
		}
	}
	if (NumCols > 0)
	{
		MatrixInnerSizes.Add(ResultId, NumRows);
	}
	SpvVecs.Add(ResultId, MoveTemp(Slice));
	return true;
}

uint32 FSpirvToIrTranslator::GetMatrixNumRows(uint32 SpvId) const
{
	if (const uint32* NumRows = MatrixInnerSizes.Find(SpvId))
	{
		return *NumRows;
	}
	if (const uint32* TypeId = AllSpvIdTypes.Find(SpvId))
	{
		const FSpvTypeInfo* T = Types.Find(*TypeId);
		const FSpvTypeInfo* ColType = T != nullptr && T->VecCount > 1 ? Types.Find(T->ElemTypeId) : nullptr;
		if (ColType != nullptr && ColType->VecCount > 1)
		{
			return ColType->VecCount;
		}
	}
	return 0;
}

void FSpirvToIrTranslator::AppendZeroFlat(uint32 TypeId, TArray<FIrNodeRef>& OutFlat)
{
	if (const TArray<uint32>* Members = StructMemberTypes.Find(TypeId))
	{
		for (uint32 MemberTypeId : *Members)
		{
			AppendZeroFlat(MemberTypeId, OutFlat);
		}
		return;
	}
	if (const FSpvTypeInfo* T = Types.Find(TypeId))
	{
		if (T->VecCount > 1 && T->ElemTypeId != 0)
		{
			for (uint32 i = 0; i < T->VecCount; ++i)
			{
				AppendZeroFlat(T->ElemTypeId, OutFlat);
			}
			return;
		}
	}
	OutFlat.Add({Module.MakeLiteral(ToIrKind(GetTypeKind(TypeId)), 0u), 0});
}

// ---------------------------------------------------------------------------
// ClassifyFunction
// ---------------------------------------------------------------------------

EVVMIntrinsicKind FSpirvToIrTranslator::ClassifyFunction(const FString& Name) const
{
	if (Name == TEXT("InputDataFloat"))
	{
		return EVVMIntrinsicKind::InputDataFloat;
	}
	if (Name == TEXT("InputDataInt"))
	{
		return EVVMIntrinsicKind::InputDataInt;
	}
	if (Name == TEXT("InputDataHalf"))
	{
		return EVVMIntrinsicKind::InputDataHalf;
	}
	if (Name == TEXT("InputDataNoadvanceFloat"))
	{
		return EVVMIntrinsicKind::InputDataNoAdvanceFloat;
	}
	if (Name == TEXT("InputDataNoadvanceInt"))
	{
		return EVVMIntrinsicKind::InputDataNoAdvanceInt;
	}
	if (Name == TEXT("InputDataNoadvanceHalf"))
	{
		return EVVMIntrinsicKind::InputDataNoAdvanceHalf;
	}
	if (Name == TEXT("InputDataNoadvanceBool"))
	{
		return EVVMIntrinsicKind::InputDataNoAdvanceInt;
	}
	if (Name == TEXT("OutputDataFloat"))
	{
		return EVVMIntrinsicKind::OutputDataFloat;
	}
	if (Name == TEXT("OutputDataInt"))
	{
		return EVVMIntrinsicKind::OutputDataInt;
	}
	if (Name == TEXT("OutputDataHalf"))
	{
		return EVVMIntrinsicKind::OutputDataHalf;
	}
	if (Name == TEXT("OutputDataBool"))
	{
		return EVVMIntrinsicKind::OutputDataInt;
	}
	if (Name == TEXT("InputDataBool"))
	{
		return EVVMIntrinsicKind::InputDataInt;
	}
	if (Name == TEXT("ExecIndex"))
	{
		return EVVMIntrinsicKind::ExecIndex;
	}
	if (Name == TEXT("ExecIndexf"))
	{
		return EVVMIntrinsicKind::ExecIndexf;
	}
	if (Name == TEXT("AcquireIndex"))
	{
		return EVVMIntrinsicKind::AcquireIndex;
	}
	if (Name == TEXT("AcquireID"))
	{
		return EVVMIntrinsicKind::AcquireID;
	}
	if (Name == TEXT("UpdateID"))
	{
		return EVVMIntrinsicKind::UpdateID;
	}
	if (Name == TEXT("EnterStatScope"))
	{
		return EVVMIntrinsicKind::EnterStatScope;
	}
	if (Name == TEXT("ExitStatScope"))
	{
		return EVVMIntrinsicKind::ExitStatScope;
	}
	if (Name == TEXT("rand"))
	{
		return EVVMIntrinsicKind::Rand;
	}
	if (Name == TEXT("Modulo"))
	{
		return EVVMIntrinsicKind::ModuloFunc;
	}
	if (Name == TEXT("noise"))
	{
		return EVVMIntrinsicKind::NoiseFunc;
	}
	return EVVMIntrinsicKind::ExternalFunc;
}

// ---------------------------------------------------------------------------
// BuildModuleTables
// ---------------------------------------------------------------------------

bool FSpirvToIrTranslator::BuildModuleTables()
{
	TMap<uint32, TArray<uint32>> FuncTypeParams;

	uint32 CurrentFuncId  = 0;
	bool   bInsideFunc    = false;
	bool   bFuncHasBody   = false;
	// Pointers derived from the current function's parameters -> parameter index, to find out parameters (stored to).
	TMap<uint32, int32> ParamPointers;

	for (int32 i = 0; i < Instrs.Num(); ++i)
	{
		const FSpvInstr& Instr = Instrs[i];

		switch (Instr.Op)
		{
		case SpvOpName:
			if (Instr.Operands.Num() >= 1)
			{
				Names.Add(Instr.Operands[0], ReadSpvString(Instr.Operands.GetData() + 1, Instr.Operands.Num() - 1));
			}
			break;

		case SpvOpExtInstImport:
		{
			FString SetName = ReadSpvString(Instr.Operands.GetData(), Instr.Operands.Num());
			if (SetName == TEXT("GLSL.std.450"))
			{
				GlslExtSetId = Instr.ResultId;
			}
			break;
		}

		case SpvOpEntryPoint:
			if (Instr.Operands.Num() >= 2)
			{
				EntryFuncId = Instr.Operands[1];
			}
			break;

		case SpvOpTypeVoid:
		{
			FSpvTypeInfo& T = Types.Add(Instr.ResultId);
			T.Kind = ESpvScalarKind::Void;
			break;
		}
		case SpvOpTypeBool:
		{
			FSpvTypeInfo& T = Types.Add(Instr.ResultId);
			T.Kind  = ESpvScalarKind::Bool;
			T.Width = 1;
			break;
		}
		case SpvOpTypeInt:
		{
			FSpvTypeInfo& T = Types.Add(Instr.ResultId);
			T.Kind    = ESpvScalarKind::Int;
			T.Width   = Instr.Operands.Num() > 0 ? Instr.Operands[0] : 32;
			T.bSigned = Instr.Operands.Num() > 1 ? (Instr.Operands[1] != 0) : true;
			// Every VM register is 32 bits wide, and conversions and constants are only lowered for that width.
			if (T.Width != 32)
			{
				return Fail(TEXT("%u-bit integers are not supported by VectorVM; use 32-bit int"), T.Width);
			}
			break;
		}
		case SpvOpTypeFloat:
		{
			FSpvTypeInfo& T = Types.Add(Instr.ResultId);
			T.Kind  = ESpvScalarKind::Float;
			T.Width = Instr.Operands.Num() > 0 ? Instr.Operands[0] : 32;
			if (T.Width != 32)
			{
				return Fail(TEXT("%u-bit floats (double/half) are not supported by VectorVM; use float"), T.Width);
			}
			break;
		}
		case SpvOpTypeVector:
		{
			FSpvTypeInfo& T    = Types.Add(Instr.ResultId);
			T.ElemTypeId       = Instr.Operands.Num() > 0 ? Instr.Operands[0] : 0;
			T.VecCount         = Instr.Operands.Num() > 1 ? Instr.Operands[1] : 1;
			if (const FSpvTypeInfo* Elem = Types.Find(T.ElemTypeId))
			{
				T.Kind = Elem->Kind;
			}
			break;
		}
		case SpvOpTypeMatrix:
		{
			FSpvTypeInfo& T = Types.Add(Instr.ResultId);
			T.ElemTypeId    = Instr.Operands.Num() > 0 ? Instr.Operands[0] : 0;
			T.VecCount      = Instr.Operands.Num() > 1 ? Instr.Operands[1] : 1;
			if (const FSpvTypeInfo* Elem = Types.Find(T.ElemTypeId))
			{
				T.Kind = Elem->Kind;
			}
			break;
		}
		case SpvOpTypePointer:
		{
			FSpvTypeInfo& T = Types.Add(Instr.ResultId);
			T.Kind          = ESpvScalarKind::Unknown;
			if (Instr.Operands.Num() > 1)
			{
				T.ElemTypeId = Instr.Operands[1];
			}
			break;
		}
		case SpvOpTypeFunction:
		{
			TArray<uint32>& Params = FuncTypeParams.Add(Instr.ResultId);
			for (int32 Pi = 1; Pi < Instr.Operands.Num(); ++Pi)
			{
				Params.Add(Instr.Operands[Pi]);
			}
			break;
		}

		case SpvOpConstantTrue:
		{
			FSpvConstInfo& C = Constants.Add(Instr.ResultId);
			C.TypeId   = Instr.TypeId;
			C.RawValue = 0xFFFFFFFFu;
			break;
		}
		case SpvOpConstantFalse:
		{
			FSpvConstInfo& C = Constants.Add(Instr.ResultId);
			C.TypeId   = Instr.TypeId;
			C.RawValue = 0u;
			break;
		}
		case SpvOpConstant:
		{
			FSpvConstInfo& C = Constants.Add(Instr.ResultId);
			C.TypeId   = Instr.TypeId;
			C.RawValue = Instr.Operands.Num() > 0 ? Instr.Operands[0] : 0u;
			break;
		}
		case SpvOpConstantNull:
		case SpvOpUndef:
		{
			FSpvConstInfo& C = Constants.Add(Instr.ResultId);
			C.TypeId   = Instr.TypeId;
			C.RawValue = 0u;
			break;
		}
		case SpvOpConstantComposite:
		{
			TArray<uint32>& Constituents = ConstantComposites.Add(Instr.ResultId);
			for (uint32 ConstituentId : Instr.Operands)
			{
				Constituents.Add(ConstituentId);
			}
			break;
		}

		case SpvOpTypeStruct:
			StructMemberTypes.Add(Instr.ResultId, TArray<uint32>(Instr.Operands));
			break;

		case SpvOpMemberName:
			if (Instr.Operands.Num() >= 2)
			{
				StructMemberNames.FindOrAdd(Instr.Operands[0]).Add(
				    Instr.Operands[1],
				    ReadSpvString(Instr.Operands.GetData() + 2, Instr.Operands.Num() - 2));
			}
			break;

		case SpvOpMemberDecorate:
			if (Instr.Operands.Num() >= 4 && Instr.Operands[2] == (uint32)SpvDecorationOffset)
			{
				StructMemberByteOffsets.FindOrAdd(Instr.Operands[0]).Add(Instr.Operands[1], Instr.Operands[3]);
			}
			else if (Instr.Operands.Num() >= 4 && Instr.Operands[2] == 7u /*MatrixStride*/)
			{
				StructMemberMatrixStride.FindOrAdd(Instr.Operands[0]).Add(Instr.Operands[1], Instr.Operands[3]);
			}
			break;

		case SpvOpVariable:
			if (Instr.Operands.Num() >= 1 && Instr.Operands[0] == SpvStorageClassUniform)
			{
				UniformVarIds.Add(Instr.ResultId);
				UniformVarTypeIds.Add(Instr.ResultId, Instr.TypeId);
			}
			break;

		case SpvOpFunction:
		{
			CurrentFuncId = Instr.ResultId;
			bInsideFunc   = true;
			bFuncHasBody  = false;

			FSpvFuncInfo& F = Functions.FindOrAdd(CurrentFuncId);
			F.FirstInstrIdx = i;
			ParamPointers.Reset();

			if (const FString* N = Names.Find(CurrentFuncId))
			{
				F.Name          = *N;
				F.IntrinsicKind = ClassifyFunction(F.Name);
				F.bImpureCall   = F.Name.Contains(TEXT("_UEImpureCall"));
			}
			if (Instr.Operands.Num() >= 2)
			{
				if (const TArray<uint32>* Params = FuncTypeParams.Find(Instr.Operands[1]))
				{
					F.ParamTypeIds = *Params;
				}
			}
			break;
		}
		case SpvOpFunctionParameter:
			if (CurrentFuncId != 0)
			{
				if (FSpvFuncInfo* F = Functions.Find(CurrentFuncId))
				{
					const FString* N = Names.Find(Instr.ResultId);
					ParamPointers.Add(Instr.ResultId, F->ParamNames.Num());
					F->ParamNames.Add(N ? *N : TEXT(""));
					F->ParamWritten.Add(false);
				}
			}
			break;

		case SpvOpLabel:
			if (bInsideFunc)
			{
				bFuncHasBody = true;
			}
			break;

		case SpvOpAccessChain:
		case SpvOpInBoundsAccessChain:
		case SpvOpCopyObject:
			if (bInsideFunc && Instr.Operands.Num() >= 1)
			{
				if (const int32* ParamIdx = ParamPointers.Find(Instr.Operands[0]))
				{
					ParamPointers.Add(Instr.ResultId, *ParamIdx);
				}
			}
			break;

		case SpvOpStore:
		case SpvOpCopyMemory:
			if (bInsideFunc && Instr.Operands.Num() >= 1)
			{
				const int32* ParamIdx = ParamPointers.Find(Instr.Operands[0]);
				FSpvFuncInfo* F = ParamIdx != nullptr ? Functions.Find(CurrentFuncId) : nullptr;
				if (F != nullptr && F->ParamWritten.IsValidIndex(*ParamIdx))
				{
					F->ParamWritten[*ParamIdx] = true;
				}
			}
			break;

		case SpvOpFunctionEnd:
			if (CurrentFuncId != 0)
			{
				FSpvFuncInfo& F = Functions.FindOrAdd(CurrentFuncId);
				F.LastInstrIdx  = i;
				F.bHasBody      = bFuncHasBody;
			}
			CurrentFuncId = 0;
			bInsideFunc   = false;
			break;

		default:
			break;
		}
	}

	// Resolve entry function by HLSL name first (DXC may wrap under @main).
	{
		const FString EntryName    = Input.EntryPointName;
		const FString DotEntryName = TEXT(".") + EntryName;
		uint32 NamedFuncId = 0;
		for (const TPair<uint32, FSpvFuncInfo>& Pair : Functions)
		{
			const FString& FunctionName = Pair.Value.Name;
			if (FunctionName == EntryName || FunctionName.EndsWith(DotEntryName))
			{
				NamedFuncId = Pair.Key;
			}
		}
		if (NamedFuncId != 0)
		{
			EntryFuncId = NamedFuncId;
		}
	}

	if (EntryFuncId == 0)
	{
		return Fail(TEXT("Could not locate entry function '%s' in SPIR-V module"), *Input.EntryPointName);
	}
	if (!Functions.Contains(EntryFuncId))
	{
		return Fail(TEXT("Entry function ID %u not found in function table"), EntryFuncId);
	}

	return true;
}

// ---------------------------------------------------------------------------
// BuildCbufferLayout
// ---------------------------------------------------------------------------

bool FSpirvToIrTranslator::BuildCbufferLayout()
{
	auto GetMemberSizeBytes = [&](uint32 MemberTypeId) -> uint32
	{
		const FSpvTypeInfo* T = Types.Find(MemberTypeId);
		if (!T)
		{
			return 4u;
		}
		return (T->VecCount > 1) ? (T->VecCount * 4u) : 4u;
	};

	auto StripTypePrefix = [](FString Name) -> FString
	{
		if (Name.StartsWith(TEXT("type.")))
		{
			Name.RightChopInline(5);
		}
		else if (Name.StartsWith(TEXT("type_")))
		{
			Name.RightChopInline(5);
		}
		return Name;
	};

	// Build the flat FCbufferVarInfo array consumed by the shared BuildCbufferLayout utility. Top-level cbuffer
	// variables (VarId != 0) are added first, sorted by VarId. Nested user-defined struct types (VarId == 0) follow for
	// the C-struct override pass.
	TArray<FCbufferVarInfo> Vars;
	TSet<uint32> TopLevelStructTypeIds;

	TArray<uint32> SortedVarIds = UniformVarIds.Array();
	SortedVarIds.Sort();

	for (const uint32 VarId : SortedVarIds)
	{
		const uint32* PtrTypeIdPtr = UniformVarTypeIds.Find(VarId);
		if (!PtrTypeIdPtr)
		{
			continue;
		}
		const FSpvTypeInfo* PtrType = Types.Find(*PtrTypeIdPtr);
		if (!PtrType)
		{
			continue;
		}
		const uint32 StructTypeId = PtrType->ElemTypeId;
		TopLevelStructTypeIds.Add(StructTypeId);

		FCbufferVarInfo& V = Vars.AddDefaulted_GetRef();
		V.VarId = VarId;
		if (const FString* TypeName = Names.Find(StructTypeId))
		{
			V.StructName = StripTypePrefix(*TypeName);
		}

		const TMap<uint32, uint32>*  MemberOffsets = StructMemberByteOffsets.Find(StructTypeId);
		const TArray<uint32>*        MemberTypes   = StructMemberTypes.Find(StructTypeId);
		const TMap<uint32, FString>* MemberNames   = StructMemberNames.Find(StructTypeId);
		if (MemberOffsets)
		{
			for (const TPair<uint32, uint32>& Pair : *MemberOffsets)
			{
				const uint32 MemberIdx = Pair.Key;
				FCbufferMemberInfo& M  = V.Members.AddDefaulted_GetRef();
				M.MemberIndex          = MemberIdx;
				M.ByteOffset           = Pair.Value;
				if (MemberNames)
				{
					if (const FString* N = MemberNames->Find(MemberIdx))
					{
						M.Name = *N;
					}
				}
				uint32 MemberTypeId = 0;
				if (MemberTypes && MemberTypes->IsValidIndex((int32)MemberIdx))
				{
					MemberTypeId = (*MemberTypes)[MemberIdx];
				}
				M.SizeBytes = GetMemberSizeBytes(MemberTypeId);
			}
		}
	}

	// Nested struct types: not top-level cbuffer vars, but their member offsets may need C-struct override (e.g.
	// LWCUserParamStruct_SWC).
	for (const TPair<uint32, TMap<uint32, uint32>>& StructPair : StructMemberByteOffsets)
	{
		const uint32 StructTypeId = StructPair.Key;
		if (TopLevelStructTypeIds.Contains(StructTypeId))
		{
			continue;
		}

		FCbufferVarInfo& V = Vars.AddDefaulted_GetRef();
		V.VarId = 0;
		if (const FString* TypeName = Names.Find(StructTypeId))
		{
			V.StructName = StripTypePrefix(*TypeName);
		}

		const TMap<uint32, FString>* MemberNames = StructMemberNames.Find(StructTypeId);
		for (const TPair<uint32, uint32>& Pair : StructPair.Value)
		{
			const uint32 MemberIdx = Pair.Key;
			FCbufferMemberInfo& M  = V.Members.AddDefaulted_GetRef();
			M.MemberIndex          = MemberIdx;
			M.ByteOffset           = Pair.Value;
			if (MemberNames)
			{
				if (const FString* N = MemberNames->Find(MemberIdx))
				{
					M.Name = *N;
				}
			}
		}
	}

	// Compute base offsets and apply any C-struct overrides.
	FCbufferLayoutResult LayoutResult = ::BuildCbufferLayout(Vars, DeclaredCbufferLayout, DeclaredMemberCStructOffsets);
	if (!LayoutResult.Error.IsEmpty())
	{
		return Fail(TEXT("%s"), *LayoutResult.Error);
	}

	UniformVarBaseOffsets  = MoveTemp(LayoutResult.UniformVarBaseOffsets);
	CbufferTotalSizeBytes  = LayoutResult.TotalSizeBytes;

	// Propagate updated member byte offsets (C-struct overrides) back into StructMemberByteOffsets so downstream
	// cbuffer-load resolution uses them.
	for (const FCbufferVarInfo& V : Vars)
	{
		// Find the struct type ID for this entry.
		uint32 StructTypeId = 0;
		if (V.VarId != 0)
		{
			if (const uint32* PtrTypeIdPtr = UniformVarTypeIds.Find(V.VarId))
			{
				if (const FSpvTypeInfo* PtrType = Types.Find(*PtrTypeIdPtr))
				{
					StructTypeId = PtrType->ElemTypeId;
				}
			}
		}
		else
		{
			// Nested struct: match by name.
			for (const TPair<uint32, TMap<uint32, uint32>>& SP : StructMemberByteOffsets)
			{
				if (const FString* TypeName = Names.Find(SP.Key))
				{
					FString Stripped = StripTypePrefix(*TypeName);
					if (Stripped == V.StructName)
					{
						StructTypeId = SP.Key;
						break;
					}
				}
			}
		}

		if (StructTypeId == 0)
		{
			continue;
		}
		TMap<uint32, uint32>* MemberOffsets = StructMemberByteOffsets.Find(StructTypeId);
		if (!MemberOffsets)
		{
			continue;
		}
		for (const FCbufferMemberInfo& M : V.Members)
		{
			MemberOffsets->Add(M.MemberIndex, M.ByteOffset);
		}
	}

	return true;
}

// ---------------------------------------------------------------------------
// ScalarizePrePass
// ---------------------------------------------------------------------------

void FSpirvToIrTranslator::ScalarizePrePass()
{
	uint32 NextId = SpirvWords[3];

	FSpvFuncInfo& EntryFunc = Functions[EntryFuncId];
	if (EntryFunc.FirstInstrIdx == INDEX_NONE || EntryFunc.LastInstrIdx == INDEX_NONE)
	{
		return;
	}

	TMap<uint32, uint32> SpvIdToTypeId;
	SpvIdToTypeId.Reserve(Instrs.Num());
	AllSpvIdTypes.Reserve(Instrs.Num());
	for (const FSpvInstr& I : Instrs)
	{
		if (I.ResultId != 0 && I.TypeId != 0)
		{
			SpvIdToTypeId.Add(I.ResultId, I.TypeId);
			AllSpvIdTypes.Add(I.ResultId, I.TypeId);
		}
	}

	TMap<uint64, uint32> ExtractCache;

	// Output contains only the entry function body - global declarations (types, constants, decorations) were consumed
	// by BuildModuleTables before this pass and are not needed again.
	const int32 ScalarizedInstrCountEstimate = (EntryFunc.LastInstrIdx - EntryFunc.FirstInstrIdx + 1) * 2 /* growth factor */;

	TArray<FSpvInstr> NewInstrs;
	NewInstrs.Reserve(ScalarizedInstrCountEstimate);

	auto GetOrEmitExtract = [&](uint32 SrcId, uint32 CompIdx, uint32 ElemTypeId) -> uint32
	{
		const uint64 Key = ((uint64)SrcId << 3) | CompIdx;
		if (uint32* Existing = ExtractCache.Find(Key))
		{
			return *Existing;
		}

		uint32 ExtractId = NextId++;
		FSpvInstr& Ex    = NewInstrs.AddDefaulted_GetRef();
		Ex.Op            = SpvOpCompositeExtract;
		Ex.TypeId        = ElemTypeId;
		Ex.ResultId      = ExtractId;
		Ex.Operands.Add(SrcId);
		Ex.Operands.Add(CompIdx);
		ExtractCache.Add(Key, ExtractId);
		return ExtractId;
	};

	const int32 NewFirstInstrIdx = 0;

	for (int32 i = EntryFunc.FirstInstrIdx; i <= EntryFunc.LastInstrIdx; ++i)
	{
		const FSpvInstr& Instr = Instrs[i];

		if (Instr.ResultId == 0 || Instr.TypeId == 0)
		{
			NewInstrs.Add(Instr);
			continue;
		}

		const FSpvTypeInfo* TypeInfo = Types.Find(Instr.TypeId);
		if (!TypeInfo || TypeInfo->VecCount <= 1)
		{
			NewInstrs.Add(Instr);
			continue;
		}

		const uint32 N          = TypeInfo->VecCount;
		const uint32 ElemTypeId = TypeInfo->ElemTypeId;

		int32  NumSrcOps   = 0;
		int32  ArgStartIdx = 0;
		SpvOp  ScalarOp    = Instr.Op;
		bool   bExtInst    = false;

		switch (Instr.Op)
		{
		case SpvOpFAdd: case SpvOpFSub: case SpvOpFMul: case SpvOpFDiv:
		case SpvOpFRem: case SpvOpFMod:
			NumSrcOps = 2; break;
		case SpvOpFNegate:
			NumSrcOps = 1; break;
		case SpvOpVectorTimesScalar:
			NumSrcOps = 2; ScalarOp = SpvOpFMul; break;

		case SpvOpIAdd: case SpvOpISub: case SpvOpIMul:
		case SpvOpSDiv: case SpvOpUDiv: case SpvOpSRem: case SpvOpSMod: case SpvOpUMod:
			NumSrcOps = 2; break;
		case SpvOpSNegate: case SpvOpNot:
			NumSrcOps = 1; break;

		case SpvOpFOrdEqual: case SpvOpFOrdNotEqual:
		case SpvOpFOrdLessThan: case SpvOpFOrdLessThanEqual:
		case SpvOpFOrdGreaterThan: case SpvOpFOrdGreaterThanEqual:
		case SpvOpFUnordEqual: case SpvOpFUnordNotEqual:
		case SpvOpFUnordLessThan: case SpvOpFUnordLessThanEqual:
		case SpvOpFUnordGreaterThan: case SpvOpFUnordGreaterThanEqual:
		case SpvOpIEqual: case SpvOpINotEqual:
		case SpvOpSLessThan: case SpvOpSLessThanEqual:
		case SpvOpSGreaterThan: case SpvOpSGreaterThanEqual:
		case SpvOpULessThan: case SpvOpULessThanEqual:
		case SpvOpUGreaterThan: case SpvOpUGreaterThanEqual:
		case SpvOpLogicalAnd: case SpvOpLogicalOr:
		case SpvOpLogicalEqual: case SpvOpLogicalNotEqual:
		case SpvOpBitwiseAnd: case SpvOpBitwiseOr: case SpvOpBitwiseXor:
		case SpvOpShiftLeftLogical: case SpvOpShiftRightLogical: case SpvOpShiftRightArithmetic:
			NumSrcOps = 2; break;
		case SpvOpLogicalNot:
			NumSrcOps = 1; break;

		case SpvOpBitcast:
		{
			// Only a same-width component-wise reinterpret (e.g. int3 -> float3) splits per component.
			const uint32* SrcTypeId = Instr.Operands.Num() > 0 ? SpvIdToTypeId.Find(Instr.Operands[0]) : nullptr;
			const FSpvTypeInfo* SrcTypeInfo = SrcTypeId ? Types.Find(*SrcTypeId) : nullptr;
			if (SrcTypeInfo == nullptr || SrcTypeInfo->VecCount != N)
			{
				NewInstrs.Add(Instr);
				continue;
			}
			NumSrcOps = 1;
			break;
		}

		case SpvOpConvertFToS: case SpvOpConvertSToF:
		case SpvOpConvertFToU: case SpvOpConvertUToF:
		case SpvOpFConvert:    case SpvOpSConvert:   case SpvOpUConvert:
		case SpvOpSatConvertSToU: case SpvOpSatConvertUToS:
			NumSrcOps = 1; break;

		case SpvOpSelect:
			NumSrcOps = 3; break;

		case SpvOpExtInst:
		{
			if (Instr.Operands.Num() < 2)
			{
				NewInstrs.Add(Instr);
				continue;
			}
			const int32 ExtArgCount = GetGlslExtInstArgCount(Instr.Operands[1]);
			if (ExtArgCount < 0)
			{
				NewInstrs.Add(Instr);
				continue;
			}
			NumSrcOps  = ExtArgCount;
			ArgStartIdx = 2;
			ScalarOp   = SpvOpExtInst;
			bExtInst   = true;
			break;
		}

		case SpvOpCompositeConstruct:
		{
			if (Instr.Operands.Num() == (int32)N)
			{
				bool bAllScalar = true;
				for (uint32 ConstituentId : Instr.Operands)
				{
					if (const uint32* SrcTypeId = SpvIdToTypeId.Find(ConstituentId))
					{
						if (const FSpvTypeInfo* SrcType = Types.Find(*SrcTypeId))
						{
							if (SrcType->VecCount > 1)
							{
								bAllScalar = false;
								break;
							}
						}
					}
				}
				if (bAllScalar)
				{
					TArray<uint32>& CompIds = ScalarComponentIds.Add(Instr.ResultId);
					CompIds = TArray<uint32>(Instr.Operands.GetData(), N);
				}
			}
			NewInstrs.Add(Instr);
			continue;
		}

		default:
			NewInstrs.Add(Instr);
			continue;
		}

		if (Instr.Operands.Num() < ArgStartIdx + NumSrcOps)
		{
			NewInstrs.Add(Instr);
			continue;
		}

		TArray<uint32>& CompIds = ScalarComponentIds.Add(Instr.ResultId);
		CompIds.SetNum(N);
		for (uint32 c = 0; c < N; ++c)
		{
			CompIds[c] = NextId++;
			ScalarCompParent.Add(CompIds[c], {Instr.ResultId, c});
		}

		TArray<TArray<uint32>> SrcCompIds;
		SrcCompIds.SetNum(NumSrcOps);

		for (int32 k = 0; k < NumSrcOps; ++k)
		{
			const uint32 SrcId = Instr.Operands[ArgStartIdx + k];
			SrcCompIds[k].SetNum(N);

			if (const TArray<uint32>* AlreadyScalar = ScalarComponentIds.Find(SrcId))
			{
				for (uint32 c = 0; c < N; ++c)
				{
					SrcCompIds[k][c] = (*AlreadyScalar)[FMath::Min(c, (uint32)AlreadyScalar->Num() - 1)];
				}
			}
			else
			{
				bool   bSrcIsVector  = false;
				uint32 SrcElemTypeId = ElemTypeId;
				if (const uint32* SrcTypeId = SpvIdToTypeId.Find(SrcId))
				{
					if (const FSpvTypeInfo* SrcTypeInfo = Types.Find(*SrcTypeId))
					{
						if (SrcTypeInfo->VecCount > 1)
						{
							bSrcIsVector  = true;
							SrcElemTypeId = SrcTypeInfo->ElemTypeId;
						}
					}
				}

				if (bSrcIsVector)
				{
					if (const TArray<uint32>* ConstComps = ConstantComposites.Find(SrcId))
					{
						for (uint32 c = 0; c < N; ++c)
						{
							SrcCompIds[k][c] = (*ConstComps)[FMath::Min(c, (uint32)ConstComps->Num() - 1)];
						}
					}
					else
					{
						for (uint32 c = 0; c < N; ++c)
						{
							SrcCompIds[k][c] = GetOrEmitExtract(SrcId, c, SrcElemTypeId);
						}
					}
				}
				else
				{
					for (uint32 c = 0; c < N; ++c)
					{
						SrcCompIds[k][c] = SrcId;
					}
				}
			}
		}

		for (uint32 c = 0; c < N; ++c)
		{
			FSpvInstr& S = NewInstrs.AddDefaulted_GetRef();
			S.Op         = ScalarOp;
			S.TypeId     = ElemTypeId;
			S.ResultId   = CompIds[c];
			if (bExtInst)
			{
				S.Operands.Add(Instr.Operands[0]);
				S.Operands.Add(Instr.Operands[1]);
			}
			for (int32 k = 0; k < NumSrcOps; ++k)
			{
				S.Operands.Add(SrcCompIds[k][c]);
			}
		}
	}

	const int32 NewLastInstrIdx = NewInstrs.Num() - 1;

	Instrs                      = MoveTemp(NewInstrs);
	EntryFunc.FirstInstrIdx     = NewFirstInstrIdx;
	EntryFunc.LastInstrIdx      = NewLastInstrIdx;
}


// ---------------------------------------------------------------------------
// HandleIntrinsicCall
// ---------------------------------------------------------------------------

bool FSpirvToIrTranslator::HandleIntrinsicCall(const FSpvInstr& Instr, FSpvFuncInfo& Func)
{
	const EVVMIntrinsicKind Kind = Func.IntrinsicKind;

	switch (Kind)
	{
	case EVVMIntrinsicKind::InputDataFloat:
	case EVVMIntrinsicKind::InputDataInt:
	case EVVMIntrinsicKind::InputDataHalf:
	case EVVMIntrinsicKind::InputDataNoAdvanceFloat:
	case EVVMIntrinsicKind::InputDataNoAdvanceInt:
	case EVVMIntrinsicKind::InputDataNoAdvanceHalf:
	{
		uint32 DatasetIdx = 0, RegIdx = 0;
		if (!GetConstUInt(Instr.Operands, 1, DatasetIdx, TEXT("InputData.DatasetIdx")))
		{
			return false;
		}
		if (!GetConstUInt(Instr.Operands, 2, RegIdx, TEXT("InputData.RegIdx")))
		{
			return false;
		}

		EVvmIrOp     Op       = EVvmIrOp::InputDataFloat;
		EIrScalarKind ResKind = EIrScalarKind::Float;
		switch (Kind)
		{
		case EVVMIntrinsicKind::InputDataInt:            Op = EVvmIrOp::InputDataInt;            ResKind = EIrScalarKind::Int;   break;
		case EVVMIntrinsicKind::InputDataHalf:           Op = EVvmIrOp::InputDataHalf;           ResKind = EIrScalarKind::Float; break;
		case EVVMIntrinsicKind::InputDataNoAdvanceFloat: Op = EVvmIrOp::InputDataNoAdvanceFloat; ResKind = EIrScalarKind::Float; break;
		case EVVMIntrinsicKind::InputDataNoAdvanceInt:   Op = EVvmIrOp::InputDataNoAdvanceInt;   ResKind = EIrScalarKind::Int;   break;
		case EVVMIntrinsicKind::InputDataNoAdvanceHalf:  Op = EVvmIrOp::InputDataNoAdvanceHalf;  ResKind = EIrScalarKind::Float; break;
		default: break;
		}

		FIrNode* N = EmitNode(Op, ResKind, Instr.ResultId, false);
		N->Payload.DataIo.DatasetIdx  = (uint16)DatasetIdx;
		N->Payload.DataIo.RegisterIdx = (uint16)RegIdx;
		SpvScalars.Add(Instr.ResultId, {N, 0});
		return true;
	}

	case EVVMIntrinsicKind::OutputDataFloat:
	case EVVMIntrinsicKind::OutputDataInt:
	case EVVMIntrinsicKind::OutputDataHalf:
	{
		// SPIR-V calling convention: all args are pointers to local variables. Operands: [0]=FuncId, [1]=DatasetIdxPtr,
		// [2]=RegisterIdxPtr,
		//           [3]=AcquireIdxPtr, [4]=ValuePtr
		// IR OutputData node has two inputs: Inputs[0]=AcquireIdx, Inputs[1]=Value.
		uint32 DatasetIdx = 0, RegIdx = 0;
		if (!GetConstUInt(Instr.Operands, 1, DatasetIdx, TEXT("OutputData.DatasetIdx")))
		{
			return false;
		}
		if (!GetConstUInt(Instr.Operands, 2, RegIdx, TEXT("OutputData.RegIdx")))
		{
			return false;
		}
		if (Instr.Operands.Num() < 5)
		{
			return Fail(TEXT("OutputData: too few args (need 5, got %d)"), Instr.Operands.Num());
		}

		FIrNodeRef AcquireRef;
		if (!ResolveScalar(Instr.Operands[3], AcquireRef, TEXT("OutputData.AcquireIdx")))
		{
			return false;
		}

		FIrNodeRef ValueRef;
		if (!ResolveScalar(Instr.Operands[4], ValueRef, TEXT("OutputData.Value")))
		{
			return false;
		}

		EVvmIrOp Op = EVvmIrOp::OutputDataFloat;
		switch (Kind)
		{
		case EVVMIntrinsicKind::OutputDataInt:  Op = EVvmIrOp::OutputDataInt;  break;
		case EVVMIntrinsicKind::OutputDataHalf: Op = EVvmIrOp::OutputDataHalf; break;
		default: break;
		}

		FIrNodeRef OutputDataInputs[2] = {AcquireRef, ValueRef};
		FIrNode*   N = EmitNode(Op, EIrScalarKind::Void, 0, true, MakeArrayView(OutputDataInputs, 2));
		N->Payload.DataIo.DatasetIdx  = (uint16)DatasetIdx;
		N->Payload.DataIo.RegisterIdx = (uint16)RegIdx;
		return true;
	}

	case EVVMIntrinsicKind::ExecIndex:
	{
		FIrNode* N = EmitNode(EVvmIrOp::ExecIndex, EIrScalarKind::Int, Instr.ResultId, false);
		SpvScalars.Add(Instr.ResultId, {N, 0});
		return true;
	}

	case EVVMIntrinsicKind::ExecIndexf:
	{
		FIrNode*  Idx    = EmitNode(EVvmIrOp::ExecIndex, EIrScalarKind::Int, 0, false);
		FIrNodeRef IdxRef = {Idx, 0};
		FIrNode*   N      = EmitNode(EVvmIrOp::ConvSToF, EIrScalarKind::Float, Instr.ResultId, false, MakeArrayView(&IdxRef, 1));
		SpvScalars.Add(Instr.ResultId, {N, 0});
		return true;
	}

	case EVVMIntrinsicKind::AcquireIndex:
	{
		uint32 DatasetIdx = 0;
		if (!GetConstUInt(Instr.Operands, 1, DatasetIdx, TEXT("AcquireIndex.DatasetIdx")))
		{
			return false;
		}
		if (Instr.Operands.Num() < 3)
		{
			return Fail(TEXT("AcquireIndex: expected at least 3 operands, got %d"), Instr.Operands.Num());
		}
		FIrNodeRef ValidRef;
		if (!ResolveScalar(Instr.Operands[2], ValidRef, TEXT("AcquireIndex.Valid")))
		{
			return false;
		}
		FIrNode* N = EmitNode(EVvmIrOp::AcquireIndex, EIrScalarKind::Int, Instr.ResultId, true, MakeArrayView(&ValidRef, 1));
		N->Payload.DataIo.DatasetIdx = (uint16)DatasetIdx;
		SpvScalars.Add(Instr.ResultId, {N, 0});
		return true;
	}

	case EVVMIntrinsicKind::AcquireID:
	{
		// AcquireID(DatasetIdx, &IndexOut, &TagOut) - output 0=index, output 1=tag
		uint32 DatasetIdx = 0;
		if (!GetConstUInt(Instr.Operands, 1, DatasetIdx, TEXT("AcquireID.DatasetIdx")))
		{
			return false;
		}
		FIrNode* N = EmitNode(EVvmIrOp::AcquireID, EIrScalarKind::Int, 0, true);
		N->Payload.DataIo.DatasetIdx = (uint16)DatasetIdx;
		if (Instr.Operands.Num() >= 3)
		{
			SpvScalars.Add(Instr.Operands[2], {N, 0});
		}
		if (Instr.Operands.Num() >= 4)
		{
			SpvScalars.Add(Instr.Operands[3], {N, 1});
		}
		return true;
	}

	case EVVMIntrinsicKind::UpdateID:
	{
		uint32 DatasetIdx = 0;
		if (!GetConstUInt(Instr.Operands, 1, DatasetIdx, TEXT("UpdateID.DatasetIdx")))
		{
			return false;
		}
		if (Instr.Operands.Num() < 4)
		{
			return Fail(TEXT("UpdateID: too few args"));
		}

		FIrNodeRef IndexRef, TagRef;
		if (!ResolveScalar(Instr.Operands[2], IndexRef, TEXT("UpdateID.Index")))
		{
			return false;
		}
		if (!ResolveScalar(Instr.Operands[3], TagRef, TEXT("UpdateID.Tag")))
		{
			return false;
		}

		FIrNodeRef UpdateIDInputs[2] = {IndexRef, TagRef};
		FIrNode*   N = EmitNode(EVvmIrOp::UpdateID, EIrScalarKind::Void, 0, true, MakeArrayView(UpdateIDInputs, 2));
		N->Payload.DataIo.DatasetIdx = (uint16)DatasetIdx;
		return true;
	}

	case EVVMIntrinsicKind::EnterStatScope:
	{
		// Instr.Operands[0] = function ID, Instr.Operands[1] = scope-index arg (optional; the old translator emits 0
		// when absent).
		uint32 ScopeIdx = 0;
		if (Instr.Operands.Num() > 1)
		{
			if (!GetConstUInt(Instr.Operands, 1, ScopeIdx, TEXT("EnterStatScope.ScopeIdx")))
			{
				return false;
			}
		}
		// The scope-index operand must be stored in the literal constant table so the VVM runtime can read it at the
		// byte offset the bytecode carries. Wire it as Input[0] so AllocateRegisters registers it in the constant
		// table.
		FIrNodeRef ScopeInput = {Module.MakeLiteralInt((int32)ScopeIdx), 0};
		FIrNode*   N = EmitNode(EVvmIrOp::EnterStatScope, EIrScalarKind::Void, 0, true, MakeArrayView(&ScopeInput, 1));
		N->Payload.StatScope.ScopeIdx = (int32)ScopeIdx;
		return true;
	}

	case EVVMIntrinsicKind::ExitStatScope:
	{
		// ExitStatScope has no arguments - it just pops the scope stack.
		EmitNode(EVvmIrOp::ExitStatScope, EIrScalarKind::Void, 0, true);
		return true;
	}

	case EVVMIntrinsicKind::Rand:
	{
		if (Instr.Operands.Num() < 2)
		{
			return Fail(TEXT("Rand: missing range argument"));
		}
		const ESpvScalarKind ResKind = GetTypeKind(Instr.TypeId);
		EVvmIrOp Op = (ResKind == ESpvScalarKind::Int) ? EVvmIrOp::Randomi : EVvmIrOp::Rand;
		FIrNodeRef RangeRef;
		if (!ResolveScalar(Instr.Operands[1], RangeRef, TEXT("Rand.Range")))
		{
			return false;
		}
		FIrNode* N = EmitNode(Op, ToIrKind(ResKind), Instr.ResultId, false, MakeArrayView(&RangeRef, 1));
		SpvScalars.Add(Instr.ResultId, {N, 0});
		return true;
	}

	case EVVMIntrinsicKind::ModuloFunc:
	{
		// Modulo(x, y) - DXC [noinline] convention passes x and y as OpVariable pointers (Instr.Operands[1] and
		// Instr.Operands[2]). Trace through to the stored value so we can resolve the operands, then emit fmod. The
		// function may be called with scalar or vector-typed arguments depending on the caller; both cases are handled
		// here.
		if (Instr.Operands.Num() < 3)
		{
			return Fail(TEXT("Modulo: too few operands"));
		}
		auto ResolveModArg = [&](uint32 ArgId) -> uint32
		{
			if (const FSpvVarInfo* V = Variables.Find(ArgId))
			{
				if (V->CurrentValueId != 0)
				{
					return V->CurrentValueId;
				}
			}
			return ArgId;
		};
		const uint32 XId = ResolveModArg(Instr.Operands[1]);
		const uint32 YId = ResolveModArg(Instr.Operands[2]);

		// Determine whether the result is scalar or vector by checking the return type.
		const FSpvTypeInfo* ResultTypeInfo = Types.Find(Instr.TypeId);
		const uint32 VecN = (ResultTypeInfo && ResultTypeInfo->VecCount > 1) ? ResultTypeInfo->VecCount : 0u;

		if (VecN > 0)
		{
			// Vector Modulo: emit one FMod node per component and register SpvVecs.
			EnsureVecComponents(XId);
			EnsureVecComponents(YId);
			const TArray<FIrNodeRef>* XComps = SpvVecs.Find(XId);
			const TArray<FIrNodeRef>* YComps = SpvVecs.Find(YId);
			if (!XComps || !YComps || XComps->Num() != (int32)VecN || YComps->Num() != (int32)VecN)
			{
				return Fail(TEXT("Modulo (vector): cannot resolve %u-component operands"), VecN);
			}
			TArray<FIrNodeRef>& ResultComps = SpvVecs.Add(Instr.ResultId);
			for (uint32 i = 0; i < VecN; ++i)
			{
				FIrNodeRef FModInputs[2] = {(*XComps)[(int32)i], (*YComps)[(int32)i]};
				FIrNode*   N = EmitNode(EVvmIrOp::FMod, EIrScalarKind::Float, 0, false, MakeArrayView(FModInputs, 2));
				ResultComps.Add({N, 0});
			}
			return true;
		}

		// Scalar Modulo.
		FIrNodeRef XRef, YRef;
		if (!ResolveScalar(XId, XRef, TEXT("Modulo.X")))
		{
			return false;
		}
		if (!ResolveScalar(YId, YRef, TEXT("Modulo.Y")))
		{
			return false;
		}
		FIrNodeRef FModInputs[2] = {XRef, YRef};
		FIrNode*   N = EmitNode(EVvmIrOp::FMod, EIrScalarKind::Float, Instr.ResultId, false, MakeArrayView(FModInputs, 2));
		SpvScalars.Add(Instr.ResultId, {N, 0});
		return true;
	}

	case EVVMIntrinsicKind::NoiseFunc:
	{
		// noise(float), noise(float2) and noise(float3) map to the VM's noise / noise2D / noise3D ops by argument
		// width.
		if (Instr.Operands.Num() < 2)
		{
			return Fail(TEXT("noise: missing argument"));
		}
		uint32 ArgId = Instr.Operands[1];
		if (const FSpvVarInfo* V = Variables.Find(ArgId))
		{
			if (V->CurrentValueId != 0)
			{
				ArgId = V->CurrentValueId;
			}
		}

		TArray<FIrNodeRef, TInlineAllocator<3>> Args;
		if (EnsureVecComponents(ArgId))
		{
			Args.Append(SpvVecs[ArgId]);
		}
		else
		{
			FIrNodeRef Ref;
			if (!ResolveScalar(ArgId, Ref, TEXT("noise.Arg")))
			{
				return false;
			}
			Args.Add(Ref);
		}

		static constexpr EVvmIrOp NoiseOps[] = {EVvmIrOp::Noise, EVvmIrOp::Noise2D, EVvmIrOp::Noise3D};
		if (Args.Num() < 1 || Args.Num() > UE_ARRAY_COUNT(NoiseOps))
		{
			return Fail(TEXT("noise: unsupported %d-component argument"), Args.Num());
		}
		FIrNode* N = EmitNode(NoiseOps[Args.Num() - 1], EIrScalarKind::Float, Instr.ResultId, false, MakeArrayView(Args.GetData(), Args.Num()));
		SpvScalars.Add(Instr.ResultId, {N, 0});
		return true;
	}

	case EVVMIntrinsicKind::ExternalFunc:
		return HandleExternalCall(Instr, Func);

	default:
		return Fail(TEXT("HandleIntrinsicCall: unhandled kind %d for '%s'"), (int32)Kind, *Func.Name);
	}
}

// ---------------------------------------------------------------------------
// HandleExternalCall
// ---------------------------------------------------------------------------

bool FSpirvToIrTranslator::HandleExternalCall(const FSpvInstr& Instr, FSpvFuncInfo& Func)
{
	// Instr.Operands[0] = funcId, Instr.Operands[1..n] = args
	const int32 NumArgs = Instr.Operands.Num() - 1;

	TArray<FIrNodeRef> InputRefs;

	// Output pointer args: each carries the ArgId and how many scalar outputs it expands to (1 for scalar pointers, N
	// for vector pointers of size N).
	struct FOutArg
	{
		uint32 ArgId;
		uint32 VecCount;
	};
	TArray<FOutArg> OutputArgs;

	for (int32 k = 0; k < NumArgs; ++k)
	{
		const uint32 ArgId    = Instr.Operands[1 + k];
		bool         bIsPtr   = false;
		uint32       VecCount = 1;

		if (Func.ParamTypeIds.IsValidIndex(k))
		{
			const uint32 ParamTypeId = Func.ParamTypeIds[k];
			if (const FSpvTypeInfo* ParamType = Types.Find(ParamTypeId))
			{
				bIsPtr = (ParamType->Kind == ESpvScalarKind::Unknown);
				if (bIsPtr && ParamType->ElemTypeId != 0)
				{
					// One output slot per scalar: a struct (e.g. int + float3) or matrix is flattened, matching the
					// external function's declared output count.
					VecCount = FMath::Max(GetFlatWidth(ParamType->ElemTypeId), 1u);
				}
				// DXC's [noinline] convention passes every parameter by pointer, so the pointer type says nothing about
				// direction. An out parameter is one the declaration's default body assigns. Niagara-generated names
				// decide first: "In_" is always an input, and "Out_" is always an output, because Niagara's stubs leave
				// object and parameter map outputs unassigned.
				if (bIsPtr)
				{
					const FString* ParamName = Func.ParamNames.IsValidIndex(k) ? &Func.ParamNames[k] : nullptr;
					const bool bWritten = Func.ParamWritten.IsValidIndex(k) && Func.ParamWritten[k];
					if (ParamName != nullptr && ParamName->StartsWith(TEXT("In_")))
					{
						bIsPtr = false;
					}
					else if (!bWritten && (ParamName == nullptr || !ParamName->StartsWith(TEXT("Out_"))))
					{
						bIsPtr = false;
					}
				}
			}
		}

		if (bIsPtr)
		{
			OutputArgs.Add({ArgId, VecCount});
		}
		else
		{
			// Input passed by reference: the caller stores a value (possibly a vector/matrix) into the variable before
			// the call. Trace through Variables[ArgId].CurrentValueId to find the stored value, then expand all
			// scalar components if it is a vector or matrix. This mirrors DXCv1's VectorComponents expansion in
			// HandleExternalCall.
			uint32 StoredId = 0;
			if (const FSpvVarInfo* V = Variables.Find(ArgId))
			{
				StoredId = V->CurrentValueId;
			}

			bool bHandledAsVector = false;
			if (StoredId != 0 && StoredId != ArgId)
			{
				// First check SpvVecs directly; if not found, try lazy-populating from ConstantComposites (handles
				// global OpConstantComposite inputs).
				if (SpvVecs.Find(StoredId) == nullptr)
				{
					EnsureVecComponents(StoredId);
				}
				if (const TArray<FIrNodeRef>* Comps = SpvVecs.Find(StoredId))
				{
					for (const FIrNodeRef& CompRef : *Comps)
					{
						InputRefs.Add(CompRef);
					}
					bHandledAsVector = true;
				}
			}

			if (!bHandledAsVector && EnsureVecComponents(ArgId))
			{
				InputRefs.Append(SpvVecs[ArgId]);
				bHandledAsVector = true;
			}

			if (!bHandledAsVector)
			{
				FIrNodeRef Ref;
				if (!ResolveScalar(ArgId, Ref, TEXT("ExternalCall.Input")))
				{
					return false;
				}
				InputRefs.Add(Ref);
			}
		}
	}

	const int32 NumInputs = InputRefs.Num();

	// Count total scalar outputs: sum of each arg's VecCount plus 1 for non-void return. Do NOT count void-returning
	// functions - in SPIR-V every OpFunctionCall has a ResultId even when the return type is void, so we must check the
	// type explicitly.
	const FSpvTypeInfo* RetTypeInfo = Types.Find(Instr.TypeId);
	const bool bHasReturnValue = (Instr.ResultId != 0) && RetTypeInfo && (RetTypeInfo->Kind != ESpvScalarKind::Void);
	int32 NumOutputs = bHasReturnValue ? 1 : 0;
	for (const FOutArg& OA : OutputArgs)
	{
		NumOutputs += (int32)OA.VecCount;
	}

	// IR edges store input and output slots as uint8 (indices 0-255).
	constexpr int32 MaxExtFuncSlots = MAX_uint8 + 1;
	if (NumInputs > MaxExtFuncSlots || NumOutputs > MaxExtFuncSlots)
	{
		return Fail(TEXT("ExternalCall %s: %d flattened inputs and %d outputs exceed the limit of %d each"),
			*Func.Name, NumInputs, NumOutputs, MaxExtFuncSlots);
	}

	// Impure calls are always live (side effects); pure calls can be DCE'd if all outputs are unused (matching DXCv1's
	// dead external-func elimination).
	FIrNode* N = EmitNode(EVvmIrOp::ExternalFuncCall, EIrScalarKind::Void, 0, Func.bImpureCall,
	                      MakeArrayView(InputRefs.GetData(), InputRefs.Num()));
	N->ExtFuncName                  = Func.Name;
	N->Payload.ExtFunc.NumInputs    = NumInputs;
	N->Payload.ExtFunc.NumOutputs   = NumOutputs;
	N->Payload.ExtFunc.bImpure      = Func.bImpureCall;
	N->Payload.ExtFunc.FuncTableIdx = INDEX_NONE;

	// Register each output arg. Scalar args -> SpvScalars; vector args -> SpvVecs. This allows downstream OpAccessChain
	// + OpLoad to resolve individual components.
	uint8 OutIdx = 0;
	for (const FOutArg& OA : OutputArgs)
	{
		if (OA.VecCount <= 1)
		{
			SpvScalars.Add(OA.ArgId, {N, OutIdx++});
		}
		else
		{
			TArray<FIrNodeRef>& Comps = SpvVecs.Add(OA.ArgId);
			Comps.SetNum(OA.VecCount);
			for (uint32 c = 0; c < OA.VecCount; ++c)
			{
				Comps[(int32)c] = {N, OutIdx++};
			}
		}
	}
	if (bHasReturnValue)
	{
		SpvScalars.Add(Instr.ResultId, {N, OutIdx});
	}

	return true;
}

// ---------------------------------------------------------------------------
// HandleExtInst  (GLSLstd450)
// ---------------------------------------------------------------------------

bool FSpirvToIrTranslator::HandleExtInst(const FSpvInstr& Instr)
{
	if (Instr.Operands.Num() < 2)
	{
		return Fail(TEXT("HandleExtInst: malformed"));
	}

	const uint32        ExtOp  = Instr.Operands[1];
	const EIrScalarKind IrKind = ToIrKind(GetTypeKind(Instr.TypeId));

	auto GetArg = [&](int32 k, FIrNodeRef& Out, const TCHAR* Ctx) -> bool
	{
		if (Instr.Operands.Num() < 3 + k)
		{
			return Fail(TEXT("%s: too few operands"), Ctx);
		}
		return ResolveScalar(Instr.Operands[2 + k], Out, Ctx);
	};

	switch (ExtOp)
	{
	case GLSLstd450Radians:
	case GLSLstd450Degrees:
	{
		FIrNodeRef X;
		if (!GetArg(0, X, TEXT("Radians/Degrees")))
		{
			return false;
		}
		const float Factor = (ExtOp == GLSLstd450Radians) ? (UE_PI / 180.f) : (180.f / UE_PI);
		FIrNode*    Lit    = Module.MakeLiteralFloat(Factor);
		FIrNodeRef  Inputs[2] = {X, {Lit, 0}};
		FIrNode*    N = EmitNode(EVvmIrOp::FMul, EIrScalarKind::Float, Instr.ResultId, false, MakeArrayView(Inputs, 2));
		SpvScalars.Add(Instr.ResultId, {N, 0});
		return true;
	}

	case GLSLstd450Cross:
	{
		if (Instr.Operands.Num() < 4)
		{
			return Fail(TEXT("Cross: too few operands"));
		}
		const uint32 AId = Instr.Operands[2];
		const uint32 BId = Instr.Operands[3];

		FIrNodeRef A[3], B[3];
		for (uint32 c = 0; c < 3; ++c)
		{
			if (!ResolveVecComponent(AId, c, A[c], TEXT("Cross.A")))
			{
				return false;
			}
			if (!ResolveVecComponent(BId, c, B[c], TEXT("Cross.B")))
			{
				return false;
			}
		}

		// result[c] = A[idxA]*B[idxB] - A[idxC]*B[idxD]
		const int32 IdxA[3] = {1, 2, 0};
		const int32 IdxB[3] = {2, 0, 1};
		const int32 IdxC[3] = {2, 0, 1};
		const int32 IdxD[3] = {1, 2, 0};

		TArray<FIrNodeRef>& OutComps = SpvVecs.Add(Instr.ResultId);
		OutComps.SetNum(3);
		for (int32 c = 0; c < 3; ++c)
		{
			FIrNodeRef Mul0Inputs[2] = {A[IdxA[c]], B[IdxB[c]]};
			FIrNode*   Mul0 = EmitNode(EVvmIrOp::FMul, EIrScalarKind::Float, 0, false, MakeArrayView(Mul0Inputs, 2));
			FIrNodeRef Mul1Inputs[2] = {A[IdxC[c]], B[IdxD[c]]};
			FIrNode*   Mul1 = EmitNode(EVvmIrOp::FMul, EIrScalarKind::Float, 0, false, MakeArrayView(Mul1Inputs, 2));
			FIrNodeRef SubInputs[2]  = {{Mul0, 0}, {Mul1, 0}};
			FIrNode*   Sub  = EmitNode(EVvmIrOp::FSub, EIrScalarKind::Float, 0, false, MakeArrayView(SubInputs, 2));
			OutComps[c] = {Sub, 0};
		}
		return true;
	}

	case GLSLstd450Length:
	case GLSLstd450Normalize:
	{
		if (Instr.Operands.Num() < 3)
		{
			return Fail(TEXT("Length/Normalize: too few operands"));
		}
		const uint32 VId = Instr.Operands[2];
		const uint32 VecN = LookupVecCount(VId);

		TArray<FIrNodeRef> VComps;
		VComps.SetNum(VecN);
		for (uint32 c = 0; c < VecN; ++c)
		{
			if (!ResolveVecComponent(VId, c, VComps[c], TEXT("Length.V")))
			{
				return false;
			}
		}

		// dot = sum(v[i]*v[i])
		FIrNode* DotNode = nullptr;
		for (uint32 c = 0; c < VecN; ++c)
		{
			FIrNodeRef SqInputs[2] = {VComps[c], VComps[c]};
			FIrNode*   Sq = EmitNode(EVvmIrOp::FMul, EIrScalarKind::Float, 0, false, MakeArrayView(SqInputs, 2));
			if (DotNode == nullptr)
			{
				DotNode = Sq;
			}
			else
			{
				FIrNodeRef AddInputs[2] = {{DotNode, 0}, {Sq, 0}};
				DotNode = EmitNode(EVvmIrOp::FAdd, EIrScalarKind::Float, 0, false, MakeArrayView(AddInputs, 2));
			}
		}

		if (ExtOp == GLSLstd450Length)
		{
			FIrNodeRef SqrtIn[1] = {{DotNode, 0}};
			FIrNode*   LenNode   = EmitNode(EVvmIrOp::Sqrt, EIrScalarKind::Float, 0, false, MakeArrayView(SqrtIn, 1));
			LenNode->SpvId = Instr.ResultId;
			SpvScalars.Add(Instr.ResultId, {LenNode, 0});
		}
		else
		{
			// Normalize: rsq(dot) * v[c] - cheaper than sqrt + div
			FIrNodeRef RsqIn[1]  = {{DotNode, 0}};
			FIrNode*   RsqNode   = EmitNode(EVvmIrOp::Rsq, EIrScalarKind::Float, 0, false, MakeArrayView(RsqIn, 1));
			FIrNodeRef RsqRef    = {RsqNode, 0};
			TArray<FIrNodeRef>& OutComps = SpvVecs.Add(Instr.ResultId);
			OutComps.SetNum(VecN);
			for (uint32 c = 0; c < VecN; ++c)
			{
				FIrNodeRef MulInputs[2] = {VComps[c], RsqRef};
				FIrNode*   Mul = EmitNode(EVvmIrOp::FMul, EIrScalarKind::Float, 0, false, MakeArrayView(MulInputs, 2));
				OutComps[c] = {Mul, 0};
			}
		}
		return true;
	}

	case GLSLstd450Step:
	{
		// step(edge, x) = (x >= edge) ? 1.0 : 0.0
		FIrNodeRef Edge, X;
		if (!GetArg(0, Edge, TEXT("Step.Edge")))
		{
			return false;
		}
		if (!GetArg(1, X, TEXT("Step.X")))
		{
			return false;
		}
		FIrNodeRef CmpInputs[2] = {X, Edge};
		FIrNode*   Cmp  = EmitNode(EVvmIrOp::FCmpGe, EIrScalarKind::Int, 0, false, MakeArrayView(CmpInputs, 2));
		FIrNode*   One  = Module.MakeLiteralFloat(1.f);
		FIrNode*   Zero = Module.MakeLiteralFloat(0.f);
		FIrNodeRef SelInputs[3] = {{Cmp, 0}, {One, 0}, {Zero, 0}};
		FIrNode*   N = EmitNode(EVvmIrOp::Select, EIrScalarKind::Float, Instr.ResultId, false, MakeArrayView(SelInputs, 3));
		SpvScalars.Add(Instr.ResultId, {N, 0});
		return true;
	}

	default:
	{
		struct FExtMapping
		{
			uint32 Ext;
			EVvmIrOp IrOp;
			int32 NumArgs;
			EIrScalarKind Kind;
		};
		static const FExtMapping Mappings[] =
		{
			{GLSLstd450Sin,         EVvmIrOp::Sin,       1, EIrScalarKind::Float},
			{GLSLstd450Cos,         EVvmIrOp::Cos,       1, EIrScalarKind::Float},
			{GLSLstd450Tan,         EVvmIrOp::Tan,       1, EIrScalarKind::Float},
			{GLSLstd450Asin,        EVvmIrOp::Asin,      1, EIrScalarKind::Float},
			{GLSLstd450Acos,        EVvmIrOp::Acos,      1, EIrScalarKind::Float},
			{GLSLstd450Atan,        EVvmIrOp::Atan,      1, EIrScalarKind::Float},
			{GLSLstd450Atan2,       EVvmIrOp::Atan2,     2, EIrScalarKind::Float},
			{GLSLstd450Exp,         EVvmIrOp::Exp,       1, EIrScalarKind::Float},
			{GLSLstd450Exp2,        EVvmIrOp::Exp2,      1, EIrScalarKind::Float},
			{GLSLstd450Log,         EVvmIrOp::Log,       1, EIrScalarKind::Float},
			{GLSLstd450Log2,        EVvmIrOp::Log2,      1, EIrScalarKind::Float},
			{GLSLstd450Pow,         EVvmIrOp::Pow,       2, EIrScalarKind::Float},
			{GLSLstd450Sqrt,        EVvmIrOp::Sqrt,      1, EIrScalarKind::Float},
			{GLSLstd450InverseSqrt, EVvmIrOp::Rsq,       1, EIrScalarKind::Float},
			{GLSLstd450FAbs,        EVvmIrOp::Abs,       1, EIrScalarKind::Float},
			{GLSLstd450SAbs,        EVvmIrOp::AbsI,      1, EIrScalarKind::Int},
			{GLSLstd450FSign,       EVvmIrOp::Sign,      1, EIrScalarKind::Float},
			{GLSLstd450SSign,       EVvmIrOp::SignI,     1, EIrScalarKind::Int},
			{GLSLstd450Floor,       EVvmIrOp::Floor,     1, EIrScalarKind::Float},
			{GLSLstd450Ceil,        EVvmIrOp::Ceil,      1, EIrScalarKind::Float},
			{GLSLstd450Round,       EVvmIrOp::Round,     1, EIrScalarKind::Float},
			{GLSLstd450RoundEven,   EVvmIrOp::Round,     1, EIrScalarKind::Float},
			{GLSLstd450Trunc,       EVvmIrOp::Trunc,     1, EIrScalarKind::Float},
			{GLSLstd450Fract,       EVvmIrOp::Frac,      1, EIrScalarKind::Float},
			{GLSLstd450FMin,        EVvmIrOp::FMin,      2, EIrScalarKind::Float},
			{GLSLstd450SMin,        EVvmIrOp::IMin,      2, EIrScalarKind::Int},
			{GLSLstd450NMin,        EVvmIrOp::FMin,      2, EIrScalarKind::Float},
			{GLSLstd450FMax,        EVvmIrOp::FMax,      2, EIrScalarKind::Float},
			{GLSLstd450SMax,        EVvmIrOp::IMax,      2, EIrScalarKind::Int},
			{GLSLstd450NMax,        EVvmIrOp::FMax,      2, EIrScalarKind::Float},
			{GLSLstd450FClamp,      EVvmIrOp::FClamp,    3, EIrScalarKind::Float},
			{GLSLstd450SClamp,      EVvmIrOp::IClamp,    3, EIrScalarKind::Int},
			{GLSLstd450NClamp,      EVvmIrOp::FClamp,    3, EIrScalarKind::Float},
			{GLSLstd450FMix,        EVvmIrOp::Mix,       3, EIrScalarKind::Float},
			{GLSLstd450Fma,         EVvmIrOp::Fma,       3, EIrScalarKind::Float},
		};

		for (const FExtMapping& M : Mappings)
		{
			if (M.Ext != ExtOp)
			{
				continue;
			}

			TArray<FIrNodeRef, TInlineAllocator<4>> Args;
			for (int32 k = 0; k < M.NumArgs; ++k)
			{
				FIrNodeRef Ref;
				if (!GetArg(k, Ref, TEXT("ExtInst")))
				{
					return false;
				}
				Args.Add(Ref);
			}

			EIrScalarKind OutKind = (IrKind != EIrScalarKind::Void) ? IrKind : M.Kind;
			FIrNode* N = EmitNode(M.IrOp, OutKind, Instr.ResultId, false, MakeArrayView(Args.GetData(), Args.Num()));
			SpvScalars.Add(Instr.ResultId, {N, 0});
			return true;
		}

		return Fail(TEXT("Unsupported GLSL.std.450 opcode %u"), ExtOp);
	}
	} // switch (ExtOp)
}

// ---------------------------------------------------------------------------
// ProcessInstr - main SPIR-V opcode dispatch
// ---------------------------------------------------------------------------

bool FSpirvToIrTranslator::ProcessInstr(const FSpvInstr& Instr)
{
	switch (Instr.Op)
	{
	// Already handled in BuildModuleTables - skip
	case SpvOpNop:
	case SpvOpName: case SpvOpMemberName:
	case SpvOpDecorate: case SpvOpMemberDecorate:
	case SpvOpExtInstImport:
	case SpvOpEntryPoint: case SpvOpExecutionMode:
	case SpvOpSource: case SpvOpSourceContinued: case SpvOpSourceExtension:
	case SpvOpString: case SpvOpModuleProcessed:
	case SpvOpCapability: case SpvOpMemoryModel:
	case SpvOpTypeVoid: case SpvOpTypeBool: case SpvOpTypeInt: case SpvOpTypeFloat:
	case SpvOpTypeVector: case SpvOpTypeMatrix: case SpvOpTypeArray: case SpvOpTypeRuntimeArray:
	case SpvOpTypeStruct: case SpvOpTypePointer: case SpvOpTypeFunction:
	case SpvOpConstant: case SpvOpConstantTrue: case SpvOpConstantFalse:
	case SpvOpConstantNull: case SpvOpUndef: case SpvOpConstantComposite:
		return true;

	// ---- Function / block structure ----
	case SpvOpFunction:
	{
		FSpvFuncInfo* FuncInfo = Functions.Find(Instr.ResultId);
		check(FuncInfo != nullptr);
		FIrFunction* IrFunc = Module.MakeFunction(Instr.ResultId, FuncInfo->Name);
		Module.Functions.Add(IrFunc);
		if (Instr.ResultId == EntryFuncId)
		{
			Module.EntryFunction = IrFunc;
		}
		CurrentFunction = IrFunc;
		CurrentBlock    = nullptr;
		return true;
	}

	case SpvOpFunctionParameter:
		return true;

	case SpvOpFunctionEnd:
		CurrentFunction = nullptr;
		CurrentBlock    = nullptr;
		return true;

	case SpvOpLabel:
	{
		// VVM scripts are straight-line: all labels within a function are just continuation points (stat-scope markers,
		// conditional branch targets). Keeping everything in one block per function ensures AllocateRegisters sees the
		// full live range of every node - cross-label uses would otherwise escape the per-block LastUsePos scan,
		// causing registers to be recycled while still referenced by later instructions.
		if (CurrentBlock == nullptr)
		{
			FIrBlock* Block = Module.MakeBlock(Instr.ResultId);
			Block->Function = CurrentFunction;
			if (CurrentFunction)
			{
				CurrentFunction->Blocks.Add(Block);
			}
			CurrentBlock = Block;
		}
		CurrentBlockLabelId = Instr.ResultId;
		return true;
	}

	// ---- Variables ----
	case SpvOpVariable:
	{
		if (Instr.Operands.Num() >= 1 && Instr.Operands[0] != SpvStorageClassUniform)
		{
			FSpvVarInfo& V   = Variables.FindOrAdd(Instr.ResultId);
			V.PointeeTypeId  = 0;
			V.CurrentValueId = 0;
			if (const FSpvTypeInfo* PtrType = Types.Find(Instr.TypeId))
			{
				V.PointeeTypeId = PtrType->ElemTypeId;
			}
			if (Instr.Operands.Num() >= 2)
			{
				V.CurrentValueId = Instr.Operands[1];
			}
		}
		return true;
	}

	case SpvOpStore:
	{
		if (Instr.Operands.Num() < 2)
		{
			return true;
		}
		const uint32 PtrId = Instr.Operands[0];
		if (FSpvVarInfo* V = Variables.Find(PtrId))
		{
			V->CurrentValueId = Instr.Operands[1];
			// OpLoad prefers a value registered directly on the pointer (an external call's out parameter), so drop
			// it or the load would return that value instead of this later store.
			SpvScalars.Remove(PtrId);
			SpvVecs.Remove(PtrId);
			return true;
		}
		return Fail(TEXT("OpStore through %s: only whole local variables can be written; a store through a member or element pointer would be lost"),
			*IdStr(PtrId));
	}

	case SpvOpLoad:
	{
		if (Instr.Operands.Num() < 1)
		{
			return true;
		}
		const uint32 PtrId = Instr.Operands[0];

		// Uniform (cbuffer) load - expand to CbufferLoad node(s)
		if (UniformVarIds.Contains(PtrId))
		{
			const uint32* BaseOffPtr = UniformVarBaseOffsets.Find(PtrId);
			if (!BaseOffPtr)
			{
				return true;
			}

			const ESpvScalarKind ScalarKind = GetTypeKind(Instr.TypeId);
			const EIrScalarKind  IrK        = ToIrKind(ScalarKind);
			const uint32         VecN       = GetVecCount(Instr.TypeId);

			// Detect matrix type: Kind==Unknown with ElemTypeId pointing to a vector.
			const FSpvTypeInfo* LoadTypeInfo = Types.Find(Instr.TypeId);
			const FSpvTypeInfo* ColTypeInfo  = (LoadTypeInfo && LoadTypeInfo->ElemTypeId != 0)
			                                   ? Types.Find(LoadTypeInfo->ElemTypeId) : nullptr;
			const bool bIsMatrix = ColTypeInfo && ColTypeInfo->VecCount > 1;

			if (bIsMatrix)
			{
				// Expand to NumCols * NumRows cbuffer loads in flat column-major order. Cbuffer layout is column-major:
				// column c occupies bytes [c * ColStride ... c * ColStride + NumRows*4).
				const uint32 NumCols   = LoadTypeInfo->VecCount;
				const uint32 NumRows   = ColTypeInfo->VecCount;
				const uint32 ColStride = NumRows * 4u; // unpadded - no MatrixStride tracking yet
				const EIrScalarKind ElemIrK = ToIrKind(GetTypeKind(ColTypeInfo->ElemTypeId));
				MatrixInnerSizes.Add(Instr.ResultId, NumRows);
				TArray<FIrNodeRef>& Flat = SpvVecs.Add(Instr.ResultId);
				Flat.SetNum(NumCols * NumRows);
				for (uint32 Col = 0; Col < NumCols; ++Col)
				{
					for (uint32 Row = 0; Row < NumRows; ++Row)
					{
						const int32 ElemOffset = (int32)*BaseOffPtr + (int32)(Col * ColStride + Row * 4u);
						Flat[(int32)(Col * NumRows + Row)] = {GetOrMakeCbufferLoad(ElemIrK, ElemOffset), 0};
					}
				}
			}
			else if (VecN <= 1)
			{
				SpvScalars.Add(Instr.ResultId, {GetOrMakeCbufferLoad(IrK, (int32)*BaseOffPtr), 0});
			}
			else
			{
				TArray<FIrNodeRef>& Comps = SpvVecs.Add(Instr.ResultId);
				Comps.SetNum(VecN);
				for (uint32 c = 0; c < VecN; ++c)
				{
					Comps[c] = {GetOrMakeCbufferLoad(IrK, (int32)*BaseOffPtr + (int32)(c * 4u)), 0};
				}
			}
			return true;
		}

		// Direct scalar ref (e.g. AcquireID output pointer, ExternalCall output)
		if (const FIrNodeRef* ScalarRef = SpvScalars.Find(PtrId))
		{
			SpvScalars.Add(Instr.ResultId, *ScalarRef);
			return true;
		}

		// Direct vector ref
		if (const TArray<FIrNodeRef>* VecRef = SpvVecs.Find(PtrId))
		{
			TArray<FIrNodeRef> Comps = *VecRef;
			SpvVecs.Add(Instr.ResultId, MoveTemp(Comps));
			return true;
		}

		// Function-scope variable
		if (const FSpvVarInfo* V = Variables.Find(PtrId))
		{
			if (V->CurrentValueId == 0)
			{
				ESpvScalarKind VarKind = GetTypeKind(V->PointeeTypeId);
				SpvScalars.Add(Instr.ResultId, {Module.MakeLiteral(ToIrKind(VarKind), 0u), 0});
			}
			else
			{
				FIrNodeRef Ref;
				if (EnsureVecComponents(V->CurrentValueId))
				{
					TArray<FIrNodeRef> Comps = SpvVecs[V->CurrentValueId];
					SpvVecs.Add(Instr.ResultId, MoveTemp(Comps));
				}
				else if (ResolveScalar(V->CurrentValueId, Ref, TEXT("Load.Var")))
				{
					SpvScalars.Add(Instr.ResultId, Ref);
				}
				else
				{
					return false;
				}
			}
			return true;
		}

		return true;
	}

	case SpvOpAccessChain:
	case SpvOpInBoundsAccessChain:
	{
		if (Instr.Operands.Num() < 1)
		{
			return true;
		}
		const uint32 BaseId = Instr.Operands[0];
		if (!UniformVarIds.Contains(BaseId))
		{
			// Not a uniform - a local flattened value (e.g. a vector or struct output of an external function call
			// registered in SpvVecs). Register the addressed member/component so a subsequent OpLoad finds it.
			if (Instr.Operands.Num() >= 2)
			{
				if (const TArray<FIrNodeRef>* Comps = SpvVecs.Find(BaseId))
				{
					TArray<uint32, TInlineAllocator<4>> Indices;
					for (int32 k = 1; k < Instr.Operands.Num(); ++k)
					{
						const FSpvConstInfo* C = Constants.Find(Instr.Operands[k]);
						if (C == nullptr)
						{
							return Fail(TEXT("AccessChain into %s uses a non-constant index"), *IdStr(BaseId));
						}
						Indices.Add(C->RawValue);
					}

					uint32 Offset = 0;
					uint32 LeafTypeId = 0;
					const uint32 BaseTypeId = GetPointeeTypeId(BaseId);
					if (BaseTypeId == 0 || !WalkFlatIndices(BaseTypeId, Indices, Offset, LeafTypeId))
					{
						return Fail(TEXT("AccessChain into %s: cannot map the index path onto its components"), *IdStr(BaseId));
					}
					const TArray<FIrNodeRef> Flat = *Comps;
					return AddFlatSlice(Instr.ResultId, Flat, Offset, LeafTypeId, TEXT("AccessChain"));
				}
			}
			return true;
		}

		const uint32* BaseOffPtr = UniformVarBaseOffsets.Find(BaseId);
		if (!BaseOffPtr)
		{
			return true;
		}
		const uint32* PtrTypeIdPtr = UniformVarTypeIds.Find(BaseId);
		if (!PtrTypeIdPtr)
		{
			return true;
		}
		const FSpvTypeInfo* BasePtrType = Types.Find(*PtrTypeIdPtr);
		if (!BasePtrType)
		{
			return true;
		}

		int32  ByteOffset    = (int32)*BaseOffPtr;
		uint32 CurrentTypeId = BasePtrType->ElemTypeId;

		for (int32 k = 1; k < Instr.Operands.Num(); ++k)
		{
			const uint32 IdxId = Instr.Operands[k];
			const FSpvConstInfo* IdxConst = Constants.Find(IdxId);
			if (IdxConst == nullptr)
			{
				return Fail(TEXT("AccessChain %s into a cbuffer: index %d is not a constant; VectorVM cannot index constants dynamically"),
					*IdStr(Instr.ResultId), k);
			}
			const uint32 IdxVal = IdxConst->RawValue;
			if (StructMemberByteOffsets.Contains(CurrentTypeId))
			{
				// Struct member access: look up member byte offset directly. Note: struct types are NOT in the Types
				// map, so Types.Find must not be called here - it would return null and cause early exit.
				const TMap<uint32,uint32>& MemberOffsets = StructMemberByteOffsets[CurrentTypeId];
				const uint32* MemberOff = MemberOffsets.Find(IdxVal);
				const TArray<uint32>* MemberTypes = StructMemberTypes.Find(CurrentTypeId);
				if (MemberOff == nullptr || MemberTypes == nullptr || !MemberTypes->IsValidIndex(static_cast<int32>(IdxVal)))
				{
					return Fail(TEXT("AccessChain %s into a cbuffer: struct member %u has no known offset"), *IdStr(Instr.ResultId), IdxVal);
				}
				ByteOffset += static_cast<int32>(*MemberOff);
				CurrentTypeId = (*MemberTypes)[IdxVal];
			}
			else
			{
				// Vector component, matrix column or array element: step over whole elements, laid out like the full
				// loads above (4-byte components, unpadded columns).
				// Arrays are not in Types (cbuffer arrays are not supported), so anything unknown here is an error
				// rather than a silent read of the first element.
				const FSpvTypeInfo* CurType = Types.Find(CurrentTypeId);
				if (CurType == nullptr || CurType->ElemTypeId == 0 || IdxVal >= FMath::Max(CurType->VecCount, 1u))
				{
					return Fail(TEXT("AccessChain %s into a cbuffer: index %d steps into an unsupported type (cbuffer arrays are not supported)"),
						*IdStr(Instr.ResultId), k);
				}
				ByteOffset   += (int32)(IdxVal * GetFlatWidth(CurType->ElemTypeId) * 4u);
				CurrentTypeId = CurType->ElemTypeId;
			}
		}

		// Register result as a uniform-like pointer with the computed base offset
		UniformVarIds.Add(Instr.ResultId);
		UniformVarBaseOffsets.Add(Instr.ResultId, (uint32)ByteOffset);
		UniformVarTypeIds.Add(Instr.ResultId, Instr.TypeId);
		return true;
	}

	case SpvOpCompositeExtract:
	{
		if (Instr.Operands.Num() < 2)
		{
			return true;
		}
		const uint32 CompositeId = Instr.Operands[0];
		const uint32 Idx0        = Instr.Operands[1];

		// Struct value: members are flattened in order, so a member index is not a component index.
		if (const uint32* CompositeTypeId = AllSpvIdTypes.Find(CompositeId))
		{
			if (StructMemberTypes.Contains(*CompositeTypeId))
			{
				if (!EnsureVecComponents(CompositeId))
				{
					return Fail(TEXT("CompositeExtract: struct value %s has no components"), *IdStr(CompositeId));
				}
				uint32 Offset = 0;
				uint32 LeafTypeId = 0;
				const TArrayView<const uint32> Indices(Instr.Operands.GetData() + 1, Instr.Operands.Num() - 1);
				if (!WalkFlatIndices(*CompositeTypeId, Indices, Offset, LeafTypeId))
				{
					return Fail(TEXT("CompositeExtract from %s: cannot map the index path onto its components"), *IdStr(CompositeId));
				}
				const TArray<FIrNodeRef> Flat = SpvVecs[CompositeId];
				return AddFlatSlice(Instr.ResultId, Flat, Offset, LeafTypeId, TEXT("CompositeExtract"));
			}
		}

		// Two-index form: OpCompositeExtract %scalar %matrix col row Flat column-major storage: flatIdx = col * NumRows
		// + row
		if (Instr.Operands.Num() >= 3)
		{
			const uint32 Idx1     = Instr.Operands[2];
			const uint32 MatRows  = GetMatrixNumRows(CompositeId);
			const uint32 NumRows  = MatRows != 0 ? MatRows : 4u;
			const uint32 FlatIdx  = Idx0 * NumRows + Idx1;
			FIrNodeRef Comp;
			if (ResolveVecComponent(CompositeId, FlatIdx, Comp, TEXT("CompositeExtract2")))
			{
				SpvScalars.Add(Instr.ResultId, Comp);
			}
			return true;
		}

		// One-index from a matrix: extract column Idx0 as a vector. SpvVecs[CompositeId] is flat column-major, so
		// column Idx0 starts at Idx0 * NumRows.
		if (const uint32 NumRows = GetMatrixNumRows(CompositeId))
		{
			// EnsureVecComponents registers constant matrices, which no instruction produces.
			const TArray<FIrNodeRef>* Flat = EnsureVecComponents(CompositeId) ? SpvVecs.Find(CompositeId) : nullptr;
			if (Flat == nullptr || !Flat->IsValidIndex(static_cast<int32>((Idx0 + 1) * NumRows - 1)))
			{
				return Fail(TEXT("CompositeExtract %s: column %u of matrix %s is not available"), *IdStr(Instr.ResultId), Idx0, *IdStr(CompositeId));
			}
			TArray<FIrNodeRef> ColComps;
			ColComps.SetNum(NumRows);
			for (uint32 r = 0; r < NumRows; ++r)
			{
				ColComps[r] = (*Flat)[Idx0 * NumRows + r];
			}
			SpvVecs.Add(Instr.ResultId, MoveTemp(ColComps));
			return true;
		}

		// One-index from a vector: standard path.
		if (EnsureVecComponents(CompositeId))
		{
			FIrNodeRef Comp;
			if (ResolveVecComponent(CompositeId, Idx0, Comp, TEXT("CompositeExtract")))
			{
				SpvScalars.Add(Instr.ResultId, Comp);
			}
		}
		else
		{
			FIrNodeRef Ref;
			if (ResolveScalar(CompositeId, Ref, TEXT("CompositeExtract.Scalar")))
			{
				SpvScalars.Add(Instr.ResultId, Ref);
			}
		}
		return true;
	}

	case SpvOpCompositeInsert:
	{
		// Operands: [Object, Composite, Index0, Index1, ...]. The result is a copy of Composite with the element at the
		// index path replaced by Object. The path can step through struct members, matrix columns and vector
		// components, and Object can be a scalar, a vector or a whole struct member.
		if (Instr.Operands.Num() < 3)
		{
			return Fail(TEXT("CompositeInsert %s: expected an object, a composite and at least one index"), *IdStr(Instr.ResultId));
		}
		const uint32 ObjectId    = Instr.Operands[0];
		const uint32 CompositeId = Instr.Operands[1];
		const uint32 TypeId      = Instr.TypeId; // the composite's type, by definition of the instruction

		if (!EnsureVecComponents(CompositeId))
		{
			return Fail(TEXT("CompositeInsert %s: cannot resolve the components of composite %s"), *IdStr(Instr.ResultId), *IdStr(CompositeId));
		}
		TArray<FIrNodeRef> Flat = SpvVecs[CompositeId];
		if ((uint32)Flat.Num() != GetFlatWidth(TypeId))
		{
			return Fail(TEXT("CompositeInsert %s: composite %s has %d components but its type has %u"),
				*IdStr(Instr.ResultId), *IdStr(CompositeId), Flat.Num(), GetFlatWidth(TypeId));
		}

		uint32 Offset = 0;
		uint32 LeafTypeId = 0;
		const TArrayView<const uint32> Indices(Instr.Operands.GetData() + 2, Instr.Operands.Num() - 2);
		if (!WalkFlatIndices(TypeId, Indices, Offset, LeafTypeId))
		{
			return Fail(TEXT("CompositeInsert %s: cannot map the index path onto the components of %s"), *IdStr(Instr.ResultId), *IdStr(CompositeId));
		}

		const uint32 Width = GetFlatWidth(LeafTypeId);
		if (Width == 1)
		{
			if (!ResolveScalar(ObjectId, Flat[(int32)Offset], TEXT("CompositeInsert.Object")))
			{
				return false;
			}
		}
		else
		{
			if (!EnsureVecComponents(ObjectId))
			{
				return Fail(TEXT("CompositeInsert %s: cannot resolve the components of object %s"), *IdStr(Instr.ResultId), *IdStr(ObjectId));
			}
			const TArray<FIrNodeRef>& ObjectFlat = SpvVecs[ObjectId];
			if ((uint32)ObjectFlat.Num() != Width)
			{
				return Fail(TEXT("CompositeInsert %s: object %s has %d components but the element it replaces has %u"),
					*IdStr(Instr.ResultId), *IdStr(ObjectId), ObjectFlat.Num(), Width);
			}
			for (uint32 i = 0; i < Width; ++i)
			{
				Flat[(int32)(Offset + i)] = ObjectFlat[(int32)i];
			}
		}

		const FSpvTypeInfo* ResultType = Types.Find(TypeId);
		const FSpvTypeInfo* ColType = ResultType != nullptr ? Types.Find(ResultType->ElemTypeId) : nullptr;
		if (ColType != nullptr && ColType->VecCount > 1)
		{
			MatrixInnerSizes.Add(Instr.ResultId, ColType->VecCount);
		}
		SpvVecs.Add(Instr.ResultId, MoveTemp(Flat));
		return true;
	}

	case SpvOpCompositeConstruct:
	{
		// ScalarizePrePass already registered ScalarComponentIds - populate SpvVecs eagerly
		if (const TArray<uint32>* ScalarComps = ScalarComponentIds.Find(Instr.ResultId))
		{
			TArray<FIrNodeRef>& Comps = SpvVecs.FindOrAdd(Instr.ResultId);
			if (Comps.IsEmpty())
			{
				for (uint32 CompId : *ScalarComps)
				{
					FIrNodeRef Ref;
					if (ResolveScalar(CompId, Ref, TEXT("CompositeConstruct")))
					{
						Comps.Add(Ref);
					}
				}
			}
		}
		else
		{
			// Matrix composite: constituents are column vectors, not scalars. Flatten each column into a contiguous
			// SpvVecs entry (column-major).
			const FSpvTypeInfo* ResultTypeInfo = Types.Find(Instr.TypeId);
			if (ResultTypeInfo)
			{
				const FSpvTypeInfo* ColTypeInfo = Types.Find(ResultTypeInfo->ElemTypeId);
				if (ResultTypeInfo->VecCount > 1 && (ColTypeInfo == nullptr || ColTypeInfo->VecCount <= 1))
				{
					// Vector built from a mix of vectors and scalars, e.g. float3(v.xy, z). ScalarizePrePass only registers
					// all-scalar constructs, so append each constituent's components in order. Built locally:
					// resolving a component can add to SpvVecs and invalidate references into it.
					TArray<FIrNodeRef> Comps;
					for (uint32 ConstituentId : Instr.Operands)
					{
						const uint32* ConstituentTypeId = AllSpvIdTypes.Find(ConstituentId);
						const uint32 Width = ConstituentTypeId != nullptr ? GetVecCount(*ConstituentTypeId) : 1;
						for (uint32 c = 0; c < Width; ++c)
						{
							FIrNodeRef Ref;
							const bool bResolved = (Width > 1)
								? ResolveVecComponent(ConstituentId, c, Ref, TEXT("CompositeConstruct.Constituent"))
								: ResolveScalar(ConstituentId, Ref, TEXT("CompositeConstruct.Constituent"));
							if (!bResolved)
							{
								return false;
							}
							Comps.Add(Ref);
						}
					}
					if ((uint32)Comps.Num() != ResultTypeInfo->VecCount)
					{
						return Fail(TEXT("CompositeConstruct %s: constituents have %d components but the vector has %u"),
							*IdStr(Instr.ResultId), Comps.Num(), ResultTypeInfo->VecCount);
					}
					SpvVecs.Add(Instr.ResultId, MoveTemp(Comps));
				}
				else if (ColTypeInfo && ColTypeInfo->VecCount > 1)
				{
					const uint32 NumCols = ResultTypeInfo->VecCount;
					const uint32 NumRows = ColTypeInfo->VecCount;
					if ((int32)NumCols == Instr.Operands.Num())
					{
						MatrixInnerSizes.Add(Instr.ResultId, NumRows);
						TArray<FIrNodeRef>& Flat = SpvVecs.Add(Instr.ResultId);
						Flat.SetNum(NumCols * NumRows);
						for (uint32 Col = 0; Col < NumCols; ++Col)
						{
							const uint32 ColId = Instr.Operands[(int32)Col];
							if (EnsureVecComponents(ColId))
							{
								const TArray<FIrNodeRef>* ColComps = SpvVecs.Find(ColId);
								if (ColComps)
								{
									for (uint32 Row = 0; Row < NumRows; ++Row)
									{
										if (ColComps->IsValidIndex((int32)Row))
										{
											Flat[(int32)(Col * NumRows + Row)] = (*ColComps)[(int32)Row];
										}
									}
								}
							}
						}
					}
				}
			}
			else if (StructMemberTypes.Contains(Instr.TypeId))
			{
				// Struct-typed CompositeConstruct: TypeId is an OpTypeStruct (not in the Types vector/matrix map).
				// Treat each operand as a struct member and flatten into SpvVecs so HandleExternalCall can read the
				// individual fields. Members that are themselves vectors are flattened component-by-component. Built
				// locally: EnsureVecComponents can add to SpvVecs and invalidate references into it.
				TArray<FIrNodeRef> Comps;
				for (uint32 MemberId : Instr.Operands)
				{
					if (EnsureVecComponents(MemberId))
					{
						Comps.Append(SpvVecs[MemberId]);
					}
					else
					{
						FIrNodeRef Ref;
						if (!ResolveScalar(MemberId, Ref, TEXT("CompositeConstruct.StructMember")))
						{
							return false;
						}
						Comps.Add(Ref);
					}
				}
				SpvVecs.Add(Instr.ResultId, MoveTemp(Comps));
			}
		}
		return true;
	}

	case SpvOpVectorShuffle:
	{
		if (Instr.Operands.Num() < 2)
		{
			return true;
		}
		const uint32 Vec1Id = Instr.Operands[0];
		const uint32 Vec2Id = Instr.Operands[1];
		const uint32 Vec1Count = LookupVecCount(Vec1Id);

		const int32 NumOut = Instr.Operands.Num() - 2;
		TArray<FIrNodeRef>& OutComps = SpvVecs.Add(Instr.ResultId);
		OutComps.SetNum(NumOut);

		for (int32 c = 0; c < NumOut; ++c)
		{
			const uint32 Idx = Instr.Operands[2 + c];
			if (Idx == 0xFFFFFFFFu)
			{
				OutComps[c] = {Module.MakeLiteralFloat(0.f), 0};
			}
			else if (Vec1Count > 0 && Idx < Vec1Count)
			{
				ResolveVecComponent(Vec1Id, Idx, OutComps[c], TEXT("VectorShuffle.V1"));
			}
			else
			{
				ResolveVecComponent(Vec2Id, Idx - Vec1Count, OutComps[c], TEXT("VectorShuffle.V2"));
			}
		}
		return true;
	}

	case SpvOpCopyObject:
	{
		if (Instr.Operands.Num() < 1)
		{
			return true;
		}
		const uint32 SrcId = Instr.Operands[0];
		FIrNodeRef Ref;
		if (EnsureVecComponents(SrcId))
		{
			TArray<FIrNodeRef> Comps = SpvVecs[SrcId];
			SpvVecs.Add(Instr.ResultId, MoveTemp(Comps));
		}
		else if (ResolveScalar(SrcId, Ref, TEXT("CopyObject")))
		{
			SpvScalars.Add(Instr.ResultId, Ref);
		}
		else
		{
			return false;
		}
		return true;
	}

	// ---- Float arithmetic ----
	case SpvOpFAdd: case SpvOpFSub: case SpvOpFMul: case SpvOpFDiv:
	case SpvOpFRem: case SpvOpFMod: case SpvOpFNegate:
	{
		EVvmIrOp Op;
		switch (Instr.Op)
		{
		case SpvOpFAdd:    Op = EVvmIrOp::FAdd; break;
		case SpvOpFSub:    Op = EVvmIrOp::FSub; break;
		case SpvOpFMul:    Op = EVvmIrOp::FMul; break;
		case SpvOpFDiv:    Op = EVvmIrOp::FDiv; break;
		case SpvOpFRem:    Op = EVvmIrOp::FMod; break;
		case SpvOpFMod:    Op = EVvmIrOp::FMod; break;
		default:           Op = EVvmIrOp::FNeg; break;
		}
		const bool  bUnary  = (Instr.Op == SpvOpFNegate);
		const int32 NumSrcs = bUnary ? 1 : 2;
		TArray<FIrNodeRef, TInlineAllocator<2>> Srcs;
		for (int32 k = 0; k < NumSrcs; ++k)
		{
			FIrNodeRef Ref;
			if (!ResolveScalar(Instr.Operands[k], Ref, TEXT("FArith")))
			{
				return false;
			}
			Srcs.Add(Ref);
		}
		FIrNode* N = EmitNode(Op, EIrScalarKind::Float, Instr.ResultId, false, MakeArrayView(Srcs.GetData(), Srcs.Num()));
		SpvScalars.Add(Instr.ResultId, {N, 0});
		return true;
	}

	// VectorVM integer ops are all signed: divi/mini/maxi/f2i/i2f give wrong results for uint values >= 2^31. Reject
	// rather than miscompile, as HLSLcc does.
	case SpvOpUDiv: case SpvOpUMod: case SpvOpConvertFToU: case SpvOpConvertUToF:
	{
		return Fail(TEXT("Unsigned integer op %u is not supported by VectorVM; use int instead of uint"), (uint32)Instr.Op);
	}

	// Integer remainder, logical shift and unsigned compares are expanded by LowerUnsupportedScalarOps; only a vector
	// form that ScalarizePrePass could not split can reach here.
	case SpvOpSRem: case SpvOpSMod:
	case SpvOpShiftRightLogical:
	case SpvOpULessThan: case SpvOpULessThanEqual: case SpvOpUGreaterThan: case SpvOpUGreaterThanEqual:
	{
		return Fail(TEXT("SPIR-V op %u was not lowered by LowerUnsupportedScalarOps (vector form?)"), (uint32)Instr.Op);
	}

	// ---- Int arithmetic ----
	case SpvOpIAdd: case SpvOpISub: case SpvOpIMul:
	case SpvOpSDiv:
	case SpvOpSNegate:
	{
		EVvmIrOp Op;
		switch (Instr.Op)
		{
		case SpvOpIAdd:    Op = EVvmIrOp::IAdd; break;
		case SpvOpISub:    Op = EVvmIrOp::ISub; break;
		case SpvOpIMul:    Op = EVvmIrOp::IMul; break;
		case SpvOpSDiv:    Op = EVvmIrOp::SDiv; break;
		default:           Op = EVvmIrOp::SNeg; break;
		}
		const bool  bUnary  = (Instr.Op == SpvOpSNegate);
		const int32 NumSrcs = bUnary ? 1 : 2;
		TArray<FIrNodeRef, TInlineAllocator<2>> Srcs;
		for (int32 k = 0; k < NumSrcs; ++k)
		{
			FIrNodeRef Ref;
			if (!ResolveScalar(Instr.Operands[k], Ref, TEXT("IArith")))
			{
				return false;
			}
			Srcs.Add(Ref);
		}
		FIrNode* N = EmitNode(Op, EIrScalarKind::Int, Instr.ResultId, false, MakeArrayView(Srcs.GetData(), Srcs.Num()));
		SpvScalars.Add(Instr.ResultId, {N, 0});
		return true;
	}

	// ---- Bitwise / logical ----
	case SpvOpNot: case SpvOpLogicalNot:
	case SpvOpBitwiseAnd: case SpvOpBitwiseOr: case SpvOpBitwiseXor:
	case SpvOpLogicalAnd: case SpvOpLogicalOr:
	case SpvOpLogicalEqual: case SpvOpLogicalNotEqual:
	case SpvOpShiftLeftLogical: case SpvOpShiftRightArithmetic:
	{
		EVvmIrOp Op;
		switch (Instr.Op)
		{
		case SpvOpNot:                  Op = EVvmIrOp::BitNot;   break;
		case SpvOpLogicalNot:           Op = EVvmIrOp::LogNot;   break;
		case SpvOpBitwiseAnd:           Op = EVvmIrOp::BitAnd;   break;
		case SpvOpBitwiseOr:            Op = EVvmIrOp::BitOr;    break;
		case SpvOpBitwiseXor:           Op = EVvmIrOp::BitXor;   break;
		case SpvOpLogicalAnd:           Op = EVvmIrOp::LogAnd;   break;
		case SpvOpLogicalOr:            Op = EVvmIrOp::LogOr;    break;
		case SpvOpLogicalEqual:         Op = EVvmIrOp::LogCmpEq; break;
		case SpvOpLogicalNotEqual:      Op = EVvmIrOp::LogCmpNe; break;
		case SpvOpShiftLeftLogical:     Op = EVvmIrOp::Shl;      break;
		// Signed >> becomes bit_rshift, an arithmetic shift at runtime; this matches what HLSLcc (VVM_1_0) emits.
		default:                        Op = EVvmIrOp::Shr;      break;
		}
		const bool  bUnary  = (Instr.Op == SpvOpNot || Instr.Op == SpvOpLogicalNot);
		const int32 NumSrcs = bUnary ? 1 : 2;
		TArray<FIrNodeRef, TInlineAllocator<2>> Srcs;
		for (int32 k = 0; k < NumSrcs; ++k)
		{
			FIrNodeRef Ref;
			if (!ResolveScalar(Instr.Operands[k], Ref, TEXT("Bitwise")))
			{
				return false;
			}
			Srcs.Add(Ref);
		}
		FIrNode* N = EmitNode(Op, EIrScalarKind::Int, Instr.ResultId, false, MakeArrayView(Srcs.GetData(), Srcs.Num()));
		SpvScalars.Add(Instr.ResultId, {N, 0});
		return true;
	}

	// ---- Float comparisons ----
	case SpvOpFOrdEqual:          case SpvOpFOrdNotEqual:
	case SpvOpFOrdLessThan:       case SpvOpFOrdLessThanEqual:
	case SpvOpFOrdGreaterThan:    case SpvOpFOrdGreaterThanEqual:
	case SpvOpFUnordEqual:        case SpvOpFUnordNotEqual:
	case SpvOpFUnordLessThan:     case SpvOpFUnordLessThanEqual:
	case SpvOpFUnordGreaterThan:  case SpvOpFUnordGreaterThanEqual:
	{
		// The VM has ordered cmpeq/cmplt/cmple/cmpgt/cmpge (false if either input is NaN) and unordered cmpneq (true if
		// either input is NaN). Following the fast-math policy (see VectorVMIRPasses.cpp), ordered and unordered forms of a
		// comparison map to the same VM op, as a GPU compile that assumes no NaN may treat them. So the NaN result of an
		// unordered comparison that spirv-opt made from a negation (!(a <= b) -> OpFUnordGreaterThan) is not kept.
		// Both != forms map to cmpneq: DXC emits OpFOrdNotEqual for HLSL's !=, which HLSL, C++ and HLSLcc define as true
		// for NaN.
		FIrNodeRef A, B;
		if (!ResolveScalar(Instr.Operands[0], A, TEXT("FCmp.A")))
		{
			return false;
		}
		if (!ResolveScalar(Instr.Operands[1], B, TEXT("FCmp.B")))
		{
			return false;
		}
		EVvmIrOp Op;
		switch (Instr.Op)
		{
		case SpvOpFOrdEqual:              case SpvOpFUnordEqual:              Op = EVvmIrOp::FCmpEq;  break;
		case SpvOpFOrdNotEqual:           case SpvOpFUnordNotEqual:           Op = EVvmIrOp::FUCmpNe; break;
		case SpvOpFOrdLessThan:           case SpvOpFUnordLessThan:           Op = EVvmIrOp::FCmpLt;  break;
		case SpvOpFOrdLessThanEqual:      case SpvOpFUnordLessThanEqual:      Op = EVvmIrOp::FCmpLe;  break;
		case SpvOpFOrdGreaterThan:        case SpvOpFUnordGreaterThan:        Op = EVvmIrOp::FCmpGt;  break;
		default:                                                              Op = EVvmIrOp::FCmpGe;  break;
		}
		FIrNodeRef Inputs[2] = {A, B};
		FIrNode* N = EmitNode(Op, EIrScalarKind::Int, Instr.ResultId, false, MakeArrayView(Inputs, 2));
		SpvScalars.Add(Instr.ResultId, {N, 0});
		return true;
	}

	// ---- Int comparisons ----
	case SpvOpIEqual: case SpvOpINotEqual:
	case SpvOpSLessThan: case SpvOpSLessThanEqual: case SpvOpSGreaterThan: case SpvOpSGreaterThanEqual:
	{
		EVvmIrOp Op;
		switch (Instr.Op)
		{
		case SpvOpIEqual:            Op = EVvmIrOp::ICmpEq; break;
		case SpvOpINotEqual:         Op = EVvmIrOp::ICmpNe; break;
		case SpvOpSLessThan:         Op = EVvmIrOp::SCmpLt; break;
		case SpvOpSLessThanEqual:    Op = EVvmIrOp::SCmpLe; break;
		case SpvOpSGreaterThan:      Op = EVvmIrOp::SCmpGt; break;
		default:                     Op = EVvmIrOp::SCmpGe; break;
		}
		FIrNodeRef A, B;
		if (!ResolveScalar(Instr.Operands[0], A, TEXT("ICmp.A")))
		{
			return false;
		}
		if (!ResolveScalar(Instr.Operands[1], B, TEXT("ICmp.B")))
		{
			return false;
		}
		FIrNodeRef Inputs[2] = {A, B};
		FIrNode* N = EmitNode(Op, EIrScalarKind::Int, Instr.ResultId, false, MakeArrayView(Inputs, 2));
		SpvScalars.Add(Instr.ResultId, {N, 0});
		return true;
	}

	// ---- Select ----
	case SpvOpSelect:
	{
		if (Instr.Operands.Num() < 3)
		{
			return true;
		}
		FIrNodeRef Cond, TrueV, FalseV;
		if (!ResolveScalar(Instr.Operands[0], Cond, TEXT("Select.Cond")))
		{
			return false;
		}
		if (!ResolveScalar(Instr.Operands[1], TrueV, TEXT("Select.True")))
		{
			return false;
		}
		if (!ResolveScalar(Instr.Operands[2], FalseV, TEXT("Select.False")))
		{
			return false;
		}
		FIrNodeRef Inputs[3] = {Cond, TrueV, FalseV};
		EIrScalarKind OutKind = ToIrKind(GetTypeKind(Instr.TypeId));
		FIrNode* N = EmitNode(EVvmIrOp::Select, OutKind, Instr.ResultId, false, MakeArrayView(Inputs, 3));
		SpvScalars.Add(Instr.ResultId, {N, 0});
		return true;
	}

	// ---- Conversions ----
	case SpvOpConvertFToS: case SpvOpConvertSToF:
	case SpvOpBitcast: case SpvOpFConvert: case SpvOpSConvert: case SpvOpUConvert:
	{
		EVvmIrOp     Op;
		EIrScalarKind OutKind;
		switch (Instr.Op)
		{
		case SpvOpConvertFToS: Op = EVvmIrOp::ConvFToS; OutKind = EIrScalarKind::Int;   break;
		case SpvOpConvertSToF: Op = EVvmIrOp::ConvSToF; OutKind = EIrScalarKind::Float; break;
		default:               Op = EVvmIrOp::Bitcast;  OutKind = ToIrKind(GetTypeKind(Instr.TypeId)); break;
		}
		FIrNodeRef Src;
		if (!ResolveScalar(Instr.Operands[0], Src, TEXT("Convert")))
		{
			return false;
		}
		FIrNode* N = EmitNode(Op, OutKind, Instr.ResultId, false, MakeArrayView(&Src, 1));
		SpvScalars.Add(Instr.ResultId, {N, 0});
		return true;
	}

	// ---- ExtInst ----
	case SpvOpExtInst:
	{
		if (Instr.Operands.Num() < 2)
		{
			return true;
		}
		if (Instr.Operands[0] != GlslExtSetId)
		{
			return true;
		}
		if (Instr.Operands[1] == GLSLstd450SmoothStep)
		{
			// Scalar SmoothStep is expanded by LowerUnsupportedScalarOps; only a vector form can reach here.
			return Fail(TEXT("GLSLstd450SmoothStep was not lowered (vector form?)"));
		}
		return HandleExtInst(Instr);
	}

	// ---- Function call ----
	case SpvOpFunctionCall:
	{
		if (Instr.Operands.Num() < 1)
		{
			return true;
		}
		FSpvFuncInfo* FuncInfo = Functions.Find(Instr.Operands[0]);
		if (!FuncInfo)
		{
			return Fail(TEXT("FunctionCall: unknown func %u"), Instr.Operands[0]);
		}
		if (IsSideEffectingCall(*FuncInfo))
		{
			// VectorVM has no branches: every block runs for every instance, so a side effect under a condition would
			// happen unconditionally. Reject it until conditional writes are supported.
			bool* bAlwaysRuns = BlockAlwaysRuns.Find(CurrentBlockLabelId);
			if (bAlwaysRuns == nullptr)
			{
				const bool bRuns = (CurrentBlockLabelId == EntryBlockLabelId) || PostDominates(CurrentBlockLabelId, EntryBlockLabelId);
				bAlwaysRuns = &BlockAlwaysRuns.Add(CurrentBlockLabelId, bRuns);
			}
			if (!*bAlwaysRuns)
			{
				return Fail(TEXT("'%s' is called inside a branch; VectorVM cannot make outputs or other side effects conditional. Compute the value with a select and make the call unconditionally."), *FuncInfo->Name);
			}
		}
		if (FuncInfo->IntrinsicKind != EVVMIntrinsicKind::Unknown)
		{
			return HandleIntrinsicCall(Instr, *FuncInfo);
		}
		return HandleExternalCall(Instr, *FuncInfo);
	}

	// ---- Phi (select from predecessors) ----
	case SpvOpPhi:
	{
		// Operands: [val0, parent0, val1, parent1, ...]
		const int32 NumIncoming = Instr.Operands.Num() / 2;
		if (NumIncoming < 1)
		{
			return Fail(TEXT("OpPhi %s has no incoming values"), *IdStr(Instr.ResultId));
		}

		// The value from the last incoming edge is the fallback, so its condition is never needed.
		const uint32* MergeHeader = MergeToHeader.Find(CurrentBlockLabelId);
		const uint32 HeaderId = MergeHeader ? *MergeHeader : EntryBlockLabelId;
		TArray<FPathPred, TInlineAllocator<4>> EdgePreds;
		EdgePreds.SetNum(NumIncoming);
		for (int32 k = 0; k + 1 < NumIncoming; ++k)
		{
			if (!GetEdgePred(Instr.Operands[2 * k + 1], CurrentBlockLabelId, HeaderId, EdgePreds[k]))
			{
				return false;
			}
		}

		// Matrices and structs are selected component by component over their flat storage.
		const uint32 VecN = GetFlatWidth(Instr.TypeId);
		const bool bStruct = StructMemberTypes.Contains(Instr.TypeId);
		const EIrScalarKind OutKind = ToIrKind(GetTypeKind(Instr.TypeId));
		TArray<FIrNodeRef, TInlineAllocator<4>> OutComps;
		OutComps.SetNum(VecN);
		for (uint32 c = 0; c < VecN; ++c)
		{
			FIrNodeRef Result;
			for (int32 k = NumIncoming - 1; k >= 0; --k)
			{
				const uint32 ValId = Instr.Operands[2 * k];
				FIrNodeRef Val;
				const bool bResolved = (VecN > 1)
					? ResolveVecComponent(ValId, c, Val, TEXT("Phi.Value"))
					: ResolveScalar(ValId, Val, TEXT("Phi.Value"));
				if (!bResolved)
				{
					return false;
				}

				if (k == NumIncoming - 1 || EdgePreds[k].IsAlwaysTrue())
				{
					Result = Val;
					continue;
				}

				const FPathPred& Pred = EdgePreds[k];
				FIrNodeRef SelIn[3] = {Pred.Ref, Pred.bNegated ? Result : Val, Pred.bNegated ? Val : Result};
				// Struct members can differ in kind, so take it from the struct type: a component produced by an external
				// call's out parameter belongs to the Void-kind call node.
				const EIrScalarKind SelKind = bStruct ? ToIrKind(GetFlatLeafKind(Instr.TypeId, c)) : OutKind;
				if (SelKind == EIrScalarKind::Void)
				{
					return Fail(TEXT("OpPhi %s: cannot determine the scalar kind of struct component %u"), *IdStr(Instr.ResultId), c);
				}
				FIrNode* Sel = EmitNode(EVvmIrOp::Select, SelKind, 0, false, MakeArrayView(SelIn, 3));
				Result = {Sel, 0};
			}
			OutComps[c] = Result;
		}

		if (VecN > 1)
		{
			if (const uint32 NumRows = GetMatrixNumRows(Instr.ResultId))
			{
				MatrixInnerSizes.Add(Instr.ResultId, NumRows);
			}
			SpvVecs.Add(Instr.ResultId, TArray<FIrNodeRef>(OutComps.GetData(), OutComps.Num()));
		}
		else
		{
			SpvScalars.Add(Instr.ResultId, OutComps[0]);
		}
		return true;
	}

	// ---- Branches ----
	// BuildControlFlowGraph records terminators; OpPhi turns them into select conditions.
	case SpvOpBranch:
	case SpvOpBranchConditional:
	case SpvOpSwitch:
	case SpvOpSelectionMerge:
		return true;

	case SpvOpLoopMerge:
		return Fail(TEXT("Loops are not supported by VectorVM; unroll the loop"));

	case SpvOpReturn:
	case SpvOpReturnValue:
		return true;

	// ---- Dot product ----
	case SpvOpDot:
	{
		if (Instr.Operands.Num() < 2)
		{
			return true;
		}
		const uint32 AId = Instr.Operands[0];
		const uint32 BId = Instr.Operands[1];
		const uint32 VecN = LookupVecCount(AId);

		FIrNode* Acc = nullptr;
		for (uint32 c = 0; c < VecN; ++c)
		{
			FIrNodeRef Ac, Bc;
			if (!ResolveVecComponent(AId, c, Ac, TEXT("Dot.A")))
			{
				return false;
			}
			if (!ResolveVecComponent(BId, c, Bc, TEXT("Dot.B")))
			{
				return false;
			}
			FIrNodeRef MulIn[2] = {Ac, Bc};
			FIrNode*   Mul = EmitNode(EVvmIrOp::FMul, EIrScalarKind::Float, 0, false, MakeArrayView(MulIn, 2));
			if (Acc == nullptr)
			{
				Acc = Mul;
			}
			else
			{
				FIrNodeRef AddIn[2] = {{Acc, 0}, {Mul, 0}};
				Acc = EmitNode(EVvmIrOp::FAdd, EIrScalarKind::Float, 0, false, MakeArrayView(AddIn, 2));
			}
		}
		if (Acc)
		{
			Acc->SpvId = Instr.ResultId;
			SpvScalars.Add(Instr.ResultId, {Acc, 0});
		}
		return true;
	}

	// ---- Transpose ----
	case SpvOpTranspose:
	{
		if (Instr.Operands.Num() < 1)
		{
			return true;
		}
		const uint32 SrcId = Instr.Operands[0];

		// Determine result dimensions from result type.
		const FSpvTypeInfo* ResultType = Types.Find(Instr.TypeId);
		if (!ResultType)
		{
			return true;
		}
		const uint32 NumColsOut = ResultType->VecCount; // = NumRowsIn
		const FSpvTypeInfo* ColType = Types.Find(ResultType->ElemTypeId);
		const uint32 NumRowsOut = ColType ? ColType->VecCount : NumColsOut; // = NumColsIn

		if (!EnsureVecComponents(SrcId))
		{
			return Fail(TEXT("Transpose: cannot flatten source matrix SpvId=%s"), *IdStr(SrcId));
		}

		const TArray<FIrNodeRef>* SrcFlat = SpvVecs.Find(SrcId);
		if (!SrcFlat)
		{
			return true;
		}

		// SrcFlat is column-major: SrcFlat[ColIn * NumRowsIn + RowIn] where NumRowsIn = NumColsOut, NumColsIn =
		// NumRowsOut
		MatrixInnerSizes.Add(Instr.ResultId, NumRowsOut);
		TArray<FIrNodeRef>& DstFlat = SpvVecs.Add(Instr.ResultId);
		DstFlat.SetNum(NumColsOut * NumRowsOut);

		for (uint32 ColOut = 0; ColOut < NumColsOut; ++ColOut)
		{
			for (uint32 RowOut = 0; RowOut < NumRowsOut; ++RowOut)
			{
				// In the source, this element is at (ColIn=RowOut, RowIn=ColOut)
				const uint32 SrcFlatIdx = RowOut * NumColsOut + ColOut;
				if (SrcFlat->IsValidIndex((int32)SrcFlatIdx))
				{
					DstFlat[(int32)(ColOut * NumRowsOut + RowOut)] = (*SrcFlat)[(int32)SrcFlatIdx];
				}
			}
		}
		return true;
	}

	// ---- MatrixTimesVector ----
	case SpvOpMatrixTimesVector:
	{
		if (Instr.Operands.Num() < 2)
		{
			return true;
		}
		const uint32 MatId = Instr.Operands[0];
		const uint32 VecId = Instr.Operands[1];

		uint32 NumCols = 0, NumRows = 0;
		if (!LookupMatrixDims(MatId, NumCols, NumRows))
		{
			return true;
		}
		if (NumCols == 0 || NumRows == 0)
		{
			return true;
		}

		TArray<FIrNodeRef>& OutComps = SpvVecs.Add(Instr.ResultId);
		OutComps.SetNum(NumRows);
		for (uint32 Row = 0; Row < NumRows; ++Row)
		{
			FIrNode* Acc = nullptr;
			for (uint32 Col = 0; Col < NumCols; ++Col)
			{
				FIrNodeRef MatComp, VecComp;
				if (!ResolveVecComponent(MatId, Col * NumRows + Row, MatComp, TEXT("MtV.Mat")))
				{
					return false;
				}
				if (!ResolveVecComponent(VecId, Col, VecComp, TEXT("MtV.Vec")))
				{
					return false;
				}
				FIrNodeRef MulIn[2] = {MatComp, VecComp};
				FIrNode*   Mul = EmitNode(EVvmIrOp::FMul, EIrScalarKind::Float, 0, false, MakeArrayView(MulIn, 2));
				if (Acc == nullptr)
				{
					Acc = Mul;
				}
				else
				{
					FIrNodeRef AddIn[2] = {{Acc, 0}, {Mul, 0}};
					Acc = EmitNode(EVvmIrOp::FAdd, EIrScalarKind::Float, 0, false, MakeArrayView(AddIn, 2));
				}
			}
			OutComps[Row] = {Acc, 0};
		}
		return true;
	}

	// ---- VectorTimesMatrix ----
	case SpvOpVectorTimesMatrix:
	{
		if (Instr.Operands.Num() < 2)
		{
			return true;
		}
		const uint32 VecId = Instr.Operands[0];
		const uint32 MatId = Instr.Operands[1];

		uint32 NumCols = 0, NumRows = 0;
		if (!LookupMatrixDims(MatId, NumCols, NumRows))
		{
			return true;
		}
		if (NumCols == 0 || NumRows == 0)
		{
			return true;
		}

		TArray<FIrNodeRef>& OutComps = SpvVecs.Add(Instr.ResultId);
		OutComps.SetNum(NumCols);
		for (uint32 Col = 0; Col < NumCols; ++Col)
		{
			FIrNode* Acc = nullptr;
			for (uint32 Row = 0; Row < NumRows; ++Row)
			{
				FIrNodeRef VecComp, MatComp;
				if (!ResolveVecComponent(VecId, Row, VecComp, TEXT("VtM.Vec")))
				{
					return false;
				}
				if (!ResolveVecComponent(MatId, Col * NumRows + Row, MatComp, TEXT("VtM.Mat")))
				{
					return false;
				}
				FIrNodeRef MulIn[2] = {VecComp, MatComp};
				FIrNode*   Mul = EmitNode(EVvmIrOp::FMul, EIrScalarKind::Float, 0, false, MakeArrayView(MulIn, 2));
				if (Acc == nullptr)
				{
					Acc = Mul;
				}
				else
				{
					FIrNodeRef AddIn[2] = {{Acc, 0}, {Mul, 0}};
					Acc = EmitNode(EVvmIrOp::FAdd, EIrScalarKind::Float, 0, false, MakeArrayView(AddIn, 2));
				}
			}
			OutComps[Col] = {Acc, 0};
		}
		return true;
	}

	// ---- MatrixTimesMatrix ----
	case SpvOpMatrixTimesMatrix:
	{
		if (Instr.Operands.Num() < 2)
		{
			return true;
		}
		const uint32 MatAId = Instr.Operands[0];
		const uint32 MatBId = Instr.Operands[1];

		// Determine result dimensions from result type.
		const FSpvTypeInfo* ResultType = Types.Find(Instr.TypeId);
		if (!ResultType)
		{
			return Fail(TEXT("MatTimesMatrix: unknown result type"));
		}
		const uint32 NumColsB = ResultType->VecCount;
		const FSpvTypeInfo* ColType = Types.Find(ResultType->ElemTypeId);
		const uint32 NumRowsA = ColType ? ColType->VecCount : NumColsB;

		// Ensure both input matrices are fully flattened into SpvVecs (required when they are OpConstantComposite of
		// column vectors).
		if (!EnsureVecComponents(MatAId))
		{
			return Fail(TEXT("MatTimesMatrix: cannot flatten matrix A SpvId=%s"), *IdStr(MatAId));
		}
		if (!EnsureVecComponents(MatBId))
		{
			return Fail(TEXT("MatTimesMatrix: cannot flatten matrix B SpvId=%s"), *IdStr(MatBId));
		}

		// Inner dimension: derive from element count of A (total = NumColsA * NumRowsA).
		uint32 NumColsA = NumRowsA; // default: square
		{
			if (const TArray<FIrNodeRef>* AFlat = SpvVecs.Find(MatAId))
			{
				if (NumRowsA > 0)
				{
					NumColsA = (uint32)AFlat->Num() / NumRowsA;
				}
			}
		}
		if (NumColsA == 0)
		{
			NumColsA = NumRowsA;
		}

		// Emit the result matrix flat column-major into SpvVecs.
		MatrixInnerSizes.Add(Instr.ResultId, NumRowsA);
		TArray<FIrNodeRef>& ResultFlat = SpvVecs.Add(Instr.ResultId);
		ResultFlat.SetNum(NumColsB * NumRowsA);

		for (uint32 ColB = 0; ColB < NumColsB; ++ColB)
		{
			for (uint32 RowA = 0; RowA < NumRowsA; ++RowA)
			{
				FIrNode* Acc = nullptr;
				for (uint32 k = 0; k < NumColsA; ++k)
				{
					FIrNodeRef AElem, BElem;
					if (!ResolveVecComponent(MatAId, k * NumRowsA + RowA, AElem, TEXT("MtM.A")))
					{
						return false;
					}
					if (!ResolveVecComponent(MatBId, ColB * NumColsA + k, BElem, TEXT("MtM.B")))
					{
						return false;
					}
					FIrNodeRef MulIn[2] = {AElem, BElem};
					FIrNode*   Mul = EmitNode(EVvmIrOp::FMul, EIrScalarKind::Float, 0, false, MakeArrayView(MulIn, 2));
					if (Acc == nullptr)
					{
						Acc = Mul;
					}
					else
					{
						FIrNodeRef AddIn[2] = {{Acc, 0}, {Mul, 0}};
						Acc = EmitNode(EVvmIrOp::FAdd, EIrScalarKind::Float, 0, false, MakeArrayView(AddIn, 2));
					}
				}
				ResultFlat[ColB * NumRowsA + RowA] = {Acc, 0};
			}
		}
		return true;
	}

	// ---- MatrixTimesScalar (HLSL mul(M, s) / mul(s, M); M * s is a plain OpFMul) ----
	case SpvOpMatrixTimesScalar:
	{
		if (Instr.Operands.Num() < 2)
		{
			return Fail(TEXT("MatrixTimesScalar: missing operands"));
		}
		const uint32 MatId = Instr.Operands[0];
		uint32 NumCols = 0;
		uint32 NumRows = 0;
		if (!LookupMatrixDims(MatId, NumCols, NumRows) || !EnsureVecComponents(MatId))
		{
			return Fail(TEXT("MatrixTimesScalar: cannot flatten source matrix SpvId=%s"), *IdStr(MatId));
		}
		FIrNodeRef Scale;
		if (!ResolveScalar(Instr.Operands[1], Scale, TEXT("MatrixTimesScalar.Scalar")))
		{
			return false;
		}

		// Column-major flat layout, matching OpCompositeConstruct of a matrix.
		const TArray<FIrNodeRef> SrcFlat = SpvVecs[MatId];
		if (SrcFlat.Num() != (int32)(NumCols * NumRows))
		{
			return Fail(TEXT("MatrixTimesScalar: SpvId=%s has %d components, expected %u"), *IdStr(MatId), SrcFlat.Num(), NumCols * NumRows);
		}
		TArray<FIrNodeRef> DstFlat;
		DstFlat.SetNum(SrcFlat.Num());
		for (int32 i = 0; i < SrcFlat.Num(); ++i)
		{
			FIrNodeRef MulIn[2] = {SrcFlat[i], Scale};
			DstFlat[i] = {EmitNode(EVvmIrOp::FMul, EIrScalarKind::Float, 0, false, MakeArrayView(MulIn, 2)), 0};
		}
		MatrixInnerSizes.Add(Instr.ResultId, NumRows);
		SpvVecs.Add(Instr.ResultId, MoveTemp(DstFlat));
		return true;
	}

	// ---- VectorTimesScalar: ScalarizePrePass splits the vector form, so only a 1-component result reaches here ----
	case SpvOpVectorTimesScalar:
	{
		if (Instr.Operands.Num() < 2)
		{
			return Fail(TEXT("VectorTimesScalar: missing operands"));
		}
		FIrNodeRef A, B;
		if (!ResolveScalar(Instr.Operands[0], A, TEXT("VTS.A")))
		{
			return false;
		}
		if (!ResolveScalar(Instr.Operands[1], B, TEXT("VTS.B")))
		{
			return false;
		}
		FIrNodeRef Inputs[2] = {A, B};
		FIrNode* N = EmitNode(EVvmIrOp::FMul, EIrScalarKind::Float, Instr.ResultId, false, MakeArrayView(Inputs, 2));
		SpvScalars.Add(Instr.ResultId, {N, 0});
		return true;
	}

	default:
		// Structural no-result ops (merges, debug info, ...) need no IR; an unknown op that defines a value does.
		if (Instr.ResultId != 0)
		{
			return Fail(TEXT("Unsupported SPIR-V opcode %u"), (uint32)Instr.Op);
		}
		return true;
	}
}

// ---------------------------------------------------------------------------
// Run
// ---------------------------------------------------------------------------

void FSpirvToIrTranslator::BuildControlFlowGraph()
{
	const FSpvFuncInfo& EntryFunc = Functions[EntryFuncId];
	if (EntryFunc.FirstInstrIdx == INDEX_NONE || EntryFunc.LastInstrIdx == INDEX_NONE)
	{
		return;
	}

	auto AddEdge = [this](uint32 FromId, uint32 ToId)
	{
		BlockCfg.FindOrAdd(ToId).Preds.AddUnique(FromId);
	};

	uint32 BlockId = 0;
	for (int32 i = EntryFunc.FirstInstrIdx; i <= EntryFunc.LastInstrIdx; ++i)
	{
		const FSpvInstr& Instr = Instrs[i];
		switch (Instr.Op)
		{
		case SpvOpLabel:
			BlockId = Instr.ResultId;
			BlockCfg.FindOrAdd(BlockId);
			if (EntryBlockLabelId == 0)
			{
				EntryBlockLabelId = BlockId;
			}
			break;

		case SpvOpSelectionMerge:
			if (Instr.Operands.Num() >= 1)
			{
				MergeToHeader.Add(Instr.Operands[0], BlockId);
			}
			break;

		case SpvOpBranch:
		case SpvOpBranchConditional:
		case SpvOpSwitch:
		case SpvOpReturn:
		case SpvOpReturnValue:
		case SpvOpKill:
		case SpvOpUnreachable:
		{
			FSpvBlockCfg& Cfg = BlockCfg.FindOrAdd(BlockId);
			Cfg.TermOp = Instr.Op;
			Cfg.TermOperands = Instr.Operands;
			if (Instr.Op == SpvOpBranch && Instr.Operands.Num() >= 1)
			{
				AddEdge(BlockId, Instr.Operands[0]);
			}
			else if (Instr.Op == SpvOpBranchConditional && Instr.Operands.Num() >= 3)
			{
				AddEdge(BlockId, Instr.Operands[1]);
				AddEdge(BlockId, Instr.Operands[2]);
			}
			else if (Instr.Op == SpvOpSwitch && Instr.Operands.Num() >= 2)
			{
				// [selector, default, (literal, label)*] - VectorVM selectors are 32-bit, so one literal word per case.
				AddEdge(BlockId, Instr.Operands[1]);
				for (int32 k = 3; k < Instr.Operands.Num(); k += 2)
				{
					AddEdge(BlockId, Instr.Operands[k]);
				}
			}
			break;
		}

		default:
			break;
		}
	}
}

bool FSpirvToIrTranslator::PostDominates(uint32 BlockId, uint32 HeaderId) const
{
	// Acyclic CFG: BlockId post-dominates HeaderId unless some path from HeaderId exits without passing it.
	TArray<uint32, TInlineAllocator<16>> Stack;
	TSet<uint32> Visited;
	Stack.Add(HeaderId);
	while (!Stack.IsEmpty())
	{
		const uint32 Id = Stack.Pop(EAllowShrinking::No);
		if (Id == BlockId || Visited.Contains(Id))
		{
			continue;
		}
		Visited.Add(Id);

		const FSpvBlockCfg* Cfg = BlockCfg.Find(Id);
		if (Cfg == nullptr)
		{
			return false;
		}
		if (Cfg->TermOp == SpvOpBranch && Cfg->TermOperands.Num() >= 1)
		{
			Stack.Add(Cfg->TermOperands[0]);
		}
		else if (Cfg->TermOp == SpvOpBranchConditional && Cfg->TermOperands.Num() >= 3)
		{
			Stack.Add(Cfg->TermOperands[1]);
			Stack.Add(Cfg->TermOperands[2]);
		}
		else if (Cfg->TermOp == SpvOpSwitch && Cfg->TermOperands.Num() >= 2)
		{
			Stack.Add(Cfg->TermOperands[1]);
			for (int32 k = 3; k < Cfg->TermOperands.Num(); k += 2)
			{
				Stack.Add(Cfg->TermOperands[k]);
			}
		}
		else
		{
			return false;
		}
	}
	return true;
}

bool FSpirvToIrTranslator::IsSideEffectingCall(const FSpvFuncInfo& Func) const
{
	switch (Func.IntrinsicKind)
	{
	case EVVMIntrinsicKind::OutputDataFloat:
	case EVVMIntrinsicKind::OutputDataInt:
	case EVVMIntrinsicKind::OutputDataHalf:
	case EVVMIntrinsicKind::AcquireIndex:
	case EVVMIntrinsicKind::AcquireID:
	case EVVMIntrinsicKind::UpdateID:
		return true;
	case EVVMIntrinsicKind::Unknown:
	case EVVMIntrinsicKind::ExternalFunc:
		return Func.bImpureCall;
	default:
		return false;
	}
}

FIrNodeRef FSpirvToIrTranslator::MaterializePred(const FPathPred& Pred)
{
	check(!Pred.IsAlwaysTrue());
	if (!Pred.bNegated)
	{
		return Pred.Ref;
	}
	FIrNode* Not = EmitNode(EVvmIrOp::LogNot, EIrScalarKind::Int, 0, false, MakeArrayView(&Pred.Ref, 1));
	return {Not, 0};
}

FSpirvToIrTranslator::FPathPred FSpirvToIrTranslator::AndPred(const FPathPred& A, const FPathPred& B)
{
	if (A.IsAlwaysTrue())
	{
		return B;
	}
	if (B.IsAlwaysTrue())
	{
		return A;
	}
	FIrNodeRef Inputs[2] = {MaterializePred(A), MaterializePred(B)};
	FIrNode* And = EmitNode(EVvmIrOp::LogAnd, EIrScalarKind::Int, 0, false, MakeArrayView(Inputs, 2));
	return {{And, 0}, false};
}

FSpirvToIrTranslator::FPathPred FSpirvToIrTranslator::OrPred(const FPathPred& A, const FPathPred& B)
{
	if (A.IsAlwaysTrue() || B.IsAlwaysTrue())
	{
		return {};
	}
	FIrNodeRef Inputs[2] = {MaterializePred(A), MaterializePred(B)};
	FIrNode* Or = EmitNode(EVvmIrOp::LogOr, EIrScalarKind::Int, 0, false, MakeArrayView(Inputs, 2));
	return {{Or, 0}, false};
}

bool FSpirvToIrTranslator::GetTerminatorPred(uint32 FromId, uint32 ToId, FPathPred& Out)
{
	const uint64 Key = ((uint64)FromId << 32) | ToId;
	if (const FPathPred* Cached = TermPredCache.Find(Key))
	{
		Out = *Cached;
		return true;
	}

	const FSpvBlockCfg* Cfg = BlockCfg.Find(FromId);
	if (Cfg == nullptr)
	{
		return Fail(TEXT("OpPhi parent %s is not a block"), *IdStr(FromId));
	}

	Out = {};
	if (Cfg->TermOp == SpvOpBranchConditional && Cfg->TermOperands.Num() >= 3)
	{
		const uint32 TrueId  = Cfg->TermOperands[1];
		const uint32 FalseId = Cfg->TermOperands[2];
		if (TrueId != FalseId)
		{
			FIrNodeRef Cond;
			if (!ResolveScalar(Cfg->TermOperands[0], Cond, TEXT("Branch.Cond")))
			{
				return false;
			}
			Out = {Cond, ToId == FalseId};
		}
	}
	else if (Cfg->TermOp == SpvOpSwitch && Cfg->TermOperands.Num() >= 2)
	{
		FIrNodeRef Selector;
		if (!ResolveScalar(Cfg->TermOperands[0], Selector, TEXT("Switch.Selector")))
		{
			return false;
		}
		// The default edge is taken when no case with a different target matches.
		const bool bIsDefault = (Cfg->TermOperands[1] == ToId);
		FPathPred AnyMatch;
		bool bAnyCase = false;
		for (int32 k = 2; k + 1 < Cfg->TermOperands.Num(); k += 2)
		{
			if ((Cfg->TermOperands[k + 1] == ToId) == bIsDefault)
			{
				continue;
			}
			FIrNodeRef CmpIn[2] = {Selector, {Module.MakeLiteral(EIrScalarKind::Int, Cfg->TermOperands[k]), 0}};
			FIrNode* Cmp = EmitNode(EVvmIrOp::ICmpEq, EIrScalarKind::Int, 0, false, MakeArrayView(CmpIn, 2));
			const FPathPred CasePred = {{Cmp, 0}, false};
			AnyMatch = bAnyCase ? OrPred(AnyMatch, CasePred) : CasePred;
			bAnyCase = true;
		}
		if (bAnyCase)
		{
			Out = AnyMatch;
			if (bIsDefault)
			{
				Out.bNegated = !Out.bNegated;
			}
		}
		else if (!bIsDefault)
		{
			return Fail(TEXT("OpSwitch in %s has no edge to %s"), *IdStr(FromId), *IdStr(ToId));
		}
	}
	else if (Cfg->TermOp != SpvOpBranch)
	{
		return Fail(TEXT("OpPhi parent %s does not branch to %s"), *IdStr(FromId), *IdStr(ToId));
	}

	TermPredCache.Add(Key, Out);
	return true;
}

bool FSpirvToIrTranslator::GetEdgePred(uint32 FromId, uint32 ToId, uint32 HeaderId, FPathPred& Out)
{
	FPathPred FromPred;
	FPathPred TermPred;
	if (!GetBlockPred(FromId, HeaderId, FromPred) || !GetTerminatorPred(FromId, ToId, TermPred))
	{
		return false;
	}
	Out = AndPred(FromPred, TermPred);
	return true;
}

bool FSpirvToIrTranslator::GetBlockPred(uint32 BlockId, uint32 HeaderId, FPathPred& Out)
{
	if (BlockId == HeaderId)
	{
		Out = {};
		return true;
	}

	const uint64 Key = ((uint64)BlockId << 32) | HeaderId;
	if (const FPathPred* Cached = BlockPredCache.Find(Key))
	{
		Out = *Cached;
		return true;
	}

	if (BlockPredInProgress.Contains(BlockId))
	{
		return Fail(TEXT("Loops are not supported by VectorVM; unroll the loop (back edge to %s)"), *IdStr(BlockId));
	}

	const FSpvBlockCfg* Cfg = BlockCfg.Find(BlockId);
	if (Cfg == nullptr || Cfg->Preds.IsEmpty())
	{
		return Fail(TEXT("Block %s is not reachable from selection header %s"), *IdStr(BlockId), *IdStr(HeaderId));
	}

	BlockPredInProgress.Add(BlockId);
	bool bOk = true;
	const uint32* InnerHeader = MergeToHeader.Find(BlockId);
	if (Cfg->Preds.Num() > 1 && InnerHeader && PostDominates(BlockId, *InnerHeader))
	{
		// A merge block that every path from its header reaches runs exactly when the header does.
		bOk = GetBlockPred(*InnerHeader, HeaderId, Out);
	}
	else
	{
		const TArray<uint32>& Preds = Cfg->Preds;
		for (int32 k = 0; k < Preds.Num() && bOk; ++k)
		{
			FPathPred EdgePred;
			bOk = GetEdgePred(Preds[k], BlockId, HeaderId, EdgePred);
			Out = (k == 0) ? EdgePred : OrPred(Out, EdgePred);
		}
	}
	BlockPredInProgress.Remove(BlockId);

	if (bOk)
	{
		BlockPredCache.Add(Key, Out);
	}
	return bOk;
}

bool FSpirvToIrTranslator::Run()
{
	if (!ParseSpirvBinary(SpirvWords, Instrs, OutErrors))
	{
		return false;
	}

	if (!BuildModuleTables())
	{
		return false;
	}

	if (!BuildCbufferLayout())
	{
		return false;
	}
	Module.CbufferTotalSizeBytes = CbufferTotalSizeBytes;

	// Populate CbufferSlotNames: one entry per struct member, keyed by flat byte offset.
	for (const TPair<uint32, uint32>& VarPair : UniformVarTypeIds)
	{
		uint32 StructTypeId = 0;
		if (const FSpvTypeInfo* PtrType = Types.Find(VarPair.Value))
		{
			StructTypeId = PtrType->ElemTypeId;
		}
		if (StructTypeId == 0)
		{
			continue;
		}
		const TMap<uint32, uint32>* MemberOffsets = StructMemberByteOffsets.Find(StructTypeId);
		const TMap<uint32, FString>* MemberNames  = StructMemberNames.Find(StructTypeId);
		if (!MemberOffsets)
		{
			continue;
		}
		const int32 VarBaseOff = (int32)UniformVarBaseOffsets.FindRef(VarPair.Key);
		for (const TPair<uint32, uint32>& OffPair : *MemberOffsets)
		{
			const int32 FlatByteOff = VarBaseOff + (int32)OffPair.Value;
			FString Name = MemberNames ? MemberNames->FindRef(OffPair.Key) : FString();
			if (Name.IsEmpty())
			{
				Name = FString::Printf(TEXT("field%u"), OffPair.Key);
			}
			Module.CbufferSlotNames.Add(FlatByteOff, Name);
		}
	}

	ScalarizePrePass();

	FSpvFuncInfo& EntryFunc = Functions[EntryFuncId];
	UE::VectorVM::Spirv::LowerUnsupportedScalarOps(Instrs, EntryFunc.FirstInstrIdx, EntryFunc.LastInstrIdx, GlslExtSetId, Types, Constants,
		SpirvWords.Num() > 3 ? SpirvWords[3] : 0u);

	// ProcessInstr and the resolvers hold references into SpvVecs/SpvScalars across inserts (including the resolvers'
	// lazy inserts). Every key is a result ID below the ID bound, so reserving the bound up front means the maps can
	// never reallocate and those references stay valid.
	uint32 IdBound = SpirvWords.Num() > 3 ? SpirvWords[3] : 0;
	for (const FSpvInstr& Instr : Instrs)
	{
		IdBound = FMath::Max(IdBound, Instr.ResultId + 1);
	}
	SpvVecs.Reserve(IdBound);
	SpvScalars.Reserve(IdBound);

	BuildControlFlowGraph();

	for (int32 i = EntryFunc.FirstInstrIdx; i <= EntryFunc.LastInstrIdx; ++i)
	{
		// Some handlers treat a failed resolve as "nothing to register" and carry on, but Fail() has already recorded
		// the error by then, so a recorded error always fails the translation instead of producing partial code.
		if (!ProcessInstr(Instrs[i]) || !OutErrors.IsEmpty())
		{
			return false;
		}
	}

	// A load past the declared cbuffer data would read the literal table (or past the constant table) at runtime.
	for (const TPair<int32, FIrNode*>& Load : CbufferNodeByOffset)
	{
		if (Load.Key < 0 || (uint32)Load.Key + 4u > CbufferTotalSizeBytes)
		{
			return Fail(TEXT("Cbuffer load at byte offset %d is outside the %u bytes of declared cbuffer data"), Load.Key, CbufferTotalSizeBytes);
		}
	}

	return true;
}

} // namespace

// ---------------------------------------------------------------------------
// Public entry point
// ---------------------------------------------------------------------------

bool VectorVMSpirvToIR(
    TArrayView<const uint32>              Spirv,
    const FShaderCompilerInput&           Input,
    FIrModule&                            OutModule,
    FString&                              OutErrors,
    const TArray<TPair<FString, uint32>>* DeclaredCbufferLayout,
    const TMap<FString, uint32>*          DeclaredMemberCStructOffsets)
{
	FSpirvToIrTranslator Translator(
	    Spirv, Input, OutModule, OutErrors,
	    DeclaredCbufferLayout, DeclaredMemberCStructOffsets);
	return Translator.Run();
}

