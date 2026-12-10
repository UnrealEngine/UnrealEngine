// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VVMTestConfig.h"

#if WITH_VECTORVM_TESTS

#include "Misc/AutomationTest.h"
#include "VVMAssembler.h"
#include "VVMReference.h"
#include "VVMTestHarness.h"
#include "VVMTestValues.h"
#include "VectorVMBridge.h"
#include "VectorVMOptimizedProgram.h"
#include "VectorVMTypes.h"

namespace VVMTest::VerifierTests
{

using EOp = EVectorVMOp;

constexpr EAutomationTestFlags GTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

/** Inputs, an op, an external function call, acquireindex and outputs: one instruction of every kind the verifier decodes. */
static FTestProgram MakeProgram()
{
	FTestProgram Program;
	Program.Name = TEXT("verifier");
	Program.Constants.Add(0xFFFFFFFFu);   // keep-all mask
	Program.Constants.Add(0x40000000u);   // 2.0f

	FTestExternalFunction& Function = Program.ExternalFunctions.AddDefaulted_GetRef();
	Function.NumInputs = 2;
	Function.NumOutputs = 1;
	Function.Function = [](TConstArrayView<uint32> Inputs, TArrayView<uint32> Outputs)
	{
		Outputs[0] = Inputs[0] + Inputs[1];
	};

	FAssembler Asm;
	Asm.Input(EOp::inputdata_float, 0, 0, 0);
	Asm.Input(EOp::inputdata_int32, 0, 0, 1);
	Asm.Op(EOp::mul, { Reg(0), Const(1) }, 2);
	Asm.ExternalFunctionCall(0, { Reg(1), Reg(1) }, { 3 });
	Asm.AcquireIndex(0, Const(0), 4);
	Asm.Output(EOp::outputdata_float, 0, 4, Reg(2), 0);
	Asm.Output(EOp::outputdata_int32, 0, 4, Reg(3), 0);
	Asm.Done();
	Program.Bytecode = Asm.GetBytecode();
	return Program;
}

/** Position of the first Op in MakeProgram's optimized bytecode, found by walking its instructions; INDEX_NONE if absent. */
static int32 FindOp(const TArray<uint8>& Bytecode, EOp Op)
{
	int32 Pos = 0;
	while (Pos < Bytecode.Num())
	{
		const EOp Current = static_cast<EOp>(Bytecode[Pos]);
		if (Current == Op)
		{
			return Pos;
		}
		switch (Current)
		{
		case EOp::acquireindex:        Pos += 4; break;
		case EOp::mul:                 Pos += 7; break;
		case EOp::update_id:           Pos += 6; break;
		case EOp::external_func_call:  Pos += 3 + 2 * 3; break;
		case EOp::outputdata_float:
		case EOp::outputdata_int32:
		case EOp::outputdata_half:
		case EOp::outputdata_float_from_half:
		case EOp::outputdata_half_from_half: Pos += 3 + 4 * Bytecode[Pos + 1]; break;
		default:                       return INDEX_NONE;
		}
	}
	return INDEX_NONE;
}

/** Byte offset of the bytecode inside frozen context data. */
static int32 GetBytecodeOffset(const TArray<uint8>& ContextData)
{
	VectorVM::Runtime::FVectorVMRuntimeContext Context;
	VectorVM::Bridge::ThawRuntimeContext(ContextData, Context);
	return static_cast<int32>(Context.OutputBytecode - ContextData.GetData());
}

static bool Rejects(const TCHAR* What, const TArray<uint8>& ContextData)
{
	FString Error;
	const bool bAccepted = VectorVM::Bridge::VerifyContextData(ContextData, &Error);
	if (bAccepted)
	{
		AddFailure(FString::Printf(TEXT("verifier accepted context data with %s"), What));
	}
	return !bAccepted;
}

/** Like Rejects, and the error must name the expected problem: corrupt data can also fail an earlier, unrelated check. */
static bool RejectsWith(const TCHAR* What, const TArray<uint8>& ContextData, const TCHAR* ExpectedError)
{
	FString Error;
	if (VectorVM::Bridge::VerifyContextData(ContextData, &Error))
	{
		AddFailure(FString::Printf(TEXT("verifier accepted context data with %s"), What));
		return false;
	}
	if (!Error.Contains(ExpectedError))
	{
		AddFailure(FString::Printf(TEXT("verifier rejected context data with %s for another reason: %s"), What, *Error));
		return false;
	}
	return true;
}

VVM_AUTOMATION_TEST(FVVMVerifierAcceptsOptimizerOutputTest, "VectorVM.Verifier.AcceptsOptimizerOutput", GTestFlags)
bool FVVMVerifierAcceptsOptimizerOutputTest::RunTest(const FString& Parameters)
{
	// Every other VectorVM test also runs its programs through the verifier, in AllocVectorVMState.
	const FOptimizedProgram Optimized = OptimizeProgram(MakeProgram());
	VVM_CHECK(Optimized.ErrorFlags == 0);
	FString Error;
	VVM_CHECK(VectorVM::Bridge::VerifyContextData(Optimized.ContextData, &Error));
	if (!Error.IsEmpty())
	{
		AddFailure(Error);
	}
	return true;
}

VVM_AUTOMATION_TEST(FVVMVerifierRejectsCorruptDataTest, "VectorVM.Verifier.RejectsCorruptContextData", GTestFlags)
bool FVVMVerifierRejectsCorruptDataTest::RunTest(const FString& Parameters)
{
	const FOptimizedProgram Optimized = OptimizeProgram(MakeProgram());
	const TArray<uint8>& Valid = Optimized.ContextData;
	if (!VVM_CHECK(Optimized.ErrorFlags == 0 && VectorVM::Bridge::VerifyContextData(Valid)))
	{
		return true;
	}
	const int32 BytecodeOffset = GetBytecodeOffset(Valid);

	Rejects(TEXT("no data"), TArray<uint8>());
	{
		TArray<uint8> Data(Valid.GetData(), 16);
		Rejects(TEXT("a truncated header"), Data);
	}
	{
		TArray<uint8> Data(Valid.GetData(), Valid.Num() - 16);
		Rejects(TEXT("truncated tables"), Data);
	}
	{
		// NumBytecodeBytes is the first header field: one byte cannot hold the done ops the runtime reads ahead into.
		TArray<uint8> Data = Valid;
		Data[0] = 1;
		Data[1] = Data[2] = Data[3] = 0;
		Rejects(TEXT("bytecode cut short"), Data);
	}
	{
		TArray<uint8> Data = Valid;
		Data[BytecodeOffset] = 0xFE;
		Rejects(TEXT("an unknown opcode"), Data);
	}
	{
		// Walk to the first op with register operands and point its first operand far outside the register table.
		TArray<uint8> Data = Valid;
		const int32 MulPos = FindOp(Optimized.OptimizedBytecode, EOp::mul);
		const int32 OpPos = BytecodeOffset + MulPos;
		if (VVM_CHECK(MulPos != INDEX_NONE))
		{
			Data[OpPos + 1] = 0xFF;
			Data[OpPos + 2] = 0x7F;
			Rejects(TEXT("a register operand outside the register table"), Data);
		}
	}
	{
		// The mul's output register redirected into the constant range would overwrite a shared constant buffer.
		TArray<uint8> Data = Valid;
		const int32 MulPos = FindOp(Optimized.OptimizedBytecode, EOp::mul);
		const int32 OpPos = BytecodeOffset + MulPos;
		if (VVM_CHECK(MulPos != INDEX_NONE) && VVM_CHECK(Optimized.NumConstsRemapped > 0))
		{
			const uint16 ConstReg = static_cast<uint16>(Optimized.NumTempRegisters);
			Data[OpPos + 5] = static_cast<uint8>(ConstReg & 0xFF);
			Data[OpPos + 6] = static_cast<uint8>(ConstReg >> 8);
			Rejects(TEXT("an op writing a constant register"), Data);
		}
	}
	{
		// External function table entries sized by MaxExtFnUsed: a call past the table must be caught.
		VectorVM::Runtime::FVectorVMRuntimeContext Context;
		VectorVM::Bridge::ThawRuntimeContext(Valid, Context);
		TArray<uint8> Data = Valid;
		const int32 TableOffset = static_cast<int32>(reinterpret_cast<const uint8*>(Context.ExtFnTable) - Valid.GetData());
		FVectorVMExtFunctionData Entry;
		FMemory::Memcpy(&Entry, Data.GetData() + TableOffset, sizeof(Entry));
		Entry.NumInputs = 40;
		FMemory::Memcpy(Data.GetData() + TableOffset, &Entry, sizeof(Entry));
		RejectsWith(TEXT("an external function with more operands than the decode buffer"), Data, TEXT("the decode buffer holds"));
	}
	{
		VectorVM::Runtime::FVectorVMRuntimeContext Context;
		VectorVM::Bridge::ThawRuntimeContext(Valid, Context);
		TArray<uint8> Data = Valid;
		const int32 TypeOffset = static_cast<int32>(reinterpret_cast<const uint8*>(Context.OutputRemapDataType) - Valid.GetData());
		Data[TypeOffset] = 7;
		Rejects(TEXT("an unknown output data type"), Data);
	}
	{
		// A 32-bit output op writing a buffer set up for halves would write past it.
		VectorVM::Runtime::FVectorVMRuntimeContext Context;
		VectorVM::Bridge::ThawRuntimeContext(Valid, Context);
		TArray<uint8> Data = Valid;
		const int32 TypeOffset = static_cast<int32>(reinterpret_cast<const uint8*>(Context.OutputRemapDataType) - Valid.GetData());
		for (uint32 OutputIdx = 0; OutputIdx < Context.NumOutputInstructions; ++OutputIdx)
		{
			Data[TypeOffset + 2 * OutputIdx] = 2;
			Data[TypeOffset + 2 * OutputIdx + 1] = 0;
		}
		RejectsWith(TEXT("32-bit outputs to half buffers"), Data, TEXT("output register"));
	}
	{
		// MakeProgram writes one float and one int output; swapping their data types sends each op to the other buffers.
		VectorVM::Runtime::FVectorVMRuntimeContext Context;
		VectorVM::Bridge::ThawRuntimeContext(Valid, Context);
		TArray<uint8> Data = Valid;
		const int32 TypeOffset = static_cast<int32>(reinterpret_cast<const uint8*>(Context.OutputRemapDataType) - Valid.GetData());
		for (uint32 OutputIdx = 0; OutputIdx < Context.NumOutputInstructions; ++OutputIdx)
		{
			Data[TypeOffset + 2 * OutputIdx] ^= 1;
		}
		RejectsWith(TEXT("float and int output data types swapped"), Data, TEXT("output register"));
	}
	{
		// An output register with no destination has a null pointer at run time.
		VectorVM::Runtime::FVectorVMRuntimeContext Context;
		VectorVM::Bridge::ThawRuntimeContext(Valid, Context);
		TArray<uint8> Data = Valid;
		const int32 DstOffset = static_cast<int32>(reinterpret_cast<const uint8*>(Context.OutputRemapDst) - Valid.GetData());
		for (uint32 OutputIdx = 0; OutputIdx < Context.NumOutputInstructions; ++OutputIdx)
		{
			Data[DstOffset + 2 * OutputIdx] = 0xFF;
			Data[DstOffset + 2 * OutputIdx + 1] = 0xFF;
		}
		RejectsWith(TEXT("outputs with no destination"), Data, TEXT("output register"));
	}
	{
		VectorVM::Runtime::FVectorVMRuntimeContext Context;
		VectorVM::Bridge::ThawRuntimeContext(Valid, Context);
		TArray<uint8> Data = Valid;
		const int32 RemapOffset = static_cast<int32>(reinterpret_cast<const uint8*>(Context.ConstRemap[1]) - Valid.GetData());
		if (VVM_CHECK(Context.NumConstsRemapped > 0))
		{
			Data[RemapOffset] = 0xFF;
			Data[RemapOffset + 1] = 0xFF;
			RejectsWith(TEXT("a constant remapped from outside the constant tables"), Data, TEXT("are allocated"));
		}
	}
	{
		// NumTempRegisters is the uint32 at byte 10 of the serialized header.
		TArray<uint8> Data = Valid;
		Data[10] = 0;
		Data[11] = 0;
		Data[12] = 2;
		Data[13] = 0;
		RejectsWith(TEXT("more temp registers than 16-bit registers address"), Data, TEXT("temp registers"));
	}
	{
		// NumDummyRegsReq is the uint32 at byte 34 of the serialized header.
		TArray<uint8> Data = Valid;
		Data[34] = 0xFF;
		Data[35] = 0xFF;
		RejectsWith(TEXT("more dummy registers than any call has operands"), Data, TEXT("dummy registers"));
	}
	return true;
}

/** Points the register operand at OperandOffset bytes into the first Op at the first constant register; the verifier must reject it. */
static void RejectsConstantOperand(const TCHAR* What, const FTestProgram& Program, EOp Op, int32 OperandOffset)
{
	VVM_CONTEXT(What);
	const FOptimizedProgram Optimized = OptimizeProgram(Program);
	if (!VVM_CHECK(Optimized.ErrorFlags == 0 && VectorVM::Bridge::VerifyContextData(Optimized.ContextData)) || !VVM_CHECK(Optimized.NumConstsRemapped > 0))
	{
		return;
	}
	const int32 OpPos = FindOp(Optimized.OptimizedBytecode, Op);
	if (!VVM_CHECK(OpPos != INDEX_NONE))
	{
		return;
	}
	TArray<uint8> Data = Optimized.ContextData;
	const int32 OperandPos = GetBytecodeOffset(Data) + OpPos + OperandOffset;
	const uint16 ConstReg = static_cast<uint16>(Optimized.NumTempRegisters);
	Data[OperandPos] = static_cast<uint8>(ConstReg & 0xFF);
	Data[OperandPos + 1] = static_cast<uint8>(ConstReg >> 8);
	RejectsWith(What, Data, TEXT("a value per instance"));
}

VVM_AUTOMATION_TEST(FVVMVerifierRejectsSharedSourcesTest, "VectorVM.Verifier.RejectsConstantsWhereOpsReadEveryInstance", GTestFlags)
bool FVVMVerifierRejectsSharedSourcesTest::RunTest(const FString& Parameters)
{
	// These ops read one value per instance whether or not the register advances, so a 16-byte constant register or
	// no-advance input would be read past its end.
	{
		FTestProgram Program;
		Program.Name = TEXT("verifier_half_output");
		Program.Constants.Add(0xFFFFFFFFu);
		FAssembler Asm;
		Asm.Input(EOp::inputdata_half, 0, 0, 0);
		Asm.AcquireIndex(0, Const(0), 1);
		Asm.Output(EOp::outputdata_float, 0, 1, Reg(0), 0);
		Asm.Done();
		Program.Bytecode = Asm.GetBytecode();
		// outputdata_float_from_half: count(1) data set(1) source(2) destination(2)
		RejectsConstantOperand(TEXT("a constant source for outputdata_float_from_half"), Program, EOp::outputdata_float_from_half, 3);
	}
	{
		FTestProgram Program;
		Program.Name = TEXT("verifier_update_id");
		Program.Constants.Add(0xFFFFFFFFu);
		FAssembler Asm;
		Asm.Input(EOp::inputdata_int32, 0, 0, 0);
		Asm.Input(EOp::inputdata_int32, 0, 1, 1);
		Asm.AcquireIndex(0, Const(0), 2);
		Asm.UpdateID(0, 0, 1);
		Asm.Done();
		Program.Bytecode = Asm.GetBytecode();
		// update_id: ID index register(2) acquireindex register(2) data set(1)
		RejectsConstantOperand(TEXT("a constant ID index register for update_id"), Program, EOp::update_id, 1);
	}
	return true;
}

VVM_AUTOMATION_TEST(FVVMVerifierUncalledExternalFunctionsTest, "VectorVM.Verifier.AcceptsUncalledExternalFunctions", GTestFlags)
bool FVVMVerifierUncalledExternalFunctionsTest::RunTest(const FString& Parameters)
{
	// The caller's function table can be longer than the functions the bytecode calls; the state must hold all of it.
	constexpr int32 NumInstances = 37;
	FTestCase Case;
	Case.Program = MakeProgram();
	FTestExternalFunction& Uncalled = Case.Program.ExternalFunctions.AddDefaulted_GetRef();
	Uncalled.NumInputs = 1;
	Uncalled.NumOutputs = 1;
	Uncalled.Function = [](TConstArrayView<uint32> Inputs, TArrayView<uint32> Outputs)
	{
		Outputs[0] = Inputs[0];
	};
	FDataSetBuffers& In = Case.Inputs.AddDefaulted_GetRef();
	In.Floats.Add(MakeColumn(EValueKind::Float, 0, NumInstances));
	In.Ints.Add(MakeColumn(EValueKind::Int, 1, NumInstances));
	FOutputLayout& Out = Case.Outputs.AddDefaulted_GetRef();
	Out.NumFloats = 1;
	Out.NumInts = 1;

	const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
	if (!VVM_CHECK(Optimized.ErrorFlags == 0) || !VVM_CHECK(Optimized.NumExtFns == 2 && Optimized.MaxExtFnUsed == 0))
	{
		return true;
	}
	FString Error;
	if (!VVM_CHECK(VectorVM::Bridge::VerifyContextData(Optimized.ContextData, &Error)))
	{
		AddFailure(Error);
		return true;
	}
	RunAndCompare(Case, Optimized, NumInstances, GExactTolerance);
	return true;
}

VVM_AUTOMATION_TEST(FVVMFreezeOptimizedProgramTest, "VectorVM.Verifier.FreezeOptimizedProgramMatchesOptimizer", GTestFlags)
bool FVVMFreezeOptimizedProgramTest::RunTest(const FString& Parameters)
{
	// A shader format that optimizes on its own returns the same tables the optimizer keeps; freezing them must give the
	// optimizer's context data byte for byte.
	const FTestProgram Program = MakeProgram();
	const FOptimizedProgram Optimized = OptimizeProgram(Program);
	if (!VVM_CHECK(Optimized.ErrorFlags == 0))
	{
		return true;
	}

	VectorVM::Runtime::FVectorVMRuntimeContext Context;
	VectorVM::Bridge::ThawRuntimeContext(Optimized.ContextData, Context);

	FVectorVMOptimizedProgram OptimizedProgram;
	OptimizedProgram.Bytecode = TArray<uint8>(Context.OutputBytecode, Context.NumBytecodeBytes);
	OptimizedProgram.ConstRemap = TArray<uint16>(Context.ConstRemap[1], Context.NumConstsRemapped);
	OptimizedProgram.InputRemapTable = TArray<uint16>(Context.InputRemapTable, Context.NumInputsRemapped);
	OptimizedProgram.InputDataSetOffsets = TArray<uint16>(Context.InputDataSetOffsets, Context.NumInputDataSets * 8);
	OptimizedProgram.OutputRemapDataSetIdx = TArray<uint8>(Context.OutputRemapDataSetIdx, Context.NumOutputsRemapped);
	OptimizedProgram.OutputRemapDataType = TArray<uint16>(Context.OutputRemapDataType, Context.NumOutputsRemapped);
	OptimizedProgram.OutputRemapDst = TArray<uint16>(Context.OutputRemapDst, Context.NumOutputsRemapped);
	TArray<FVectorVMExtFunctionData> ExtFnTable;
	for (const FTestExternalFunction& Function : Program.ExternalFunctions)
	{
		OptimizedProgram.ExtFnNumInputs.Add(Function.NumInputs);
		OptimizedProgram.ExtFnNumOutputs.Add(Function.NumOutputs);
		FVectorVMExtFunctionData& Entry = ExtFnTable.AddZeroed_GetRef();
		Entry.NumInputs = Function.NumInputs;
		Entry.NumOutputs = Function.NumOutputs;
	}
	OptimizedProgram.MaxOutputDataSet = Context.MaxOutputDataSet;
	OptimizedProgram.NumConstsAlloced = Context.NumConstsAlloced;
	OptimizedProgram.NumTempRegisters = Context.NumTempRegisters;
	OptimizedProgram.NumNoAdvanceInputs = Context.NumNoAdvanceInputs;
	OptimizedProgram.NumOutputInstructions = Context.NumOutputInstructions;
	OptimizedProgram.MaxExtFnRegisters = Context.MaxExtFnRegisters;
	OptimizedProgram.NumDummyRegsReq = Context.NumDummyRegsReq;
	OptimizedProgram.MaxExtFnUsed = Context.MaxExtFnUsed;
	OptimizedProgram.Flags = Context.Flags;

	TArray<uint8> Frozen;
	FString Error;
	if (VVM_CHECK(VectorVM::Bridge::FreezeOptimizedProgram(OptimizedProgram, ExtFnTable, Context.HashId, Frozen, &Error)))
	{
		VVM_CHECK(Frozen == Optimized.ContextData);
	}
	else
	{
		AddFailure(Error);
	}

	// The consuming overload freezes the same bytes and leaves the caller's program empty.
	FVectorVMOptimizedProgram Consumed = OptimizedProgram;
	TArray<uint8> FrozenFromConsumed;
	VVM_CHECK(VectorVM::Bridge::FreezeOptimizedProgram(MoveTemp(Consumed), ExtFnTable, Context.HashId, FrozenFromConsumed));
	VVM_CHECK(FrozenFromConsumed == Frozen);
	VVM_CHECK(Consumed.IsEmpty());

	// A caller whose function table disagrees with the one the program was built for must not get context data.
	ExtFnTable[0].NumInputs += 1;
	VVM_CHECK(!VectorVM::Bridge::FreezeOptimizedProgram(OptimizedProgram, ExtFnTable, Context.HashId, Frozen));
	VVM_CHECK(Frozen.IsEmpty());
	return true;
}

} // namespace VVMTest::VerifierTests

#endif // WITH_VECTORVM_TESTS
