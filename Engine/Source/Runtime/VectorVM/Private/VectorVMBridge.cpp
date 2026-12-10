// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VectorVMBridge.h"

#include "Memory/MemoryView.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "VectorVMEditor.h"
#include "VectorVMOptimizedProgram.h"
#include "VectorVMOptimizer.h"
#include "VectorVMTypes.h"

DEFINE_LOG_CATEGORY_STATIC(LogVectorVMBridge, Log, All);

namespace VectorVM::Bridge
{

struct FRuntimeContextData
{
	FRuntimeContextData() = default;

	FRuntimeContextData(const Runtime::FVectorVMRuntimeContext& Context)
	: NumBytecodeBytes(Context.NumBytecodeBytes)
	, MaxOutputDataSet(Context.MaxOutputDataSet)
	, NumConstsAlloced(Context.NumConstsAlloced)
	, NumTempRegisters(Context.NumTempRegisters)
	, NumConstsRemapped(Context.NumConstsRemapped)
	, NumInputsRemapped(Context.NumInputsRemapped)
	, NumNoAdvanceInputs(Context.NumNoAdvanceInputs)
	, NumInputDataSets(Context.NumInputDataSets)
	, NumOutputsRemapped(Context.NumOutputsRemapped)
	, NumOutputInstructions(Context.NumOutputInstructions)
	, NumExtFns(Context.NumExtFns)
	, MaxExtFnRegisters(Context.MaxExtFnRegisters)
	, NumDummyRegsReq(Context.NumDummyRegsReq)
	, MaxExtFnUsed(Context.MaxExtFnUsed)
	, Flags(Context.Flags)
	, HashId(Context.HashId)
	{}

	FRuntimeContextData(TConstArrayView<uint8> ContextData)
	{
		FMemoryReaderView Ar(ContextData);
		Ar << *this;
	}

	void CopyToContext(Runtime::FVectorVMRuntimeContext& Context) const
	{
		Context.NumBytecodeBytes = NumBytecodeBytes;
		Context.MaxOutputDataSet = MaxOutputDataSet;
		Context.NumConstsAlloced = NumConstsAlloced;
		Context.NumTempRegisters = NumTempRegisters;
		Context.NumConstsRemapped = NumConstsRemapped;
		Context.NumInputsRemapped = NumInputsRemapped;
		Context.NumNoAdvanceInputs = NumNoAdvanceInputs;
		Context.NumInputDataSets = NumInputDataSets;
		Context.NumOutputsRemapped = NumOutputsRemapped;
		Context.NumOutputInstructions = NumOutputInstructions;
		Context.NumExtFns = NumExtFns;
		Context.MaxExtFnRegisters = MaxExtFnRegisters;
		Context.NumDummyRegsReq = NumDummyRegsReq;
		Context.MaxExtFnUsed = MaxExtFnUsed;
		Context.Flags = Flags;
		Context.HashId = HashId;
	}

	friend FArchive& operator<<(FArchive& Ar, FRuntimeContextData& ContextInfo);

	uint32 NumBytecodeBytes = 0;
	uint32 MaxOutputDataSet = 0;
	uint16 NumConstsAlloced = 0;
	uint32 NumTempRegisters = 0;
	uint16 NumConstsRemapped = 0;
	uint16 NumInputsRemapped = 0;
	uint16 NumNoAdvanceInputs = 0;
	uint16 NumInputDataSets = 0;
	uint16 NumOutputsRemapped = 0;
	uint16 NumOutputInstructions = 0;
	uint32 NumExtFns = 0;
	uint32 MaxExtFnRegisters = 0;
	uint32 NumDummyRegsReq = 0;
	int32 MaxExtFnUsed = -1;
	uint32 Flags = 0;
	uint64 HashId = 0;
};

FArchive& operator<<(FArchive& Ar, FRuntimeContextData& ContextInfo)
{
	Ar << ContextInfo.NumBytecodeBytes;
	Ar << ContextInfo.MaxOutputDataSet;
	Ar << ContextInfo.NumConstsAlloced;
	Ar << ContextInfo.NumTempRegisters;
	Ar << ContextInfo.NumConstsRemapped;
	Ar << ContextInfo.NumInputsRemapped;
	Ar << ContextInfo.NumNoAdvanceInputs;
	Ar << ContextInfo.NumInputDataSets;
	Ar << ContextInfo.NumOutputsRemapped;
	Ar << ContextInfo.NumOutputInstructions;
	Ar << ContextInfo.NumExtFns;
	Ar << ContextInfo.MaxExtFnRegisters;
	Ar << ContextInfo.NumDummyRegsReq;
	Ar << ContextInfo.MaxExtFnUsed;
	Ar << ContextInfo.Flags;
	Ar << ContextInfo.HashId;

	return Ar;
}

struct FContextInfoLayout
{
	FContextInfoLayout(const FRuntimeContextData& Context)
		: PropertySize(sizeof(Context))
		, BytecodeSize(Context.NumBytecodeBytes)
		, ConstRemapSize(Context.NumConstsRemapped * sizeof(uint16))
		, InputRemapSize(Context.NumInputsRemapped * sizeof(uint16))
		, InputDataSetOffsetsSize(Context.NumInputDataSets * 8 * sizeof(uint16))
		, OutputRemapDataSetIdxSize(Context.NumOutputsRemapped * sizeof(uint8))
		, OutputRemapDataTypeSize(Context.NumOutputsRemapped * sizeof(uint16))
		, OutputRemapDstSize(Context.NumOutputsRemapped * sizeof(uint16))
		, ExtFnSize(Context.NumExtFns * sizeof(FVectorVMExtFunctionData))
		, PropertyOffset(0)
		, BytecodeOffset(Align(PropertyOffset + PropertySize, 16))
		, ConstRemapOffset(Align(BytecodeOffset + BytecodeSize, 16))
		, InputRemapOffset(Align(ConstRemapOffset + ConstRemapSize, 16))
		, InputDataSetOffsetsOffset(Align(InputRemapOffset + InputRemapSize, 16))
		, OutputRemapDataSetIdxOffset(Align(InputDataSetOffsetsOffset + InputDataSetOffsetsSize, 16))
		, OutputRemapDataTypeOffset(Align(OutputRemapDataSetIdxOffset + OutputRemapDataSetIdxSize, 16))
		, OutputRemapDstOffset(Align(OutputRemapDataTypeOffset + OutputRemapDataTypeSize, 16))
		, ExtFnOffset(Align(OutputRemapDstOffset + OutputRemapDstSize, 16))
		, TotalSize(Align(ExtFnOffset + ExtFnSize, 16))
	{
	}

	const uint32 PropertySize;
	const uint32 BytecodeSize;
	const uint32 ConstRemapSize;
	const uint32 InputRemapSize;
	const uint32 InputDataSetOffsetsSize;
	const uint32 OutputRemapDataSetIdxSize;
	const uint32 OutputRemapDataTypeSize;
	const uint32 OutputRemapDstSize;
	const uint32 ExtFnSize;

	const size_t PropertyOffset;
	const size_t BytecodeOffset;
	const size_t ConstRemapOffset;
	const size_t InputRemapOffset;
	const size_t InputDataSetOffsetsOffset;
	const size_t OutputRemapDataSetIdxOffset;
	const size_t OutputRemapDataTypeOffset;
	const size_t OutputRemapDstOffset;
	const size_t ExtFnOffset;
	const size_t TotalSize;
};

#if WITH_EDITORONLY_DATA
/** Source tables for WriteContextData, which checks that each holds at least as many bytes as the matching FContextInfoLayout size. */
struct FContextTables
{
	FMemoryView Bytecode;
	FMemoryView ConstRemap;
	FMemoryView InputRemapTable;
	FMemoryView InputDataSetOffsets;
	FMemoryView OutputRemapDataSetIdx;
	FMemoryView OutputRemapDataType;
	FMemoryView OutputRemapDst;
	TConstArrayView<FVectorVMExtFunctionData> ExtFnTable;
};

static void WriteContextData(FRuntimeContextData& RuntimeData, const FContextTables& Tables, TArray<uint8>& ContextData)
{
	FContextInfoLayout Layout(RuntimeData);

	ContextData.SetNumZeroed(Layout.TotalSize);
	uint8* BufferData = ContextData.GetData();

	FMemoryWriter Ar(ContextData);
	Ar << RuntimeData;

	auto CopyTable = [BufferData](size_t Offset, FMemoryView Source, uint32 NumBytes)
	{
		check(Source.GetSize() >= NumBytes);
		if (NumBytes > 0)
		{
			FMemory::Memcpy(BufferData + Offset, Source.GetData(), NumBytes);
		}
	};
	CopyTable(Layout.BytecodeOffset, Tables.Bytecode, Layout.BytecodeSize);
	CopyTable(Layout.ConstRemapOffset, Tables.ConstRemap, Layout.ConstRemapSize);
	CopyTable(Layout.InputRemapOffset, Tables.InputRemapTable, Layout.InputRemapSize);
	CopyTable(Layout.InputDataSetOffsetsOffset, Tables.InputDataSetOffsets, Layout.InputDataSetOffsetsSize);
	CopyTable(Layout.OutputRemapDataSetIdxOffset, Tables.OutputRemapDataSetIdx, Layout.OutputRemapDataSetIdxSize);
	CopyTable(Layout.OutputRemapDataTypeOffset, Tables.OutputRemapDataType, Layout.OutputRemapDataTypeSize);
	CopyTable(Layout.OutputRemapDstOffset, Tables.OutputRemapDst, Layout.OutputRemapDstSize);
	CopyTable(Layout.ExtFnOffset, MakeMemoryView(Tables.ExtFnTable), Layout.ExtFnSize);

	// external function pointers
	FVectorVMExtFunctionData* ExtFunctionTable = reinterpret_cast<FVectorVMExtFunctionData*>(BufferData + Layout.ExtFnOffset);
	for (uint32 ExtFunctionIt = 0; ExtFunctionIt < RuntimeData.NumExtFns; ++ExtFunctionIt)
	{
		ExtFunctionTable[ExtFunctionIt].Function = nullptr;
	}
}

void FreezeOptimizerContext(const Optimizer::FVectorVMOptimizerContext& Context, TArray<uint8>& ContextData)
{
	FRuntimeContextData RuntimeData(Context);

	// The optimizer context holds bare pointers sized by the same counts the header carries.
	const FContextInfoLayout Layout(RuntimeData);
	FContextTables Tables;
	Tables.Bytecode = FMemoryView(Context.OutputBytecode, Layout.BytecodeSize);
	Tables.ConstRemap = FMemoryView(Context.ConstRemap[1], Layout.ConstRemapSize);
	Tables.InputRemapTable = FMemoryView(Context.InputRemapTable, Layout.InputRemapSize);
	Tables.InputDataSetOffsets = FMemoryView(Context.InputDataSetOffsets, Layout.InputDataSetOffsetsSize);
	Tables.OutputRemapDataSetIdx = FMemoryView(Context.OutputRemapDataSetIdx, Layout.OutputRemapDataSetIdxSize);
	Tables.OutputRemapDataType = FMemoryView(Context.OutputRemapDataType, Layout.OutputRemapDataTypeSize);
	Tables.OutputRemapDst = FMemoryView(Context.OutputRemapDst, Layout.OutputRemapDstSize);
	Tables.ExtFnTable = MakeArrayView(Context.ExtFnTable, static_cast<int32>(RuntimeData.NumExtFns));
	WriteContextData(RuntimeData, Tables, ContextData);

	// Self-check: AllocVectorVMState rejects data that fails verification, so report it where the data is produced.
	FString VerifyError;
	if (!VerifyContextData(ContextData, &VerifyError))
	{
		UE_LOGF(LogVectorVMBridge, Warning, "Optimized VectorVM script '%s' fails verification and will not run: %ls", Context.Init.ScriptName ? Context.Init.ScriptName : "", *VerifyError);
	}
}

bool FreezeOptimizedProgram(FVectorVMOptimizedProgram&& Program, TConstArrayView<FVectorVMExtFunctionData> ExtFnTable, uint64 HashId, TArray<uint8>& ContextData, FString* OutError)
{
	const bool bFrozen = FreezeOptimizedProgram(AsConst(Program), ExtFnTable, HashId, ContextData, OutError);
	Program = FVectorVMOptimizedProgram();
	return bFrozen;
}

bool FreezeOptimizedProgram(const FVectorVMOptimizedProgram& Program, TConstArrayView<FVectorVMExtFunctionData> ExtFnTable, uint64 HashId, TArray<uint8>& ContextData, FString* OutError)
{
	ContextData.Reset();

	auto Fail = [&ContextData, OutError](FString&& Message)
	{
		ContextData.Reset();
		if (OutError)
		{
			*OutError = MoveTemp(Message);
		}
		return false;
	};

	if (Program.IsEmpty())
	{
		return Fail(TEXT("the program has no bytecode"));
	}
	if (ExtFnTable.Num() != Program.ExtFnNumInputs.Num() || ExtFnTable.Num() != Program.ExtFnNumOutputs.Num())
	{
		return Fail(FString::Printf(TEXT("the program was built for %d external functions, the caller passed %d"), Program.ExtFnNumInputs.Num(), ExtFnTable.Num()));
	}
	for (int32 FnIdx = 0; FnIdx < ExtFnTable.Num(); ++FnIdx)
	{
		if (ExtFnTable[FnIdx].NumInputs != Program.ExtFnNumInputs[FnIdx] || ExtFnTable[FnIdx].NumOutputs != Program.ExtFnNumOutputs[FnIdx])
		{
			return Fail(FString::Printf(TEXT("external function %d has %d inputs and %d outputs, the program was built for %d and %d"),
				FnIdx, ExtFnTable[FnIdx].NumInputs, ExtFnTable[FnIdx].NumOutputs, Program.ExtFnNumInputs[FnIdx], Program.ExtFnNumOutputs[FnIdx]));
		}
	}
	const int32 NumOutputsRemapped = Program.OutputRemapDst.Num();
	if (Program.InputDataSetOffsets.Num() % 8 != 0
		|| Program.OutputRemapDataSetIdx.Num() != NumOutputsRemapped
		|| Program.OutputRemapDataType.Num() != NumOutputsRemapped)
	{
		return Fail(TEXT("the program's table sizes are inconsistent"));
	}
	if (Program.ConstRemap.Num() > MAX_uint16 || Program.InputRemapTable.Num() > MAX_uint16 || Program.InputDataSetOffsets.Num() / 8 > MAX_uint16 || NumOutputsRemapped > MAX_uint16)
	{
		return Fail(TEXT("the program's tables exceed the 16-bit counts of the context data"));
	}

	FRuntimeContextData RuntimeData;
	RuntimeData.NumBytecodeBytes = static_cast<uint32>(Program.Bytecode.Num());
	RuntimeData.MaxOutputDataSet = Program.MaxOutputDataSet;
	RuntimeData.NumConstsAlloced = Program.NumConstsAlloced;
	RuntimeData.NumTempRegisters = Program.NumTempRegisters;
	RuntimeData.NumConstsRemapped = static_cast<uint16>(Program.ConstRemap.Num());
	RuntimeData.NumInputsRemapped = static_cast<uint16>(Program.InputRemapTable.Num());
	RuntimeData.NumNoAdvanceInputs = Program.NumNoAdvanceInputs;
	RuntimeData.NumInputDataSets = static_cast<uint16>(Program.InputDataSetOffsets.Num() / 8);
	RuntimeData.NumOutputsRemapped = static_cast<uint16>(NumOutputsRemapped);
	RuntimeData.NumOutputInstructions = Program.NumOutputInstructions;
	RuntimeData.NumExtFns = static_cast<uint32>(ExtFnTable.Num());
	RuntimeData.MaxExtFnRegisters = Program.MaxExtFnRegisters;
	RuntimeData.NumDummyRegsReq = Program.NumDummyRegsReq;
	RuntimeData.MaxExtFnUsed = Program.MaxExtFnUsed;
	RuntimeData.Flags = Program.Flags;
	RuntimeData.HashId = HashId;

	FContextTables Tables;
	Tables.Bytecode = MakeMemoryView(Program.Bytecode);
	Tables.ConstRemap = MakeMemoryView(Program.ConstRemap);
	Tables.InputRemapTable = MakeMemoryView(Program.InputRemapTable);
	Tables.InputDataSetOffsets = MakeMemoryView(Program.InputDataSetOffsets);
	Tables.OutputRemapDataSetIdx = MakeMemoryView(Program.OutputRemapDataSetIdx);
	Tables.OutputRemapDataType = MakeMemoryView(Program.OutputRemapDataType);
	Tables.OutputRemapDst = MakeMemoryView(Program.OutputRemapDst);
	Tables.ExtFnTable = ExtFnTable;
	WriteContextData(RuntimeData, Tables, ContextData);

	FString VerifyError;
	if (!VerifyContextData(ContextData, &VerifyError))
	{
		return Fail(FString::Printf(TEXT("the frozen program fails verification: %s"), *VerifyError));
	}
	return true;
}
#endif // WITH_EDITORONLY_DATA

namespace VerifierPrivate
{
	constexpr uint8 GOpNumInputs[] =
	{
#define VVM_OP_XM(OpCode, Cat, NumInputs, ...) NumInputs,
		VVM_OP_XM_LIST
#undef VVM_OP_XM
	};

	constexpr uint8 GOpNumOutputs[] =
	{
#define VVM_OP_XM(OpCode, Cat, NumInputs, NumOutputs, ...) NumOutputs,
		VVM_OP_XM_LIST
#undef VVM_OP_XM
	};

	constexpr int32 GNumOpCodes = UE_ARRAY_COUNT(GOpNumInputs);
	static_assert(UE_ARRAY_COUNT(VVM_OP_CATEGORIES) == GNumOpCodes);

	FORCEINLINE uint16 ReadU16(const uint8* Ptr)
	{
		// The runtime reads operands as native uint16; every platform the VM runs on is little endian.
		return static_cast<uint16>(Ptr[0] | (Ptr[1] << 8));
	}

	/**
	 * Register operands of an Op-category instruction in the optimized encoding, or false for ops that are never written
	 * there. The op table's operand counts drive the dispatch for typed ops; the ops that decode their own operands are
	 * listed explicitly with the counts their runtime functions read.
	 */
	bool GetOpOperandCounts(EVectorVMOp Op, int32& OutNumInputs, int32& OutNumOutputs)
	{
		switch (Op)
		{
		case EVectorVMOp::exec_index:
		case EVectorVMOp::exec_indexf:
			OutNumInputs = 0;
			OutNumOutputs = 1;
			return true;
		case EVectorVMOp::fasi:
		case EVectorVMOp::iasf:
			// The optimizer removes these casts; their runtime functions read no operands, so a written one would misdecode.
			return false;
		default:
			OutNumInputs = GOpNumInputs[static_cast<int32>(Op)];
			OutNumOutputs = GOpNumOutputs[static_cast<int32>(Op)];
			return OutNumInputs + OutNumOutputs > 0;
		}
	}
} // namespace VerifierPrivate

bool VerifyContextData(TConstArrayView<uint8> ContextData, FString* OutError)
{
	using namespace VerifierPrivate;

	auto Fail = [OutError](FString&& Message)
	{
		if (OutError)
		{
			*OutError = MoveTemp(Message);
		}
		return false;
	};

	if (ContextData.IsEmpty())
	{
		return Fail(TEXT("no context data"));
	}

	FRuntimeContextData Header;
	{
		FMemoryReaderView Ar(ContextData);
		Ar << Header;
		if (Ar.IsError())
		{
			return Fail(TEXT("the context data is shorter than its header"));
		}
	}

	// Registers and function indices are 16 bits, so no real table is longer; the bound also keeps the table sizes in the
	// layout from wrapping.
	constexpr uint32 MaxTableEntries = 0x10000;
	if (Header.NumConstsRemapped > MaxTableEntries || Header.NumInputsRemapped > MaxTableEntries || Header.NumInputDataSets > MaxTableEntries
		|| Header.NumOutputsRemapped > MaxTableEntries || Header.NumExtFns > MaxTableEntries || Header.MaxExtFnRegisters > MaxTableEntries)
	{
		return Fail(TEXT("a table count is larger than 16-bit registers can address"));
	}
	// The runtime sizes per-batch register storage from these counts.
	if (Header.NumTempRegisters > MaxTableEntries)
	{
		return Fail(FString::Printf(TEXT("%u temp registers, more than 16-bit registers can address"), Header.NumTempRegisters));
	}
	if (Header.NumDummyRegsReq > Header.MaxExtFnRegisters)
	{
		// Dummy registers stand in for unused external function operands, of which a call has at most MaxExtFnRegisters.
		return Fail(FString::Printf(TEXT("%u dummy registers but external function calls have at most %u operands"), Header.NumDummyRegsReq, Header.MaxExtFnRegisters));
	}

	const FContextInfoLayout Layout(Header);
	if (Layout.TotalSize > static_cast<size_t>(ContextData.Num()))
	{
		return Fail(FString::Printf(TEXT("the tables need %llu bytes, the context data has %d"), static_cast<uint64>(Layout.TotalSize), ContextData.Num()));
	}

	const uint8* Buffer = ContextData.GetData();
	const uint8* Bytecode = Buffer + Layout.BytecodeOffset;
	const uint16* ConstRemapTable = reinterpret_cast<const uint16*>(Buffer + Layout.ConstRemapOffset);
	const uint16* InputRemapTable = reinterpret_cast<const uint16*>(Buffer + Layout.InputRemapOffset);
	const uint16* InputDataSetOffsets = reinterpret_cast<const uint16*>(Buffer + Layout.InputDataSetOffsetsOffset);
	const uint8* OutputRemapDataSetIdx = Buffer + Layout.OutputRemapDataSetIdxOffset;
	const uint16* OutputRemapDataType = reinterpret_cast<const uint16*>(Buffer + Layout.OutputRemapDataTypeOffset);
	const uint16* OutputRemapDst = reinterpret_cast<const uint16*>(Buffer + Layout.OutputRemapDstOffset);
	const FVectorVMExtFunctionData* ExtFnTable = reinterpret_cast<const FVectorVMExtFunctionData*>(Buffer + Layout.ExtFnOffset);

	// --- counts and tables -------------------------------------------------------------------------------------------

	if (Header.NumBytecodeBytes == 0)
	{
		return Fail(TEXT("the program has no bytecode"));
	}
	if (Header.MaxExtFnUsed < -1 || Header.MaxExtFnUsed >= static_cast<int32>(MaxTableEntries))
	{
		return Fail(FString::Printf(TEXT("the highest external function used is %d"), Header.MaxExtFnUsed));
	}
	for (uint32 FnIdx = 0; FnIdx < Header.NumExtFns; ++FnIdx)
	{
		if (ExtFnTable[FnIdx].NumInputs < 0 || ExtFnTable[FnIdx].NumOutputs < 0)
		{
			return Fail(FString::Printf(TEXT("external function %u has a negative operand count"), FnIdx));
		}
	}
	if (Header.MaxOutputDataSet > 0xFF)
	{
		return Fail(FString::Printf(TEXT("%u output data sets do not fit the one-byte data set index"), Header.MaxOutputDataSet));
	}
	if (Header.NumOutputInstructions > Header.NumOutputsRemapped)
	{
		// The runtime sets up NumOutputInstructions output buffers from the remap tables, which hold NumOutputsRemapped entries.
		return Fail(FString::Printf(TEXT("%u output buffers but only %u output remap entries"), Header.NumOutputInstructions, Header.NumOutputsRemapped));
	}
	for (uint32 OutputIdx = 0; OutputIdx < Header.NumOutputInstructions; ++OutputIdx)
	{
		if (OutputRemapDataType[OutputIdx] > 2)
		{
			return Fail(FString::Printf(TEXT("output %u has data type %u"), OutputIdx, OutputRemapDataType[OutputIdx]));
		}
		if (OutputRemapDataSetIdx[OutputIdx] >= Header.MaxOutputDataSet)
		{
			return Fail(FString::Printf(TEXT("output %u writes data set %u, but there are %u output data sets"), OutputIdx, OutputRemapDataSetIdx[OutputIdx], Header.MaxOutputDataSet));
		}
	}
	if (Header.NumConstsRemapped > Header.NumConstsAlloced)
	{
		return Fail(FString::Printf(TEXT("%u constants remapped but only %u allocated"), Header.NumConstsRemapped, Header.NumConstsAlloced));
	}
	for (uint32 ConstIdx = 0; ConstIdx < Header.NumConstsRemapped; ++ConstIdx)
	{
		// The runtime looks each remapped constant up in the constant tables, which hold the NumConstsAlloced entries the
		// compiler laid out.
		if (ConstRemapTable[ConstIdx] >= Header.NumConstsAlloced)
		{
			return Fail(FString::Printf(TEXT("constant %u reads constant table entry %u, but %u are allocated"), ConstIdx, ConstRemapTable[ConstIdx], Header.NumConstsAlloced));
		}
	}
	if (Header.NumInputDataSets > 0x100)
	{
		return Fail(FString::Printf(TEXT("%u input data sets do not fit the one-byte data set index"), Header.NumInputDataSets));
	}
	// Inputs that advance per instance and hold halves point at 16-bit data, which only the half-aware ops can read.
	TBitArray<> HalfInputs(false, Header.NumInputsRemapped);
	// No-advance inputs are copied into the constant buffer and hold one value for all instances.
	TBitArray<> NoAdvanceInputs(false, Header.NumInputsRemapped);
	{
		// Each data set's eight offsets: float, int, half, no-advance float, int, half, end, no-advance count. The runtime
		// walks the data sets in order and maps one input per remap entry, so the ranges must tile the remap table.
		uint32 Expected = 0;
		uint32 NumNoAdvance = 0;
		for (uint32 DataSetIdx = 0; DataSetIdx < Header.NumInputDataSets; ++DataSetIdx)
		{
			const uint16* Offsets = InputDataSetOffsets + DataSetIdx * 8;
			if (Offsets[0] != Expected)
			{
				return Fail(FString::Printf(TEXT("input data set %u starts at remap entry %u, expected %u"), DataSetIdx, Offsets[0], Expected));
			}
			for (int32 TypeIdx = 0; TypeIdx < 6; ++TypeIdx)
			{
				if (Offsets[TypeIdx + 1] < Offsets[TypeIdx])
				{
					return Fail(FString::Printf(TEXT("input data set %u has decreasing offsets"), DataSetIdx));
				}
			}
			if (Offsets[7] != Offsets[6] - Offsets[3])
			{
				return Fail(FString::Printf(TEXT("input data set %u counts %u no-advance inputs, its offsets give %u"), DataSetIdx, Offsets[7], Offsets[6] - Offsets[3]));
			}
			if (Offsets[6] > Header.NumInputsRemapped)
			{
				return Fail(FString::Printf(TEXT("input data set %u ends at remap entry %u, there are %u"), DataSetIdx, Offsets[6], Header.NumInputsRemapped));
			}
			HalfInputs.SetRange(Offsets[2], Offsets[3] - Offsets[2], true);
			NoAdvanceInputs.SetRange(Offsets[3], Offsets[6] - Offsets[3], true);
			Expected = Offsets[6];
			NumNoAdvance += Offsets[7];
		}
		if (Expected != Header.NumInputsRemapped)
		{
			return Fail(FString::Printf(TEXT("the input data sets cover %u remap entries, there are %u"), Expected, Header.NumInputsRemapped));
		}
		if (NumNoAdvance > Header.NumNoAdvanceInputs)
		{
			// No-advance inputs are copied into the constant buffer, which has room for NumNoAdvanceInputs of them.
			return Fail(FString::Printf(TEXT("%u no-advance inputs but room for %u"), NumNoAdvance, Header.NumNoAdvanceInputs));
		}
	}
	for (uint32 InputIdx = 0; InputIdx < Header.NumInputsRemapped; ++InputIdx)
	{
		// The runtime keeps two flag bits above the input register index.
		if (InputRemapTable[InputIdx] >= 0x4000)
		{
			return Fail(FString::Printf(TEXT("input %u reads register %u, which collides with the input flag bits"), InputIdx, InputRemapTable[InputIdx]));
		}
	}

	// --- bytecode ------------------------------------------------------------------------------------------------------

	// Register table: [temps][constants][inputs][input chunk bases][outputs]. Instructions never address the chunk bases.
	const uint32 NumTemps = Header.NumTempRegisters;
	const uint32 InputEnd = NumTemps + Header.NumConstsRemapped + Header.NumInputsRemapped;
	const uint32 OutputBase = InputEnd + Header.NumInputsRemapped;
	const uint32 NumRegisters = OutputBase + Header.NumOutputInstructions;
	const uint32 InputBase = NumTemps + Header.NumConstsRemapped;
	// An output register with no destination has a null pointer at run time.
	auto IsOutput = [=](uint16 Reg)
	{
		return Reg >= OutputBase && Reg < NumRegisters && OutputRemapDst[Reg - OutputBase] != 0xFFFF;
	};
	constexpr uint16 HalfOutputDataType = 2;
	auto IsHalfOutput = [=](uint16 Reg)
	{
		return OutputRemapDataType[Reg - OutputBase] == HalfOutputDataType;
	};
	// Ordinary ops write 32 bits per instance, which a half output buffer cannot hold.
	auto IsWritable = [=](uint16 Reg)
	{
		return Reg < NumTemps || (IsOutput(Reg) && !IsHalfOutput(Reg));
	};
	// What a half-aware op may read. A 32-bit value read as halves gives wrong results but stays within its buffer.
	auto IsReadable = [=](uint16 Reg)
	{
		return Reg < InputEnd || IsWritable(Reg);
	};
	// What every other op may read: not a half input that advances per instance.
	auto IsReadable32 = [=, &HalfInputs](uint16 Reg)
	{
		return IsReadable(Reg) && !(Reg >= InputBase && Reg < InputEnd && HalfInputs[Reg - InputBase]);
	};
	// Holds a value per instance. Some ops read every instance without checking whether the register advances, which
	// for a constant or a no-advance input would read past its one register.
	auto HoldsValuePerInstance = [=, &NoAdvanceInputs](uint16 Reg)
	{
		if (Reg >= InputBase && Reg < InputEnd)
		{
			return !NoAdvanceInputs[Reg - InputBase];
		}
		return Reg < NumTemps || IsOutput(Reg);
	};

	const uint32 NumBytes = Header.NumBytecodeBytes;
	// Outputs read the mask acquireindex writes for their data set, so an acquireindex of the data set must come first.
	TBitArray<> AcquiredDataSets(false, Header.MaxOutputDataSet);
	uint32 Pos = 0;
	for (;;)
	{
		if (Pos >= NumBytes)
		{
			return Fail(TEXT("the bytecode ends without a done op"));
		}
		const uint32 OpPos = Pos;
		const uint8 OpByte = Bytecode[Pos];
		if (OpByte >= GNumOpCodes)
		{
			return Fail(FString::Printf(TEXT("byte %u: unknown opcode %u"), OpPos, OpByte));
		}
		const EVectorVMOp Op = static_cast<EVectorVMOp>(OpByte);
		auto Need = [&](uint32 NumOperandBytes)
		{
			return OpPos + 1 + NumOperandBytes <= NumBytes;
		};
		auto Truncated = [&]()
		{
			return Fail(FString::Printf(TEXT("byte %u: opcode %u runs past the end of the bytecode"), OpPos, OpByte));
		};
		auto BadRegister = [&](int32 OperandIdx, uint16 Reg, const TCHAR* What)
		{
			return Fail(FString::Printf(TEXT("byte %u: opcode %u operand %d is register %u, which is not %s (%u registers)"), OpPos, OpByte, OperandIdx, Reg, What, NumRegisters));
		};

		switch (VVM_OP_CATEGORIES[OpByte])
		{
		case EVectorVMOpCategory::Other:
		{
			if (Op != EVectorVMOp::done)
			{
				return Fail(FString::Printf(TEXT("byte %u: opcode %u is never written to optimized bytecode"), OpPos, OpByte));
			}
			// The exec loop can read up to six bytes past an opcode, so the program ends with eight done ops.
			if (OpPos + 8 > NumBytes)
			{
				return Fail(FString::Printf(TEXT("byte %u: the final done op is not followed by seven more bytes"), OpPos));
			}
			return true;
		}

		case EVectorVMOpCategory::Op:
		{
			int32 NumInputs = 0;
			int32 NumOutputs = 0;
			if (!GetOpOperandCounts(Op, NumInputs, NumOutputs))
			{
				return Fail(FString::Printf(TEXT("byte %u: opcode %u is never written to optimized bytecode"), OpPos, OpByte));
			}
			const uint32 NumOperands = static_cast<uint32>(NumInputs + NumOutputs);
			if (!Need(2 * NumOperands))
			{
				return Truncated();
			}
			for (uint32 OperandIdx = 0; OperandIdx < NumOperands; ++OperandIdx)
			{
				const uint16 Reg = ReadU16(Bytecode + OpPos + 1 + 2 * OperandIdx);
				if (OperandIdx < static_cast<uint32>(NumInputs))
				{
					const bool bReadsHalves = Op == EVectorVMOp::half_to_float;
					if (bReadsHalves ? !IsReadable(Reg) : !IsReadable32(Reg))
					{
						return BadRegister(OperandIdx, Reg, bReadsHalves ? TEXT("readable") : TEXT("readable as 32-bit values"));
					}
				}
				else if (!IsWritable(Reg))
				{
					return BadRegister(OperandIdx, Reg, TEXT("a temp or output register"));
				}
			}
			Pos = OpPos + 1 + 2 * NumOperands;
			break;
		}

		case EVectorVMOpCategory::Output:
		{
			// count(1) data set(1) sources(2 * count) destinations(2 * count)
			if (!Need(2))
			{
				return Truncated();
			}
			const uint32 NumOutputs = Bytecode[OpPos + 1];
			const uint32 DataSetIdx = Bytecode[OpPos + 2];
			if (NumOutputs == 0)
			{
				return Fail(FString::Printf(TEXT("byte %u: output op with no outputs"), OpPos));
			}
			if (DataSetIdx >= Header.MaxOutputDataSet)
			{
				return Fail(FString::Printf(TEXT("byte %u: output op writes data set %u, but there are %u output data sets"), OpPos, DataSetIdx, Header.MaxOutputDataSet));
			}
			if (!AcquiredDataSets[DataSetIdx])
			{
				return Fail(FString::Printf(TEXT("byte %u: output op for data set %u before any acquireindex of it"), OpPos, DataSetIdx));
			}
			if (!Need(2 + 4 * NumOutputs))
			{
				return Truncated();
			}
			const bool bReadsHalves = Op == EVectorVMOp::outputdata_float_from_half || Op == EVectorVMOp::outputdata_half_from_half;
			// The remap data type selects the data set's float, int or half buffers.
			const uint16 DstDataType = Op == EVectorVMOp::outputdata_int32 ? 1 : (Op == EVectorVMOp::outputdata_half || Op == EVectorVMOp::outputdata_half_from_half ? HalfOutputDataType : 0);
			for (uint32 OutputIdx = 0; OutputIdx < NumOutputs; ++OutputIdx)
			{
				const uint16 Src = ReadU16(Bytecode + OpPos + 3 + 2 * OutputIdx);
				const uint16 Dst = ReadU16(Bytecode + OpPos + 3 + 2 * (NumOutputs + OutputIdx));
				if (bReadsHalves ? !IsReadable(Src) : !IsReadable32(Src))
				{
					return BadRegister(OutputIdx, Src, bReadsHalves ? TEXT("readable") : TEXT("readable as 32-bit values"));
				}
				if (bReadsHalves && !HoldsValuePerInstance(Src))
				{
					return BadRegister(OutputIdx, Src, TEXT("a register with a value per instance"));
				}
				// The op writes 16 or 32 bits per instance into a buffer set up for the destination's remap data type.
				if (!IsOutput(Dst) || OutputRemapDataType[Dst - OutputBase] != DstDataType)
				{
					return BadRegister(NumOutputs + OutputIdx, Dst, DstDataType == HalfOutputDataType ? TEXT("a half output register") : (DstDataType == 1 ? TEXT("an int output register") : TEXT("a float output register")));
				}
			}
			Pos = OpPos + 3 + 4 * NumOutputs;
			break;
		}

		case EVectorVMOpCategory::IndexGen:
		{
			// acquireindex: keep flag register(2) data set(1)
			if (!Need(3))
			{
				return Truncated();
			}
			const uint16 Reg = ReadU16(Bytecode + OpPos + 1);
			const uint32 DataSetIdx = Bytecode[OpPos + 3];
			if (!IsReadable32(Reg))
			{
				return BadRegister(0, Reg, TEXT("readable as 32-bit values"));
			}
			if (DataSetIdx >= Header.MaxOutputDataSet)
			{
				return Fail(FString::Printf(TEXT("byte %u: acquireindex for data set %u, but there are %u output data sets"), OpPos, DataSetIdx, Header.MaxOutputDataSet));
			}
			AcquiredDataSets[DataSetIdx] = true;
			Pos = OpPos + 4;
			break;
		}

		case EVectorVMOpCategory::ExtFnCall:
		{
			// function index(2) registers(2 * (inputs + outputs)); 0xFFFF is an unused operand backed by a dummy register
			if (!Need(2))
			{
				return Truncated();
			}
			const uint32 FnIdx = ReadU16(Bytecode + OpPos + 1);
			if (FnIdx >= Header.NumExtFns)
			{
				return Fail(FString::Printf(TEXT("byte %u: calls external function %u of %u"), OpPos, FnIdx, Header.NumExtFns));
			}
			const uint32 NumInputs = static_cast<uint32>(ExtFnTable[FnIdx].NumInputs);
			const uint64 TotalOperands = static_cast<uint64>(NumInputs) + static_cast<uint64>(ExtFnTable[FnIdx].NumOutputs);
			if (TotalOperands > Header.MaxExtFnRegisters)
			{
				return Fail(FString::Printf(TEXT("byte %u: external function %u has %llu operands, the decode buffer holds %u"), OpPos, FnIdx, TotalOperands, Header.MaxExtFnRegisters));
			}
			const uint32 NumOperands = static_cast<uint32>(TotalOperands);
			if (!Need(2 + 2 * NumOperands))
			{
				return Truncated();
			}
			uint32 NumDummies = 0;
			for (uint32 OperandIdx = 0; OperandIdx < NumOperands; ++OperandIdx)
			{
				const uint16 Reg = ReadU16(Bytecode + OpPos + 3 + 2 * OperandIdx);
				if (Reg == 0xFFFF)
				{
					++NumDummies;
				}
				else if (OperandIdx < NumInputs ? !IsReadable32(Reg) : !IsWritable(Reg))
				{
					return BadRegister(OperandIdx, Reg, OperandIdx < NumInputs ? TEXT("readable as 32-bit values") : TEXT("a temp or output register"));
				}
			}
			if (NumDummies > Header.NumDummyRegsReq)
			{
				return Fail(FString::Printf(TEXT("byte %u: %u unused external function operands, room for %u"), OpPos, NumDummies, Header.NumDummyRegsReq));
			}
			Pos = OpPos + 3 + 2 * NumOperands;
			break;
		}

		case EVectorVMOpCategory::RWBuffer:
		{
			// update_id / acquire_id: register(2) register(2) data set(1)
			if (!Need(5))
			{
				return Truncated();
			}
			const uint16 Reg0 = ReadU16(Bytecode + OpPos + 1);
			const uint16 Reg1 = ReadU16(Bytecode + OpPos + 3);
			const uint32 DataSetIdx = Bytecode[OpPos + 5];
			if (Op == EVectorVMOp::update_id)
			{
				// Persistent ID indices, read for every instance.
				if (!IsReadable32(Reg0) || !HoldsValuePerInstance(Reg0))
				{
					return BadRegister(0, Reg0, TEXT("readable as 32-bit values with a value per instance"));
				}
				// The runtime never reads the second operand, the acquireindex result.
				if (!IsReadable32(Reg1))
				{
					return BadRegister(1, Reg1, TEXT("readable as 32-bit values"));
				}
				// update_id reads the data set's kept-instance mask and output count, which exist per output data set.
				if (DataSetIdx >= Header.MaxOutputDataSet)
				{
					return Fail(FString::Printf(TEXT("byte %u: update_id for data set %u, but there are %u output data sets"), OpPos, DataSetIdx, Header.MaxOutputDataSet));
				}
				if (!AcquiredDataSets[DataSetIdx])
				{
					return Fail(FString::Printf(TEXT("byte %u: update_id for data set %u before any acquireindex of it"), OpPos, DataSetIdx));
				}
			}
			else
			{
				if (!IsWritable(Reg0))
				{
					return BadRegister(0, Reg0, TEXT("a temp or output register"));
				}
				if (!IsWritable(Reg1))
				{
					return BadRegister(1, Reg1, TEXT("a temp or output register"));
				}
			}
			Pos = OpPos + 6;
			break;
		}

		default:
			// Input and stat ops are dropped by the optimizer and would decode as no-ops with stray operand bytes.
			return Fail(FString::Printf(TEXT("byte %u: opcode %u is never written to optimized bytecode"), OpPos, OpByte));
		}
	}
}

void ThawRuntimeContext(TConstArrayView<uint8> ContextData, Runtime::FVectorVMRuntimeContext& Context)
{
	FMemory::Memzero(Context);

	FRuntimeContextData RuntimeData(ContextData);

	FContextInfoLayout Layout(RuntimeData);

	RuntimeData.CopyToContext(Context);
	const uint8* BufferData = ContextData.GetData();
	Context.OutputBytecode = const_cast<uint8*>(reinterpret_cast<const uint8*>(BufferData + Layout.BytecodeOffset));
	Context.ConstRemap[1] = const_cast<uint16*>(reinterpret_cast<const uint16*>(BufferData + Layout.ConstRemapOffset));
	Context.InputRemapTable = const_cast<uint16*>(reinterpret_cast<const uint16*>(BufferData + Layout.InputRemapOffset));
	Context.InputDataSetOffsets = const_cast<uint16*>(reinterpret_cast<const uint16*>(BufferData + Layout.InputDataSetOffsetsOffset));
	Context.OutputRemapDataSetIdx = const_cast<uint8*>(reinterpret_cast<const uint8*>(BufferData + Layout.OutputRemapDataSetIdxOffset));
	Context.OutputRemapDataType = const_cast<uint16*>(reinterpret_cast<const uint16*>(BufferData + Layout.OutputRemapDataTypeOffset));
	Context.OutputRemapDst = const_cast<uint16*>(reinterpret_cast<const uint16*>(BufferData + Layout.OutputRemapDstOffset));
	Context.ExtFnTable = const_cast<FVectorVMExtFunctionData*>(reinterpret_cast<const FVectorVMExtFunctionData*>(BufferData + Layout.ExtFnOffset));
}

} // VectorVM::Bridge