// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VVMTestConfig.h"

#if WITH_VECTORVM_TESTS

#include "Misc/AutomationTest.h"
#include "VVMAssembler.h"
#include "VVMReference.h"
#include "VVMTestHarness.h"
#include "VVMTestValues.h"

/**
 * Programs where few or no temp registers stay live: acquireindex with nothing reading its index, results of
 * acquire_id / update_id / exec_index / external functions that nothing reads, and programs with no instructions
 * left after dead code removal. Compilers emit these for scripts that write no attributes (for example Niagara
 * modules compiled without a system). The optimizer must accept them and the VM must run them.
 */
namespace VVMTest::NoLiveTempsTests
{

using EOp = EVectorVMOp;
using EV = EValueKind;

constexpr EAutomationTestFlags GTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

static constexpr int32 GMaxInstances = 1000;
static constexpr int32 GInstanceCounts[] = { 1, 3, 4, 5, 37, GMaxInstances };

static constexpr uint32 GKeepAllBits = 0xFFFFFFFFu;
static constexpr uint32 GKillAllBits = 0u;

static FTestCase MakeCase(const FString& Name, int32 NumDataSets)
{
	FTestCase Case;
	Case.Program.Name = Name;
	Case.Inputs.SetNum(NumDataSets);
	Case.Outputs.SetNum(NumDataSets);
	return Case;
}

static FOperand AddConstant(FTestCase& Case, uint32 Bits)
{
	Case.Program.Constants.Add(Bits);
	return Const(static_cast<uint16>(Case.Program.Constants.Num() - 1));
}

/** Reads a new int column of data set 0 into DstReg. */
static void AddIntInput(FTestCase& Case, FAssembler& Asm, EV Kind, int32 Operand, uint16 DstReg)
{
	FDataSetBuffers& In = Case.Inputs[0];
	Asm.Input(EOp::inputdata_int32, 0, static_cast<uint16>(In.Ints.Num()), DstReg);
	In.Ints.Add(MakeColumn(Kind, Operand, GMaxInstances));
}

static void Finish(FTestCase& Case, FAssembler& Asm)
{
	Asm.Done();
	Case.Program.Bytecode = Asm.GetBytecode();
}

/** Optimizes, checks that the optimizer accepted the program, then runs it against the reference at every count. */
static FOptimizedProgram OptimizeAndRun(const FTestCase& Case)
{
	VVM_CONTEXT(Case.Program.Name);
	FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
	if (!VVM_CHECK(Optimized.ErrorFlags == 0) || !VVM_CHECK(Optimized.ContextData.Num() > 0))
	{
		return Optimized;
	}
	for (int32 NumInstances : GInstanceCounts)
	{
		RunAndCompare(Case, Optimized, NumInstances, GExactTolerance);
	}
	return Optimized;
}

/** Runs a program whose external function's result nobody reads, and checks that the VM still called it for every instance. */
static void OptimizeAndRunCountingCalls(FTestCase& Case)
{
	std::atomic<int32> VMInstanceCount = 0;
	Case.Program.ExternalFunctions[0].VMInstanceCount = &VMInstanceCount;
	// Comparing outputs cannot tell whether the call was kept, so check the bytecode and count the calls.
	VVM_CHECK(OptimizeAndRun(Case).ContainsOp(EOp::external_func_call));
	int32 ExpectedCount = 0;
	for (int32 NumInstances : GInstanceCounts)
	{
		ExpectedCount += NumInstances;
	}
	VVM_CHECK(VMInstanceCount.load() == ExpectedCount);
	Case.Program.ExternalFunctions[0].VMInstanceCount = nullptr;
}

/** Optimizes a program that dead code removal should empty: the optimizer must accept it and leave only done ops. */
static void CheckNothingLeft(const FTestCase& Case)
{
	VVM_CONTEXT(Case.Program.Name);
	const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
	VVM_CHECK(Optimized.ErrorFlags == 0);
	if (VVM_CHECK(!Optimized.OptimizedBytecode.IsEmpty()))
	{
		VVM_CHECK(static_cast<EOp>(Optimized.OptimizedBytecode[0]) == EOp::done);
	}
}

/** acquireindex is the only instruction left; this is what Niagara modules that write nothing compile to. */
static FTestCase MakeAcquireIndexOnlyCase(const FString& Name, uint32 KeepBits)
{
	FTestCase Case = MakeCase(Name, 1);
	FAssembler Asm;
	const FOperand Keep = AddConstant(Case, KeepBits);
	Asm.EnterStatScope(0);
	Asm.AcquireIndex(0, Keep, 0);
	Asm.ExitStatScope();
	Finish(Case, Asm);
	return Case;
}

VVM_AUTOMATION_TEST(FVVMNoLiveTempsAcquireIndexKeepAllTest, "VectorVM.NoLiveTemps.AcquireIndexOnlyKeepAll", GTestFlags)
bool FVVMNoLiveTempsAcquireIndexKeepAllTest::RunTest(const FString& Parameters)
{
	OptimizeAndRun(MakeAcquireIndexOnlyCase(TEXT("acquireindex_only_keep_all"), GKeepAllBits));
	return true;
}

VVM_AUTOMATION_TEST(FVVMNoLiveTempsAcquireIndexKillAllTest, "VectorVM.NoLiveTemps.AcquireIndexOnlyKillAll", GTestFlags)
bool FVVMNoLiveTempsAcquireIndexKillAllTest::RunTest(const FString& Parameters)
{
	OptimizeAndRun(MakeAcquireIndexOnlyCase(TEXT("acquireindex_only_kill_all"), GKillAllBits));
	return true;
}

VVM_AUTOMATION_TEST(FVVMNoLiveTempsAcquireIndexFromInputTest, "VectorVM.NoLiveTemps.AcquireIndexFromInputNoOutputs", GTestFlags)
bool FVVMNoLiveTempsAcquireIndexFromInputTest::RunTest(const FString& Parameters)
{
	FTestCase Case = MakeCase(TEXT("acquireindex_from_input_no_outputs"), 1);
	FAssembler Asm;
	AddIntInput(Case, Asm, EV::Bool, 0, 0);
	Asm.AcquireIndex(0, Reg(0), 1);
	Finish(Case, Asm);
	OptimizeAndRun(Case);
	return true;
}

VVM_AUTOMATION_TEST(FVVMNoLiveTempsSecondDataSetTest, "VectorVM.NoLiveTemps.AcquireIndexOnSecondDataSetOnly", GTestFlags)
bool FVVMNoLiveTempsSecondDataSetTest::RunTest(const FString& Parameters)
{
	// Data set 0 has outputs, data set 1 only an acquireindex: the runtime still needs per-chunk state for data set 1.
	FTestCase Case = MakeCase(TEXT("acquireindex_second_dataset_only"), 2);
	FAssembler Asm;
	AddIntInput(Case, Asm, EV::Bool, 0, 0);
	AddIntInput(Case, Asm, EV::Int, 1, 1);
	Asm.AcquireIndex(0, AddConstant(Case, GKeepAllBits), 2);
	Asm.Output(EOp::outputdata_int32, 0, 2, Reg(1), 0);
	Case.Outputs[0].NumInts = 1;
	Asm.AcquireIndex(1, Reg(0), 3);
	Finish(Case, Asm);
	OptimizeAndRun(Case);
	return true;
}

VVM_AUTOMATION_TEST(FVVMNoLiveTempsUnusedResultsTest, "VectorVM.NoLiveTemps.UnusedExecIndexAndExternalFunctionResults", GTestFlags)
bool FVVMNoLiveTempsUnusedResultsTest::RunTest(const FString& Parameters)
{
	FTestCase Case = MakeCase(TEXT("unused_exec_index_and_external_function_results"), 1);
	FTestExternalFunction& Function = Case.Program.ExternalFunctions.AddDefaulted_GetRef();
	Function.NumInputs = 1;
	Function.NumOutputs = 1;
	Function.Function = [](TConstArrayView<uint32> Inputs, TArrayView<uint32> Outputs)
	{
		Outputs[0] = Inputs[0] * 3u;
	};

	FAssembler Asm;
	AddIntInput(Case, Asm, EV::Int, 0, 0);
	Asm.ExecIndex(1);
	Asm.ExternalFunctionCall(0, { Reg(0) }, { 2 });
	Asm.AcquireIndex(0, AddConstant(Case, GKeepAllBits), 3);
	Finish(Case, Asm);
	OptimizeAndRunCountingCalls(Case);
	return true;
}

VVM_AUTOMATION_TEST(FVVMNoLiveTempsAcquireIDTest, "VectorVM.NoLiveTemps.AcquireIDWithUnusedResults", GTestFlags)
bool FVVMNoLiveTempsAcquireIDTest::RunTest(const FString& Parameters)
{
	FTestCase Case = MakeCase(TEXT("acquire_id_unused_results"), 1);
	FAssembler Asm;
	Asm.AcquireIndex(0, AddConstant(Case, GKeepAllBits), 0);
	Asm.AcquireID(0, 1, 2);
	Case.IDs.SetNum(1);
	Case.IDs[0] = MakeIDTables(GMaxInstances, 2 * GMaxInstances + 64, INDEX_NONE);
	Finish(Case, Asm);
	OptimizeAndRun(Case);
	return true;
}

VVM_AUTOMATION_TEST(FVVMNoLiveTempsAcquireIDOneResultUsedTest, "VectorVM.NoLiveTemps.AcquireIDWithOneResultUsed", GTestFlags)
bool FVVMNoLiveTempsAcquireIDOneResultUsedTest::RunTest(const FString& Parameters)
{
	// The unread result must not share a register with the one an output reads, whichever of the two it is.
	for (int32 UsedResult = 0; UsedResult < 2; ++UsedResult)
	{
		FTestCase Case = MakeCase(UsedResult == 0 ? TEXT("acquire_id_first_result_used") : TEXT("acquire_id_second_result_used"), 1);
		FAssembler Asm;
		Asm.AcquireIndex(0, AddConstant(Case, GKeepAllBits), 0);
		Asm.AcquireID(0, 1, 2);
		Asm.Output(EOp::outputdata_int32, 0, 0, Reg(static_cast<uint16>(1 + UsedResult)), 0);
		Case.Outputs[0].NumInts = 1;
		Case.IDs.SetNum(1);
		Case.IDs[0] = MakeIDTables(GMaxInstances, 2 * GMaxInstances + 64, INDEX_NONE);
		Finish(Case, Asm);
		OptimizeAndRun(Case);
	}
	return true;
}

VVM_AUTOMATION_TEST(FVVMNoLiveTempsExternalResultOverwrittenTest, "VectorVM.NoLiveTemps.ExternalFunctionResultOverwrittenBeforeRead", GTestFlags)
bool FVVMNoLiveTempsExternalResultOverwrittenTest::RunTest(const FString& Parameters)
{
	// The external function's result register is written again before anything reads it; the call itself stays.
	FTestCase Case = MakeCase(TEXT("external_function_result_overwritten"), 1);
	FTestExternalFunction& Function = Case.Program.ExternalFunctions.AddDefaulted_GetRef();
	Function.NumInputs = 1;
	Function.NumOutputs = 1;
	Function.Function = [](TConstArrayView<uint32> Inputs, TArrayView<uint32> Outputs)
	{
		Outputs[0] = Inputs[0] * 3u;
	};

	FAssembler Asm;
	AddIntInput(Case, Asm, EV::Int, 0, 0);
	Asm.AcquireIndex(0, AddConstant(Case, GKeepAllBits), 1);
	Asm.ExternalFunctionCall(0, { Reg(0) }, { 2 });
	Asm.Op(EOp::addi, { Reg(0), Reg(0) }, 2);
	Asm.Output(EOp::outputdata_int32, 0, 1, Reg(2), 0);
	Case.Outputs[0].NumInts = 1;
	Finish(Case, Asm);
	// The output reads the addi, not the call.
	OptimizeAndRunCountingCalls(Case);
	return true;
}

VVM_AUTOMATION_TEST(FVVMNoLiveTempsUpdateIDTest, "VectorVM.NoLiveTemps.UpdateIDWithoutOutputs", GTestFlags)
bool FVVMNoLiveTempsUpdateIDTest::RunTest(const FString& Parameters)
{
	FTestCase Case = MakeCase(TEXT("update_id_without_outputs"), 1);
	FAssembler Asm;
	AddIntInput(Case, Asm, EV::Bool, 0, 0);
	FDataSetBuffers& In = Case.Inputs[0];
	Asm.Input(EOp::inputdata_int32, 0, static_cast<uint16>(In.Ints.Num()), 1);
	TArray<uint32>& IDColumn = In.Ints.AddDefaulted_GetRef();
	for (int32 Instance = 0; Instance < GMaxInstances; ++Instance)
	{
		IDColumn.Add(static_cast<uint32>(MakeUniqueID(Instance)));
	}
	AddIntInput(Case, Asm, EV::Int, 2, 2);
	Asm.AcquireIndex(0, Reg(0), 3);
	Asm.UpdateID(0, 1, 2);
	Case.IDs.SetNum(1);
	Case.IDs[0] = MakeIDTables(5, GMaxInstances + 64, 7);
	Finish(Case, Asm);
	OptimizeAndRun(Case);
	return true;
}

/** Programs whose instructions are all removed: the optimizer must succeed and leave only done ops; there is nothing to run. */
VVM_AUTOMATION_TEST(FVVMNoLiveTempsNothingLeftTest, "VectorVM.NoLiveTemps.NoInstructionsLeftAfterDeadCodeRemoval", GTestFlags)
bool FVVMNoLiveTempsNothingLeftTest::RunTest(const FString& Parameters)
{
	{
		FTestCase Case = MakeCase(TEXT("stat_scopes_only"), 0);
		FAssembler Asm;
		Asm.EnterStatScope(0);
		Asm.ExitStatScope();
		Finish(Case, Asm);
		CheckNothingLeft(Case);
	}
	{
		FTestCase Case = MakeCase(TEXT("dead_input_and_op"), 1);
		FAssembler Asm;
		FDataSetBuffers& In = Case.Inputs[0];
		Asm.Input(EOp::inputdata_float, 0, 0, 0);
		In.Floats.Add(MakeColumn(EV::Float, 0, GMaxInstances));
		Asm.Op(EOp::add, { Reg(0), Reg(0) }, 1);
		Finish(Case, Asm);
		CheckNothingLeft(Case);
	}
	return true;
}

} // namespace VVMTest::NoLiveTempsTests

#endif // WITH_VECTORVM_TESTS
