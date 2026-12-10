// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VVMTestConfig.h"

#if WITH_VECTORVM_TESTS

#include "Misc/AutomationTest.h"
#include "VVMAssembler.h"
#include "VVMReference.h"
#include "VVMTestHarness.h"
#include "VVMTestValues.h"

namespace VVMTest::ChunkingTests
{

using EOp = EVectorVMOp;
using EV = EValueKind;

constexpr EAutomationTestFlags GTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

/**
 * Large enough that the many-temps programs below need several chunks at the default 64 KB page, and that the
 * largest counts (4C+6) fit in the input columns. Every instance needs a distinct persistent ID in the ID tests.
 */
static constexpr int32 GProbeInstances = 32768;
static_assert(GProbeInstances <= GIDSpace, "MakeUniqueID must give every probe instance a distinct ID");
static constexpr int32 GNumLiveTemps = 48;

enum class EChunkProgramFlags : uint8
{
	None = 0,
	KillFromInput = 1 << 0,
	ExecIndex = 1 << 1,
	SecondDataSet = 1 << 2,
	UpdateID = 1 << 3,
	AcquireID = 1 << 4,
};
ENUM_CLASS_FLAGS(EChunkProgramFlags);

/**
 * Keeps GNumLiveTemps temps live at once so that chunks are small: t_k = mad(in0, Ck, Dk) feeds a running sum s,
 * and then a second reduction that reads every t_k again.
 */
static FTestCase MakeManyTempsCase(const FString& Name, EChunkProgramFlags Flags, int32 NumInstances)
{
	FTestCase Case;
	Case.Program.Name = Name;
	Case.Inputs.SetNum(1);
	Case.Outputs.SetNum(EnumHasAnyFlags(Flags, EChunkProgramFlags::SecondDataSet) ? 2 : 1);
	TArray<uint32>& Constants = Case.Program.Constants;
	Constants.Add(0xFFFFFFFFu);

	FAssembler Asm;
	FDataSetBuffers& In = Case.Inputs[0];
	In.Floats.Add(MakeColumn(EV::Float, 0, NumInstances));
	In.Floats.Add(MakeColumn(EV::Float, 1, NumInstances));
	Asm.Input(EOp::inputdata_float, 0, 0, 0);
	Asm.Input(EOp::inputdata_float, 0, 1, 1);

	FOperand Keep = Const(0);
	if (EnumHasAnyFlags(Flags, EChunkProgramFlags::KillFromInput))
	{
		Asm.Input(EOp::inputdata_int32, 0, (uint16)In.Ints.Num(), 2);
		In.Ints.Add(MakeColumn(EV::Bool, 2, NumInstances));
		Keep = Reg(2);
	}

	constexpr uint16 IDIndexReg = 3;
	constexpr uint16 IDTagReg = 4;
	if (EnumHasAnyFlags(Flags, EChunkProgramFlags::UpdateID))
	{
		Asm.Input(EOp::inputdata_int32, 0, (uint16)In.Ints.Num(), IDIndexReg);
		TArray<uint32>& IDColumn = In.Ints.AddDefaulted_GetRef();
		for (int32 Instance = 0; Instance < NumInstances; ++Instance)
		{
			IDColumn.Add((uint32)MakeUniqueID(Instance));
		}
		Asm.Input(EOp::inputdata_int32, 0, (uint16)In.Ints.Num(), IDTagReg);
		In.Ints.Add(MakeColumn(EV::Int, 4, NumInstances));
	}

	constexpr uint16 FirstTemp = 10;
	constexpr uint16 FirstPartialSum = 100;
	constexpr uint16 SumReg = FirstPartialSum + GNumLiveTemps - 2;
	constexpr uint16 FirstOut = 200;
	for (int32 Temp = 0; Temp < GNumLiveTemps; ++Temp)
	{
		Constants.Add(AsBits(0.25f * (float)(Temp + 1)));
		const FOperand Scale = Const((uint16)(Constants.Num() - 1));
		Constants.Add(AsBits((float)Temp - 7.5f));
		const FOperand Bias = Const((uint16)(Constants.Num() - 1));
		Asm.Op(EOp::mad, { Reg(0), Scale, Bias }, (uint16)(FirstTemp + Temp));
	}
	// Each partial sum gets its own register: in-place updates of one register are miscompiled (see VVMOpTests.cpp).
	Asm.Op(EOp::add, { Reg(FirstTemp), Reg(FirstTemp + 1) }, FirstPartialSum);
	for (int32 Temp = 2; Temp < GNumLiveTemps; ++Temp)
	{
		Asm.Op(EOp::add, { Reg((uint16)(FirstPartialSum + Temp - 2)), Reg((uint16)(FirstTemp + Temp)) }, (uint16)(FirstPartialSum + Temp - 1));
	}
	// Second reduction u = sum(t_k * s + in1). Every t_k is live until here and none of them is an output,
	// so Step 17 cannot alias them to output slots.
	for (int32 Temp = 0; Temp < GNumLiveTemps; ++Temp)
	{
		const uint16 Product = (uint16)(FirstOut + 2 * Temp);
		Asm.Op(EOp::mad, { Reg((uint16)(FirstTemp + Temp)), Reg(SumReg), Reg(1) }, Product);
		if (Temp > 0)
		{
			const uint16 Previous = Temp == 1 ? (uint16)FirstOut : (uint16)(FirstOut + 2 * Temp - 1);
			Asm.Op(EOp::add, { Reg(Previous), Reg(Product) }, (uint16)(Product + 1));
		}
	}
	constexpr uint16 SecondSumReg = FirstOut + 2 * GNumLiveTemps - 1;

	constexpr uint16 IndexReg = 400;
	Asm.AcquireIndex(0, Keep, IndexReg);
	FOutputLayout& Layout = Case.Outputs[0];
	Asm.Output(EOp::outputdata_float, 0, IndexReg, Reg(SecondSumReg), (uint16)Layout.NumFloats++);
	Asm.Output(EOp::outputdata_float, 0, IndexReg, Reg(SumReg), (uint16)Layout.NumFloats++);

	if (EnumHasAnyFlags(Flags, EChunkProgramFlags::ExecIndex))
	{
		Asm.ExecIndex(60);
		Asm.Output(EOp::outputdata_int32, 0, IndexReg, Reg(60), (uint16)Layout.NumInts++);
	}

	if (EnumHasAnyFlags(Flags, EChunkProgramFlags::UpdateID))
	{
		Asm.UpdateID(0, IDIndexReg, IDTagReg);
		Case.IDs.SetNum(1);
		Case.IDs[0] = MakeIDTables(5, NumInstances + 64, 7);
	}

	if (EnumHasAnyFlags(Flags, EChunkProgramFlags::AcquireID))
	{
		constexpr uint16 AcquiredIDReg = 63;
		constexpr uint16 AcquiredTagReg = 64;
		Asm.AcquireID(0, AcquiredIDReg, AcquiredTagReg);
		Asm.Output(EOp::outputdata_int32, 0, IndexReg, Reg(AcquiredIDReg), (uint16)Layout.NumInts++);
		Asm.Output(EOp::outputdata_int32, 0, IndexReg, Reg(AcquiredTagReg), (uint16)Layout.NumInts++);
		Case.IDs.SetNum(1);
		Case.IDs[0] = MakeIDTables(NumInstances, 2 * NumInstances + 64, INDEX_NONE);
	}

	if (EnumHasAnyFlags(Flags, EChunkProgramFlags::SecondDataSet))
	{
		Constants.Add(AsBits(0.0f));
		Asm.Op(EOp::cmplt, { Reg(1), Const((uint16)(Constants.Num() - 1)) }, 61);
		Asm.AcquireIndex(1, Reg(61), 62);
		Asm.Output(EOp::outputdata_float, 1, 62, Reg(1), 0);
		Asm.Output(EOp::outputdata_float, 1, 62, Reg(SumReg), 1);
		Case.Outputs[1].NumFloats = 2;
	}

	Asm.Done();
	Case.Program.Bytecode = Asm.GetBytecode();
	return Case;
}

/**
 * Largest NumInstances that still runs as one chunk, or 0 after reporting a failure. The runtime recomputes the chunk
 * size for every NumInstances (ceil(loops / chunks)), so the boundaries are found on real executions. MaxCount is the
 * largest instance count the caller runs; it must fit in the GProbeInstances-long input columns.
 */
static int32 FindCapacity(const FTestCase& Case, const FOptimizedProgram& Optimized, TFunctionRef<int32(int32)> MaxCount)
{
	const int32 Capacity = FindSingleChunkCapacity(Case, Optimized, GProbeInstances);
	VVM_CONTEXT(FString::Printf(TEXT("SingleChunkCapacity=%d NumTempRegisters=%u"), Capacity, Optimized.NumTempRegisters));
	if (!VVM_CHECK(Capacity > 8) || !VVM_CHECK(MaxCount(Capacity) <= GProbeInstances))
	{
		return 0;
	}
	return Capacity;
}

static int32 FindCapacity(const FTestCase& Case, const FOptimizedProgram& Optimized)
{
	return FindCapacity(Case, Optimized, [](int32 C) { return 3 * C + 2; });
}

/** Expected chunk count class for the design's boundary counts, given the single-chunk capacity C. */
static void CheckChunkCount(int32 NumInstances, int32 Capacity, uint32 NumChunks)
{
	VVM_CONTEXT(FString::Printf(TEXT("NumInstances=%d C=%d NumChunks=%u"), NumInstances, Capacity, NumChunks));
	if (NumInstances <= Capacity)
	{
		VVM_CHECK(NumChunks == 1);
	}
	else if (NumInstances >= 3 * Capacity)
	{
		VVM_CHECK(NumChunks >= 3);
	}
	else
	{
		VVM_CHECK(NumChunks >= 2);
	}
}

/** RunAndCompare on a fresh state, plus the chunk-count check. */
static void RunAtBoundary(const FTestCase& Case, const FOptimizedProgram& Optimized, int32 NumInstances, int32 Capacity, bool bCompareMaxUsedID = true)
{
	const uint32 MaxInstancesPerChunk = RunAndCompare(Case, Optimized, NumInstances, GFewUlpsTolerance, bCompareMaxUsedID);
	if (VVM_CHECK(MaxInstancesPerChunk > 0))
	{
		CheckChunkCount(NumInstances, Capacity, (uint32)((NumInstances + MaxInstancesPerChunk - 1) / MaxInstancesPerChunk));
	}
}

static FString CountsToString(TConstArrayView<int32> Counts)
{
	FString Result;
	for (int32 Count : Counts)
	{
		Result += FString::Printf(TEXT("%d "), Count);
	}
	return Result;
}

VVM_AUTOMATION_TEST(FVVMChunkingBoundaryCountsTest, "VectorVM.Chunking.ManyLiveTempsMatchReferenceAtEveryBoundaryCount", GTestFlags)
bool FVVMChunkingBoundaryCountsTest::RunTest(const FString& Parameters)
{
	FTestCase Case = MakeManyTempsCase(TEXT("many_temps"), EChunkProgramFlags::None, GProbeInstances);
	const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
	VVM_CHECK(Optimized.ErrorFlags == 0);
	VVM_CHECK(Optimized.NumTempRegisters >= (uint32)GNumLiveTemps);
	CheckGolden(TEXT("Chunking/many_temps"), Optimized);

	const int32 C = FindCapacity(Case, Optimized);
	if (C == 0)
	{
		return false;
	}
	const TArray<int32> Counts = GetChunkBoundaryInstanceCounts(C);
	VVM_CONTEXT(FString::Printf(TEXT("C=%d counts=%s"), C, *CountsToString(Counts)));
	for (int32 NumInstances : Counts)
	{
		RunAtBoundary(Case, Optimized, NumInstances, C);
	}
	return true;
}

VVM_AUTOMATION_TEST(FVVMChunkingSizeIndependenceTest, "VectorVM.Chunking.ResultsAreIndependentOfChunkSize", GTestFlags)
bool FVVMChunkingSizeIndependenceTest::RunTest(const FString& Parameters)
{
	FTestCase Case = MakeManyTempsCase(TEXT("many_temps"), EChunkProgramFlags::None, GProbeInstances);
	const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
	const int32 C = FindCapacity(Case, Optimized);
	if (C == 0)
	{
		return false;
	}

	// Instance i must produce the same bits whether it ran in a single-chunk execution or a multi-chunk one.
	const int32 Small = C;
	const int32 Large = 3 * C + 2;
	FTestOutput SmallOutput;
	FTestOutput LargeOutput;
	uint32 SmallChunks = 0;
	uint32 LargeChunks = 0;
	{
		FVMInstance Instance(Optimized);
		if (!Instance.Execute(Case, Small, SmallOutput))
		{
			return false;
		}
		SmallChunks = Instance.GetLastNumChunks();
	}
	{
		FVMInstance Instance(Optimized);
		if (!Instance.Execute(Case, Large, LargeOutput))
		{
			return false;
		}
		LargeChunks = Instance.GetLastNumChunks();
	}
	VVM_CHECK(SmallChunks == 1);
	VVM_CHECK(LargeChunks >= 3);
	if (!VVM_CHECK(SmallOutput.NumOutputInstances[0] == Small) || !VVM_CHECK(LargeOutput.NumOutputInstances[0] == Large))
	{
		return false;
	}

	int32 NumMismatches = 0;
	for (int32 Column = 0; Column < SmallOutput.DataSets[0].Floats.Num(); ++Column)
	{
		for (int32 Idx = 0; Idx < Small; ++Idx)
		{
			NumMismatches += SmallOutput.DataSets[0].Floats[Column][Idx] != LargeOutput.DataSets[0].Floats[Column][Idx] ? 1 : 0;
		}
	}
	VVM_CHECK(NumMismatches == 0);
	return true;
}

VVM_AUTOMATION_TEST(FVVMChunkingStateReuseTest, "VectorVM.Chunking.StateReuseWithChangingNumInstances", GTestFlags)
bool FVVMChunkingStateReuseTest::RunTest(const FString& Parameters)
{
	FTestCase Case = MakeManyTempsCase(TEXT("many_temps_kill"), EChunkProgramFlags::KillFromInput, GProbeInstances);
	const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
	VVM_CHECK(Optimized.ErrorFlags == 0);
	CheckGolden(TEXT("Chunking/many_temps_kill"), Optimized);
	const int32 C = FindCapacity(Case, Optimized);
	if (C == 0)
	{
		return false;
	}

	const int32 Sequence[] = { 5, 3 * C + 2, 1, C, C + 1, 7, 0, 3 * C + 2, 3 * C + 2, C - 1, 0, 0, 4, 2 * C + 3 };
	FVMInstance Reused(Optimized);
	if (!VVM_CHECK(Reused.IsValid()))
	{
		return false;
	}
	for (int32 NumInstances : Sequence)
	{
		VVM_CONTEXT(FString::Printf(TEXT("NumInstances=%d"), NumInstances));
		FTestOutput Expected;
		FString Error;
		if (!VVM_CHECK(FReferenceInterpreter::Run(Case, NumInstances, Expected, Error)))
		{
			return false;
		}

		FTestOutput Actual;
		if (!Reused.Execute(Case, NumInstances, Actual))
		{
			continue;
		}
		CompareOutputs(Case, Expected, Actual, GFewUlpsTolerance, TEXT("reused state vs reference"));
		if (NumInstances > 0)
		{
			CheckChunkCount(NumInstances, C, Reused.GetLastNumChunks());

			// A fresh state must make the same chunking decision and produce the same bits as the reused one.
			FVMInstance Fresh(Optimized);
			FTestOutput FreshOutput;
			if (!Fresh.Execute(Case, NumInstances, FreshOutput))
			{
				continue;
			}
			VVM_CHECK(Fresh.GetLastMaxInstancesPerChunk() == Reused.GetLastMaxInstancesPerChunk());
			CompareOutputs(Case, FreshOutput, Actual, GExactTolerance, TEXT("reused state vs fresh state"));
		}
		else
		{
			VVM_CHECK(Actual.NumOutputInstances[0] == 0);
		}
	}
	return true;
}

VVM_AUTOMATION_TEST(FVVMChunkingZeroAfterRunTest, "VectorVM.Chunking.ZeroInstancesAfterARunThenRunAgain", GTestFlags)
bool FVVMChunkingZeroAfterRunTest::RunTest(const FString& Parameters)
{
	FTestCase Case = MakeManyTempsCase(TEXT("many_temps_kill"), EChunkProgramFlags::KillFromInput, GProbeInstances);
	const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
	FVMInstance Instance(Optimized);
	if (!VVM_CHECK(Instance.IsValid()))
	{
		return false;
	}
	for (int32 NumInstances : { 37, 0, 37, 0, 5 })
	{
		VVM_CONTEXT(FString::Printf(TEXT("NumInstances=%d"), NumInstances));
		FTestOutput Expected;
		FString Error;
		if (!VVM_CHECK(FReferenceInterpreter::Run(Case, NumInstances, Expected, Error)))
		{
			return false;
		}
		FTestOutput Actual;
		if (!Instance.Execute(Case, NumInstances, Actual))
		{
			continue;
		}
		VVM_CHECK(Actual.NumOutputInstances[0] == Expected.NumOutputInstances[0]);
		CompareOutputs(Case, Expected, Actual, GFewUlpsTolerance, TEXT("state reused after NumInstances=0"));
	}
	return true;
}

VVM_AUTOMATION_TEST(FVVMZeroOnFreshStateTest, "VectorVM.Chunking.ZeroInstancesOnAFreshState", GTestFlags)
bool FVVMZeroOnFreshStateTest::RunTest(const FString& Parameters)
{
	FTestCase Case = MakeManyTempsCase(TEXT("many_temps_kill"), EChunkProgramFlags::KillFromInput, GProbeInstances);
	const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
	FVMInstance Instance(Optimized);
	if (!VVM_CHECK(Instance.IsValid()))
	{
		return false;
	}
	for (int32 NumInstances : { 0, 37 })
	{
		VVM_CONTEXT(FString::Printf(TEXT("NumInstances=%d"), NumInstances));
		FTestOutput Expected;
		FString Error;
		if (!VVM_CHECK(FReferenceInterpreter::Run(Case, NumInstances, Expected, Error)))
		{
			return false;
		}
		FTestOutput Actual;
		if (!Instance.Execute(Case, NumInstances, Actual))
		{
			continue;
		}
		VVM_CHECK(Actual.NumOutputInstances[0] == Expected.NumOutputInstances[0]);
		CompareOutputs(Case, Expected, Actual, GFewUlpsTolerance, TEXT("fresh state, NumInstances=0 first"));
	}
	return true;
}

enum class EKeepPattern : uint8
{
	KillAll,
	Alternating,
	KeepLastThreeOfEachChunk,
	KeepOddChunks,
	KeepAll,
};

static constexpr EKeepPattern GAllKeepPatterns[] = { EKeepPattern::KillAll, EKeepPattern::Alternating, EKeepPattern::KeepLastThreeOfEachChunk, EKeepPattern::KeepOddChunks, EKeepPattern::KeepAll };

static const TCHAR* GetKeepPatternName(EKeepPattern Pattern)
{
	switch (Pattern)
	{
		case EKeepPattern::KillAll:                  return TEXT("kill_all");
		case EKeepPattern::Alternating:              return TEXT("alternating");
		case EKeepPattern::KeepLastThreeOfEachChunk: return TEXT("keep_last_three_of_each_chunk");
		case EKeepPattern::KeepOddChunks:            return TEXT("keep_odd_chunks");
		case EKeepPattern::KeepAll:                  return TEXT("keep_all");
	}
	return TEXT("");
}

/** Kept lanes are a prefix of every chunk's lanes. */
static bool IsPrefixKeepPattern(EKeepPattern Pattern)
{
	return Pattern == EKeepPattern::KillAll || Pattern == EKeepPattern::KeepAll;
}

/**
 * Fills the first NumInstances keep flags. The chunk-relative patterns use the chunk size the runtime picks for
 * NumInstances, which is not the single-chunk capacity once NumInstances needs several chunks.
 */
static void FillKeepPattern(TArray<uint32>& Keep, EKeepPattern Pattern, int32 NumInstances, int32 ChunkSize)
{
	const int32 Period = FMath::Max(ChunkSize, 1);
	for (int32 Idx = 0; Idx < NumInstances && Idx < Keep.Num(); ++Idx)
	{
		bool bKeep = true;
		switch (Pattern)
		{
			case EKeepPattern::KillAll:
			{
				bKeep = false;
				break;
			}
			case EKeepPattern::Alternating:
			{
				bKeep = (Idx & 1) == 0;
				break;
			}
			case EKeepPattern::KeepLastThreeOfEachChunk:
			{
				const int32 ChunkEnd = FMath::Min((Idx / Period + 1) * Period, NumInstances);
				bKeep = Idx >= ChunkEnd - 3;
				break;
			}
			case EKeepPattern::KeepOddChunks:
			{
				bKeep = ((Idx / Period) & 1) != 0;
				break;
			}
			case EKeepPattern::KeepAll:
			{
				bKeep = true;
				break;
			}
		}
		Keep[Idx] = bKeep ? 0xFFFFFFFFu : 0u;
	}
}

/** Runs every pattern at every count with the keep flags in int column 0, comparing MaxUsedID as bCompareMaxUsedID says. */
static void RunKeepPatterns(FTestCase& Case, const FOptimizedProgram& Optimized, TConstArrayView<EKeepPattern> Patterns, TConstArrayView<int32> Counts, int32 Capacity, TFunctionRef<bool(EKeepPattern)> CompareMaxUsedID)
{
	for (EKeepPattern Pattern : Patterns)
	{
		for (int32 NumInstances : Counts)
		{
			const uint32 ChunkSize = GetMaxInstancesPerChunk(Case, Optimized, NumInstances);
			VVM_CONTEXT(FString::Printf(TEXT("pattern=%s NumInstances=%d C=%d ChunkSize=%u"), GetKeepPatternName(Pattern), NumInstances, Capacity, ChunkSize));
			FillKeepPattern(Case.Inputs[0].Ints[0], Pattern, NumInstances, (int32)ChunkSize);
			RunAtBoundary(Case, Optimized, NumInstances, Capacity, CompareMaxUsedID(Pattern));
		}
	}
}

VVM_AUTOMATION_TEST(FVVMChunkingKillPatternsTest, "VectorVM.Chunking.KillPatternsAcrossChunkBoundaries", GTestFlags)
bool FVVMChunkingKillPatternsTest::RunTest(const FString& Parameters)
{
	FTestCase Case = MakeManyTempsCase(TEXT("many_temps_kill"), EChunkProgramFlags::KillFromInput, GProbeInstances);
	const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
	const int32 C = FindCapacity(Case, Optimized);
	if (C == 0)
	{
		return false;
	}
	RunKeepPatterns(Case, Optimized, GAllKeepPatterns, GetChunkBoundaryInstanceCounts(C), C, [](EKeepPattern) { return true; });
	return true;
}

static TArray<int32> MakeSweepCounts(int32 Capacity)
{
	TArray<int32> Counts;
	for (int32 Count = 1; Count <= 40; ++Count)
	{
		Counts.Add(Count);
	}
	for (int32 Multiple = 1; Multiple <= 4; ++Multiple)
	{
		for (int32 Delta = -6; Delta <= 6; ++Delta)
		{
			Counts.AddUnique(Multiple * Capacity + Delta);
		}
	}
	return Counts;
}

VVM_AUTOMATION_TEST(FVVMChunkingExecIndexTest, "VectorVM.Chunking.ExecIndexAcrossChunks", GTestFlags)
bool FVVMChunkingExecIndexTest::RunTest(const FString& Parameters)
{
	FTestCase Case = MakeManyTempsCase(TEXT("many_temps_exec_index"), EChunkProgramFlags::ExecIndex, GProbeInstances);
	const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
	VVM_CHECK(Optimized.ErrorFlags == 0);
	CheckGolden(TEXT("Chunking/many_temps_exec_index"), Optimized);
	const int32 C = FindCapacity(Case, Optimized, [](int32 Capacity) { return 4 * Capacity + 6; });
	if (C == 0)
	{
		return false;
	}
	for (int32 NumInstances : MakeSweepCounts(C))
	{
		VVM_CONTEXT(FString::Printf(TEXT("NumInstances=%d C=%d"), NumInstances, C));
		RunAndCompare(Case, Optimized, NumInstances, GFewUlpsTolerance);
	}
	return true;
}

static FTestCase MakeTwoDataSetsCase()
{
	return MakeManyTempsCase(TEXT("many_temps_two_datasets"), EChunkProgramFlags::KillFromInput | EChunkProgramFlags::SecondDataSet, GProbeInstances);
}

VVM_AUTOMATION_TEST(FVVMChunkingTwoDataSetsTest, "VectorVM.Chunking.TwoOutputDataSetsInASingleChunk", GTestFlags)
bool FVVMChunkingTwoDataSetsTest::RunTest(const FString& Parameters)
{
	FTestCase Case = MakeTwoDataSetsCase();
	const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
	VVM_CHECK(Optimized.ErrorFlags == 0);
	CheckGolden(TEXT("Chunking/many_temps_two_datasets"), Optimized);
	const int32 C = FindCapacity(Case, Optimized);
	if (C == 0)
	{
		return false;
	}
	for (int32 NumInstances : GetChunkBoundaryInstanceCounts(C))
	{
		if (NumInstances > C)
		{
			continue;
		}
		VVM_CONTEXT(FString::Printf(TEXT("NumInstances=%d C=%d"), NumInstances, C));
		RunAtBoundary(Case, Optimized, NumInstances, C);
	}
	return true;
}

VVM_AUTOMATION_TEST(FVVMTwoDataSetsTest, "VectorVM.Chunking.TwoOutputDataSetsAcrossMultipleChunks", GTestFlags)
bool FVVMTwoDataSetsTest::RunTest(const FString& Parameters)
{
	FTestCase Case = MakeTwoDataSetsCase();
	const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
	const int32 C = FindCapacity(Case, Optimized);
	if (C == 0)
	{
		return false;
	}
	for (int32 NumInstances : { C + 1, 3 * C + 2 })
	{
		VVM_CONTEXT(FString::Printf(TEXT("NumInstances=%d C=%d"), NumInstances, C));
		RunAtBoundary(Case, Optimized, NumInstances, C);
	}
	return true;
}

static FTestCase MakeUpdateIDCase()
{
	return MakeManyTempsCase(TEXT("many_temps_update_id"), EChunkProgramFlags::KillFromInput | EChunkProgramFlags::UpdateID, GProbeInstances);
}

static TArray<int32> MakeIDCounts(int32 C)
{
	TArray<int32> Counts = GetChunkBoundaryInstanceCounts(C);
	Counts.Append({ 2 * C + 3, 4 * C + 1 });
	return Counts;
}

VVM_AUTOMATION_TEST(FVVMChunkingUpdateIDTest, "VectorVM.Chunking.UpdateIDAcrossChunkBoundariesAndKillPatterns", GTestFlags)
bool FVVMChunkingUpdateIDTest::RunTest(const FString& Parameters)
{
	FTestCase Case = MakeUpdateIDCase();
	const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
	VVM_CHECK(Optimized.ErrorFlags == 0);
	VVM_CHECK(Optimized.ContainsOp(EOp::update_id));
	CheckGolden(TEXT("Chunking/many_temps_update_id"), Optimized);
	const int32 C = FindCapacity(Case, Optimized, [](int32 Capacity) { return 4 * Capacity + 1; });
	if (C == 0)
	{
		return false;
	}
	RunKeepPatterns(Case, Optimized, GAllKeepPatterns, MakeIDCounts(C), C, [](EKeepPattern Pattern) { return IsPrefixKeepPattern(Pattern); });
	return true;
}

VVM_AUTOMATION_TEST(FVVMChunkingUpdateIDMaxUsedIDTest, "VectorVM.Chunking.UpdateIDMaxUsedIDCoversEveryKeptID", GTestFlags)
bool FVVMChunkingUpdateIDMaxUsedIDTest::RunTest(const FString& Parameters)
{
	FTestCase Case = MakeUpdateIDCase();
	const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
	const int32 C = FindCapacity(Case, Optimized);
	if (C == 0)
	{
		return false;
	}
	RunKeepPatterns(Case, Optimized, GAllKeepPatterns, GetChunkBoundaryInstanceCounts(C), C, [](EKeepPattern) { return true; });
	return true;
}

VVM_AUTOMATION_TEST(FVVMChunkingAcquireIDTest, "VectorVM.Chunking.AcquireIDAcrossChunkBoundaries", GTestFlags)
bool FVVMChunkingAcquireIDTest::RunTest(const FString& Parameters)
{
	FTestCase Case = MakeManyTempsCase(TEXT("many_temps_acquire_id"), EChunkProgramFlags::KillFromInput | EChunkProgramFlags::AcquireID, GProbeInstances);
	const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
	VVM_CHECK(Optimized.ErrorFlags == 0);
	VVM_CHECK(Optimized.ContainsOp(EOp::acquire_id));
	CheckGolden(TEXT("Chunking/many_temps_acquire_id"), Optimized);
	const int32 C = FindCapacity(Case, Optimized, [](int32 Capacity) { return 4 * Capacity + 1; });
	if (C == 0)
	{
		return false;
	}
	const EKeepPattern Patterns[] = { EKeepPattern::Alternating, EKeepPattern::KeepAll };
	RunKeepPatterns(Case, Optimized, Patterns, MakeIDCounts(C), C, [](EKeepPattern) { return true; });
	return true;
}

} // namespace VVMTest::ChunkingTests

#endif // WITH_VECTORVM_TESTS
