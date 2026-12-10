// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VectorVMIRFinalize.h"

#include "Algo/BinarySearch.h"
#include "Algo/Sort.h"
#include "Algo/StableSort.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "ShaderFormatVectorVM.h"
#include "VectorVM.h"
#include "VectorVMIR.h"
#include "VectorVMOptimizedProgram.h"

// The steps below do the work of OptimizeVectorVMScript (Runtime/VectorVM/Private/VectorVMOptimizer.cpp) on an
// instruction list built from the IR. Each names the optimizer step whose job it takes over. Values are the IR's own SSA
// values, so the optimizer's register-number renaming (step 5), redundant-op removal (6) and cast removal (7) have no
// counterpart, and the checks the optimizer makes by comparing renamed register numbers without their type are exact here.

namespace VectorVMIRFinalizePrivate
{

enum class EOpCat : uint8
{
	Input,
	Output,
	Op,
	ExtFnCall,
	IndexGen,
	RWBuffer,
	Stat,
	Other
};

const EOpCat GOpCategories[] =
{
#define VVM_OP_XM(OpCode, Cat, ...) EOpCat::Cat,
	VVM_OP_XM_LIST
#undef VVM_OP_XM
};

// VectorVM::GetOpName is WITH_EDITOR only, and this runs in ShaderCompileWorker.
const TCHAR* const GOpNames[] =
{
#define VVM_OP_XM(OpCode, ...) TEXT(#OpCode),
	VVM_OP_XM_LIST
#undef VVM_OP_XM
};

constexpr int32 GNumOpCodes = UE_ARRAY_COUNT(GOpNames);
static_assert(UE_ARRAY_COUNT(GOpCategories) == GNumOpCodes);

constexpr uint16 InvalidReg = 0xFFFF;

bool IsRandOp(EVectorVMOp Op)
{
	return Op == EVectorVMOp::random || Op == EVectorVMOp::randomi || Op == EVectorVMOp::random_add || Op == EVectorVMOp::random_2x;
}

bool IsOrderedSideEffectOp(EVectorVMOp Op)
{
	return Op == EVectorVMOp::external_func_call || Op == EVectorVMOp::acquire_id || Op == EVectorVMOp::update_id;
}

bool IsNoAdvanceInputOp(EVectorVMOp Op)
{
	return Op == EVectorVMOp::inputdata_noadvance_float || Op == EVectorVMOp::inputdata_noadvance_int32 || Op == EVectorVMOp::inputdata_noadvance_half;
}

enum class EOperandKind : uint8
{
	None,    // an external function input without a value
	Value,   // an SSA value: the result of an instruction
	Const,   // a constant table entry, by its 4-byte index (cbuffer first, then literals)
	Input    // an entry of the input table
};

struct FOperand
{
	EOperandKind Kind = EOperandKind::None;
	int32 Id = INDEX_NONE;

	static FOperand Make(EOperandKind InKind, int32 InId)
	{
		FOperand Operand;
		Operand.Kind = InKind;
		Operand.Id = InId;
		return Operand;
	}

	bool IsValue() const
	{
		return Kind == EOperandKind::Value;
	}

	/** Same value, constant or input. An operand without a value matches nothing. */
	bool SameAs(const FOperand& Other) const
	{
		return Kind != EOperandKind::None && Kind == Other.Kind && Id == Other.Id;
	}
};

/** Register classes of the optimized register table, numbered like the optimizer's VVM_RT_* values. */
enum ERegType : uint8
{
	RT_Temp = 0,
	RT_Const = 1,
	RT_Input = 2,
	RT_Output = 3,
	RT_Invalid = 4
};

struct FReg
{
	uint8 Type = RT_Invalid;
	uint16 Reg = InvalidReg;
};

/** One distinct input: an (input op, data set, register) the program reads. */
struct FInput
{
	EVectorVMOp Op = EVectorVMOp::inputdata_float;
	uint16 DataSetIdx = 0;
	uint16 InputIdx = 0;
	/** For a half input, the value of the half_to_float that ops read instead of the input itself. */
	int32 HalfToFloatValue = INDEX_NONE;
	/** Index in the input remap table. */
	int32 Slot = INDEX_NONE;
};

struct FInstr
{
	EVectorVMOp Op = EVectorVMOp::done;
	EOpCat Cat = EOpCat::Other;
	/**
	 * Inputs. Outputs read [instance index, source]; the instance index orders the output after its acquireindex and
	 * groups outputs, and is not encoded.
	 */
	TArray<FOperand, TInlineAllocator<4>> Ins;
	/** Results as value ids; INDEX_NONE for an external function output nothing reads. */
	TArray<int32, TInlineAllocator<2>> Outs;
	uint16 DataSetIdx = 0;
	uint16 DstRegIdx = 0;
	uint16 ExtFnIdx = 0;
	int32 SerialIdx = INDEX_NONE;
	/** Merged into another instruction by FuseOps. */
	bool bRemoved = false;
	/** The result of a merge; it takes part in no further merge. */
	bool bFused = false;
	/** FIrNode::StatScopeIdx of the node the instruction was built from. */
	int32 StatScopeIdx = INDEX_NONE;
	/** Register of each operand, inputs then results, from AllocateRegisters on. */
	TArray<FReg, TInlineAllocator<6>> Regs;

	int32 NumOperands() const
	{
		return Ins.Num() + Outs.Num();
	}

	/** Operand Idx counted over inputs, then results. */
	FOperand Operand(int32 Idx) const
	{
		if (Idx < Ins.Num())
		{
			return Idx >= 0 ? Ins[Idx] : FOperand();
		}
		const int32 OutIdx = Idx - Ins.Num();
		if (OutIdx < Outs.Num() && Outs[OutIdx] != INDEX_NONE)
		{
			return FOperand::Make(EOperandKind::Value, Outs[OutIdx]);
		}
		return FOperand();
	}
};

struct FUse
{
	int32 Instr = INDEX_NONE;
	int32 OperandIdx = INDEX_NONE;
};

struct FValue
{
	/** The writer. */
	int32 Def = INDEX_NONE;
	TArray<FUse, TInlineAllocator<2>> Uses;
};

class FFinalizer
{
public:
	FFinalizer(const FIrModule& InModule, const FVectorVMCompilationOutput& InCompiled)
		: Module(InModule)
		, Compiled(InCompiled)
	{
	}

	bool Run(FVectorVMOptimizedProgram& OutProgram, FString& OutAssembly, FString& OutError);

	TConstArrayView<int32> GetOpStatScopes() const
	{
		return OutOpStatScopes;
	}

	TArray<FVectorVMOptimizedInstrInfo>& GetInstrInfo()
	{
		return OutInstrInfo;
	}

private:
	bool Build();
	bool BuildNode(const FIrNode* Node);
	bool RemoveDeadOps();
	bool EliminateCommonOps();
	bool HoistAcquireIndex();
	bool HoistOutputs();
	bool SinkIndependentOps();
	bool JoinOutputRuns();
	bool SortOutputGroups();
	bool FuseOps();
	bool BuildRemapTables();
	bool AllocateRegisters();
	void Encode();
	void BuildInstrInfo();
	void WriteAssembly(FString& OutAssembly) const;

	bool CheckInvariants(const TCHAR* AfterStep);
	void RebuildUses();
	void RebuildPositions();
	void MoveInstr(int32 FromPos, int32 ToPos);
	int32 AddInstr(EVectorVMOp Op);
	int32 NewValues(int32 Num);
	bool ResolveOperand(const FIrEdge* Edge, bool bOutputSource, FOperand& OutOperand);
	int32 NumUses(const FInstr& Ins) const;
	uint16 FinalRegister(const FReg& Reg) const;
	bool Fail(const FString& Message);

	const FIrModule& Module;
	const FVectorVMCompilationOutput& Compiled;

	TArray<FInstr> Instrs;
	/** Instruction ids in program order. */
	TArray<int32> Order;
	/** Position of each instruction id in Order. */
	TArray<int32> Pos;
	TArray<FValue> Values;
	TArray<FInput> Inputs;
	TMap<const FIrNode*, int32> NodeFirstValue;
	TMap<const FIrNode*, int32> NodeInput;

	int32 CurStatScopeIdx = INDEX_NONE;  // scope AddInstr gives new instructions (the node BuildNode is on)
	int32 NumOutputSerials = 0;
	uint32 MaxOutputDataSet = 0;
	int32 MaxExtFnUsed = -1;
	uint32 MaxExtFnRegisters = 0;
	uint32 NumDummyRegsReq = 0;
	uint32 NumTempRegisters = 0;
	uint32 Flags = 0;
	uint16 NumNoAdvanceInputs = 0;
	uint16 NumConstsAlloced = 0;

	TMap<int32, uint16> ConstSlot;
	TArray<uint16> ConstRemap;
	TArray<uint16> InputRemapTable;
	TArray<uint16> InputDataSetOffsets;
	TArray<uint8> OutputRemapDataSetIdx;
	TArray<uint16> OutputRemapDataType;
	TArray<uint16> OutputRemapDst;
	TArray<uint16> FinalTempRegRemap;
	TArray<int32> ExtFnNumInputs;
	TArray<int32> ExtFnNumOutputs;

	TArray<uint8> OutBytecode;
	TArray<int32> OutOpStatScopes;  // per encoded op
	TArray<FVectorVMOptimizedInstrInfo> OutInstrInfo;
	int32 NumEncodedOps = 0;
	FString Error;
};

bool FFinalizer::Fail(const FString& Message)
{
	if (Error.IsEmpty())
	{
		Error = Message;
	}
	return false;
}

int32 FFinalizer::AddInstr(EVectorVMOp Op)
{
	const int32 Id = Instrs.AddDefaulted();
	Instrs[Id].Op = Op;
	Instrs[Id].Cat = GOpCategories[static_cast<int32>(Op)];
	Instrs[Id].StatScopeIdx = CurStatScopeIdx;
	Pos.Add(Order.Num());
	Order.Add(Id);
	return Id;
}

int32 FFinalizer::NewValues(int32 Num)
{
	const int32 First = Values.Num();
	Values.AddDefaulted(Num);
	return First;
}

void FFinalizer::RebuildPositions()
{
	Pos.Init(INDEX_NONE, Instrs.Num());
	for (int32 Idx = 0; Idx < Order.Num(); ++Idx)
	{
		Pos[Order[Idx]] = Idx;
	}
}

void FFinalizer::RebuildUses()
{
	for (FValue& Value : Values)
	{
		Value.Uses.Reset();
	}
	for (const int32 InstrId : Order)
	{
		const FInstr& Ins = Instrs[InstrId];
		for (int32 InIdx = 0; InIdx < Ins.Ins.Num(); ++InIdx)
		{
			if (Ins.Ins[InIdx].IsValue())
			{
				Values[Ins.Ins[InIdx].Id].Uses.Add({ InstrId, InIdx });
			}
		}
	}
}

void FFinalizer::MoveInstr(int32 FromPos, int32 ToPos)
{
	if (FromPos == ToPos)
	{
		return;
	}
	const int32 InstrId = Order[FromPos];
	Order.RemoveAt(FromPos, EAllowShrinking::No);
	Order.Insert(InstrId, ToPos);
	for (int32 Idx = FMath::Min(FromPos, ToPos); Idx <= FMath::Max(FromPos, ToPos); ++Idx)
	{
		Pos[Order[Idx]] = Idx;
	}
}

int32 FFinalizer::NumUses(const FInstr& Ins) const
{
	int32 Num = 0;
	for (const int32 Value : Ins.Outs)
	{
		if (Value != INDEX_NONE)
		{
			Num += Values[Value].Uses.Num();
		}
	}
	return Num;
}

// Every value is written once, by an instruction still in the program and before each of its readers.
bool FFinalizer::CheckInvariants(const TCHAR* AfterStep)
{
	for (int32 Idx = 0; Idx < Order.Num(); ++Idx)
	{
		const int32 InstrId = Order[Idx];
		const FInstr& Ins = Instrs[InstrId];
		if (Ins.bRemoved || Pos[InstrId] != Idx)
		{
			return Fail(FString::Printf(TEXT("after %s: instruction list out of date at %d"), AfterStep, Idx));
		}
		for (const FOperand& Operand : Ins.Ins)
		{
			if (!Operand.IsValue())
			{
				continue;
			}
			const int32 Def = Values[Operand.Id].Def;
			if (Def == INDEX_NONE || Instrs[Def].bRemoved || Pos[Def] >= Idx)
			{
				return Fail(FString::Printf(TEXT("after %s: %s at %d reads a value that is not written before it"), AfterStep, GOpNames[static_cast<int32>(Ins.Op)], Idx));
			}
		}
		for (const int32 Value : Ins.Outs)
		{
			if (Value != INDEX_NONE && Values[Value].Def != InstrId)
			{
				return Fail(FString::Printf(TEXT("after %s: %s at %d writes a value another instruction owns"), AfterStep, GOpNames[static_cast<int32>(Ins.Op)], Idx));
			}
		}
	}
	return true;
}

// Bitcasts are no-ops in the VM, so an operand reads through them. Constants address the constant table by 4-byte index.
// Ops other than outputs read a half input through one half_to_float, created before its first reader.
bool FFinalizer::ResolveOperand(const FIrEdge* Edge, bool bOutputSource, FOperand& OutOperand)
{
	OutOperand = FOperand();
	if (Edge == nullptr)
	{
		return true;
	}
	const FIrNode* Producer = Edge->Producer;
	int32 OutputIdx = Edge->OutputIdx;
	while (Producer->Op == EVvmIrOp::Bitcast)
	{
		if (Producer->Inputs.Num() < 1 || Producer->Inputs[0] == nullptr)
		{
			return Fail(TEXT("bitcast without an input"));
		}
		OutputIdx = Producer->Inputs[0]->OutputIdx;
		Producer = Producer->Inputs[0]->Producer;
	}

	if (FIrModule::IsConstantOp(Producer->Op))
	{
		const uint16 ByteOffset = Producer->AllocatedReg[0];
		if (ByteOffset == InvalidReg || (ByteOffset & 3) != 0)
		{
			return Fail(FString::Printf(TEXT("constant at byte offset %u has no 4-byte constant table entry"), ByteOffset));
		}
		OutOperand = FOperand::Make(EOperandKind::Const, ByteOffset >> 2);
		return true;
	}

	if (const int32* InputId = NodeInput.Find(Producer))
	{
		const int32 Id = *InputId;
		// The runtime widens a no-advance half input to float when it sets up the batch; only a streamed one stays half.
		if (!bOutputSource && Inputs[Id].Op == EVectorVMOp::inputdata_half)
		{
			if (Inputs[Id].HalfToFloatValue == INDEX_NONE)
			{
				const int32 Value = NewValues(1);
				const int32 InstrId = AddInstr(EVectorVMOp::half_to_float);
				Instrs[InstrId].Ins.Add(FOperand::Make(EOperandKind::Input, Id));
				Instrs[InstrId].Outs.Add(Value);
				Values[Value].Def = InstrId;
				Inputs[Id].HalfToFloatValue = Value;
			}
			OutOperand = FOperand::Make(EOperandKind::Value, Inputs[Id].HalfToFloatValue);
			return true;
		}
		OutOperand = FOperand::Make(EOperandKind::Input, Id);
		return true;
	}

	if (const int32* FirstValue = NodeFirstValue.Find(Producer))
	{
		OutOperand = FOperand::Make(EOperandKind::Value, *FirstValue + OutputIdx);
		return true;
	}
	return Fail(FString::Printf(TEXT("operand produced by IR op %d, which emits no instruction"), static_cast<int32>(Producer->Op)));
}

bool FFinalizer::BuildNode(const FIrNode* Node)
{
	auto IsOutputUsed = [Node](int32 OutputIdx)
	{
		for (const FIrEdge* Use = Node->FirstUse; Use != nullptr; Use = Use->NextUse)
		{
			if (Use->OutputIdx == OutputIdx)
			{
				return true;
			}
		}
		return false;
	};
	// Operands are resolved before the instruction is added, so a half_to_float they create comes first.
	auto ResolveInputs = [this, Node](int32 NumInputs, TArray<FOperand, TInlineAllocator<4>>& OutOperands)
	{
		OutOperands.Reset();
		for (int32 InputIdx = 0; InputIdx < NumInputs; ++InputIdx)
		{
			FOperand Operand;
			if (!ResolveOperand(Node->Inputs.IsValidIndex(InputIdx) ? Node->Inputs[InputIdx] : nullptr, false, Operand))
			{
				return false;
			}
			OutOperands.Add(Operand);
		}
		return true;
	};
	auto AddResults = [this, Node](int32 InstrId, int32 NumResults)
	{
		const int32 First = NewValues(NumResults);
		NodeFirstValue.Add(Node, First);
		for (int32 Idx = 0; Idx < NumResults; ++Idx)
		{
			Instrs[InstrId].Outs.Add(First + Idx);
			Values[First + Idx].Def = InstrId;
		}
	};

	TArray<FOperand, TInlineAllocator<4>> Operands;
	switch (Node->Op)
	{
	case EVvmIrOp::Bitcast:
	case EVvmIrOp::EnterStatScope:
	case EVvmIrOp::ExitStatScope:
		// Readers of a bitcast read its input. Stat scopes are omitted, as the Niagara compile asks the optimizer to.
		return true;

	case EVvmIrOp::InputDataFloat:
	case EVvmIrOp::InputDataInt:
	case EVvmIrOp::InputDataHalf:
	case EVvmIrOp::InputDataNoAdvanceFloat:
	case EVvmIrOp::InputDataNoAdvanceInt:
	case EVvmIrOp::InputDataNoAdvanceHalf:
	{
		// Optimizer step 8: ops read inputs straight from the input buffers, so an input op emits nothing.
		EVectorVMOp Op = EVectorVMOp::inputdata_float;
		switch (Node->Op)
		{
		case EVvmIrOp::InputDataInt:            Op = EVectorVMOp::inputdata_int32;           break;
		case EVvmIrOp::InputDataHalf:           Op = EVectorVMOp::inputdata_half;            break;
		case EVvmIrOp::InputDataNoAdvanceFloat: Op = EVectorVMOp::inputdata_noadvance_float; break;
		case EVvmIrOp::InputDataNoAdvanceInt:   Op = EVectorVMOp::inputdata_noadvance_int32; break;
		case EVvmIrOp::InputDataNoAdvanceHalf:  Op = EVectorVMOp::inputdata_noadvance_half;  break;
		default: break;
		}
		const uint16 DataSetIdx = Node->Payload.DataIo.DatasetIdx;
		const uint16 InputIdx = Node->Payload.DataIo.RegisterIdx;
		if (DataSetIdx >= 255 || InputIdx >= 0x4000)
		{
			return Fail(FString::Printf(TEXT("input %u of data set %u is out of range"), InputIdx, DataSetIdx));
		}
		int32 InputId = Inputs.IndexOfByPredicate([Op, DataSetIdx, InputIdx](const FInput& Input)
		{
			return Input.Op == Op && Input.DataSetIdx == DataSetIdx && Input.InputIdx == InputIdx;
		});
		if (InputId == INDEX_NONE)
		{
			InputId = Inputs.AddDefaulted();
			Inputs[InputId].Op = Op;
			Inputs[InputId].DataSetIdx = DataSetIdx;
			Inputs[InputId].InputIdx = InputIdx;
		}
		NodeInput.Add(Node, InputId);
		return true;
	}

	case EVvmIrOp::OutputDataFloat:
	case EVvmIrOp::OutputDataInt:
	case EVvmIrOp::OutputDataHalf:
	{
		FOperand Index;
		FOperand Source;
		// Only the float and half output ops can convert a half input themselves.
		const bool bOutputConvertsHalf = Node->Op != EVvmIrOp::OutputDataInt;
		if (!ResolveOperand(Node->Inputs.IsValidIndex(0) ? Node->Inputs[0] : nullptr, false, Index)
			|| !ResolveOperand(Node->Inputs.IsValidIndex(1) ? Node->Inputs[1] : nullptr, bOutputConvertsHalf, Source))
		{
			return false;
		}
		if (!Index.IsValue() || Source.Kind == EOperandKind::None)
		{
			return Fail(TEXT("output without an instance index or a source"));
		}
		EVectorVMOp Op = Node->Op == EVvmIrOp::OutputDataFloat ? EVectorVMOp::outputdata_float : (Node->Op == EVvmIrOp::OutputDataInt ? EVectorVMOp::outputdata_int32 : EVectorVMOp::outputdata_half);
		// A half input written straight to an output is converted by the output op.
		if (Source.Kind == EOperandKind::Input && Inputs[Source.Id].Op == EVectorVMOp::inputdata_half)
		{
			if (Op == EVectorVMOp::outputdata_float)
			{
				Op = EVectorVMOp::outputdata_float_from_half;
			}
			else if (Op == EVectorVMOp::outputdata_half)
			{
				Op = EVectorVMOp::outputdata_half_from_half;
			}
		}
		const uint16 DataSetIdx = Node->Payload.DataIo.DatasetIdx;
		if (DataSetIdx >= 0xFF)
		{
			return Fail(FString::Printf(TEXT("output data set index %u does not fit one byte"), DataSetIdx));
		}
		const int32 InstrId = AddInstr(Op);
		FInstr& Ins = Instrs[InstrId];
		Ins.Ins.Add(Index);
		Ins.Ins.Add(Source);
		Ins.DataSetIdx = DataSetIdx;
		Ins.DstRegIdx = Node->Payload.DataIo.RegisterIdx;
		Ins.SerialIdx = NumOutputSerials++;
		MaxOutputDataSet = FMath::Max(MaxOutputDataSet, static_cast<uint32>(DataSetIdx + 1));
		return true;
	}

	case EVvmIrOp::AcquireIndex:
	{
		if (!ResolveInputs(1, Operands))
		{
			return false;
		}
		const uint16 DataSetIdx = Node->Payload.DataIo.DatasetIdx;
		if (DataSetIdx >= 0xFF)
		{
			return Fail(FString::Printf(TEXT("acquireindex data set index %u does not fit one byte"), DataSetIdx));
		}
		// The optimized acquireindex writes no index register: outputs find their slot from the data set's kept mask, and
		// update_id encodes the index operand but never reads it.
		for (const FIrEdge* Use = Node->FirstUse; Use != nullptr; Use = Use->NextUse)
		{
			const EVvmIrOp UserOp = Use->Consumer->Op;
			const bool bOutputIndex = Use->InputIdx == 0 && (UserOp == EVvmIrOp::OutputDataFloat || UserOp == EVvmIrOp::OutputDataInt || UserOp == EVvmIrOp::OutputDataHalf);
			const bool bUpdateIdIndex = Use->InputIdx == 1 && UserOp == EVvmIrOp::UpdateID;
			if (!bOutputIndex && !bUpdateIdIndex)
			{
				return Fail(TEXT("the acquireindex result is used as a value, not only as an output or update_id index"));
			}
		}
		const int32 InstrId = AddInstr(EVectorVMOp::acquireindex);
		Instrs[InstrId].Ins = Operands;
		Instrs[InstrId].DataSetIdx = DataSetIdx;
		AddResults(InstrId, 1);
		// The runtime sizes its per-data-set output state by MaxOutputDataSet, also for a data set that is never written.
		MaxOutputDataSet = FMath::Max(MaxOutputDataSet, static_cast<uint32>(DataSetIdx + 1));
		return true;
	}

	case EVvmIrOp::AcquireID:
	{
		if (Node->Payload.DataIo.DatasetIdx >= 0xFF)
		{
			return Fail(FString::Printf(TEXT("acquire_id data set index %u does not fit one byte"), Node->Payload.DataIo.DatasetIdx));
		}
		const int32 InstrId = AddInstr(EVectorVMOp::acquire_id);
		Instrs[InstrId].DataSetIdx = Node->Payload.DataIo.DatasetIdx;
		AddResults(InstrId, 2);
		return true;
	}

	case EVvmIrOp::UpdateID:
	{
		if (!ResolveInputs(2, Operands))
		{
			return false;
		}
		for (const FOperand& Operand : Operands)
		{
			if (Operand.Kind != EOperandKind::Value && Operand.Kind != EOperandKind::Input)
			{
				return Fail(TEXT("update_id needs its operands in registers"));
			}
		}
		if (Node->Payload.DataIo.DatasetIdx >= 0xFF)
		{
			return Fail(FString::Printf(TEXT("update_id data set index %u does not fit one byte"), Node->Payload.DataIo.DatasetIdx));
		}
		const int32 InstrId = AddInstr(EVectorVMOp::update_id);
		Instrs[InstrId].Ins = Operands;
		Instrs[InstrId].DataSetIdx = Node->Payload.DataIo.DatasetIdx;
		return true;
	}

	case EVvmIrOp::ExternalFuncCall:
	{
		const int32 FnIdx = Node->Payload.ExtFunc.FuncTableIdx;
		if (!Compiled.CalledVMFunctionTable.IsValidIndex(FnIdx) || FnIdx > 0xFFFF)
		{
			return Fail(FString::Printf(TEXT("external function %d is not in the function table"), FnIdx));
		}
		const int32 NumInputs = Compiled.CalledVMFunctionTable[FnIdx].InputParamLocations.Num();
		const int32 NumOutputs = Compiled.CalledVMFunctionTable[FnIdx].NumOutputs;
		if (NumInputs != Node->Payload.ExtFunc.NumInputs || NumOutputs != Node->Payload.ExtFunc.NumOutputs)
		{
			return Fail(FString::Printf(TEXT("external function %d does not match its function table entry"), FnIdx));
		}
		if (!ResolveInputs(NumInputs, Operands))
		{
			return false;
		}
		const int32 InstrId = AddInstr(EVectorVMOp::external_func_call);
		Instrs[InstrId].Ins = Operands;
		Instrs[InstrId].ExtFnIdx = static_cast<uint16>(FnIdx);
		AddResults(InstrId, NumOutputs);
		for (int32 OutputIdx = 0; OutputIdx < NumOutputs; ++OutputIdx)
		{
			if (!IsOutputUsed(OutputIdx))
			{
				Values[Instrs[InstrId].Outs[OutputIdx]].Def = INDEX_NONE;
				Instrs[InstrId].Outs[OutputIdx] = INDEX_NONE;
			}
		}
		MaxExtFnUsed = FMath::Max(MaxExtFnUsed, FnIdx);
		MaxExtFnRegisters = FMath::Max(MaxExtFnRegisters, static_cast<uint32>(NumInputs + NumOutputs));
		return true;
	}

	case EVvmIrOp::Random2X:
	{
		if (!ResolveInputs(1, Operands))
		{
			return false;
		}
		const int32 InstrId = AddInstr(EVectorVMOp::random_2x);
		Instrs[InstrId].Ins = Operands;
		AddResults(InstrId, 2);
		return true;
	}

	case EVvmIrOp::Literal:
	case EVvmIrOp::CbufferLoad:
	case EVvmIrOp::Branch:
	case EVvmIrOp::Phi:
		return Fail(FString::Printf(TEXT("IR op %d has no instruction"), static_cast<int32>(Node->Op)));

	default:
	{
		EVectorVMOp Op = EVectorVMOp::done;
		if (!VectorVMIRMapToVmOp(Node->Op, Op) || GOpCategories[static_cast<int32>(Op)] != EOpCat::Op)
		{
			return Fail(FString::Printf(TEXT("no VM op for IR op %d"), static_cast<int32>(Node->Op)));
		}
		if (!ResolveInputs(Node->Inputs.Num(), Operands))
		{
			return false;
		}
		const int32 InstrId = AddInstr(Op);
		Instrs[InstrId].Ins = Operands;
		AddResults(InstrId, 1);
		return true;
	}
	}
}

// Instructions in the order codegen emits the IR, which is also the compiler bytecode's order.
bool FFinalizer::Build()
{
	for (const FCalledVMFunction& Function : Compiled.CalledVMFunctionTable)
	{
		ExtFnNumInputs.Add(Function.InputParamLocations.Num());
		ExtFnNumOutputs.Add(Function.NumOutputs);
	}
	for (const FIrFunction* Function : Module.Functions)
	{
		for (const FIrBlock* Block : Function->Blocks)
		{
			for (const FIrNode* Node : Block->Nodes)
			{
				if (FIrModule::IsConstantOp(Node->Op) || Node->IsDead())
				{
					continue;
				}
				CurStatScopeIdx = Node->StatScopeIdx;
				const bool bBuilt = BuildNode(Node);
				CurStatScopeIdx = INDEX_NONE;
				if (!bBuilt)
				{
					return false;
				}
			}
		}
	}
	RebuildUses();
	return CheckInvariants(TEXT("Build"));
}

// Optimizer steps 6 and 8b: ops whose results nothing reads. The IR has already removed nearly all of them.
bool FFinalizer::RemoveDeadOps()
{
	TArray<int32> Worklist;
	for (const int32 InstrId : Order)
	{
		if (Instrs[InstrId].Cat == EOpCat::Op && NumUses(Instrs[InstrId]) == 0)
		{
			Worklist.Add(InstrId);
		}
	}
	bool bRemovedAny = false;
	while (!Worklist.IsEmpty())
	{
		const int32 InstrId = Worklist.Pop(EAllowShrinking::No);
		FInstr& Ins = Instrs[InstrId];
		if (Ins.bRemoved)
		{
			continue;
		}
		Ins.bRemoved = true;
		bRemovedAny = true;
		for (const FOperand& Operand : Ins.Ins)
		{
			if (!Operand.IsValue())
			{
				continue;
			}
			FValue& Value = Values[Operand.Id];
			Value.Uses.RemoveAll([InstrId](const FUse& Use)
			{
				return Use.Instr == InstrId;
			});
			const FInstr& Producer = Instrs[Value.Def];
			if (Producer.Cat == EOpCat::Op && !Producer.bRemoved && NumUses(Producer) == 0)
			{
				Worklist.Add(Value.Def);
			}
		}
	}
	if (bRemovedAny)
	{
		Order.RemoveAll([this](int32 InstrId)
		{
			return Instrs[InstrId].bRemoved;
		});
		RebuildPositions();
	}
	return CheckInvariants(TEXT("RemoveDeadOps"));
}

// The IR expands vector operations into scalar ones after spirv-opt has run, so identical scalar ops are common (a vector
// scaled by a scalar computes the same product per component, for instance). A pure op with the same inputs as an
// earlier one is replaced by it. Random ops and external functions are not pure. Commutative ops match either operand
// order, except float min and max, whose result for a NaN operand depends on the order.
// This runs after FuseOps: before it, a merged op would have several readers and could no longer fuse into each of them
// (two mul + add pairs are two fused ops, one mul and two adds are three). And it only merges when the earlier result is
// live past the later op anyway, so that keeping it does not take an extra register. (Merging every match saves another
// 0.5% of ops on a corpus sample, for 4% more temp registers.)
bool FFinalizer::EliminateCommonOps()
{
	using FKey = TArray<uint64, TInlineAllocator<4>>;
	auto IsCommutative = [](EVectorVMOp Op)
	{
		switch (Op)
		{
		case EVectorVMOp::add:
		case EVectorVMOp::mul:
		case EVectorVMOp::addi:
		case EVectorVMOp::muli:
		case EVectorVMOp::mini:
		case EVectorVMOp::maxi:
		case EVectorVMOp::bit_and:
		case EVectorVMOp::bit_or:
		case EVectorVMOp::bit_xor:
		case EVectorVMOp::logic_and:
		case EVectorVMOp::logic_or:
		case EVectorVMOp::logic_xor:
		case EVectorVMOp::cmpeq:
		case EVectorVMOp::cmpneq:
		case EVectorVMOp::cmpeqi:
		case EVectorVMOp::cmpneqi:
			return true;
		default:
			return false;
		}
	};
	auto MakeKey = [](EVectorVMOp Op, TConstArrayView<FOperand> Operands, bool bSwapFirstTwo)
	{
		FKey Key;
		Key.Add(static_cast<uint64>(Op));
		for (int32 Idx = 0; Idx < Operands.Num(); ++Idx)
		{
			const FOperand& Operand = Operands[bSwapFirstTwo && Idx < 2 ? 1 - Idx : Idx];
			Key.Add((static_cast<uint64>(Operand.Kind) << 32) | static_cast<uint32>(Operand.Id));
		}
		return Key;
	};
	auto HashKey = [](const FKey& Key)
	{
		uint32 Hash = 0;
		for (const uint64 Part : Key)
		{
			Hash = HashCombineFast(Hash, GetTypeHash(Part));
		}
		return Hash;
	};

	auto IsLiveAfter = [this](int32 InstrId, int32 AfterPos)
	{
		for (const int32 Value : Instrs[InstrId].Outs)
		{
			if (Value != INDEX_NONE && Values[Value].Uses.ContainsByPredicate([this, AfterPos](const FUse& Use) { return Pos[Use.Instr] > AfterPos; }))
			{
				return true;
			}
		}
		return false;
	};

	TMultiMap<uint32, int32> Seen;
	bool bRemovedAny = false;
	for (const int32 InstrId : Order)
	{
		FInstr& Ins = Instrs[InstrId];
		if (Ins.Cat != EOpCat::Op || IsRandOp(Ins.Op) || Ins.Ins.ContainsByPredicate([](const FOperand& Operand) { return Operand.Kind == EOperandKind::None; }))
		{
			continue;
		}
		const FKey Key = MakeKey(Ins.Op, Ins.Ins, false);
		const uint32 Hash = HashKey(Key);
		int32 Match = INDEX_NONE;
		for (int32 Pass = 0; Pass < 2 && Match == INDEX_NONE; ++Pass)
		{
			if (Pass == 1 && (!IsCommutative(Ins.Op) || Ins.Ins.Num() < 2))
			{
				break;
			}
			const FKey LookupKey = Pass == 0 ? Key : MakeKey(Ins.Op, Ins.Ins, true);
			TArray<int32, TInlineAllocator<4>> Candidates;
			Seen.MultiFind(Pass == 0 ? Hash : HashKey(LookupKey), Candidates);
			for (const int32 Candidate : Candidates)
			{
				if (Instrs[Candidate].Outs.Num() == Ins.Outs.Num() && MakeKey(Instrs[Candidate].Op, Instrs[Candidate].Ins, false) == LookupKey
					&& IsLiveAfter(Candidate, Pos[InstrId]))
				{
					Match = Candidate;
					break;
				}
			}
		}
		if (Match == INDEX_NONE)
		{
			Seen.Add(Hash, InstrId);
			continue;
		}
		for (int32 OutIdx = 0; OutIdx < Ins.Outs.Num(); ++OutIdx)
		{
			const int32 Value = Ins.Outs[OutIdx];
			const int32 Replacement = Instrs[Match].Outs[OutIdx];
			if (Value == INDEX_NONE)
			{
				continue;
			}
			for (const FUse& Use : Values[Value].Uses)
			{
				Instrs[Use.Instr].Ins[Use.OperandIdx] = FOperand::Make(EOperandKind::Value, Replacement);
			}
			Values[Replacement].Uses.Append(Values[Value].Uses);
			Values[Value].Uses.Reset();
			Values[Value].Def = INDEX_NONE;
		}
		Ins.bRemoved = true;
		bRemovedAny = true;
	}
	if (bRemovedAny)
	{
		Order.RemoveAll([this](int32 InstrId)
		{
			return Instrs[InstrId].bRemoved;
		});
		RebuildPositions();
		RebuildUses();
	}
	return CheckInvariants(TEXT("EliminateCommonOps"));
}

// Optimizer step 9: move each acquireindex and the instructions it depends on as early as possible, keeping external
// function calls, acquire_id and update_id in order (update_id frees the IDs that acquire_id hands out).
bool FFinalizer::HoistAcquireIndex()
{
	TArray<bool> InChain;
	InChain.Init(false, Instrs.Num());
	TArray<int32> Chain;
	TArray<int32> Stack;

	int32 LowestPos = 0;
	for (int32 AcquirePos = 0; AcquirePos < Order.Num(); ++AcquirePos)
	{
		const int32 AcquireId = Order[AcquirePos];
		if (Instrs[AcquireId].Op != EVectorVMOp::acquireindex)
		{
			continue;
		}

		Chain.Reset();
		Stack.Reset();
		Stack.Add(AcquireId);
		while (!Stack.IsEmpty())
		{
			const FInstr& Ins = Instrs[Stack.Pop(EAllowShrinking::No)];
			for (const FOperand& Operand : Ins.Ins)
			{
				if (!Operand.IsValue())
				{
					continue;
				}
				const int32 Def = Values[Operand.Id].Def;
				if (!InChain[Def])
				{
					InChain[Def] = true;
					Chain.Add(Def);
					Stack.Add(Def);
				}
			}
		}
		for (const int32 InstrId : Chain)
		{
			InChain[InstrId] = false;
		}
		// Moved in program order, every instruction still follows the ones it reads.
		Algo::SortBy(Chain, [this](int32 InstrId)
		{
			return Pos[InstrId];
		});

		for (const int32 InstrId : Chain)
		{
			const int32 ChainPos = Pos[InstrId];
			if (ChainPos > LowestPos)
			{
				if (IsOrderedSideEffectOp(Instrs[InstrId].Op))
				{
					for (int32 Idx = LowestPos; Idx < ChainPos; ++Idx)
					{
						if (IsOrderedSideEffectOp(Instrs[Order[Idx]].Op))
						{
							LowestPos = Idx + 1;
						}
					}
				}
				MoveInstr(ChainPos, LowestPos);
			}
			++LowestPos;
		}
		if (LowestPos < Pos[AcquireId])
		{
			MoveInstr(Pos[AcquireId], LowestPos++);
		}
	}
	return CheckInvariants(TEXT("HoistAcquireIndex"));
}

// Optimizer step 10: move each output of a computed value up to right after the last earlier instruction that reads or
// writes the value, but not above its acquireindex, so its register is free sooner. Outputs of constants and inputs hold
// no register and stay where they are. (The optimizer matches their operands against unrelated registers, by number.)
bool FFinalizer::HoistOutputs()
{
	for (int32 OutputPos = 0; OutputPos < Order.Num(); ++OutputPos)
	{
		const FInstr& Output = Instrs[Order[OutputPos]];
		if (Output.Cat != EOpCat::Output || !Output.Ins[1].IsValue())
		{
			continue;
		}
		int32 LowestPos = Pos[Values[Output.Ins[0].Id].Def];
		const FValue& Value = Values[Output.Ins[1].Id];
		int32 LastPos = Pos[Value.Def];
		for (const FUse& Use : Value.Uses)
		{
			const int32 UsePos = Pos[Use.Instr];
			if (UsePos < OutputPos && UsePos > LastPos)
			{
				LastPos = UsePos;
			}
		}
		if (LastPos >= LowestPos && LastPos + 1 < OutputPos)
		{
			MoveInstr(OutputPos, LastPos + 1);
		}
	}
	return CheckInvariants(TEXT("HoistOutputs"));
}

// Optimizer step 11: move each op that reads no values (only constants and inputs) to right before its first reader.
bool FFinalizer::SinkIndependentOps()
{
	int32 LastReader = INDEX_NONE;
	for (int32 InsPos = 0; InsPos < Order.Num(); ++InsPos)
	{
		const int32 SkipReader = LastReader;
		LastReader = INDEX_NONE;
		const FInstr& Ins = Instrs[Order[InsPos]];
		if (Ins.Cat != EOpCat::Op || Ins.Ins.ContainsByPredicate([](const FOperand& Operand) { return Operand.IsValue(); }))
		{
			continue;
		}
		int32 ReaderPos = INDEX_NONE;
		for (const int32 Value : Ins.Outs)
		{
			if (Value == INDEX_NONE)
			{
				continue;
			}
			for (const FUse& Use : Values[Value].Uses)
			{
				if (ReaderPos == INDEX_NONE || Pos[Use.Instr] < ReaderPos)
				{
					ReaderPos = Pos[Use.Instr];
				}
			}
		}
		if (ReaderPos == INDEX_NONE || ReaderPos <= InsPos + 1)
		{
			continue;
		}
		// As in the optimizer, an op whose reader the previous op was just moved in front of stays where it is, so two
		// independent ops feeding one reader do not keep trading places.
		const int32 Reader = Order[ReaderPos];
		if (Reader == SkipReader)
		{
			continue;
		}
		MoveInstr(InsPos, ReaderPos - 1);
		LastReader = Reader;
		--InsPos;
	}
	return CheckInvariants(TEXT("SinkIndependentOps"));
}

// Encoding batches adjacent outputs with the same op, data set and instance index into one instruction. Step 10 puts each
// output right after the value it writes, which splits the outputs of values computed one after another. A run of
// outputs followed closely by a run it can batch with moves down to join it. The values it writes then live a few
// instructions longer, but register allocation can keep them in their output buffers. That does not work for half
// outputs (their buffers hold converted values), so a run with a half output of a computed value stays where it is.
bool FFinalizer::JoinOutputRuns()
{
	constexpr int32 MaxGap = 4;
	auto CanBatch = [this](int32 A, int32 B)
	{
		const FInstr& InsA = Instrs[A];
		const FInstr& InsB = Instrs[B];
		return InsA.Op == InsB.Op && InsA.DataSetIdx == InsB.DataSetIdx && InsA.Ins[0].SameAs(InsB.Ins[0]);
	};
	int32 StartPos = 0;
	while (StartPos < Order.Num())
	{
		if (Instrs[Order[StartPos]].Cat != EOpCat::Output)
		{
			++StartPos;
			continue;
		}
		int32 EndPos = StartPos + 1;
		while (EndPos < Order.Num() && Instrs[Order[EndPos]].Cat == EOpCat::Output)
		{
			++EndPos;
		}
		int32 NextStart = EndPos;
		while (NextStart < Order.Num() && NextStart - EndPos <= MaxGap && Instrs[Order[NextStart]].Cat != EOpCat::Output)
		{
			++NextStart;
		}
		if (NextStart >= Order.Num() || NextStart == EndPos || NextStart - EndPos > MaxGap)
		{
			StartPos = EndPos;
			continue;
		}
		int32 NextEnd = NextStart + 1;
		while (NextEnd < Order.Num() && Instrs[Order[NextEnd]].Cat == EOpCat::Output)
		{
			++NextEnd;
		}
		bool bJoin = false;
		const bool bHoldsTemps = TArrayView<int32>(Order.GetData() + StartPos, EndPos - StartPos).ContainsByPredicate([this](int32 InstrId)
		{
			return Instrs[InstrId].Op == EVectorVMOp::outputdata_half && Instrs[InstrId].Ins[1].IsValue();
		});
		for (int32 Idx = StartPos; Idx < EndPos && !bJoin && !bHoldsTemps; ++Idx)
		{
			for (int32 NextIdx = NextStart; NextIdx < NextEnd && !bJoin; ++NextIdx)
			{
				bJoin = CanBatch(Order[Idx], Order[NextIdx]);
			}
		}
		if (!bJoin)
		{
			StartPos = EndPos;
			continue;
		}
		// Rotate the run past the instructions in between; outputs write no values, so nothing in between reads them.
		const int32 RunLength = EndPos - StartPos;
		TArray<int32, TInlineAllocator<16>> Run(Order.GetData() + StartPos, RunLength);
		for (int32 Idx = StartPos; Idx < NextStart - RunLength; ++Idx)
		{
			Order[Idx] = Order[Idx + RunLength];
		}
		for (int32 Idx = 0; Idx < RunLength; ++Idx)
		{
			Order[NextStart - RunLength + Idx] = Run[Idx];
		}
		for (int32 Idx = StartPos; Idx < NextStart; ++Idx)
		{
			Pos[Order[Idx]] = Idx;
		}
		// The joined run may in turn join the run after it.
		StartPos = NextStart - RunLength;
	}
	return CheckInvariants(TEXT("JoinOutputRuns"));
}

// Optimizer step 12: sort each run of adjacent outputs by op, data set, instance index and destination, so that encoding
// can batch them. Unlike the optimizer, a run that ends the program is sorted too, and float and int outputs come after
// the others: register allocation can use their buffers for values that die before them.
bool FFinalizer::SortOutputGroups()
{
	auto SortKey = [this](int32 InstrId)
	{
		const FInstr& Ins = Instrs[InstrId];
		const bool bAliasable = Ins.Op == EVectorVMOp::outputdata_float || Ins.Op == EVectorVMOp::outputdata_int32;
		return MakeTuple(bAliasable, static_cast<int32>(Ins.Op), Ins.DataSetIdx, Ins.Ins[0].Id, Ins.DstRegIdx);
	};
	for (int32 StartPos = 0; StartPos < Order.Num(); ++StartPos)
	{
		if (Instrs[Order[StartPos]].Cat != EOpCat::Output)
		{
			continue;
		}
		int32 EndPos = StartPos + 1;
		while (EndPos < Order.Num() && Instrs[Order[EndPos]].Cat == EOpCat::Output)
		{
			++EndPos;
		}
		if (EndPos - StartPos > 1)
		{
			TArrayView<int32> Run(Order.GetData() + StartPos, EndPos - StartPos);
			Algo::StableSortBy(Run, SortKey);
			for (int32 Idx = StartPos; Idx < EndPos; ++Idx)
			{
				Pos[Order[Idx]] = Idx;
			}
		}
		StartPos = EndPos;
	}
	return CheckInvariants(TEXT("SortOutputGroups"));
}

// Optimizer steps 13 and 14: merge pairs of instructions that have a fused op. A pair is an op and the one instruction
// that reads its result, two adjacent ops with the same inputs, or exec_index and its one reader. Pairs are collected in
// program order, then merged greedily; the fused op takes the reader's place (for same-input pairs, the first op's).
// The operand mappings are the optimizer's, which the VectorVM.Fused tests check against the reference interpreter.
bool FFinalizer::FuseOps()
{
	struct FMergeableOp
	{
		int32 Ins0;   // the producer, merged away
		int32 Ins1;   // the reader, which becomes the fused op
		int32 Type;   // 0: exec_index, -1: same inputs, otherwise 1 << (input of Ins1 that reads Ins0's result)
	};
	TArray<FMergeableOp> MergeableOps;

	for (int32 InsPos = 0; InsPos < Order.Num(); ++InsPos)
	{
		const int32 InstrId = Order[InsPos];
		const FInstr& Ins = Instrs[InstrId];
		if (Ins.Op == EVectorVMOp::exec_index)
		{
			const FValue& Value = Values[Ins.Outs[0]];
			if (Value.Uses.Num() > 0)
			{
				const int32 Reader = Value.Uses[0].Instr;
				const bool bOneReader = !Value.Uses.ContainsByPredicate([Reader](const FUse& Use) { return Use.Instr != Reader; });
				if (bOneReader && (Instrs[Reader].Op == EVectorVMOp::i2f || Instrs[Reader].Op == EVectorVMOp::addi))
				{
					MergeableOps.Add({ InstrId, Reader, 0 });
				}
			}
			continue;
		}
		if (Ins.Cat != EOpCat::Op)
		{
			continue;
		}

		if (InsPos + 1 < Order.Num())
		{
			const int32 NextId = Order[InsPos + 1];
			const FInstr& Next = Instrs[NextId];
			if (Next.Cat == EOpCat::Op && Ins.Ins.Num() > 0 && Ins.Ins.Num() == Next.Ins.Num())
			{
				bool bSameInputs = true;
				for (int32 InIdx = 0; InIdx < Ins.Ins.Num() && bSameInputs; ++InIdx)
				{
					bSameInputs = Ins.Ins[InIdx].SameAs(Next.Ins[InIdx]);
				}
				if (bSameInputs)
				{
					MergeableOps.Add({ NextId, InstrId, -1 });
				}
			}
		}

		if (NumUses(Ins) == 1)
		{
			for (const int32 Value : Ins.Outs)
			{
				if (Value == INDEX_NONE || Values[Value].Uses.IsEmpty())
				{
					continue;
				}
				const FUse& Use = Values[Value].Uses[0];
				const FInstr& Reader = Instrs[Use.Instr];
				if (Reader.Cat == EOpCat::Op && Reader.Ins.Num() < 4)
				{
					MergeableOps.Add({ InstrId, Use.Instr, 1 << Use.OperandIdx });
				}
			}
		}
	}

	TArray<FOperand, TInlineAllocator<6>> NewOps;
	bool bBadMerge = false;
	for (const FMergeableOp& Merge : MergeableOps)
	{
		FInstr& Ins0 = Instrs[Merge.Ins0];
		FInstr& Ins1 = Instrs[Merge.Ins1];
		if (Ins0.bRemoved || Ins0.bFused || Ins1.bRemoved || Ins1.bFused)
		{
			continue;
		}

		auto RegMatch = [&Ins0, &Ins1](int32 Ins0OperandIdx, int32 Ins1OperandIdx)
		{
			return Ins0.Operand(Ins0OperandIdx).SameAs(Ins1.Operand(Ins1OperandIdx));
		};
		auto CreateNewRegs = [&NewOps](int32 Num)
		{
			NewOps.Reset();
			NewOps.SetNum(Num);
		};
		auto From0 = [&NewOps, &Ins0](int32 NewIdx, int32 OrigIdx)
		{
			NewOps[NewIdx] = Ins0.Operand(OrigIdx);
		};
		auto From1 = [&NewOps, &Ins1](int32 NewIdx, int32 OrigIdx)
		{
			NewOps[NewIdx] = Ins1.Operand(OrigIdx);
		};
		auto SetMerged = [this, &NewOps, &Ins0, &Ins1, &Merge, &bBadMerge](EVectorVMOp NewOp, int32 NumInputs, int32 NumOutputs)
		{
			for (int32 Idx = NumInputs; Idx < NumInputs + NumOutputs; ++Idx)
			{
				if (!NewOps[Idx].IsValue())
				{
					bBadMerge = true;
					return;
				}
			}
			Ins1.Op = NewOp;
			Ins1.Ins.Reset();
			Ins1.Outs.Reset();
			for (int32 Idx = 0; Idx < NumInputs; ++Idx)
			{
				Ins1.Ins.Add(NewOps[Idx]);
			}
			for (int32 Idx = NumInputs; Idx < NumInputs + NumOutputs; ++Idx)
			{
				Ins1.Outs.Add(NewOps[Idx].Id);
				Values[NewOps[Idx].Id].Def = Merge.Ins1;
			}
			Ins0.bRemoved = true;
			Ins1.bFused = true;
		};
		const int32 Type = Merge.Type;

		if (Type == 0)
		{
			if (Ins0.Op == EVectorVMOp::exec_index && Ins1.Op == EVectorVMOp::i2f)
			{
				CreateNewRegs(1);
				From1(0, 1);
				SetMerged(EVectorVMOp::exec_indexf, 0, 1);
			}
			else if (Ins0.Op == EVectorVMOp::exec_index && Ins1.Op == EVectorVMOp::addi)
			{
				// exec_index + exec_index has no fused op. (The optimizer compares a register past exec_index's operand
				// here instead.)
				if (!(RegMatch(0, 0) && RegMatch(0, 1)))
				{
					CreateNewRegs(2);
					if (RegMatch(0, 0))
					{
						From1(0, 1);
					}
					else
					{
						From1(0, 0);
					}
					From1(1, 2);
					SetMerged(EVectorVMOp::exec_index_addi, 1, 1);
				}
			}
		}
		else if (Type == 1 && Ins1.Op == EVectorVMOp::select)
		{
			EVectorVMOp NewOp = EVectorVMOp::done;
			bool bReverseInputs = false;
			// a > b and a >= b fuse as b < a and b <= a: swapping the compare operands keeps the NaN behavior.
			bool bSwapCompareOperands = false;
			switch (Ins0.Op)
			{
			case EVectorVMOp::cmplt:   NewOp = EVectorVMOp::cmplt_select;                                  break;
			case EVectorVMOp::cmple:   NewOp = EVectorVMOp::cmple_select;                                  break;
			case EVectorVMOp::cmpgt:   NewOp = EVectorVMOp::cmplt_select;   bSwapCompareOperands = true;   break;
			case EVectorVMOp::cmpge:   NewOp = EVectorVMOp::cmple_select;   bSwapCompareOperands = true;   break;
			case EVectorVMOp::cmpeq:   NewOp = EVectorVMOp::cmpeq_select;                                  break;
			case EVectorVMOp::cmpneq:  NewOp = EVectorVMOp::cmpeq_select;   bReverseInputs = true;         break;
			case EVectorVMOp::cmplti:  NewOp = EVectorVMOp::cmplti_select;                                 break;
			case EVectorVMOp::cmplei:  NewOp = EVectorVMOp::cmplei_select;                                 break;
			case EVectorVMOp::cmpgti:  NewOp = EVectorVMOp::cmplei_select;  bReverseInputs = true;         break;
			case EVectorVMOp::cmpgei:  NewOp = EVectorVMOp::cmplti_select;  bReverseInputs = true;         break;
			case EVectorVMOp::cmpeqi:  NewOp = EVectorVMOp::cmpeqi_select;                                 break;
			case EVectorVMOp::cmpneqi: NewOp = EVectorVMOp::cmpeqi_select;  bReverseInputs = true;         break;
			default: break;
			}
			if (NewOp != EVectorVMOp::done)
			{
				CreateNewRegs(5);
				if (bSwapCompareOperands)
				{
					From0(0, 1);
					From0(1, 0);
				}
				else
				{
					From0(0, 0);
					From0(1, 1);
				}
				if (bReverseInputs)
				{
					From1(2, 2);
					From1(3, 1);
				}
				else
				{
					From1(2, 1);
					From1(3, 2);
				}
				From1(4, 3);
				SetMerged(NewOp, 4, 1);
			}
		}
		else if (Type >= 1 && (Ins1.Op == EVectorVMOp::logic_and || Ins1.Op == EVectorVMOp::logic_or))
		{
			const bool bAnd = Ins1.Op == EVectorVMOp::logic_and;
			EVectorVMOp NewOp = EVectorVMOp::done;
			switch (Ins0.Op)
			{
			case EVectorVMOp::cmplt:   NewOp = bAnd ? EVectorVMOp::cmplt_logic_and  : EVectorVMOp::cmplt_logic_or;   break;
			case EVectorVMOp::cmple:   NewOp = bAnd ? EVectorVMOp::cmple_logic_and  : EVectorVMOp::cmple_logic_or;   break;
			case EVectorVMOp::cmpgt:   NewOp = bAnd ? EVectorVMOp::cmpgt_logic_and  : EVectorVMOp::cmpgt_logic_or;   break;
			case EVectorVMOp::cmpge:   NewOp = bAnd ? EVectorVMOp::cmpge_logic_and  : EVectorVMOp::cmpge_logic_or;   break;
			case EVectorVMOp::cmpeq:   NewOp = bAnd ? EVectorVMOp::cmpeq_logic_and  : EVectorVMOp::cmpeq_logic_or;   break;
			case EVectorVMOp::cmpneq:  NewOp = bAnd ? EVectorVMOp::cmpne_logic_and  : EVectorVMOp::cmpne_logic_or;   break;
			case EVectorVMOp::cmplti:  NewOp = bAnd ? EVectorVMOp::cmplti_logic_and : EVectorVMOp::cmplti_logic_or;  break;
			case EVectorVMOp::cmplei:  NewOp = bAnd ? EVectorVMOp::cmplei_logic_and : EVectorVMOp::cmplei_logic_or;  break;
			case EVectorVMOp::cmpgti:  NewOp = bAnd ? EVectorVMOp::cmpgti_logic_and : EVectorVMOp::cmpgti_logic_or;  break;
			case EVectorVMOp::cmpgei:  NewOp = bAnd ? EVectorVMOp::cmpgei_logic_and : EVectorVMOp::cmpgei_logic_or;  break;
			case EVectorVMOp::cmpeqi:  NewOp = bAnd ? EVectorVMOp::cmpeqi_logic_and : EVectorVMOp::cmpeqi_logic_or;  break;
			case EVectorVMOp::cmpneqi: NewOp = bAnd ? EVectorVMOp::cmpnei_logic_and : EVectorVMOp::cmpnei_logic_or;  break;
			default: break;
			}
			if (NewOp != EVectorVMOp::done)
			{
				CreateNewRegs(4);
				From0(0, 0);
				From0(1, 1);
				if (RegMatch(2, 0))
				{
					From1(2, 1);
				}
				else
				{
					From1(2, 0);
				}
				From1(3, 2);
				SetMerged(NewOp, 3, 1);
			}
		}
		else if (Type >= 1 && Ins0.Op == EVectorVMOp::mad)
		{
			EVectorVMOp NewOp = EVectorVMOp::done;
			switch (Ins1.Op)
			{
			case EVectorVMOp::mad:
				CreateNewRegs(6);
				From0(0, 0);
				From0(1, 1);
				From0(2, 2);
				if (RegMatch(3, 2))
				{
					// the first mad is the add operand of the second
					NewOp = EVectorVMOp::mad_mad0;
					From1(3, 0);
					From1(4, 1);
				}
				else
				{
					// the first mad is a mul operand of the second
					NewOp = EVectorVMOp::mad_mad1;
					if (RegMatch(3, 0))
					{
						From1(3, 1);
					}
					else
					{
						From1(3, 0);
					}
					From1(4, 2);
				}
				From1(5, 3);
				SetMerged(NewOp, 5, 1);
				break;
			case EVectorVMOp::add:
			case EVectorVMOp::mul:
			case EVectorVMOp::sub:
				NewOp = Ins1.Op == EVectorVMOp::add ? EVectorVMOp::mad_add : (Ins1.Op == EVectorVMOp::mul ? EVectorVMOp::mad_mul : EVectorVMOp::mad_sub0);
				CreateNewRegs(5);
				From0(0, 0);
				From0(1, 1);
				From0(2, 2);
				if (RegMatch(3, 0))
				{
					From1(3, 1);
				}
				else
				{
					if (NewOp == EVectorVMOp::mad_sub0)
					{
						NewOp = EVectorVMOp::mad_sub1;
					}
					From1(3, 0);
				}
				From1(4, 2);
				SetMerged(NewOp, 4, 1);
				break;
			case EVectorVMOp::sqrt:
				CreateNewRegs(4);
				From0(0, 0);
				From0(1, 1);
				From0(2, 2);
				From1(3, 1);
				SetMerged(EVectorVMOp::mad_sqrt, 3, 1);
				break;
			default:
				break;
			}
		}
		else if (Ins0.Op == EVectorVMOp::mul)
		{
			if (Type >= 1)
			{
				EVectorVMOp NewOp = EVectorVMOp::done;
				bool bTwoOperandMerge = false;
				switch (Ins1.Op)
				{
				case EVectorVMOp::mad:
					CreateNewRegs(5);
					From0(0, 0);
					From0(1, 1);
					if (RegMatch(2, 0))
					{
						NewOp = EVectorVMOp::mul_mad0;
						From1(2, 1);
						From1(3, 2);
					}
					else if (RegMatch(2, 1))
					{
						NewOp = EVectorVMOp::mul_mad0;
						From1(2, 0);
						From1(3, 2);
					}
					else if (RegMatch(2, 2))
					{
						NewOp = EVectorVMOp::mul_mad1;
						From1(2, 0);
						From1(3, 1);
					}
					From1(4, 3);
					if (NewOp != EVectorVMOp::done)
					{
						SetMerged(NewOp, 4, 1);
					}
					break;
				case EVectorVMOp::add:
					NewOp = EVectorVMOp::mul_add;
					bTwoOperandMerge = true;
					break;
				case EVectorVMOp::sub:
					NewOp = EVectorVMOp::mul_sub0;
					bTwoOperandMerge = true;
					break;
				case EVectorVMOp::mul:
					NewOp = EVectorVMOp::mul_mul;
					bTwoOperandMerge = true;
					break;
				case EVectorVMOp::max:
					// mul_max computes max(a * b, c); only fuse when the mul feeds the first max operand (NaN operand order).
					if (RegMatch(2, 0))
					{
						NewOp = EVectorVMOp::mul_max;
						bTwoOperandMerge = true;
					}
					break;
				default:
					break;
				}
				if (bTwoOperandMerge)
				{
					CreateNewRegs(4);
					From0(0, 0);
					From0(1, 1);
					if (RegMatch(2, 0))
					{
						From1(2, 1);
					}
					else
					{
						From1(2, 0);
						if (NewOp == EVectorVMOp::mul_sub0)
						{
							NewOp = EVectorVMOp::mul_sub1;
						}
					}
					From1(3, 2);
					SetMerged(NewOp, 3, 1);
				}
			}
			else if (Type == -1 && Ins1.Op == EVectorVMOp::mul)
			{
				CreateNewRegs(4);
				From0(0, 0);
				From0(1, 1);
				From0(2, 2);
				From1(3, 2);
				SetMerged(EVectorVMOp::mul_2x, 2, 2);
			}
		}
		else if (Type >= 1 && Ins0.Op == EVectorVMOp::add)
		{
			if (Ins1.Op == EVectorVMOp::mad)
			{
				// add_mad1 is mad(a, b, x + y): an add feeding a mul operand of the mad has no fused op, so that pair is
				// skipped. (The optimizer stops merging altogether at such a pair.)
				if (RegMatch(2, 2))
				{
					CreateNewRegs(5);
					From0(0, 0);
					From0(1, 1);
					From1(2, 0);
					From1(3, 1);
					From1(4, 3);
					SetMerged(EVectorVMOp::add_mad1, 4, 1);
				}
			}
			else if (Ins1.Op == EVectorVMOp::add)
			{
				CreateNewRegs(4);
				From0(0, 0);
				From0(1, 1);
				if (RegMatch(2, 0))
				{
					From1(2, 1);
				}
				else
				{
					From1(2, 0);
				}
				From1(3, 2);
				SetMerged(EVectorVMOp::add_add, 3, 1);
			}
		}
		else if (Type >= 1 && Ins0.Op == EVectorVMOp::sub)
		{
			if (Ins1.Op == EVectorVMOp::cmplt && Type == 2)
			{
				CreateNewRegs(4);
				From0(0, 0);
				From0(1, 1);
				From1(2, 0);
				From1(3, 2);
				SetMerged(EVectorVMOp::sub_cmplt1, 3, 1);
			}
			else if (Ins1.Op == EVectorVMOp::neg)
			{
				CreateNewRegs(3);
				From0(0, 0);
				From0(1, 1);
				From1(2, 1);
				SetMerged(EVectorVMOp::sub_neg, 2, 1);
			}
			else if (Ins1.Op == EVectorVMOp::mul)
			{
				CreateNewRegs(4);
				From0(0, 0);
				From0(1, 1);
				if (RegMatch(2, 0))
				{
					From1(2, 1);
				}
				else
				{
					From1(2, 0);
				}
				From1(3, 2);
				SetMerged(EVectorVMOp::sub_mul, 3, 1);
			}
		}
		else if (Ins0.Op == EVectorVMOp::div && Type >= 1)
		{
			switch (Ins1.Op)
			{
			case EVectorVMOp::mad:
				// only when the quotient is one of the mul operands
				if (RegMatch(2, 0) || RegMatch(2, 1))
				{
					CreateNewRegs(5);
					From0(0, 0);
					From0(1, 1);
					if (RegMatch(2, 0))
					{
						From1(2, 1);
					}
					else
					{
						From1(2, 0);
					}
					From1(3, 2);
					From1(4, 3);
					SetMerged(EVectorVMOp::div_mad0, 4, 1);
				}
				break;
			case EVectorVMOp::f2i:
				CreateNewRegs(3);
				From0(0, 0);
				From0(1, 1);
				From1(2, 1);
				SetMerged(EVectorVMOp::div_f2i, 2, 1);
				break;
			case EVectorVMOp::mul:
				CreateNewRegs(4);
				From0(0, 0);
				From0(1, 1);
				if (RegMatch(2, 0))
				{
					From1(2, 1);
				}
				else
				{
					From1(2, 0);
				}
				From1(3, 2);
				SetMerged(EVectorVMOp::div_mul, 3, 1);
				break;
			default:
				break;
			}
		}
		else if (Type >= 1 && Ins0.Op == EVectorVMOp::muli && Ins1.Op == EVectorVMOp::addi)
		{
			CreateNewRegs(4);
			From0(0, 0);
			From0(1, 1);
			if (RegMatch(2, 0))
			{
				From1(2, 1);
			}
			else
			{
				From1(2, 0);
			}
			From1(3, 2);
			SetMerged(EVectorVMOp::muli_addi, 3, 1);
		}
		else if (Type >= 1 && Ins0.Op == EVectorVMOp::addi && (Ins1.Op == EVectorVMOp::bit_rshift || Ins1.Op == EVectorVMOp::muli))
		{
			const EVectorVMOp NewOp = Ins1.Op == EVectorVMOp::bit_rshift ? EVectorVMOp::addi_bit_rshift : EVectorVMOp::addi_muli;
			// addi_bit_rshift computes (a + b) >> c, so it cannot represent a sum used as the shift amount
			if (NewOp == EVectorVMOp::addi_muli || RegMatch(2, 0))
			{
				CreateNewRegs(4);
				From0(0, 0);
				From0(1, 1);
				if (RegMatch(2, 0))
				{
					From1(2, 1);
				}
				else
				{
					From1(2, 0);
				}
				From1(3, 2);
				SetMerged(NewOp, 3, 1);
			}
		}
		else if (Ins0.Op == EVectorVMOp::b2i && Ins1.Op == EVectorVMOp::b2i && Type == -1)
		{
			CreateNewRegs(3);
			From0(0, 0);
			From0(1, 1);
			From1(2, 1);
			SetMerged(EVectorVMOp::b2i_2x, 1, 2);
		}
		else if (Ins0.Op == EVectorVMOp::i2f && Type >= 1)
		{
			if (Ins1.Op == EVectorVMOp::div)
			{
				EVectorVMOp NewOp = EVectorVMOp::i2f_div0;
				CreateNewRegs(3);
				From0(0, 0);
				if (RegMatch(1, 0))
				{
					From1(1, 1);
				}
				else
				{
					From1(1, 0);
					NewOp = EVectorVMOp::i2f_div1;
				}
				From1(2, 2);
				SetMerged(NewOp, 2, 1);
			}
			else if (Ins1.Op == EVectorVMOp::mul)
			{
				CreateNewRegs(3);
				From0(0, 0);
				if (RegMatch(1, 0))
				{
					From1(1, 1);
				}
				else
				{
					From1(1, 0);
				}
				From1(2, 2);
				SetMerged(EVectorVMOp::i2f_mul, 2, 1);
			}
			else if (Ins1.Op == EVectorVMOp::mad)
			{
				EVectorVMOp NewOp = EVectorVMOp::i2f_mad0;
				CreateNewRegs(4);
				if (RegMatch(1, 0))
				{
					From0(0, 0);
					From1(1, 1);
					From1(2, 2);
				}
				else if (RegMatch(1, 1))
				{
					From0(0, 0);
					From1(1, 0);
					From1(2, 2);
				}
				else
				{
					NewOp = EVectorVMOp::i2f_mad1;
					From1(0, 0);
					From1(1, 1);
					From0(2, 0);
				}
				From1(3, 3);
				SetMerged(NewOp, 3, 1);
			}
		}
		else if (Ins0.Op == EVectorVMOp::f2i && Type >= 1)
		{
			if (Ins1.Op == EVectorVMOp::select && Type == 2)
			{
				CreateNewRegs(4);
				From1(0, 0);
				From0(1, 0);
				From1(2, 2);
				From1(3, 3);
				SetMerged(EVectorVMOp::f2i_select1, 3, 1);
			}
			else if (Ins1.Op == EVectorVMOp::maxi || Ins1.Op == EVectorVMOp::addi)
			{
				CreateNewRegs(3);
				From0(0, 0);
				if (RegMatch(1, 0))
				{
					From1(1, 1);
				}
				else
				{
					From1(1, 0);
				}
				From1(2, 2);
				SetMerged(Ins1.Op == EVectorVMOp::maxi ? EVectorVMOp::f2i_maxi : EVectorVMOp::f2i_addi, 2, 1);
			}
		}
		else if (Type >= 1 && Ins0.Op == EVectorVMOp::bit_and && Ins1.Op == EVectorVMOp::i2f)
		{
			CreateNewRegs(3);
			From0(0, 0);
			From0(1, 1);
			From1(2, 1);
			SetMerged(EVectorVMOp::bit_and_i2f, 2, 1);
		}
		else if (Ins0.Op == EVectorVMOp::random && Ins1.Op == EVectorVMOp::random && Type == -1)
		{
			CreateNewRegs(3);
			From0(0, 0);
			From0(1, 1);
			From1(2, 1);
			SetMerged(EVectorVMOp::random_2x, 1, 2);
		}
		else if (Type >= 1 && Ins0.Op == EVectorVMOp::select && (Ins1.Op == EVectorVMOp::mul || Ins1.Op == EVectorVMOp::add))
		{
			CreateNewRegs(5);
			From0(0, 0);
			From0(1, 1);
			From0(2, 2);
			if (RegMatch(3, 0))
			{
				From1(3, 1);
			}
			else
			{
				From1(3, 0);
			}
			From1(4, 2);
			SetMerged(Ins1.Op == EVectorVMOp::mul ? EVectorVMOp::select_mul : EVectorVMOp::select_add, 4, 1);
		}
		else if (((Ins0.Op == EVectorVMOp::cos && Ins1.Op == EVectorVMOp::sin) || (Ins0.Op == EVectorVMOp::sin && Ins1.Op == EVectorVMOp::cos)) && Type == -1)
		{
			CreateNewRegs(3);
			From0(0, 0);
			if (Ins0.Op == EVectorVMOp::sin)
			{
				From0(1, 1);
				From1(2, 1);
			}
			else
			{
				From1(1, 1);
				From0(2, 1);
			}
			SetMerged(EVectorVMOp::sin_cos, 1, 2);
		}
		else if (Ins0.Op == EVectorVMOp::neg && Ins1.Op == EVectorVMOp::cmplt && Type == 1)
		{
			// neg_cmplt computes -a < b; a negation feeding the second compare operand is not commutable into it
			CreateNewRegs(3);
			From0(0, 0);
			From1(1, 1);
			From1(2, 2);
			SetMerged(EVectorVMOp::neg_cmplt, 2, 1);
		}
		else if (Ins0.Op == EVectorVMOp::random && Ins1.Op == EVectorVMOp::add && Type >= 1)
		{
			CreateNewRegs(3);
			From0(0, 0);
			if (Type == 1)
			{
				From1(1, 1);
			}
			else
			{
				From1(1, 0);
			}
			From1(2, 2);
			SetMerged(EVectorVMOp::random_add, 2, 1);
		}
		else if (Ins0.Op == EVectorVMOp::max && Ins1.Op == EVectorVMOp::f2i && Type == 1)
		{
			CreateNewRegs(3);
			From0(0, 0);
			From0(1, 1);
			From1(2, 1);
			SetMerged(EVectorVMOp::max_f2i, 2, 1);
		}
		else if (Type >= 1)
		{
			EVectorVMOp NewOp = EVectorVMOp::done;
			if (Ins0.Op == EVectorVMOp::bit_rshift && Ins1.Op == EVectorVMOp::bit_and)
			{
				NewOp = EVectorVMOp::bit_rshift_bit_and;
			}
			else if (Ins0.Op == EVectorVMOp::fmod && Ins1.Op == EVectorVMOp::add)
			{
				NewOp = EVectorVMOp::fmod_add;
			}
			else if (Ins0.Op == EVectorVMOp::bit_or && Ins1.Op == EVectorVMOp::muli)
			{
				NewOp = EVectorVMOp::bit_or_muli;
			}
			else if (Ins0.Op == EVectorVMOp::bit_lshift && Ins1.Op == EVectorVMOp::bit_or)
			{
				NewOp = EVectorVMOp::bit_lshift_bit_or;
			}
			if (NewOp != EVectorVMOp::done)
			{
				CreateNewRegs(4);
				From0(0, 0);
				From0(1, 1);
				if (RegMatch(2, 0))
				{
					From1(2, 1);
				}
				else
				{
					From1(2, 0);
				}
				From1(3, 2);
				SetMerged(NewOp, 3, 1);
			}
		}
	}
	if (bBadMerge)
	{
		return Fail(TEXT("a fused op would write a non-value"));
	}

	Order.RemoveAll([this](int32 InstrId)
	{
		return Instrs[InstrId].bRemoved;
	});
	RebuildPositions();
	RebuildUses();
	return CheckInvariants(TEXT("FuseOps"));
}

// Optimizer step 15: the constant, input and output tables.
bool FFinalizer::BuildRemapTables()
{
	// Constants, in first-use order. ConstRemap[0] (constant table index -> slot) is sized in multiples of 512 entries.
	int32 MaxConstIdx = -1;
	TArray<bool> InputUsed;
	InputUsed.Init(false, Inputs.Num());
	for (const int32 InstrId : Order)
	{
		for (const FOperand& Operand : Instrs[InstrId].Ins)
		{
			if (Operand.Kind == EOperandKind::Const)
			{
				if (!ConstSlot.Contains(Operand.Id))
				{
					if (Operand.Id >= 0x4000)
					{
						return Fail(TEXT("constant table index out of range"));
					}
					ConstSlot.Add(Operand.Id, static_cast<uint16>(ConstRemap.Num()));
					ConstRemap.Add(static_cast<uint16>(Operand.Id));
					MaxConstIdx = FMath::Max(MaxConstIdx, Operand.Id);
				}
			}
			else if (Operand.Kind == EOperandKind::Input)
			{
				InputUsed[Operand.Id] = true;
			}
		}
	}
	NumConstsAlloced = MaxConstIdx >= 0 ? static_cast<uint16>((MaxConstIdx + 1 + 511) & ~511) : 0;

	// Inputs, sorted by data set, input type and register. InputDataSetOffsets has 8 entries per data set: where each of
	// the 6 input types starts, the end, and the number of no-advance inputs.
	TArray<int32> UsedInputs;
	for (int32 InputId = 0; InputId < Inputs.Num(); ++InputId)
	{
		if (InputUsed[InputId])
		{
			UsedInputs.Add(InputId);
		}
	}
	if (UsedInputs.Num() > 0)
	{
		auto InputKey = [this](int32 InputId)
		{
			const FInput& Input = Inputs[InputId];
			const uint32 InputType = static_cast<uint32>(static_cast<int32>(Input.Op) - static_cast<int32>(EVectorVMOp::inputdata_float));
			return (static_cast<uint32>(Input.DataSetIdx) << 24) | (InputType << 20) | static_cast<uint32>(Input.InputIdx);
		};
		Algo::SortBy(UsedInputs, InputKey);

		int32 MaxInputDataSet = 0;
		for (const int32 InputId : UsedInputs)
		{
			MaxInputDataSet = FMath::Max(MaxInputDataSet, static_cast<int32>(Inputs[InputId].DataSetIdx));
		}
		const int32 NumInputDataSets = MaxInputDataSet + 1;
		InputDataSetOffsets.SetNumZeroed(NumInputDataSets * 8);

		const int32 FloatOp = static_cast<int32>(EVectorVMOp::inputdata_float);
		const int32 LastInputOp = static_cast<int32>(EVectorVMOp::inputdata_noadvance_half);
		int32 PrevInputOp = FloatOp;
		int32 PrevInputDataSet = 0;
		const int32 NumInputs = UsedInputs.Num();
		for (int32 Slot = 0; Slot < NumInputs; ++Slot)
		{
			FInput& Input = Inputs[UsedInputs[Slot]];
			Input.Slot = Slot;
			if (IsNoAdvanceInputOp(Input.Op))
			{
				++NumNoAdvanceInputs;
			}
			const int32 InputOp = static_cast<int32>(Input.Op);
			const int32 DataSet = Input.DataSetIdx;
			if (DataSet != PrevInputDataSet)
			{
				// the types the previous data set has no inputs of
				for (int32 Type = 0; Type <= LastInputOp - PrevInputOp; ++Type)
				{
					InputDataSetOffsets[PrevInputDataSet * 8 + Type + PrevInputOp - FloatOp + 1] = static_cast<uint16>(Slot);
				}
				// data sets in between without inputs
				for (int32 EmptyDataSet = PrevInputDataSet + 1; EmptyDataSet < DataSet; ++EmptyDataSet)
				{
					for (int32 Type = 0; Type < 8; ++Type)
					{
						InputDataSetOffsets[EmptyDataSet * 8 + Type] = static_cast<uint16>(Slot);
					}
				}
				// the types this data set has no inputs of before this one
				for (int32 Type = 0; Type <= InputOp - FloatOp; ++Type)
				{
					InputDataSetOffsets[DataSet * 8 + Type] = static_cast<uint16>(Slot);
				}
				PrevInputOp = InputOp;
				PrevInputDataSet = DataSet;
			}
			else if (InputOp != PrevInputOp)
			{
				for (int32 Op = PrevInputOp + 1; Op <= InputOp; ++Op)
				{
					InputDataSetOffsets[DataSet * 8 + Op - FloatOp] = static_cast<uint16>(Slot);
				}
				PrevInputOp = InputOp;
				PrevInputDataSet = DataSet;
			}
		}
		for (int32 Type = 0; Type <= LastInputOp - PrevInputOp; ++Type)
		{
			InputDataSetOffsets[PrevInputDataSet * 8 + Type + PrevInputOp - FloatOp + 1] = static_cast<uint16>(NumInputs);
		}
		for (int32 DataSet = 0; DataSet < NumInputDataSets; ++DataSet)
		{
			InputDataSetOffsets[DataSet * 8 + 7] = static_cast<uint16>(InputDataSetOffsets[DataSet * 8 + 6] - InputDataSetOffsets[DataSet * 8 + 3]);
		}

		InputRemapTable.SetNum(NumInputs);
		for (int32 Slot = 0; Slot < NumInputs; ++Slot)
		{
			InputRemapTable[Slot] = Inputs[UsedInputs[Slot]].InputIdx;
		}
	}

	// Outputs: one output register per output instruction, numbered in compile order. Two outputs to one destination
	// would both be copied there at the end of a chunk, and the optimizer leaves the second one's remap entry unset, so
	// such a program goes to the legacy path rather than guess which write should win.
	OutputRemapDataSetIdx.SetNumZeroed(NumOutputSerials);
	OutputRemapDataType.SetNumZeroed(NumOutputSerials);
	OutputRemapDst.Init(InvalidReg, NumOutputSerials);
	TSet<uint64> Destinations;
	for (const int32 InstrId : Order)
	{
		const FInstr& Ins = Instrs[InstrId];
		if (Ins.Cat != EOpCat::Output)
		{
			continue;
		}
		uint16 DataType = 0;
		switch (Ins.Op)
		{
		case EVectorVMOp::outputdata_int32:
			DataType = 1;
			break;
		case EVectorVMOp::outputdata_half:
		case EVectorVMOp::outputdata_half_from_half:
			DataType = 2;
			break;
		default:
			break;
		}
		bool bAlreadyWritten = false;
		Destinations.Add((static_cast<uint64>(Ins.DataSetIdx) << 32) | (static_cast<uint64>(DataType) << 16) | Ins.DstRegIdx, &bAlreadyWritten);
		if (bAlreadyWritten)
		{
			return Fail(FString::Printf(TEXT("two outputs to register %u of data set %u"), Ins.DstRegIdx, Ins.DataSetIdx));
		}
		OutputRemapDataSetIdx[Ins.SerialIdx] = static_cast<uint8>(Ins.DataSetIdx);
		OutputRemapDataType[Ins.SerialIdx] = DataType;
		OutputRemapDst[Ins.SerialIdx] = Ins.DstRegIdx;
	}
	return true;
}

// Optimizer steps 16 and 17: registers from liveness, scanning backwards. The buffer of a float or int output is free
// for other values before that output (the output writes it last), so each value goes into a free output buffer if
// there is one, an output's source preferably into that output's own buffer, and into the lowest free temp register
// otherwise. (The optimizer allocates temps first and then renames whole registers into output buffers, which depends on
// which values happened to share a register.) Half outputs are converted when written, so their buffers are not used.
bool FFinalizer::AllocateRegisters()
{
	TArray<FReg> ValueReg;
	ValueReg.Init(FReg(), Values.Num());
	TArray<bool> TempBusy;
	TArray<bool> OutputFree;
	OutputFree.Init(false, NumOutputSerials);
	int32 NumTemps = 0;
	auto TakeRegister = [&TempBusy, &OutputFree, &NumTemps](int32 PreferredOutput)
	{
		FReg Reg;
		const int32 Output = PreferredOutput != INDEX_NONE && OutputFree[PreferredOutput] ? PreferredOutput : OutputFree.IndexOfByKey(true);
		if (Output != INDEX_NONE)
		{
			Reg.Type = RT_Output;
			Reg.Reg = static_cast<uint16>(Output);
			return Reg;
		}
		int32 Temp = TempBusy.IndexOfByKey(false);
		if (Temp == INDEX_NONE)
		{
			Temp = TempBusy.Add(false);
		}
		NumTemps = FMath::Max(NumTemps, Temp + 1);
		Reg.Type = RT_Temp;
		Reg.Reg = static_cast<uint16>(Temp);
		return Reg;
	};
	auto SetBusy = [&TempBusy, &OutputFree](const FReg& Reg, bool bBusy)
	{
		if (Reg.Type == RT_Temp)
		{
			TempBusy[Reg.Reg] = bBusy;
		}
		else
		{
			OutputFree[Reg.Reg] = !bBusy;
		}
	};

	for (int32 InsPos = Order.Num() - 1; InsPos >= 0; --InsPos)
	{
		FInstr& Ins = Instrs[Order[InsPos]];
		Ins.Regs.Init(FReg(), Ins.NumOperands());
		// A result nothing reads still needs somewhere to go (acquireindex encodes no result register). It takes its
		// register while the instruction's other results still hold theirs: the instruction writes all of them.
		TArray<FReg, TInlineAllocator<2>> ResultRegs;
		for (int32 OutIdx = 0; OutIdx < Ins.Outs.Num(); ++OutIdx)
		{
			const int32 Value = Ins.Outs[OutIdx];
			if (Value != INDEX_NONE && ValueReg[Value].Type == RT_Invalid && Ins.Op != EVectorVMOp::acquireindex)
			{
				FReg& Reg = Ins.Regs[Ins.Ins.Num() + OutIdx];
				Reg = TakeRegister(INDEX_NONE);
				SetBusy(Reg, true);
				ResultRegs.Add(Reg);
			}
		}
		for (int32 OutIdx = 0; OutIdx < Ins.Outs.Num(); ++OutIdx)
		{
			const int32 Value = Ins.Outs[OutIdx];
			if (Value == INDEX_NONE || ValueReg[Value].Type == RT_Invalid)
			{
				continue;
			}
			FReg& Reg = Ins.Regs[Ins.Ins.Num() + OutIdx];
			Reg = ValueReg[Value];
			ValueReg[Value] = FReg();
			ResultRegs.Add(Reg);
		}
		// An external function gets pointers to its registers and may write an output for an instance before it reads
		// that instance's inputs, so its inputs must not reuse its output registers.
		const bool bInputsMayFollowOutputs = Ins.Op == EVectorVMOp::external_func_call;
		auto ReleaseResults = [&ResultRegs, &SetBusy]()
		{
			for (const FReg& Reg : ResultRegs)
			{
				SetBusy(Reg, false);
			}
		};
		if (!bInputsMayFollowOutputs)
		{
			ReleaseResults();
		}

		const bool bAliasableOutput = Ins.Op == EVectorVMOp::outputdata_float || Ins.Op == EVectorVMOp::outputdata_int32;
		if (bAliasableOutput)
		{
			OutputFree[Ins.SerialIdx] = true;
		}
		for (int32 InIdx = 0; InIdx < Ins.Ins.Num(); ++InIdx)
		{
			const FOperand& Operand = Ins.Ins[InIdx];
			FReg& Reg = Ins.Regs[InIdx];
			switch (Operand.Kind)
			{
			case EOperandKind::Const:
				Reg.Type = RT_Const;
				Reg.Reg = ConstSlot[Operand.Id];
				break;
			case EOperandKind::Input:
				Reg.Type = RT_Input;
				Reg.Reg = static_cast<uint16>(Inputs[Operand.Id].Slot);
				break;
			case EOperandKind::Value:
				// An output's instance index is not encoded.
				if (Ins.Cat == EOpCat::Output && InIdx == 0)
				{
					break;
				}
				if (ValueReg[Operand.Id].Type == RT_Invalid)
				{
					ValueReg[Operand.Id] = TakeRegister(bAliasableOutput ? Ins.SerialIdx : INDEX_NONE);
					SetBusy(ValueReg[Operand.Id], true);
				}
				Reg = ValueReg[Operand.Id];
				break;
			default:
				break;
			}
		}
		if (bInputsMayFollowOutputs)
		{
			ReleaseResults();
		}
	}
	if (NumTemps >= 0x8000)
	{
		return Fail(TEXT("too many temp registers"));
	}
	NumTempRegisters = static_cast<uint32>(NumTemps);
	FinalTempRegRemap.SetNum(NumTemps);
	for (int32 Idx = 0; Idx < NumTemps; ++Idx)
	{
		FinalTempRegRemap[Idx] = static_cast<uint16>(Idx);
	}
	return true;
}

uint16 FFinalizer::FinalRegister(const FReg& Reg) const
{
	const uint32 NumConsts = static_cast<uint32>(ConstRemap.Num());
	const uint32 NumInputs = static_cast<uint32>(InputRemapTable.Num());
	switch (Reg.Type)
	{
	case RT_Temp:
		return FinalTempRegRemap[Reg.Reg];
	case RT_Const:
		return static_cast<uint16>(Reg.Reg + NumTempRegisters);
	case RT_Input:
		return static_cast<uint16>(Reg.Reg + NumTempRegisters + NumConsts);
	case RT_Output:
		return static_cast<uint16>(Reg.Reg + NumTempRegisters + NumConsts + NumInputs * 2);
	default:
		return InvalidReg;
	}
}

// Optimizer step 18: the optimized bytecode. Adjacent outputs with the same op, data set and instance index are one
// instruction.
void FFinalizer::BuildInstrInfo()
{
	using EOperandInfo = FVectorVMOptimizedInstrInfo::EOperand;
	auto Pack = [](EOperandInfo Kind, int32 Id)
	{
		return (static_cast<uint32>(Kind) << FVectorVMOptimizedInstrInfo::KindShift) | (static_cast<uint32>(Id) & FVectorVMOptimizedInstrInfo::IdMask);
	};
	OutInstrInfo.Reset();
	for (const int32 InstrId : Order)
	{
		const FInstr& Ins = Instrs[InstrId];
		FVectorVMOptimizedInstrInfo& Info = OutInstrInfo.AddDefaulted_GetRef();
		Info.StatScopeIdx = Ins.StatScopeIdx;
		Info.Op = static_cast<uint8>(Ins.Op);
		Info.DataSetIdx = Ins.DataSetIdx;
		if (Ins.Cat == EOpCat::ExtFnCall)
		{
			Info.Operands.Add(Pack(EOperandInfo::ExtFn, Ins.ExtFnIdx));
		}
		for (const FOperand& Operand : Ins.Ins)
		{
			switch (Operand.Kind)
			{
			case EOperandKind::Value:
				Info.Operands.Add(Pack(EOperandInfo::Value, Operand.Id));
				break;
			case EOperandKind::Const:
				Info.Operands.Add(Pack(EOperandInfo::Const, Operand.Id));
				break;
			case EOperandKind::Input:
				Info.Operands.Add(Pack(EOperandInfo::Input, Operand.Id));
				break;
			default:
				Info.Operands.Add(Pack(EOperandInfo::None, 0));
				break;
			}
		}
		for (const int32 Out : Ins.Outs)
		{
			Info.Operands.Add(Out == INDEX_NONE ? Pack(EOperandInfo::None, 0) : Pack(EOperandInfo::Result, Out));
		}
		if (Ins.Cat == EOpCat::Output)
		{
			Info.Operands.Add(Pack(EOperandInfo::OutputReg, Ins.DstRegIdx));
		}
	}
}

void FFinalizer::Encode()
{
	OutBytecode.Reset();
	OutOpStatScopes.Reset();
	NumEncodedOps = 0;
	auto WriteByte = [this](uint32 Byte)
	{
		OutBytecode.Add(static_cast<uint8>(Byte));
	};
	auto WriteU16 = [this](uint32 Value)
	{
		OutBytecode.Add(static_cast<uint8>(Value & 0xFF));
		OutBytecode.Add(static_cast<uint8>((Value >> 8) & 0xFF));
	};
	const uint32 OutputBase = NumTempRegisters + static_cast<uint32>(ConstRemap.Num()) + static_cast<uint32>(InputRemapTable.Num()) * 2;

	for (int32 InsPos = 0; InsPos < Order.Num(); ++InsPos)
	{
		const FInstr& Ins = Instrs[Order[InsPos]];
		if (IsRandOp(Ins.Op))
		{
			Flags |= VectorVM::VVMFlag_HasRandInstruction;
		}
		++NumEncodedOps;
		OutOpStatScopes.Add(Ins.StatScopeIdx);
		switch (Ins.Cat)
		{
		case EOpCat::Output:
		{
			int32 NumBatched = 1;
			while (InsPos + NumBatched < Order.Num() && NumBatched < 0xFF)
			{
				const FInstr& Next = Instrs[Order[InsPos + NumBatched]];
				if (Next.Op != Ins.Op || Next.DataSetIdx != Ins.DataSetIdx || !Next.Ins[0].SameAs(Ins.Ins[0]))
				{
					break;
				}
				++NumBatched;
			}
			WriteByte(static_cast<uint32>(Ins.Op));
			WriteByte(static_cast<uint32>(NumBatched));
			WriteByte(Ins.DataSetIdx);
			for (int32 Idx = 0; Idx < NumBatched; ++Idx)
			{
				WriteU16(FinalRegister(Instrs[Order[InsPos + Idx]].Regs[1]));
			}
			for (int32 Idx = 0; Idx < NumBatched; ++Idx)
			{
				WriteU16(OutputBase + Instrs[Order[InsPos + Idx]].SerialIdx);
			}
			InsPos += NumBatched - 1;
			break;
		}

		case EOpCat::Op:
			WriteByte(static_cast<uint32>(Ins.Op));
			for (const FReg& Reg : Ins.Regs)
			{
				WriteU16(FinalRegister(Reg));
			}
			break;

		case EOpCat::IndexGen:
			WriteByte(static_cast<uint32>(Ins.Op));
			WriteU16(FinalRegister(Ins.Regs[0]));
			WriteByte(Ins.DataSetIdx);
			break;

		case EOpCat::ExtFnCall:
		{
			uint32 NumDummyRegs = 0;
			WriteByte(static_cast<uint32>(Ins.Op));
			WriteU16(Ins.ExtFnIdx);
			for (const FReg& Reg : Ins.Regs)
			{
				const uint16 Final = FinalRegister(Reg);
				if (Final == InvalidReg)
				{
					++NumDummyRegs;
				}
				WriteU16(Final);
			}
			NumDummyRegsReq = FMath::Max(NumDummyRegsReq, NumDummyRegs);
			break;
		}

		case EOpCat::RWBuffer:
			WriteByte(static_cast<uint32>(Ins.Op));
			WriteU16(FinalRegister(Ins.Regs[0]));
			WriteU16(FinalRegister(Ins.Regs[1]));
			WriteByte(Ins.DataSetIdx);
			break;

		default:
			checkNoEntry();
			break;
		}
	}
	// The exec loop can read up to six bytes past an opcode.
	for (int32 Idx = 0; Idx < 8; ++Idx)
	{
		WriteByte(static_cast<uint32>(EVectorVMOp::done));
	}
	OutBytecode.Add(0);
}

// The listing format of GenerateHumanReadableScript, with every op listed once.
void FFinalizer::WriteAssembly(FString& OutAssembly) const
{
	auto WriteRegisterList = [](const FInstr& Ins, int32 First, int32 Count, FStringBuilderBase& Builder)
	{
		for (int32 Idx = 0; Idx < Count; ++Idx)
		{
			if (Idx > 0)
			{
				Builder << TEXT(", ");
			}
			const FReg& Reg = Ins.Regs[First + Idx];
			switch (Reg.Type)
			{
			case RT_Temp:   Builder << TEXT("R"); break;
			case RT_Const:  Builder << TEXT("C"); break;
			case RT_Input:  Builder << TEXT("I"); break;
			case RT_Output: Builder << TEXT("O"); break;
			default: break;
			}
			Builder << TEXT("[") << Reg.Reg << TEXT("]");
		}
	};

	OutAssembly += TEXT("\n-------------------------------\n");
	OutAssembly += TEXT("Summary\n");
	OutAssembly += TEXT("-------------------------------\n");
	OutAssembly += FString::Printf(TEXT("Num Byte Code Ops: %d\n"), NumEncodedOps);
	OutAssembly += FString::Printf(TEXT("Num Temp Registers: %u\n"), NumTempRegisters);
	OutAssembly += FString::Printf(TEXT("Num Constants: %d\n"), ConstRemap.Num());
	OutAssembly += FString::Printf(TEXT("Num Inputs: %d\n"), InputRemapTable.Num());
	OutAssembly += FString::Printf(TEXT("Num Outputs: %d\n"), OutputRemapDst.Num());
	OutAssembly += TEXT("-------------------------------\n");
	OutAssembly += FString::Printf(TEXT("Byte Code (%d Ops)\n"), NumEncodedOps);
	OutAssembly += TEXT("-------------------------------\n");

	for (int32 InsPos = 0; InsPos < Order.Num(); ++InsPos)
	{
		const FInstr& Ins = Instrs[Order[InsPos]];
		const TCHAR* OpName = GOpNames[static_cast<int32>(Ins.Op)];
		const int32 NumIn = Ins.Ins.Num();
		TStringBuilder<256> Line;
		switch (Ins.Cat)
		{
		case EOpCat::Output:
			Line << OpName << TEXT("(") << Ins.DataSetIdx << TEXT(", ") << Ins.DstRegIdx << TEXT(", ");
			WriteRegisterList(Ins, 1, 1, Line);
			Line << TEXT(")");
			break;
		case EOpCat::Op:
		case EOpCat::IndexGen:
			WriteRegisterList(Ins, NumIn, Ins.Outs.Num(), Line);
			Line << TEXT(" = ") << OpName << TEXT("(");
			WriteRegisterList(Ins, 0, NumIn, Line);
			Line << TEXT(")");
			break;
		case EOpCat::ExtFnCall:
			Line << OpName << TEXT("(") << Ins.ExtFnIdx << TEXT(": ");
			WriteRegisterList(Ins, 0, NumIn, Line);
			if (NumIn > 0 && Ins.Outs.Num() > 0)
			{
				Line << TEXT(", ");
			}
			WriteRegisterList(Ins, NumIn, Ins.Outs.Num(), Line);
			Line << TEXT(")");
			break;
		default:
			Line << OpName << TEXT("(");
			WriteRegisterList(Ins, 0, Ins.Regs.Num(), Line);
			Line << TEXT(")");
			break;
		}
		OutAssembly += FString::Printf(TEXT("%d\t| "), InsPos);
		OutAssembly += Line.ToView();
		OutAssembly += TEXT(";\n");
	}
	OutAssembly += TEXT("-------------------------------\n");
}

bool FFinalizer::Run(FVectorVMOptimizedProgram& OutProgram, FString& OutAssembly, FString& OutError)
{
	bool bOk = Build() && RemoveDeadOps();
	if (bOk && Order.IsEmpty())
	{
		// The optimizer leaves a program of a single done op unoptimized; callers handle that case themselves.
		bOk = Fail(TEXT("empty program"));
	}
	bOk = bOk
		&& HoistAcquireIndex()
		&& HoistOutputs()
		&& SinkIndependentOps()
		&& JoinOutputRuns()
		&& SortOutputGroups()
		&& FuseOps()
		&& EliminateCommonOps()
		&& BuildRemapTables()
		&& AllocateRegisters();
	if (!bOk)
	{
		OutError = Error.IsEmpty() ? FString(TEXT("unknown error")) : Error;
		return false;
	}

	// The flags the Niagara compile tasks pass to OptimizeVectorVMScript, plus what encoding finds.
	Flags = VectorVM::VVMFlag_OptOmitStats | VectorVM::VVMFlag_OptSaveIntermediateState;
	Encode();
	BuildInstrInfo();

	OutProgram = FVectorVMOptimizedProgram();
	OutProgram.Bytecode = MoveTemp(OutBytecode);
	OutProgram.ConstRemap = ConstRemap;
	OutProgram.InputRemapTable = InputRemapTable;
	OutProgram.InputDataSetOffsets = InputDataSetOffsets;
	OutProgram.OutputRemapDataSetIdx = OutputRemapDataSetIdx;
	OutProgram.OutputRemapDataType = OutputRemapDataType;
	OutProgram.OutputRemapDst = OutputRemapDst;
	OutProgram.ExtFnNumInputs = ExtFnNumInputs;
	OutProgram.ExtFnNumOutputs = ExtFnNumOutputs;
	OutProgram.MaxOutputDataSet = MaxOutputDataSet;
	OutProgram.NumConstsAlloced = NumConstsAlloced;
	OutProgram.NumTempRegisters = NumTempRegisters;
	OutProgram.NumNoAdvanceInputs = NumNoAdvanceInputs;
	OutProgram.NumOutputInstructions = static_cast<uint16>(NumOutputSerials);
	OutProgram.MaxExtFnRegisters = ExtFnNumInputs.Num() > 0 ? MaxExtFnRegisters : 0;
	OutProgram.NumDummyRegsReq = NumDummyRegsReq;
	OutProgram.MaxExtFnUsed = MaxExtFnUsed;
	OutProgram.Flags = Flags;

	OutAssembly.Reset();
	WriteAssembly(OutAssembly);
	return true;
}

} // namespace VectorVMIRFinalizePrivate

bool VectorVMIRFinalize(const FIrModule& Module, FVectorVMCompilationOutput& InOutOutput, FString& OutError)
{
	InOutOutput.bIsOptimized = false;
	InOutOutput.OptimizedProgram = FVectorVMOptimizedProgram();
	InOutOutput.OptimizedAssembly.Reset();
	InOutOutput.OptimizedOpStatScopes.Reset();
	InOutOutput.OptimizedInstrs.Reset();

	VectorVMIRFinalizePrivate::FFinalizer Finalizer(Module, InOutOutput);
	FVectorVMOptimizedProgram Program;
	FString Assembly;
	if (!Finalizer.Run(Program, Assembly, OutError))
	{
		return false;
	}
	InOutOutput.OptimizedProgram = MoveTemp(Program);
	InOutOutput.OptimizedAssembly = MoveTemp(Assembly);
	InOutOutput.OptimizedOpStatScopes.Reset();
	InOutOutput.OptimizedOpStatScopes.Append(Finalizer.GetOpStatScopes());
	InOutOutput.OptimizedInstrs = MoveTemp(Finalizer.GetInstrInfo());
	InOutOutput.bIsOptimized = true;
	return true;
}
