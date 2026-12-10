// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VectorVMExecHarness.h"

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Math/Float16.h"
#include "Math/RandomStream.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeExit.h"
#include "Misc/StringBuilder.h"
#include "ShaderFormatVectorVM.h"
#include "Templates/TypeHash.h"
#include "Templates/UniquePtr.h"
#include "VectorVM.h"
#include "VectorVMBridge.h"
#include "VectorVMOptimizedProgram.h"
#include "VectorVMOptimizer.h"
#include "VectorVMRuntime.h"

// Private VectorVM header (its folder is added to the include path by the Build.cs): the optimizer context's remap tables
// are the only record of which data set registers a script reads and writes.
#include "VectorVMEditor.h"

namespace VectorVMExecHarnessPrivate
{

constexpr int32 NumRegisterTypes = 3; // float, int, half: the VM's register type order in FDataSetMeta
constexpr uint32 UnwrittenSentinel = 0xCDCDCDCDu;
// The VM loads and stores whole 4-wide vectors, so the last partial vector touches up to 3 elements past the instance count.
constexpr int32 BufferPaddingElements = 8;

static const TCHAR* const RegisterTypeNames[NumRegisterTypes] = { TEXT("float"), TEXT("int"), TEXT("half") };

static int32 GetTypeStride(int32 Type)
{
	return Type == 2 ? 2 : 4;
}

static uint32 MakeChannelKey(int32 DataSet, int32 Type, int32 Register)
{
	return ((uint32)DataSet << 24) | ((uint32)Type << 16) | (uint32)Register;
}

static void SplitChannelKey(uint32 Key, int32& OutDataSet, int32& OutType, int32& OutRegister)
{
	OutDataSet = (int32)(Key >> 24);
	OutType = (int32)((Key >> 16) & 0xFF);
	OutRegister = (int32)(Key & 0xFFFF);
}

struct FDataSetUsage
{
	int32 MaxInput[NumRegisterTypes] = { -1, -1, -1 };
	int32 MaxOutput[NumRegisterTypes] = { -1, -1, -1 };
};

static void MergeUsage(TArray<FDataSetUsage>& InOut, const TArray<FDataSetUsage>& Other)
{
	if (InOut.Num() < Other.Num())
	{
		InOut.SetNum(Other.Num());
	}
	for (int32 DataSet = 0; DataSet < Other.Num(); ++DataSet)
	{
		for (int32 Type = 0; Type < NumRegisterTypes; ++Type)
		{
			InOut[DataSet].MaxInput[Type] = FMath::Max(InOut[DataSet].MaxInput[Type], Other[DataSet].MaxInput[Type]);
			InOut[DataSet].MaxOutput[Type] = FMath::Max(InOut[DataSet].MaxOutput[Type], Other[DataSet].MaxOutput[Type]);
		}
	}
}

/** A compiled script optimized and loaded into a VM state, with everything it needs to execute. */
struct FPreparedScript
{
	FString Name;
	TArray<uint8> ContextData;
	VectorVM::Runtime::FVectorVMState* State = nullptr;
	TArray<FVMExternalFunction> ExtFunctions;
	TArray<const FVMExternalFunction*> ExtFunctionPtrs;
	TArray<FString> ExtFunctionNames;
	TArray<uint8> ConstantTable;
	TArray<FDataSetUsage> Usage;
	TSet<uint32> WrittenChannels;
	bool bUsesIDs = false;
	/** The optimizer's rewrite of the script (GenerateHumanReadableScript), which is what executes. */
	FString OptimizedScript;

	FPreparedScript() = default;
	FPreparedScript(const FPreparedScript&) = delete;
	FPreparedScript& operator=(const FPreparedScript&) = delete;

	~FPreparedScript()
	{
		if (State != nullptr)
		{
			VectorVM::Runtime::FreeVectorVMState(State);
		}
	}
};

/**
 * Data interfaces are not available here, so every external function is replaced by a stub whose outputs are constants
 * derived from the function name, output index and the output's declared kind. Both compilations call the same names, so
 * they see the same values and everything downstream of a call is still compared; what a call does with its inputs is not.
 * Without a matching declaration every output is 0, the one bit pattern valid as a float, an int and a bool.
 */
static FVMExternalFunction MakeExternalFunctionStub(const FCalledVMFunction& Function, const FVMExecDataTypes& Types)
{
	using EKind = FVMExecDataTypes::EKind;

	const int32 NumInputs = Function.InputParamLocations.Num();
	const int32 NumOutputs = Function.NumOutputs;
	const uint32 NameHash = GetTypeHash(Function.Name);
	TArray<uint32> OutputBits;
	OutputBits.SetNumZeroed(NumOutputs);
	const TArray<EKind>* Kinds = Types.ExternalFunctionOutputKinds.Find(Function.Name);
	if (Kinds != nullptr && Kinds->Num() == NumOutputs)
	{
		for (int32 OutputIndex = 0; OutputIndex < NumOutputs; ++OutputIndex)
		{
			const uint32 Hash = HashCombineFast(NameHash, (uint32)OutputIndex);
			switch ((*Kinds)[OutputIndex])
			{
			case EKind::Bool:
				OutputBits[OutputIndex] = (Hash & 1u) ? 0xFFFFFFFFu : 0u;
				break;
			case EKind::Int:
				OutputBits[OutputIndex] = 1u + Hash % 3u;
				break;
			default:
			{
				const float Value = 0.25f * (float)(1u + Hash % 7u);
				FMemory::Memcpy(&OutputBits[OutputIndex], &Value, sizeof(uint32));
				break;
			}
			}
		}
	}
	return FVMExternalFunction::CreateLambda([NumInputs, OutputBits](FVectorVMExternalFunctionContext& Context)
	{
		for (int32 InputIndex = 0; InputIndex < NumInputs; ++InputIndex)
		{
			int32 Advance = 0;
			Context.GetNextRegister(&Advance);
		}
		for (int32 OutputIndex = 0; OutputIndex < OutputBits.Num(); ++OutputIndex)
		{
			int32 Advance = 0;
			uint32* Dest = reinterpret_cast<uint32*>(Context.GetNextRegister(&Advance));
			const uint32 Bits = OutputBits[OutputIndex];
			if (Advance > 0)
			{
				for (int32 Instance = 0; Instance < Context.GetNumInstances(); ++Instance)
				{
					Dest[Instance * Advance] = Bits;
				}
			}
		}
	});
}

static bool PrepareScript(const FVectorVMCompilationOutput& Output, const TCHAR* Name, uint32 CbufferBytes, const TArray<uint32>& ParameterDwords,
	const FVMExecDataTypes& Types, bool bDumpOptimizedScript, FPreparedScript& Out, FString& OutError)
{
	using namespace VectorVM::Optimizer;

	Out.Name = Name;
	if (Output.ByteCode.Num() <= 1)
	{
		OutError = FString::Printf(TEXT("%s: empty bytecode"), Name);
		return false;
	}

	const int32 NumFunctions = Output.CalledVMFunctionTable.Num();
	TArray<FVectorVMExtFunctionData> FunctionData;
	FunctionData.SetNumZeroed(NumFunctions);
	Out.ExtFunctions.Reserve(NumFunctions);
	for (int32 FunctionIndex = 0; FunctionIndex < NumFunctions; ++FunctionIndex)
	{
		const FCalledVMFunction& Function = Output.CalledVMFunctionTable[FunctionIndex];
		FunctionData[FunctionIndex].NumInputs = Function.InputParamLocations.Num();
		FunctionData[FunctionIndex].NumOutputs = Function.NumOutputs;
		Out.ExtFunctions.Add(MakeExternalFunctionStub(Function, Types));
		Out.ExtFunctionNames.Add(Function.Name);
	}
	for (const FVMExternalFunction& Function : Out.ExtFunctions)
	{
		Out.ExtFunctionPtrs.Add(&Function);
	}

	FVectorVMOptimizerContext* OptContext = AllocOptimizerContext();
	OptimizeVectorVMScript(Output.ByteCode.GetData(), Output.ByteCode.Num(), FunctionData.GetData(), NumFunctions, OptContext, GetTypeHash(Out.Name),
		VectorVM::VVMFlag_OptOmitStats | VectorVM::VVMFlag_OptSaveIntermediateState);
	ON_SCOPE_EXIT
	{
		FreeOptimizerContext(OptContext);
	};
	if (bDumpOptimizedScript)
	{
		VectorVM::Optimizer::GenerateHumanReadableScript(*OptContext, Out.OptimizedScript);
	}
	if (OptContext->Error.Flags != 0)
	{
		OutError = FString::Printf(TEXT("%s: VectorVM optimizer failed (flags 0x%08X, line %u)"), Name, OptContext->Error.Flags, OptContext->Error.Line);
		return false;
	}

	for (uint32 InstructionIndex = 0; InstructionIndex < OptContext->Intermediate.NumInstructions; ++InstructionIndex)
	{
		const EVectorVMOp OpCode = OptContext->Intermediate.Instructions[InstructionIndex].OpCode;
		if (OpCode == EVectorVMOp::acquire_id || OpCode == EVectorVMOp::update_id)
		{
			Out.bUsesIDs = true;
		}
	}

	// Buffers, written channels and the constant check follow the program that runs: the shader format's own one when
	// it optimized, else the optimizer's.
	struct FProgramTables
	{
		const uint16* InputRemapTable = nullptr;
		const uint16* InputDataSetOffsets = nullptr;
		int32 NumInputDataSets = 0;
		const uint8* OutputRemapDataSetIdx = nullptr;
		const uint16* OutputRemapDataType = nullptr;
		const uint16* OutputRemapDst = nullptr;
		int32 NumOutputsRemapped = 0;
		int32 MaxOutputDataSet = 0;
		const uint16* ConstRemap = nullptr;
		int32 NumConstsRemapped = 0;
	};
	FProgramTables Tables;
	if (Output.bIsOptimized)
	{
		const FVectorVMOptimizedProgram& Program = Output.OptimizedProgram;
		Tables.InputRemapTable = Program.InputRemapTable.GetData();
		Tables.InputDataSetOffsets = Program.InputDataSetOffsets.GetData();
		Tables.NumInputDataSets = Program.InputDataSetOffsets.Num() / 8;
		Tables.OutputRemapDataSetIdx = Program.OutputRemapDataSetIdx.GetData();
		Tables.OutputRemapDataType = Program.OutputRemapDataType.GetData();
		Tables.OutputRemapDst = Program.OutputRemapDst.GetData();
		Tables.NumOutputsRemapped = Program.OutputRemapDst.Num();
		Tables.MaxOutputDataSet = static_cast<int32>(Program.MaxOutputDataSet);
		Tables.ConstRemap = Program.ConstRemap.GetData();
		Tables.NumConstsRemapped = Program.ConstRemap.Num();
		if (bDumpOptimizedScript)
		{
			Out.OptimizedScript = Output.OptimizedAssembly;
		}
	}
	else
	{
		Tables.InputRemapTable = OptContext->InputRemapTable;
		Tables.InputDataSetOffsets = OptContext->InputDataSetOffsets;
		Tables.NumInputDataSets = static_cast<int32>(OptContext->NumInputDataSets);
		Tables.OutputRemapDataSetIdx = OptContext->OutputRemapDataSetIdx;
		Tables.OutputRemapDataType = OptContext->OutputRemapDataType;
		Tables.OutputRemapDst = OptContext->OutputRemapDst;
		Tables.NumOutputsRemapped = static_cast<int32>(OptContext->NumOutputsRemapped);
		Tables.MaxOutputDataSet = static_cast<int32>(OptContext->MaxOutputDataSet);
		Tables.ConstRemap = OptContext->ConstRemap[1];
		Tables.NumConstsRemapped = static_cast<int32>(OptContext->NumConstsRemapped);
	}

	Out.Usage.SetNum(FMath::Max<int32>(Tables.NumInputDataSets, Tables.MaxOutputDataSet));
	if (Tables.InputDataSetOffsets != nullptr && Tables.InputRemapTable != nullptr)
	{
		for (int32 DataSet = 0; DataSet < Tables.NumInputDataSets; ++DataSet)
		{
			// Per data set: [0..3] bound the regular float/int/half inputs, [3..6] the no-advance ones.
			const uint16* Offsets = Tables.InputDataSetOffsets + static_cast<SIZE_T>(DataSet) * 8;
			for (int32 Type = 0; Type < NumRegisterTypes; ++Type)
			{
				for (int32 Range = 0; Range < 2; ++Range)
				{
					const int32 First = Offsets[Type + Range * 3];
					const int32 Last = Offsets[Type + Range * 3 + 1];
					for (int32 Remap = First; Remap < Last; ++Remap)
					{
						int32& MaxInput = Out.Usage[DataSet].MaxInput[Type];
						MaxInput = FMath::Max(MaxInput, static_cast<int32>(Tables.InputRemapTable[Remap]));
					}
				}
			}
		}
	}
	for (int32 OutputIndex = 0; OutputIndex < Tables.NumOutputsRemapped; ++OutputIndex)
	{
		const int32 DataSet = Tables.OutputRemapDataSetIdx[OutputIndex];
		const int32 Type = Tables.OutputRemapDataType[OutputIndex];
		const int32 Register = Tables.OutputRemapDst[OutputIndex];
		if (Register == 0xFFFF || Type >= NumRegisterTypes)
		{
			continue;
		}
		if (DataSet >= Out.Usage.Num())
		{
			Out.Usage.SetNum(DataSet + 1);
		}
		Out.Usage[DataSet].MaxOutput[Type] = FMath::Max(Out.Usage[DataSet].MaxOutput[Type], Register);
		Out.WrittenChannels.Add(MakeChannelKey(DataSet, Type, Register));
	}

	// One constant table: the cbuffer parameters, then this compilation's literals, exactly as the bytecode addresses them.
	Out.ConstantTable.SetNumZeroed((int32)CbufferBytes);
	FMemory::Memcpy(Out.ConstantTable.GetData(), ParameterDwords.GetData(), FMath::Min<int32>((int32)CbufferBytes, ParameterDwords.Num() * 4));
	Out.ConstantTable.Append(Output.InternalConstantData);

	const int32 NumTableDwords = Out.ConstantTable.Num() / 4;
	for (int32 ConstIndex = 0; ConstIndex < Tables.NumConstsRemapped; ++ConstIndex)
	{
		const int32 SourceDword = Tables.ConstRemap[ConstIndex];
		if (SourceDword >= NumTableDwords)
		{
			OutError = FString::Printf(TEXT("%s: reads constant dword %d but the table has %d (cbuffer %u bytes + %d literal bytes); the cbuffer size is probably wrong"),
				Name, SourceDword, NumTableDwords, CbufferBytes, Output.InternalConstantData.Num());
			return false;
		}
	}

	if (Output.bIsOptimized)
	{
		// Run what the runtime will run: the shader format's own program. The optimizer pass above only supplied metadata.
		FString FreezeError;
		if (!VectorVM::Bridge::FreezeOptimizedProgram(Output.OptimizedProgram, FunctionData, GetTypeHash(Out.Name), Out.ContextData, &FreezeError))
		{
			OutError = FString::Printf(TEXT("%s: FreezeOptimizedProgram failed: %s"), Name, *FreezeError);
			return false;
		}
	}
	else
	{
		VectorVM::Bridge::FreezeOptimizerContext(*OptContext, Out.ContextData);
	}
	Out.State = VectorVM::Runtime::AllocVectorVMState(Out.ContextData);
	if (Out.State == nullptr)
	{
		OutError = FString::Printf(TEXT("%s: AllocVectorVMState failed"), Name);
		return false;
	}
	return true;
}

/** Number of instructions in optimized bytecode (a batch of outputs is one), or -1 if it cannot be walked. */
static int32 CountOptimizedOps(const uint8* Bytecode, int32 NumBytes, TConstArrayView<FVectorVMExtFunctionData> FunctionData)
{
	enum class ECat : uint8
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
	struct FOpInfo
	{
		ECat Cat;
		int32 NumOperands;
	};
	static const FOpInfo OpInfo[] =
	{
#define VVM_OP_XM(OpCode, Cat, NumIn, NumOut, ...) { ECat::Cat, NumIn + NumOut },
		VVM_OP_XM_LIST
#undef VVM_OP_XM
	};

	int32 NumOps = 0;
	int32 Offset = 0;
	while (Offset < NumBytes)
	{
		const uint8 OpCode = Bytecode[Offset];
		if (OpCode >= UE_ARRAY_COUNT(OpInfo))
		{
			return -1;
		}
		if (static_cast<EVectorVMOp>(OpCode) == EVectorVMOp::done)
		{
			return NumOps;
		}
		++NumOps;
		switch (OpInfo[OpCode].Cat)
		{
		case ECat::Output:
			if (Offset + 3 > NumBytes)
			{
				return -1;
			}
			Offset += 3 + 4 * Bytecode[Offset + 1];
			break;
		case ECat::Op:
			// The op table gives exec_index and exec_indexf an input, but they are encoded with their result only.
			if (static_cast<EVectorVMOp>(OpCode) == EVectorVMOp::exec_index || static_cast<EVectorVMOp>(OpCode) == EVectorVMOp::exec_indexf)
			{
				Offset += 3;
			}
			else
			{
				Offset += 1 + 2 * OpInfo[OpCode].NumOperands;
			}
			break;
		case ECat::IndexGen:
			Offset += 4;
			break;
		case ECat::RWBuffer:
			Offset += 6;
			break;
		case ECat::ExtFnCall:
		{
			if (Offset + 3 > NumBytes)
			{
				return -1;
			}
			const int32 FnIdx = Bytecode[Offset + 1] | (Bytecode[Offset + 2] << 8);
			if (!FunctionData.IsValidIndex(FnIdx))
			{
				return -1;
			}
			Offset += 3 + 2 * (FunctionData[FnIdx].NumInputs + FunctionData[FnIdx].NumOutputs);
			break;
		}
		default:
			return -1;
		}
	}
	return -1;
}

FOptimizedProgramCheck CheckOptimizedProgramImpl(const FVectorVMCompilationOutput& Output)
{
	using namespace VectorVM::Optimizer;

	FOptimizedProgramCheck Check;

	TArray<FVectorVMExtFunctionData> FunctionData;
	FunctionData.SetNumZeroed(Output.CalledVMFunctionTable.Num());
	for (int32 FunctionIndex = 0; FunctionIndex < FunctionData.Num(); ++FunctionIndex)
	{
		FunctionData[FunctionIndex].NumInputs = Output.CalledVMFunctionTable[FunctionIndex].InputParamLocations.Num();
		FunctionData[FunctionIndex].NumOutputs = Output.CalledVMFunctionTable[FunctionIndex].NumOutputs;
	}

	FVectorVMOptimizerContext* OptContext = AllocOptimizerContext();
	ON_SCOPE_EXIT
	{
		FreeOptimizerContext(OptContext);
	};
	OptimizeVectorVMScript(Output.ByteCode.GetData(), Output.ByteCode.Num(), FunctionData.GetData(), FunctionData.Num(), OptContext, 0,
		VectorVM::VVMFlag_OptOmitStats | VectorVM::VVMFlag_OptSaveIntermediateState);
	if (OptContext->Error.Flags != 0)
	{
		Check.OptimizerError = FString::Printf(TEXT("VectorVM::Optimizer failed (error flags 0x%x)"), OptContext->Error.Flags);
	}

	// The optimizer leaves a done-only program without bytecode; there is nothing to verify.
	if (OptContext->NumBytecodeBytes > 0)
	{
		TArray<uint8> OptimizerContextData;
		VectorVM::Bridge::FreezeOptimizerContext(*OptContext, OptimizerContextData);
		VectorVM::Bridge::VerifyContextData(OptimizerContextData, &Check.OptimizerVerifyError);
	}

	if (!Output.bIsOptimized)
	{
		Check.Status = TEXT("NOT_OPTIMIZED");
		Check.Detail = Output.FinalizeError;
		return Check;
	}

	TArray<uint8> ProgramContextData;
	if (!VectorVM::Bridge::FreezeOptimizedProgram(Output.OptimizedProgram, FunctionData, 0, ProgramContextData, &Check.Detail))
	{
		Check.Status = TEXT("FREEZE_FAILED");
		Check.ProgramVerifyError = Check.Detail;
		return Check;
	}

	const FVectorVMOptimizedProgram& Program = Output.OptimizedProgram;
	if (OptContext->Error.Flags == 0)
	{
		Check.LegacyOps = CountOptimizedOps(OptContext->OutputBytecode, static_cast<int32>(OptContext->NumBytecodeBytes), FunctionData);
		Check.LegacyTemps = static_cast<int32>(OptContext->NumTempRegisters);
	}
	Check.Ops = CountOptimizedOps(Program.Bytecode.GetData(), Program.Bytecode.Num(), FunctionData);
	Check.Temps = static_cast<int32>(Program.NumTempRegisters);
	FString OptimizerAssembly;
	if (OptContext->Error.Flags == 0)
	{
		GenerateHumanReadableScript(*OptContext, OptimizerAssembly);
	}
	{
		// Without WITH_EDITOR (this program) the optimizer prints op numbers instead of names; the editor prints names.
		static const TCHAR* const OpNames[] =
		{
#define VVM_OP_XM(OpCode, ...) TEXT(#OpCode),
			VVM_OP_XM_LIST
#undef VVM_OP_XM
		};
		for (int32 OpIdx = UE_ARRAY_COUNT(OpNames) - 1; OpIdx >= 0; --OpIdx)
		{
			OptimizerAssembly.ReplaceInline(*FString::Printf(TEXT("__OP__%d("), OpIdx), *FString::Printf(TEXT("%s("), OpNames[OpIdx]), ESearchCase::CaseSensitive);
		}
	}
	Check.LegacyAssembly = OptimizerAssembly;
	// A program that differs from the optimizer's is ranked by op count and temp registers.
	auto Differ = [&Check](const TCHAR* What)
	{
		Check.Detail = What;
		if (Check.LegacyOps < 0 || Check.Ops < 0)
		{
			Check.Status = TEXT("UNCOMPARED");
		}
		else
		{
			const bool bBetter = Check.Ops < Check.LegacyOps || Check.Temps < Check.LegacyTemps;
			const bool bWorse = Check.Ops > Check.LegacyOps || Check.Temps > Check.LegacyTemps;
			Check.Status = bBetter ? (bWorse ? TEXT("MIXED") : TEXT("BETTER")) : (bWorse ? TEXT("WORSE") : TEXT("SAME_COST"));
		}
		return Check;
	};
	auto SameArray = [](const auto* Legacy, int32 LegacyNum, const auto& Ours)
	{
		if (LegacyNum != Ours.Num())
		{
			return false;
		}
		for (int32 Idx = 0; Idx < LegacyNum; ++Idx)
		{
			if (Legacy[Idx] != Ours[Idx])
			{
				return false;
			}
		}
		return true;
	};

	if (OptContext->Error.Flags != 0)
	{
		return Differ(TEXT("optimizer failed"));
	}
	if (!SameArray(OptContext->OutputBytecode, static_cast<int32>(OptContext->NumBytecodeBytes), Program.Bytecode))
	{
		return Differ(TEXT("bytecode"));
	}
	if (!SameArray(OptContext->ConstRemap[1], OptContext->NumConstsRemapped, Program.ConstRemap))
	{
		return Differ(TEXT("constant remap"));
	}
	if (!SameArray(OptContext->InputRemapTable, OptContext->NumInputsRemapped, Program.InputRemapTable))
	{
		return Differ(TEXT("input remap"));
	}
	if (!SameArray(OptContext->InputDataSetOffsets, OptContext->NumInputDataSets * 8, Program.InputDataSetOffsets))
	{
		return Differ(TEXT("input data set offsets"));
	}
	if (!SameArray(OptContext->OutputRemapDst, OptContext->NumOutputsRemapped, Program.OutputRemapDst))
	{
		return Differ(TEXT("output remap destinations"));
	}
	for (int32 OutputIdx = 0; OutputIdx < Program.OutputRemapDst.Num(); ++OutputIdx)
	{
		// The optimizer leaves entries without an output uninitialized.
		if (Program.OutputRemapDst[OutputIdx] != 0xFFFF
			&& (OptContext->OutputRemapDataSetIdx[OutputIdx] != Program.OutputRemapDataSetIdx[OutputIdx] || OptContext->OutputRemapDataType[OutputIdx] != Program.OutputRemapDataType[OutputIdx]))
		{
			return Differ(TEXT("output remap data set or type"));
		}
	}
	if (OptContext->MaxOutputDataSet != Program.MaxOutputDataSet || OptContext->NumConstsAlloced != Program.NumConstsAlloced
		|| OptContext->NumTempRegisters != Program.NumTempRegisters || OptContext->NumNoAdvanceInputs != Program.NumNoAdvanceInputs
		|| OptContext->NumOutputInstructions != Program.NumOutputInstructions || OptContext->MaxExtFnRegisters != Program.MaxExtFnRegisters
		|| OptContext->NumDummyRegsReq != Program.NumDummyRegsReq || OptContext->MaxExtFnUsed != Program.MaxExtFnUsed
		|| OptContext->Flags != Program.Flags || OptContext->NumExtFns != static_cast<uint32>(FunctionData.Num()))
	{
		return Differ(TEXT("counts"));
	}

	// Same bytecode, tables and counts. The two listings are formatted differently, so they are not compared.
	Check.Status = TEXT("IDENTICAL");
	return Check;
}

/** Input registers shared by every run, laid out per data set as [float regs][int regs][half regs]. */
struct FInputSet
{
	struct FDataSet
	{
		TArray<TArray<uint8>> Registers;
		TArray<const uint8*> Pointers;
		uint32 TypeOffsets[NumRegisterTypes] = { 0, 0, 0 };
	};
	TArray<FDataSet> DataSets;
	int32 NumInstances = 0;
};

static float GetEdgeFloat(int32 Index, bool bNonFinite, bool& bOutValid)
{
	static const float Finite[] = { 0.0f, -0.0f, 1.0f, -1.0f, 0.5f, -0.5f, 2.0f, 1e-4f, 1000.0f, -1000.0f, 3.14159265f, 100.0f, -2.5f };
	if (Index < (int32)UE_ARRAY_COUNT(Finite))
	{
		bOutValid = true;
		return Finite[Index];
	}
	Index -= (int32)UE_ARRAY_COUNT(Finite);
	if (bNonFinite)
	{
		// Also values at the runtime's 1e-8 div/rcp/rsq guards and huge magnitudes: algebraically equal forms legitimately
		// disagree there (1/(60*x) vs (1/60)/x at a guard; x*2pi vs x*360*pi/180 as a sin argument near 1e6), so they only
		// make sense when looking for that on purpose.
		static const uint32 NonFiniteBits[] = { 0x7F800000u, 0xFF800000u, 0x7FC00000u, 0x00000001u, 0x80400000u, 0x322BCC77u, 0xB22BCC77u, 0x0DA24260u,
			0x49742400u, 0xC9742400u };
		if (Index < (int32)UE_ARRAY_COUNT(NonFiniteBits))
		{
			bOutValid = true;
			float Value = 0.0f;
			FMemory::Memcpy(&Value, &NonFiniteBits[Index], sizeof(Value));
			return Value;
		}
	}
	bOutValid = false;
	return 0.0f;
}

static void BuildInputs(const TArray<FDataSetUsage>& Usage, int32 NumInstances, bool bIDSafeInts, const FVMExecDataTypes& Types, const FVMExecOptions& Options,
	FInputSet& Out)
{
	Out.NumInstances = NumInstances;
	Out.DataSets.SetNum(Usage.Num());
	for (int32 DataSet = 0; DataSet < Usage.Num(); ++DataSet)
	{
		FInputSet::FDataSet& DataSetInputs = Out.DataSets[DataSet];
		uint32 RegisterBase = 0;
		for (int32 Type = 0; Type < NumRegisterTypes; ++Type)
		{
			DataSetInputs.TypeOffsets[Type] = RegisterBase;
			const int32 NumRegisters = Usage[DataSet].MaxInput[Type] + 1;
			for (int32 Register = 0; Register < NumRegisters; ++Register)
			{
				// One stream per register, so an instance's inputs do not depend on the instance count and a printed table
				// (-execprint) shows exactly what a compare run fed.
				FRandomStream Random((int32)HashCombineFast(HashCombineFast(Options.Seed, (uint32)DataSet), ((uint32)Type << 16) | (uint32)Register));
				TArray<uint8>& Bytes = DataSetInputs.Registers.AddDefaulted_GetRef();
				Bytes.SetNumZeroed((NumInstances + BufferPaddingElements) * GetTypeStride(Type));
				const bool bBoolRegister = Type == 1 && Types.BoolInputRegisters.Contains(((uint32)DataSet << 16) | (uint32)Register);
				for (int32 Instance = 0; Instance < NumInstances; ++Instance)
				{
					if (Type == 1)
					{
						int32 Value = 0;
						if (bBoolRegister)
						{
							Value = Random.FRand() < 0.5f ? 0 : -1;
						}
						else if (bIDSafeInts)
						{
							// Scripts with update_id index the ID table with int inputs, so keep every int a valid index.
							Value = Random.RandRange(0, NumInstances - 1);
						}
						else
						{
							// Mostly small values (enums, counts, indices), with some 0 / -1 and signed ints.
							switch (Instance % 5)
							{
							case 0: Value = 0; break;
							case 1: Value = -1; break;
							case 2: Value = 1; break;
							case 3: Value = Random.RandRange(0, 7); break;
							default: Value = Random.RandRange(-100, 100); break;
							}
						}
						FMemory::Memcpy(Bytes.GetData() + Instance * 4, &Value, 4);
						continue;
					}

					bool bEdge = false;
					float Value = GetEdgeFloat((Instance + Register) % 64, Options.bNonFiniteInputs, bEdge);
					if (!bEdge || Instance >= 32)
					{
						Value = Random.FRandRange(-8.0f, 8.0f);
						if (Random.FRand() < 0.1f)
						{
							Value = FMath::RoundToFloat(Value);
						}
					}
					if (Type == 2)
					{
						const FFloat16 Half(Value);
						FMemory::Memcpy(Bytes.GetData() + Instance * 2, &Half.Encoded, 2);
					}
					else
					{
						FMemory::Memcpy(Bytes.GetData() + Instance * 4, &Value, 4);
					}
				}
			}
			RegisterBase += (uint32)NumRegisters;
		}
		for (const TArray<uint8>& Bytes : DataSetInputs.Registers)
		{
			DataSetInputs.Pointers.Add(Bytes.GetData());
		}
	}
}

static TArray<uint32> BuildParameters(uint32 CbufferBytes, const FVMExecDataTypes& Types, const FVMExecOptions& Options)
{
	using EKind = FVMExecDataTypes::EKind;

	FRandomStream Random((int32)(Options.Seed * 7919u + 13u));
	TArray<uint32> Dwords;
	Dwords.SetNumZeroed((int32)(CbufferBytes / 4));
	const bool bTyped = Types.ParameterKinds.Num() == Dwords.Num();
	for (int32 Index = 0; Index < Dwords.Num(); ++Index)
	{
		// Untyped fallback: mostly floats with every fourth dword a small int.
		const EKind Kind = bTyped ? Types.ParameterKinds[Index] : (Index % 4 == 3 ? EKind::Int : EKind::Float);
		switch (Kind)
		{
		case EKind::Bool:
			Dwords[Index] = Random.FRand() < 0.5f ? 0u : 0xFFFFFFFFu;
			break;
		case EKind::Int:
			Dwords[Index] = (uint32)Random.RandRange(0, 7);
			break;
		default:
		{
			const float Value = Random.FRandRange(-4.0f, 4.0f);
			FMemory::Memcpy(&Dwords[Index], &Value, 4);
			break;
		}
		}
	}

	// -execparams: "Name=Value" sets the dword named Name; "Name=a;b;c" sets consecutive dwords from there (vector components).
	if (bTyped)
	{
		for (const TPair<FString, FString>& Override : Options.ParameterOverrides)
		{
			int32 First = Types.ParameterNames.Find(Override.Key);
			if (First == INDEX_NONE)
			{
				First = Types.ParameterNames.Find(Override.Key + TEXT(".0"));
			}
			if (First == INDEX_NONE)
			{
				continue;
			}
			TArray<FString> Values;
			Override.Value.ParseIntoArray(Values, TEXT(";"));
			for (int32 Component = 0; Component < Values.Num() && First + Component < Dwords.Num(); ++Component)
			{
				const int32 Index = First + Component;
				const FString& Text = Values[Component];
				switch (Types.ParameterKinds[Index])
				{
				case EKind::Bool:
					Dwords[Index] = (Text == TEXT("true") || Text == TEXT("1")) ? 0xFFFFFFFFu : 0u;
					break;
				case EKind::Int:
					Dwords[Index] = (uint32)FCString::Atoi(*Text);
					break;
				default:
				{
					const float Value = FCString::Atof(*Text);
					FMemory::Memcpy(&Dwords[Index], &Value, 4);
					break;
				}
				}
			}
		}
	}
	return Dwords;
}

struct FRunResult
{
	TMap<uint32, TArray<uint32>> Channels;
	TArray<int32> NumOutputs;
};

static void RunScript(FPreparedScript& Script, const FInputSet& Inputs, const TArray<FDataSetUsage>& Usage, int32 NumInstances, FRunResult& Out)
{
	const int32 NumDataSets = Usage.Num();
	const int32 IDCapacity = Inputs.NumInstances;

	TArray<TArray<TArray<uint8>>> OutputBytes;
	TArray<TArray<uint8*>> OutputPointers;
	TArray<TArray<int32>> IDTables;
	TArray<TArray<int32>> FreeIDTables;
	TArray<TArray<int32>> SpawnedIDTables;
	TArray<int32> NumFreeIDs;
	TArray<int32> NumSpawnedIDs;
	TArray<int32> MaxUsedIDs;
	OutputBytes.SetNum(NumDataSets);
	OutputPointers.SetNum(NumDataSets);
	IDTables.SetNum(NumDataSets);
	FreeIDTables.SetNum(NumDataSets);
	SpawnedIDTables.SetNum(NumDataSets);
	NumFreeIDs.SetNumZeroed(NumDataSets);
	NumSpawnedIDs.SetNumZeroed(NumDataSets);
	MaxUsedIDs.SetNumZeroed(NumDataSets);

	TArray<FDataSetMeta> DataSetMetas;
	DataSetMetas.SetNum(NumDataSets);
	for (int32 DataSet = 0; DataSet < NumDataSets; ++DataSet)
	{
		uint32 OutputTypeOffsets[NumRegisterTypes] = { 0, 0, 0 };
		uint32 RegisterBase = 0;
		for (int32 Type = 0; Type < NumRegisterTypes; ++Type)
		{
			OutputTypeOffsets[Type] = RegisterBase;
			const int32 NumRegisters = Usage[DataSet].MaxOutput[Type] + 1;
			for (int32 Register = 0; Register < NumRegisters; ++Register)
			{
				TArray<uint8>& Bytes = OutputBytes[DataSet].AddDefaulted_GetRef();
				Bytes.SetNumUninitialized((NumInstances + BufferPaddingElements) * GetTypeStride(Type));
				FMemory::Memset(Bytes.GetData(), 0xCD, Bytes.Num());
			}
			RegisterBase += (uint32)NumRegisters;
		}
		for (TArray<uint8>& Bytes : OutputBytes[DataSet])
		{
			OutputPointers[DataSet].Add(Bytes.GetData());
		}

		// acquire_id pops from the free list and appends the spawned IDs at its far end; update_id pushes freed IDs.
		IDTables[DataSet].Init(INDEX_NONE, IDCapacity);
		FreeIDTables[DataSet].Reserve(IDCapacity * 4 + 16);
		for (int32 ID = 0; ID < IDCapacity; ++ID)
		{
			FreeIDTables[DataSet].Add(IDCapacity - 1 - ID);
		}
		NumFreeIDs[DataSet] = IDCapacity;
		MaxUsedIDs[DataSet] = INDEX_NONE;

		const FInputSet::FDataSet* DataSetInputs = Inputs.DataSets.IsValidIndex(DataSet) ? &Inputs.DataSets[DataSet] : nullptr;
		const FDataSetMeta::FInputRegisterView InputView = DataSetInputs
			? FDataSetMeta::FInputRegisterView(DataSetInputs->Pointers.GetData(), DataSetInputs->Pointers.Num())
			: FDataSetMeta::FInputRegisterView();
		const FDataSetMeta::FOutputRegisterView OutputView(OutputPointers[DataSet].GetData(), OutputPointers[DataSet].Num());
		DataSetMetas[DataSet].Init(InputView, OutputView, 0, &IDTables[DataSet], &FreeIDTables[DataSet], &NumFreeIDs[DataSet], &NumSpawnedIDs[DataSet],
			&MaxUsedIDs[DataSet], 1, &SpawnedIDTables[DataSet]);
		for (int32 Type = 0; Type < NumRegisterTypes; ++Type)
		{
			DataSetMetas[DataSet].InputRegisterTypeOffsets[Type] = DataSetInputs ? DataSetInputs->TypeOffsets[Type] : 0;
			DataSetMetas[DataSet].OutputRegisterTypeOffsets[Type] = OutputTypeOffsets[Type];
		}
	}

	const uint8* ConstantTableData = Script.ConstantTable.GetData();
	const int32 ConstantTableBytes = Script.ConstantTable.Num();

	VectorVM::Runtime::FVectorVMExecContext ExecContext = {};
	ExecContext.VVMState = Script.State;
	ExecContext.DataSets = MakeArrayView(DataSetMetas);
	ExecContext.ExtFunctionTable = MakeArrayView(Script.ExtFunctionPtrs);
	ExecContext.UserPtrTable = TArrayView<void*>();
	ExecContext.NumInstances = NumInstances;
	ExecContext.ConstantTableData = &ConstantTableData;
	ExecContext.ConstantTableNumBytes = &ConstantTableBytes;
	ExecContext.ConstantTableCount = 1;
	VectorVM::Runtime::ExecVectorVMState(&ExecContext);

	Out.NumOutputs.SetNumZeroed(NumDataSets);
	for (int32 DataSet = 0; DataSet < NumDataSets; ++DataSet)
	{
		Out.NumOutputs[DataSet] = FMath::Max(DataSetMetas[DataSet].DataSetAccessIndex + 1, 0);
		int32 RegisterIndex = 0;
		for (int32 Type = 0; Type < NumRegisterTypes; ++Type)
		{
			const int32 NumRegisters = Usage[DataSet].MaxOutput[Type] + 1;
			for (int32 Register = 0; Register < NumRegisters; ++Register, ++RegisterIndex)
			{
				const TArray<uint8>& Bytes = OutputBytes[DataSet][RegisterIndex];
				TArray<uint32>& Values = Out.Channels.Add(MakeChannelKey(DataSet, Type, Register));
				Values.SetNumUninitialized(NumInstances);
				for (int32 Instance = 0; Instance < NumInstances; ++Instance)
				{
					if (Type == 2)
					{
						uint16 Half = 0;
						FMemory::Memcpy(&Half, Bytes.GetData() + Instance * 2, 2);
						Values[Instance] = Half == 0xCDCD ? UnwrittenSentinel : (uint32)Half;
					}
					else
					{
						FMemory::Memcpy(&Values[Instance], Bytes.GetData() + Instance * 4, 4);
					}
				}
			}
		}
	}
}

static float ChannelValueAsFloat(int32 Type, uint32 Bits)
{
	if (Type == 2)
	{
		FFloat16 Half;
		Half.Encoded = (uint16)Bits;
		return Half.GetFloat();
	}
	float Value = 0.0f;
	FMemory::Memcpy(&Value, &Bits, sizeof(Value));
	return Value;
}

static FString FormatValue(int32 Type, uint32 Bits)
{
	if (Bits == UnwrittenSentinel)
	{
		return TEXT("<unwritten>");
	}
	if (Type == 1)
	{
		return FString::Printf(TEXT("%d"), (int32)Bits);
	}
	return FString::Printf(TEXT("%.9g (0x%08X)"), ChannelValueAsFloat(Type, Bits), Bits);
}

enum class EValueMatch : uint8
{
	Identical,
	WithinTolerance,
	Mismatch,
};

static EValueMatch CompareValues(int32 Type, uint32 A, uint32 B, const FVMExecOptions& Options, double& OutRelError)
{
	OutRelError = 0.0;
	if (A == B)
	{
		return EValueMatch::Identical;
	}
	if (Type == 1 || A == UnwrittenSentinel || B == UnwrittenSentinel)
	{
		return EValueMatch::Mismatch;
	}
	const float FA = ChannelValueAsFloat(Type, A);
	const float FB = ChannelValueAsFloat(Type, B);
	if (FMath::IsNaN(FA) && FMath::IsNaN(FB))
	{
		return EValueMatch::Identical;
	}
	if (!FMath::IsFinite(FA) || !FMath::IsFinite(FB))
	{
		return EValueMatch::Mismatch;
	}
	const double Diff = FMath::Abs((double)FA - (double)FB);
	const double Scale = FMath::Max(FMath::Abs((double)FA), FMath::Abs((double)FB));
	OutRelError = Scale > 0.0 ? Diff / Scale : Diff;
	// Half outputs carry ~11 bits, so their tolerance follows the format rather than the float setting.
	const double RelTolerance = Type == 2 ? FMath::Max((double)Options.RelTolerance, 1e-3) : (double)Options.RelTolerance;
	return Diff <= (double)Options.AbsTolerance + RelTolerance * Scale ? EValueMatch::WithinTolerance : EValueMatch::Mismatch;
}

enum class EChannelStatus : uint8
{
	Identical,
	WithinTolerance,
	Nondeterministic,
	Mismatch,
};

struct FChannelRecord
{
	EChannelStatus Status = EChannelStatus::Identical;
	double MaxRelError = 0.0;
	FString Detail;
};

static void Promote(FChannelRecord& Record, EChannelStatus Status, const FString& Detail)
{
	if ((uint8)Status > (uint8)Record.Status)
	{
		Record.Status = Status;
		Record.Detail = Detail;
	}
}

/** Channels (or whole data sets, when the output count moves) that change between two runs of the same bytecode. */
static void FindNondeterministic(const FRunResult& RunA, const FRunResult& RunB, TSet<uint32>& OutChannels)
{
	for (const TPair<uint32, TArray<uint32>>& Channel : RunA.Channels)
	{
		int32 DataSet = 0;
		int32 Type = 0;
		int32 Register = 0;
		SplitChannelKey(Channel.Key, DataSet, Type, Register);
		const TArray<uint32>* Other = RunB.Channels.Find(Channel.Key);
		const int32 Count = RunA.NumOutputs.IsValidIndex(DataSet) ? RunA.NumOutputs[DataSet] : 0;
		const bool bCountMoved = !RunB.NumOutputs.IsValidIndex(DataSet) || RunB.NumOutputs[DataSet] != Count;
		bool bDiffers = bCountMoved || Other == nullptr;
		for (int32 Instance = 0; !bDiffers && Instance < Count; ++Instance)
		{
			bDiffers = Channel.Value[Instance] != (*Other)[Instance];
		}
		if (bDiffers)
		{
			OutChannels.Add(Channel.Key);
		}
	}
}

static FString DescribeChannel(uint32 Key)
{
	int32 DataSet = 0;
	int32 Type = 0;
	int32 Register = 0;
	SplitChannelKey(Key, DataSet, Type, Register);
	return FString::Printf(TEXT("dataset %d %s register %d"), DataSet, RegisterTypeNames[Type], Register);
}

static TArray<int32> GetRunSizes(int32 NumInstances)
{
	TArray<int32> Sizes;
	Sizes.Add(1);
	if (NumInstances > 5)
	{
		Sizes.Add(5);
	}
	Sizes.AddUnique(FMath::Max(NumInstances, 1));
	return Sizes;
}

static void AppendFunctionNote(FString& Report, const FPreparedScript& Script)
{
	if (Script.ExtFunctionNames.Num() > 0)
	{
		Report += FString::Printf(TEXT("  %s calls %d external function(s), replaced by constant stubs: %s\n"), *Script.Name, Script.ExtFunctionNames.Num(),
			*FString::Join(Script.ExtFunctionNames, TEXT(", ")));
	}
}

/** Identifiers, integers and single punctuation characters of HLSL text, with comments removed. */
static TArray<FString> TokenizeHlsl(const FString& Source)
{
	TArray<FString> Tokens;
	const TCHAR* P = *Source;
	const TCHAR* End = P + Source.Len();
	while (P < End)
	{
		if (FChar::IsWhitespace(*P))
		{
			++P;
		}
		else if (P + 1 < End && P[0] == '/' && P[1] == '/')
		{
			while (P < End && *P != '\n')
			{
				++P;
			}
		}
		else if (P + 1 < End && P[0] == '/' && P[1] == '*')
		{
			P += 2;
			while (P + 1 < End && !(P[0] == '*' && P[1] == '/'))
			{
				++P;
			}
			P = FMath::Min(P + 2, End);
		}
		else if (FChar::IsAlpha(*P) || *P == '_' || FChar::IsDigit(*P))
		{
			const TCHAR* Start = P;
			while (P < End && (FChar::IsAlnum(*P) || *P == '_' || *P == '.'))
			{
				++P;
			}
			Tokens.Emplace(FString::ConstructFromPtrSize(Start, int32(P - Start)));
		}
		else
		{
			Tokens.Emplace(FString::ConstructFromPtrSize(P, 1));
			++P;
		}
	}
	return Tokens;
}

/** Dword kinds of a built-in HLSL type (float3x4, int2, bool, ...), using the VM compilers' 4-byte sequential packing. */
static bool GetBuiltinKinds(const FString& TypeName, TArray<FVMExecDataTypes::EKind>& OutKinds)
{
	using EKind = FVMExecDataTypes::EKind;

	struct FBase
	{
		const TCHAR* Name;
		EKind Kind;
		int32 DwordsPerElement;
	};
	static const FBase Bases[] = {
		{ TEXT("float"), EKind::Float, 1 }, { TEXT("half"), EKind::Float, 1 }, { TEXT("double"), EKind::Float, 2 },
		{ TEXT("int"), EKind::Int, 1 }, { TEXT("uint"), EKind::Int, 1 }, { TEXT("dword"), EKind::Int, 1 }, { TEXT("bool"), EKind::Bool, 1 },
	};
	for (const FBase& Base : Bases)
	{
		if (!TypeName.StartsWith(Base.Name, ESearchCase::CaseSensitive))
		{
			continue;
		}
		const FString Suffix = TypeName.RightChop(FCString::Strlen(Base.Name));
		int32 NumElements = 1;
		if (!Suffix.IsEmpty())
		{
			FString Rows;
			FString Cols;
			const bool bMatrix = Suffix.Split(TEXT("x"), &Rows, &Cols);
			if (bMatrix ? !(Rows.IsNumeric() && Cols.IsNumeric()) : !Suffix.IsNumeric())
			{
				continue;
			}
			NumElements = bMatrix ? FCString::Atoi(*Rows) * FCString::Atoi(*Cols) : FCString::Atoi(*Suffix);
		}
		for (int32 Index = 0; Index < NumElements * Base.DwordsPerElement; ++Index)
		{
			OutKinds.Add(Base.Kind);
		}
		return true;
	}
	return false;
}

} // namespace VectorVMExecHarnessPrivate

FOptimizedProgramCheck CheckOptimizedProgram(const FVectorVMCompilationOutput& Output)
{
	return VectorVMExecHarnessPrivate::CheckOptimizedProgramImpl(Output);
}

bool FreezeCompiledProgram(const FVectorVMCompilationOutput& Output, uint64 HashId, TArray<uint8>& OutContextData, FString& OutError)
{
	using namespace VectorVM::Optimizer;

	TArray<FVectorVMExtFunctionData> FunctionData;
	FunctionData.SetNumZeroed(Output.CalledVMFunctionTable.Num());
	for (int32 FunctionIndex = 0; FunctionIndex < FunctionData.Num(); ++FunctionIndex)
	{
		FunctionData[FunctionIndex].NumInputs = Output.CalledVMFunctionTable[FunctionIndex].InputParamLocations.Num();
		FunctionData[FunctionIndex].NumOutputs = Output.CalledVMFunctionTable[FunctionIndex].NumOutputs;
	}
	if (Output.bIsOptimized && VectorVM::Bridge::FreezeOptimizedProgram(Output.OptimizedProgram, FunctionData, HashId, OutContextData, &OutError))
	{
		return true;
	}

	// The same flags NiagaraAsyncCompile optimizes with.
	FVectorVMOptimizerContext* OptContext = AllocOptimizerContext();
	ON_SCOPE_EXIT
	{
		FreeOptimizerContext(OptContext);
	};
	OptimizeVectorVMScript(Output.ByteCode.GetData(), Output.ByteCode.Num(), FunctionData.GetData(), FunctionData.Num(), OptContext, HashId,
		VectorVM::VVMFlag_OptOmitStats | VectorVM::VVMFlag_OptSaveIntermediateState);
	if (OptContext->Error.Flags != 0)
	{
		OutError = FString::Printf(TEXT("VectorVM::Optimizer failed (error flags 0x%x)"), OptContext->Error.Flags);
		return false;
	}
	VectorVM::Bridge::FreezeOptimizerContext(*OptContext, OutContextData);
	if (OutContextData.IsEmpty())
	{
		OutError = TEXT("VectorVM::Optimizer left no context data");
		return false;
	}
	// FreezeOptimizerContext only warns about data that fails verification; the runtime would reject it.
	FString VerifyError;
	if (!VectorVM::Bridge::VerifyContextData(OutContextData, &VerifyError))
	{
		OutError = FString::Printf(TEXT("VectorVM::Optimizer output fails verification: %s"), *VerifyError);
		OutContextData.Reset();
		return false;
	}
	OutError.Reset();
	return true;
}

FString DescribeOpCodes()
{
	TStringBuilder<16384> Builder;
	int32 OpIdx = 0;
#define VVM_OP_XM(OpCode, Cat, NumIn, NumOut, ...) Builder.Appendf(TEXT("%d %s %s %d %d\n"), OpIdx++, TEXT(#OpCode), TEXT(#Cat), NumIn, NumOut);
	VVM_OP_XM_LIST
#undef VVM_OP_XM
	return FString(Builder.ToView());
}

FVMExecDataTypes ParseVMExecDataTypes(const FString& PreprocessedSource, uint32 CbufferBytes)
{
	using namespace VectorVMExecHarnessPrivate;
	using EKind = FVMExecDataTypes::EKind;

	FVMExecDataTypes Types;
	const TArray<FString> Tokens = TokenizeHlsl(PreprocessedSource);
	static const TCHAR* const Qualifiers[] = { TEXT("row_major"), TEXT("column_major"), TEXT("const"), TEXT("uniform"), TEXT("precise"), TEXT("nointerpolation") };

	TMap<FString, TArray<EKind>> StructKinds;
	TArray<EKind> CbufferKinds;
	TArray<FString> CbufferNames;
	bool bCbuffersTyped = true;

	// Parses "{ [qualifiers] Type Name [ '[' N ']' ] ; ... }" starting at the '{'; returns false if any member type is unknown.
	auto ParseMembers = [&Tokens, &StructKinds](int32& Index, TArray<EKind>& OutKinds, TArray<FString>& OutNames) -> bool
	{
		bool bKnown = true;
		++Index;
		while (Index < Tokens.Num() && Tokens[Index] != TEXT("}"))
		{
			int32 Depth = 0;
			TArray<FString> Statement;
			while (Index < Tokens.Num() && !(Depth == 0 && (Tokens[Index] == TEXT(";") || Tokens[Index] == TEXT("}"))))
			{
				Depth += Tokens[Index] == TEXT("{") ? 1 : (Tokens[Index] == TEXT("}") ? -1 : 0);
				Statement.Add(Tokens[Index++]);
			}
			if (Index < Tokens.Num() && Tokens[Index] == TEXT(";"))
			{
				++Index;
			}
			Statement.RemoveAll([](const FString& Token)
			{
				for (const TCHAR* Qualifier : Qualifiers)
				{
					if (Token == Qualifier)
					{
						return true;
					}
				}
				return false;
			});
			if (Statement.Num() < 2 || Statement.Contains(TEXT("(")))
			{
				bKnown &= Statement.Num() == 0;
				continue;
			}
			int32 ArrayCount = 1;
			const int32 Bracket = Statement.Find(TEXT("["));
			if (Bracket != INDEX_NONE && Statement.IsValidIndex(Bracket + 1) && Statement[Bracket + 1].IsNumeric())
			{
				ArrayCount = FCString::Atoi(*Statement[Bracket + 1]);
			}
			TArray<EKind> ElementKinds;
			if (const TArray<EKind>* UserKinds = StructKinds.Find(Statement[0]))
			{
				ElementKinds = *UserKinds;
			}
			else if (!GetBuiltinKinds(Statement[0], ElementKinds))
			{
				bKnown = false;
				continue;
			}
			// Names per dword: the member name for a scalar, "Name.<component>" for vectors, matrices, arrays and structs.
			const int32 NumDwords = ElementKinds.Num() * ArrayCount;
			for (int32 Element = 0; Element < ArrayCount; ++Element)
			{
				OutKinds.Append(ElementKinds);
			}
			for (int32 Dword = 0; Dword < NumDwords; ++Dword)
			{
				OutNames.Add(NumDwords == 1 ? Statement[1] : FString::Printf(TEXT("%s.%d"), *Statement[1], Dword));
			}
		}
		return bKnown;
	};

	for (int32 Index = 0; Index < Tokens.Num(); ++Index)
	{
		const FString& Token = Tokens[Index];
		if ((Token == TEXT("struct") || Token == TEXT("cbuffer")) && Tokens.IsValidIndex(Index + 2) && Tokens[Index + 2] == TEXT("{"))
		{
			const FString Name = Tokens[Index + 1];
			Index += 2;
			TArray<EKind> Kinds;
			TArray<FString> Names;
			const bool bKnown = ParseMembers(Index, Kinds, Names);
			if (Token == TEXT("cbuffer"))
			{
				bCbuffersTyped &= bKnown;
				CbufferKinds.Append(Kinds);
				CbufferNames.Append(Names);
			}
			else if (bKnown)
			{
				StructKinds.Add(Name, MoveTemp(Kinds));
			}
		}
		else if (Token == TEXT("void") && Tokens.IsValidIndex(Index + 2) && Tokens[Index + 2] == TEXT("(") && !Types.ExternalFunctionOutputKinds.Contains(Tokens[Index + 1]))
		{
			// "void Name(in-params, out Type Name, ...)": the out parameters, in order, are the VM function's outputs.
			const FString Name = Tokens[Index + 1];
			int32 Cursor = Index + 3;
			TArray<EKind> OutputKinds;
			bool bKnown = true;
			bool bAnyOutput = false;
			while (Cursor < Tokens.Num() && Tokens[Cursor] != TEXT(")"))
			{
				TArray<FString> Parameter;
				while (Cursor < Tokens.Num() && Tokens[Cursor] != TEXT(",") && Tokens[Cursor] != TEXT(")"))
				{
					Parameter.Add(Tokens[Cursor++]);
				}
				if (Cursor < Tokens.Num() && Tokens[Cursor] == TEXT(","))
				{
					++Cursor;
				}
				if (Parameter.Num() >= 3 && (Parameter[0] == TEXT("out") || Parameter[0] == TEXT("inout")))
				{
					bAnyOutput = true;
					if (const TArray<EKind>* UserKinds = StructKinds.Find(Parameter[1]))
					{
						OutputKinds.Append(*UserKinds);
					}
					else
					{
						bKnown &= GetBuiltinKinds(Parameter[1], OutputKinds);
					}
				}
			}
			if (bKnown && bAnyOutput)
			{
				Types.ExternalFunctionOutputKinds.Add(Name, MoveTemp(OutputKinds));
			}
		}
		else if ((Token == TEXT("InputDataBool") || Token == TEXT("InputDataNoadvanceBool")) && Tokens.IsValidIndex(Index + 5) && Tokens[Index + 1] == TEXT("(")
			&& Tokens[Index + 2].IsNumeric() && Tokens[Index + 3] == TEXT(",") && Tokens[Index + 4].IsNumeric())
		{
			Types.BoolInputRegisters.Add(((uint32)FCString::Atoi(*Tokens[Index + 2]) << 16) | (uint32)FCString::Atoi(*Tokens[Index + 4]));
		}
	}

	if (!bCbuffersTyped)
	{
		Types.Note = TEXT("a cbuffer member has an unrecognized type; cbuffer values are untyped");
	}
	else if ((uint32)CbufferKinds.Num() * 4 != CbufferBytes)
	{
		Types.Note = FString::Printf(TEXT("typed cbuffer layout has %d bytes but the compilers use %u; cbuffer values are untyped"), CbufferKinds.Num() * 4, CbufferBytes);
	}
	else
	{
		Types.ParameterKinds = MoveTemp(CbufferKinds);
		Types.ParameterNames = MoveTemp(CbufferNames);
	}
	return Types;
}

FString ValidateVMExecParameterOverrides(const FVMExecDataTypes& Types, const FVMExecOptions& Options)
{
	if (Options.ParameterOverrides.Num() > 0 && Types.ParameterNames.Num() == 0)
	{
		return FString::Printf(TEXT("-execparams needs a typed cbuffer layout (%s)"), *Types.Note);
	}
	TArray<FString> Unknown;
	for (const TPair<FString, FString>& Override : Options.ParameterOverrides)
	{
		if (!Types.ParameterNames.Contains(Override.Key) && !Types.ParameterNames.Contains(Override.Key + TEXT(".0")))
		{
			Unknown.Add(Override.Key);
		}
	}
	return Unknown.Num() > 0 ? FString::Printf(TEXT("-execparams: no cbuffer member named %s"), *FString::Join(Unknown, TEXT(", "))) : FString();
}

FVMExecResult ExecCompareVectorVM(const FVectorVMCompilationOutput& Reference, const TCHAR* ReferenceName, const FVectorVMCompilationOutput& Candidate,
	const TCHAR* CandidateName, uint32 CbufferBytes, const FVMExecDataTypes& Types, const FVMExecOptions& Options)
{
	using namespace VectorVMExecHarnessPrivate;

	FVMExecResult Result;
	const TArray<uint32> Parameters = BuildParameters(CbufferBytes, Types, Options);

	FPreparedScript ScriptA;
	FPreparedScript ScriptB;
	if (!PrepareScript(Reference, ReferenceName, CbufferBytes, Parameters, Types, Options.bDumpOptimizedScript, ScriptA, Result.Error)
		|| !PrepareScript(Candidate, CandidateName, CbufferBytes, Parameters, Types, Options.bDumpOptimizedScript, ScriptB, Result.Error))
	{
		return Result;
	}
	if (Options.bDumpOptimizedScript)
	{
		Result.Report += FString::Printf(TEXT("Optimized %s:\n%s\nOptimized %s:\n%s\n"), ReferenceName, *ScriptA.OptimizedScript,
			CandidateName, *ScriptB.OptimizedScript);
	}
	Result.NumExternalFunctions = FMath::Max(ScriptA.ExtFunctions.Num(), ScriptB.ExtFunctions.Num());

	TArray<FDataSetUsage> Usage = ScriptA.Usage;
	MergeUsage(Usage, ScriptB.Usage);

	const TArray<int32> Sizes = GetRunSizes(Options.NumInstances);
	FInputSet Inputs;
	BuildInputs(Usage, Sizes.Last(), ScriptA.bUsesIDs || ScriptB.bUsesIDs, Types, Options, Inputs);

	TSet<uint32> AllChannels = ScriptA.WrittenChannels;
	AllChannels.Append(ScriptB.WrittenChannels);
	TMap<uint32, FChannelRecord> Records;
	for (uint32 Key : AllChannels)
	{
		Records.Add(Key);
	}

	// Pass 1: run every instance count twice per compilation. The runtime seeds rand from the clock, so a channel that
	// changes between two runs of the same bytecode depends on rand; collecting that over all counts first matters
	// because a small run can repeat a random value by chance.
	struct FSizeRuns
	{
		int32 Size = 0;
		FRunResult A1;
		FRunResult A2;
		FRunResult B1;
		FRunResult B2;
	};
	TArray<TUniquePtr<FSizeRuns>> AllRuns;
	TSet<uint32> Nondeterministic;
	TSet<int32> NondeterministicDataSets;
	for (int32 Size : Sizes)
	{
		TUniquePtr<FSizeRuns>& Runs = AllRuns.Add_GetRef(MakeUnique<FSizeRuns>());
		Runs->Size = Size;
		RunScript(ScriptA, Inputs, Usage, Size, Runs->A1);
		RunScript(ScriptA, Inputs, Usage, Size, Runs->A2);
		RunScript(ScriptB, Inputs, Usage, Size, Runs->B1);
		RunScript(ScriptB, Inputs, Usage, Size, Runs->B2);
		FindNondeterministic(Runs->A1, Runs->A2, Nondeterministic);
		FindNondeterministic(Runs->B1, Runs->B2, Nondeterministic);
		for (int32 DataSet = 0; DataSet < Usage.Num(); ++DataSet)
		{
			if (Runs->A1.NumOutputs[DataSet] != Runs->A2.NumOutputs[DataSet] || Runs->B1.NumOutputs[DataSet] != Runs->B2.NumOutputs[DataSet])
			{
				NondeterministicDataSets.Add(DataSet);
			}
		}
	}

	// rand that feeds a kill decision makes the instance count random too, but two runs can still agree by chance, so a data
	// set with any rand-dependent channel never has its instance count compared.
	for (uint32 Key : Nondeterministic)
	{
		int32 DataSet = 0;
		int32 Type = 0;
		int32 Register = 0;
		SplitChannelKey(Key, DataSet, Type, Register);
		NondeterministicDataSets.Add(DataSet);
	}

	// Pass 2: compare the deterministic channels and instance counts.
	bool bAnyOutputWritten = false;
	TArray<FString> DataSetCountMismatches;
	for (const TUniquePtr<FSizeRuns>& Runs : AllRuns)
	{
		const int32 Size = Runs->Size;
		const FRunResult& RunA1 = Runs->A1;
		const FRunResult& RunB1 = Runs->B1;
		for (int32 DataSet = 0; DataSet < Usage.Num(); ++DataSet)
		{
			const int32 CountA = RunA1.NumOutputs[DataSet];
			const int32 CountB = RunB1.NumOutputs[DataSet];
			bAnyOutputWritten |= CountA > 0 || CountB > 0;
			if (CountA != CountB && !NondeterministicDataSets.Contains(DataSet))
			{
				DataSetCountMismatches.Add(FString::Printf(TEXT("dataset %d with %d instances: %s outputs %d instances, %s outputs %d"), DataSet, Size,
					ReferenceName, CountA, CandidateName, CountB));
			}
		}

		for (TPair<uint32, FChannelRecord>& Record : Records)
		{
			const uint32 Key = Record.Key;
			if (Nondeterministic.Contains(Key))
			{
				Promote(Record.Value, EChannelStatus::Nondeterministic, TEXT("differs between two runs of the same bytecode (rand?)"));
				continue;
			}
			const bool bWrittenA = ScriptA.WrittenChannels.Contains(Key);
			const bool bWrittenB = ScriptB.WrittenChannels.Contains(Key);
			if (bWrittenA != bWrittenB)
			{
				Promote(Record.Value, EChannelStatus::Mismatch, FString::Printf(TEXT("only %s writes it"), bWrittenA ? ReferenceName : CandidateName));
				continue;
			}

			int32 DataSet = 0;
			int32 Type = 0;
			int32 Register = 0;
			SplitChannelKey(Key, DataSet, Type, Register);
			// Different instance counts in a rand-dependent data set mean differently compacted outputs: nothing lines up.
			if (RunA1.NumOutputs[DataSet] != RunB1.NumOutputs[DataSet] && NondeterministicDataSets.Contains(DataSet))
			{
				continue;
			}
			const TArray<uint32>& ValuesA = RunA1.Channels[Key];
			const TArray<uint32>& ValuesB = RunB1.Channels[Key];
			const int32 Count = FMath::Min(RunA1.NumOutputs[DataSet], RunB1.NumOutputs[DataSet]);
			for (int32 Instance = 0; Instance < Count; ++Instance)
			{
				// Both scripts write this channel, so a claimed instance still holding the fill pattern was dropped by the
				// compiler or the VM optimizer; it must fail even when both scripts drop it the same way.
				const bool bUnwrittenA = ValuesA[Instance] == UnwrittenSentinel;
				const bool bUnwrittenB = ValuesB[Instance] == UnwrittenSentinel;
				if (bUnwrittenA || bUnwrittenB)
				{
					const TCHAR* Who = bUnwrittenA && bUnwrittenB ? TEXT("both") : (bUnwrittenA ? ReferenceName : CandidateName);
					Promote(Record.Value, EChannelStatus::Mismatch, FString::Printf(TEXT("run of %d, output instance %d: not written by %s (%s=%s %s=%s)"),
						Size, Instance, Who, ReferenceName, *FormatValue(Type, ValuesA[Instance]), CandidateName, *FormatValue(Type, ValuesB[Instance])));
					break;
				}
				double RelError = 0.0;
				const EValueMatch Match = CompareValues(Type, ValuesA[Instance], ValuesB[Instance], Options, RelError);
				if (Match == EValueMatch::Mismatch)
				{
					Promote(Record.Value, EChannelStatus::Mismatch, FString::Printf(TEXT("run of %d, output instance %d: %s=%s %s=%s"), Size, Instance,
						ReferenceName, *FormatValue(Type, ValuesA[Instance]), CandidateName, *FormatValue(Type, ValuesB[Instance])));
					break;
				}
				if (Match == EValueMatch::WithinTolerance)
				{
					Promote(Record.Value, EChannelStatus::WithinTolerance, FString());
					Record.Value.MaxRelError = FMath::Max(Record.Value.MaxRelError, RelError);
				}
			}
		}
	}

	Result.bExecuted = true;
	Result.NumChannels = Records.Num();
	TArray<uint32> MismatchKeys;
	for (const TPair<uint32, FChannelRecord>& Record : Records)
	{
		switch (Record.Value.Status)
		{
		case EChannelStatus::Identical:
			++Result.NumIdentical;
			break;
		case EChannelStatus::WithinTolerance:
			++Result.NumWithinTolerance;
			Result.MaxRelErrorWithinTolerance = FMath::Max(Result.MaxRelErrorWithinTolerance, Record.Value.MaxRelError);
			break;
		case EChannelStatus::Nondeterministic:
			++Result.NumNondeterministic;
			break;
		case EChannelStatus::Mismatch:
			++Result.NumMismatched;
			MismatchKeys.Add(Record.Key);
			break;
		}
	}
	// An instance-count difference is a mismatch even when every compared channel agrees on the common prefix.
	if (DataSetCountMismatches.Num() > 0 && Result.NumMismatched == 0)
	{
		Result.NumMismatched = 1;
	}
	MismatchKeys.Sort();

	FString& Report = Result.Report;
	Report += FString::Printf(TEXT("Exec compare %s vs %s: %d output channels, %d identical, %d within tolerance (max rel err %.3g), %d mismatched, %d nondeterministic\n"),
		ReferenceName, CandidateName, Result.NumChannels, Result.NumIdentical, Result.NumWithinTolerance, Result.MaxRelErrorWithinTolerance,
		Result.NumMismatched, Result.NumNondeterministic);
	Report += FString::Printf(TEXT("  instance counts run: %s; seed %u%s\n"), *FString::JoinBy(Sizes, TEXT(", "), [](int32 Size) { return FString::FromInt(Size); }),
		Options.Seed, Options.bNonFiniteInputs ? TEXT("; non-finite inputs on") : TEXT(""));
	if (!Types.Note.IsEmpty())
	{
		Report += FString::Printf(TEXT("  note: %s\n"), *Types.Note);
	}
	AppendFunctionNote(Report, ScriptA);
	if (ScriptB.ExtFunctionNames.Num() != ScriptA.ExtFunctionNames.Num())
	{
		AppendFunctionNote(Report, ScriptB);
	}
	if (Records.Num() > 0 && !bAnyOutputWritten)
	{
		Report += TEXT("  WARNING: no instance was output. The VM only writes outputs for instances claimed with AcquireIndex(DataSet, bValid); call it before OutputData*.\n");
	}
	for (const FString& CountMismatch : DataSetCountMismatches)
	{
		Report += FString::Printf(TEXT("  MISMATCH %s\n"), *CountMismatch);
	}
	for (int32 Index = 0; Index < MismatchKeys.Num() && Index < Options.MaxReportedChannels; ++Index)
	{
		Report += FString::Printf(TEXT("  MISMATCH %s: %s\n"), *DescribeChannel(MismatchKeys[Index]), *Records[MismatchKeys[Index]].Detail);
	}
	if (MismatchKeys.Num() > Options.MaxReportedChannels)
	{
		Report += FString::Printf(TEXT("  ... %d more mismatched channels\n"), MismatchKeys.Num() - Options.MaxReportedChannels);
	}
	return Result;
}

FVMExecResult ExecPrintVectorVM(const FVectorVMCompilationOutput& Output, const TCHAR* Name, uint32 CbufferBytes, const FVMExecDataTypes& Types,
	const FVMExecOptions& Options)
{
	using namespace VectorVMExecHarnessPrivate;

	FVMExecResult Result;
	const TArray<uint32> Parameters = BuildParameters(CbufferBytes, Types, Options);
	FPreparedScript Script;
	if (!PrepareScript(Output, Name, CbufferBytes, Parameters, Types, Options.bDumpOptimizedScript, Script, Result.Error))
	{
		return Result;
	}
	if (Options.bDumpOptimizedScript)
	{
		Result.Report += FString::Printf(TEXT("Optimized %s:\n%s\n"), Name, *Script.OptimizedScript);
	}
	Result.NumExternalFunctions = Script.ExtFunctions.Num();

	const int32 NumInstances = FMath::Max(Options.NumPrintedInstances, 1);
	FInputSet Inputs;
	BuildInputs(Script.Usage, NumInstances, Script.bUsesIDs, Types, Options, Inputs);
	FRunResult Run;
	RunScript(Script, Inputs, Script.Usage, NumInstances, Run);
	Result.bExecuted = true;
	Result.NumChannels = Script.WrittenChannels.Num();

	FString& Report = Result.Report;
	Report += FString::Printf(TEXT("Exec %s: %d instances, seed %u\n"), Name, NumInstances, Options.Seed);
	AppendFunctionNote(Report, Script);
	if (CbufferBytes > 0)
	{
		Report += FString::Printf(TEXT("  cbuffer (%u bytes) as float:"), CbufferBytes);
		for (int32 Index = 0; Index < Parameters.Num() && Index < 16; ++Index)
		{
			Report += FString::Printf(TEXT(" %g"), ChannelValueAsFloat(0, Parameters[Index]));
		}
		Report += Parameters.Num() > 16 ? TEXT(" ...\n") : TEXT("\n");
	}
	for (int32 DataSet = 0; DataSet < Inputs.DataSets.Num(); ++DataSet)
	{
		int32 RegisterIndex = 0;
		for (int32 Type = 0; Type < NumRegisterTypes; ++Type)
		{
			for (int32 Register = 0; Register <= Script.Usage[DataSet].MaxInput[Type]; ++Register, ++RegisterIndex)
			{
				const TArray<uint8>& Bytes = Inputs.DataSets[DataSet].Registers[RegisterIndex];
				Report += FString::Printf(TEXT("  in  %-28s:"), *DescribeChannel(MakeChannelKey(DataSet, Type, Register)));
				for (int32 Instance = 0; Instance < NumInstances; ++Instance)
				{
					uint32 Bits = 0;
					FMemory::Memcpy(&Bits, Bytes.GetData() + Instance * GetTypeStride(Type), GetTypeStride(Type));
					Report += Type == 1 ? FString::Printf(TEXT(" %d"), (int32)Bits) : FString::Printf(TEXT(" %g"), ChannelValueAsFloat(Type, Bits));
				}
				Report += TEXT("\n");
			}
		}
	}
	TArray<uint32> Keys = Script.WrittenChannels.Array();
	Keys.Sort();
	for (uint32 Key : Keys)
	{
		int32 DataSet = 0;
		int32 Type = 0;
		int32 Register = 0;
		SplitChannelKey(Key, DataSet, Type, Register);
		const TArray<uint32>& Values = Run.Channels[Key];
		Report += FString::Printf(TEXT("  out %-28s:"), *DescribeChannel(Key));
		for (int32 Instance = 0; Instance < Run.NumOutputs[DataSet]; ++Instance)
		{
			Report += Type == 1 ? FString::Printf(TEXT(" %d"), (int32)Values[Instance]) : FString::Printf(TEXT(" %g"), ChannelValueAsFloat(Type, Values[Instance]));
		}
		Report += TEXT("\n");
	}
	if (Keys.Num() > 0 && Run.NumOutputs.Num() > 0 && Run.NumOutputs[0] == 0)
	{
		Report += TEXT("  WARNING: no instance was output. The VM only writes outputs for instances claimed with AcquireIndex(DataSet, bValid); call it before OutputData*.\n");
	}
	return Result;
}
