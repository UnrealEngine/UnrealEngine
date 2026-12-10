// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VVMTestConfig.h"

#if WITH_VECTORVM_TESTS

#include "Misc/AutomationTest.h"
#include "VVMAssembler.h"
#include "VVMReference.h"
#include "VVMTestHarness.h"
#include "VVMTestValues.h"

namespace VVMTest::OpTests
{

using EOp = EVectorVMOp;
using EV = EValueKind;

constexpr EAutomationTestFlags GTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

static const int32 GOpTestInstanceCounts[] = { 1, 3, 4, 5, 7, 8, 37 };
static constexpr int32 GMaxOpTestInstances = 64;
/**
 * Input column length for the capacity runs. Single-op programs often need no temp registers at all (inputs and
 * outputs are mapped directly), so a chunk costs about one byte per four instances and holds ~250K instances.
 */
static constexpr int32 GCapacityColumnLength = 1 << 20;
/** ID space of the capacity runs: every instance up to GCapacityColumnLength needs a distinct persistent ID. */
static constexpr int32 GCapacityIDSpace = GCapacityColumnLength;
static constexpr uint16 GKeepAllConst = 0;

/**
 * Bound for an op the VM evaluates with an approximation (estimate or polynomial), against the reference's libm
 * result. ULPs apply where both values are at least 2^-10 in magnitude; the absolute bound covers results near zero.
 * The ALU test logs the measured errors next to the bounds.
 */
static FFloatTolerance Approx(int32 MaxUlps, float MaxAbsError)
{
	return FFloatTolerance::Ulps(MaxUlps, MaxAbsError);
}

struct FAluSpec
{
	EOp Op;
	EV Inputs[3];
	bool bIntOutput;
	FFloatTolerance Tolerance;
};

static const FAluSpec GAluSpecs[] =
{
	{ EOp::add,        { EV::Float, EV::Float },              false, GExactTolerance },
	{ EOp::sub,        { EV::Float, EV::Float },              false, GExactTolerance },
	{ EOp::mul,        { EV::Float, EV::Float },              false, GExactTolerance },
	{ EOp::div,        { EV::Float, EV::Float },              false, GExactTolerance },
	{ EOp::mad,        { EV::Float, EV::Float, EV::Float },   false, GFewUlpsTolerance },
	{ EOp::lerp,       { EV::Float, EV::Float, EV::Unit },    false, GFewUlpsTolerance },
	{ EOp::rcp,        { EV::Float },                         false, Approx(32, 2.e-6f) },
	{ EOp::rsq,        { EV::Float },                         false, Approx(32, 2.e-6f) },
	{ EOp::sqrt,       { EV::Float },                         false, GExactTolerance },
	{ EOp::neg,        { EV::Float },                         false, GExactTolerance },
	{ EOp::abs,        { EV::Float },                         false, GExactTolerance },
	{ EOp::exp,        { EV::Exponent },                      false, Approx(32, 2.e-6f) },
	{ EOp::exp2,       { EV::Exponent },                      false, Approx(32, 2.e-6f) },
	{ EOp::log,        { EV::Float },                         false, Approx(32, 2.e-6f) },
	{ EOp::log2,       { EV::Positive },                      false, Approx(32, 2.e-6f) },
	{ EOp::sin,        { EV::Angle },                         false, Approx(32, 2.e-6f) },
	{ EOp::cos,        { EV::Angle },                         false, Approx(32, 2.e-6f) },
	{ EOp::tan,        { EV::Tangent },                       false, Approx(32, 2.e-6f) },
	{ EOp::asin,       { EV::Unit },                          false, Approx(32, 2.e-6f) },
	{ EOp::acos,       { EV::Unit },                          false, Approx(32, 2.e-6f) },
	{ EOp::atan,       { EV::Float },                         false, Approx(32, 2.e-6f) },
	{ EOp::atan2,      { EV::Float, EV::NonZero },            false, Approx(32, 2.e-6f) },
	{ EOp::ceil,       { EV::Float },                         false, GExactTolerance },
	{ EOp::floor,      { EV::Float },                         false, GExactTolerance },
	{ EOp::fmod,       { EV::Float, EV::NonZero },            false, GFewUlpsTolerance },
	{ EOp::frac,       { EV::Float },                         false, GExactTolerance },
	{ EOp::trunc,      { EV::Float },                         false, GExactTolerance },
	{ EOp::clamp,      { EV::Float, EV::Float, EV::Float },   false, GExactTolerance },
	{ EOp::min,        { EV::Float, EV::Float },              false, GExactTolerance },
	{ EOp::max,        { EV::Float, EV::Float },              false, GExactTolerance },
	{ EOp::pow,        { EV::Float, EV::Exponent },           false, Approx(32, 2.e-6f) },
	{ EOp::round,      { EV::Float },                         false, GExactTolerance },
	{ EOp::sign,       { EV::Float },                         false, GExactTolerance },
	{ EOp::step,       { EV::Float, EV::Float },              false, GExactTolerance },
	{ EOp::noise,      { EV::Float },                         false, GExactTolerance },
	{ EOp::cmplt,      { EV::Float, EV::Float },              true,  GExactTolerance },
	{ EOp::cmple,      { EV::Float, EV::Float },              true,  GExactTolerance },
	{ EOp::cmpgt,      { EV::Float, EV::Float },              true,  GExactTolerance },
	{ EOp::cmpge,      { EV::Float, EV::Float },              true,  GExactTolerance },
	{ EOp::cmpeq,      { EV::Float, EV::Float },              true,  GExactTolerance },
	{ EOp::cmpneq,     { EV::Float, EV::Float },              true,  GExactTolerance },
	{ EOp::select,     { EV::Bool, EV::Float, EV::Float },    false, GExactTolerance },
	{ EOp::addi,       { EV::Int, EV::Int },                  true,  GExactTolerance },
	{ EOp::subi,       { EV::Int, EV::Int },                  true,  GExactTolerance },
	{ EOp::muli,       { EV::Int, EV::Int },                  true,  GExactTolerance },
	{ EOp::divi,       { EV::Int, EV::Int },                  true,  GExactTolerance },
	{ EOp::clampi,     { EV::Int, EV::Int, EV::Int },         true,  GExactTolerance },
	{ EOp::mini,       { EV::Int, EV::Int },                  true,  GExactTolerance },
	{ EOp::maxi,       { EV::Int, EV::Int },                  true,  GExactTolerance },
	{ EOp::absi,       { EV::Int },                           true,  GExactTolerance },
	{ EOp::negi,       { EV::Int },                           true,  GExactTolerance },
	{ EOp::signi,      { EV::Int },                           true,  GExactTolerance },
	{ EOp::cmplti,     { EV::Int, EV::Int },                  true,  GExactTolerance },
	{ EOp::cmplei,     { EV::Int, EV::Int },                  true,  GExactTolerance },
	{ EOp::cmpgti,     { EV::Int, EV::Int },                  true,  GExactTolerance },
	{ EOp::cmpgei,     { EV::Int, EV::Int },                  true,  GExactTolerance },
	{ EOp::cmpeqi,     { EV::Int, EV::Int },                  true,  GExactTolerance },
	{ EOp::cmpneqi,    { EV::Int, EV::Int },                  true,  GExactTolerance },
	{ EOp::bit_and,    { EV::Int, EV::Int },                  true,  GExactTolerance },
	{ EOp::bit_or,     { EV::Int, EV::Int },                  true,  GExactTolerance },
	{ EOp::bit_xor,    { EV::Int, EV::Int },                  true,  GExactTolerance },
	{ EOp::bit_not,    { EV::Int },                           true,  GExactTolerance },
	{ EOp::bit_lshift, { EV::Int, EV::Shift },                true,  GExactTolerance },
	{ EOp::bit_rshift, { EV::Int, EV::Shift },                true,  GExactTolerance },
	{ EOp::logic_and,  { EV::Bool, EV::Bool },                true,  GExactTolerance },
	{ EOp::logic_or,   { EV::Bool, EV::Bool },                true,  GExactTolerance },
	{ EOp::logic_xor,  { EV::Bool, EV::Bool },                true,  GExactTolerance },
	{ EOp::logic_not,  { EV::Bool },                          true,  GExactTolerance },
	{ EOp::f2i,        { EV::Float },                         true,  GExactTolerance },
	{ EOp::i2f,        { EV::Int },                           false, GExactTolerance },
	{ EOp::f2b,        { EV::Float },                         true,  GExactTolerance },
	{ EOp::b2f,        { EV::Bool },                          false, GExactTolerance },
	{ EOp::i2b,        { EV::Int },                           true,  GExactTolerance },
	{ EOp::b2i,        { EV::Bool },                          true,  GExactTolerance },
	{ EOp::noise2D,    { EV::Float, EV::Float },              false, GExactTolerance },
	{ EOp::noise3D,    { EV::Float, EV::Float, EV::Float },   false, GExactTolerance },
};

/** Builds programs whose inputs come from columns of data set 0 and whose single result goes to output column 0. */
struct FProgramBuilder
{
	FTestCase Case;
	FAssembler Asm;
	int32 ColumnLength = GMaxOpTestInstances;

	explicit FProgramBuilder(const FString& Name, int32 InColumnLength = GMaxOpTestInstances)
		: ColumnLength(InColumnLength)
	{
		Case.Program.Name = Name;
		Case.Program.Constants.Add(0xFFFFFFFFu);
		Case.Inputs.SetNum(1);
		Case.Outputs.SetNum(1);
	}

	FOperand AddConstant(uint32 Value)
	{
		Case.Program.Constants.Add(Value);
		return Const((uint16)(Case.Program.Constants.Num() - 1));
	}

	FOperand AddInput(EV Kind, int32 Operand, uint16 DstReg)
	{
		FDataSetBuffers& DataSet = Case.Inputs[0];
		if (IsIntKind(Kind))
		{
			Asm.Input(EOp::inputdata_int32, 0, (uint16)DataSet.Ints.Num(), DstReg);
			DataSet.Ints.Add(MakeColumn(Kind, Operand, ColumnLength));
		}
		else
		{
			Asm.Input(EOp::inputdata_float, 0, (uint16)DataSet.Floats.Num(), DstReg);
			DataSet.Floats.Add(MakeColumn(Kind, Operand, ColumnLength));
		}
		return Reg(DstReg);
	}

	void OutputAll(uint16 IndexReg, FOperand Src, bool bInt)
	{
		FOutputLayout& Layout = Case.Outputs[0];
		if (bInt)
		{
			Asm.Output(EOp::outputdata_int32, 0, IndexReg, Src, (uint16)Layout.NumInts++);
		}
		else
		{
			Asm.Output(EOp::outputdata_float, 0, IndexReg, Src, (uint16)Layout.NumFloats++);
		}
	}

	FTestCase& Finish()
	{
		Asm.Done();
		Case.Program.Bytecode = Asm.GetBytecode();
		return Case;
	}
};

static FString OperandPattern(int32 NumInputs, uint32 ConstMask)
{
	FString Pattern;
	for (int32 InputIdx = 0; InputIdx < NumInputs; ++InputIdx)
	{
		Pattern += (ConstMask & (1u << InputIdx)) ? TEXT("C") : TEXT("R");
	}
	return Pattern;
}

/** Optimizes, checks for no optimizer errors, compares against the reference at the op-test instance counts. */
static FOptimizedProgram OptimizeAndCompare(const FTestCase& Case, const FFloatTolerance& Tolerance, TConstArrayView<int32> InstanceCounts = GOpTestInstanceCounts, FFloatErrorStats* OutStats = nullptr)
{
	VVM_CONTEXT(Case.Program.Name);
	FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
	if (VVM_CHECK(Optimized.ErrorFlags == 0) && VVM_CHECK(Optimized.ContextData.Num() > 0))
	{
		for (int32 NumInstances : InstanceCounts)
		{
			RunAndCompare(Case, Optimized, NumInstances, Tolerance, true, OutStats);
		}
	}
	return Optimized;
}

/** Single-chunk capacity of Case (see FindSingleChunkCapacity), or 0 after reporting a failure. */
static int32 FindCapacity(const FTestCase& Case, const FOptimizedProgram& Optimized, int32 ColumnLength)
{
	const int32 Capacity = FindSingleChunkCapacity(Case, Optimized, ColumnLength);
	VVM_CONTEXT(FString::Printf(TEXT("SingleChunkCapacity=%d NumTempRegisters=%u"), Capacity, Optimized.NumTempRegisters));
	return VVM_CHECK(Capacity > 8) ? Capacity : 0;
}

/** {C-1, C, C+1} and 3C+2 when the columns are long enough. */
static TArray<int32> MakeCapacityCounts(int32 Capacity, int32 ColumnLength)
{
	TArray<int32> Counts = { Capacity - 1, Capacity, Capacity + 1 };
	if (3 * Capacity + 2 <= ColumnLength)
	{
		Counts.Add(3 * Capacity + 2);
	}
	return Counts;
}

/** One chunk up to the single-chunk capacity, at least two above it. */
static void CheckCapacityChunkCount(int32 NumInstances, int32 Capacity, uint32 MaxInstancesPerChunk)
{
	if (!VVM_CHECK(MaxInstancesPerChunk > 0))
	{
		return;
	}
	const uint32 NumChunks = (uint32)((NumInstances + MaxInstancesPerChunk - 1) / MaxInstancesPerChunk);
	VVM_CONTEXT(FString::Printf(TEXT("NumInstances=%d C=%d NumChunks=%u"), NumInstances, Capacity, NumChunks));
	VVM_CHECK(NumInstances <= Capacity ? NumChunks == 1 : NumChunks >= 2);
}

static FString MakeAluCaseName(const FAluSpec& Spec, uint32 ConstMask)
{
	return FString::Printf(TEXT("%s_%s"), GetOpName(Spec.Op), *OperandPattern(GetOpNumInputs(Spec.Op), ConstMask));
}

/** r10 = op(inputs), where input k is a constant when bit k of ConstMask is set, and r10 goes to output column 0. */
static FTestCase MakeAluCase(const FAluSpec& Spec, uint32 ConstMask, int32 ColumnLength = GMaxOpTestInstances)
{
	const int32 NumInputs = GetOpNumInputs(Spec.Op);
	FProgramBuilder Builder(MakeAluCaseName(Spec, ConstMask), ColumnLength);
	TArray<FOperand> Operands;
	for (int32 InputIdx = 0; InputIdx < NumInputs; ++InputIdx)
	{
		if (ConstMask & (1u << InputIdx))
		{
			Operands.Add(Builder.AddConstant(MakeValue(Spec.Inputs[InputIdx], InputIdx, 1)));
		}
		else
		{
			Operands.Add(Builder.AddInput(Spec.Inputs[InputIdx], InputIdx, (uint16)InputIdx));
		}
	}
	Builder.Asm.Op(Spec.Op, Operands, 10);
	Builder.Asm.AcquireIndex(0, Const(GKeepAllConst), 11);
	Builder.OutputAll(11, Reg(10), Spec.bIntOutput);
	return Builder.Finish();
}

/** The spec for Op, or nullptr after reporting a failure. */
static const FAluSpec* FindAluSpec(EOp Op)
{
	for (const FAluSpec& Spec : GAluSpecs)
	{
		if (Spec.Op == Op)
		{
			return &Spec;
		}
	}
	AddFailure(FString::Printf(TEXT("no ALU spec for %s"), GetOpName(Op)));
	return nullptr;
}

VVM_AUTOMATION_TEST(FVVMOpsAluTest, "VectorVM.Ops.Alu", GTestFlags)
bool FVVMOpsAluTest::RunTest(const FString& Parameters)
{
	for (const FAluSpec& Spec : GAluSpecs)
	{
		const int32 NumInputs = GetOpNumInputs(Spec.Op);
		FString GoldenText;
		FFloatErrorStats Stats;
		for (uint32 ConstMask = 0; ConstMask < (1u << NumInputs); ++ConstMask)
		{
			const FTestCase Case = MakeAluCase(Spec, ConstMask);
			GoldenText += OptimizeAndCompare(Case, Spec.Tolerance, GOpTestInstanceCounts, &Stats).MakeSnapshot(Case.Program.Name);
		}
		CheckGoldenText(FString::Printf(TEXT("Ops/%s"), GetOpName(Spec.Op)), GoldenText);
		if (Spec.Tolerance.MaxUlps > 0)
		{
			AddInfo(FString::Printf(TEXT("%s: measured %lld ULPs, %g near zero; bound %d ULPs, %g"),
				GetOpName(Spec.Op), Stats.MaxUlps, Stats.MaxNearZeroAbsError, Spec.Tolerance.MaxUlps, Spec.Tolerance.MaxAbsError));
		}
	}
	return true;
}

VVM_AUTOMATION_TEST(FVVMOpsAluAtChunkCapacityTest, "VectorVM.Ops.AluAtChunkCapacity", GTestFlags)
bool FVVMOpsAluAtChunkCapacityTest::RunTest(const FString& Parameters)
{
	const EOp Ops[] = { EOp::add, EOp::mad, EOp::div, EOp::select, EOp::f2i, EOp::i2f, EOp::cmplti, EOp::bit_rshift, EOp::sqrt, EOp::clampi };
	for (EOp Op : Ops)
	{
		const FAluSpec* SpecPtr = FindAluSpec(Op);
		if (SpecPtr == nullptr)
		{
			continue;
		}
		const FAluSpec& Spec = *SpecPtr;
		const uint32 AllButFirstConstant = (1u << GetOpNumInputs(Op)) - 2u;
		TArray<uint32> ConstMasks;
		for (uint32 ConstMask : { 0u, 1u, AllButFirstConstant })
		{
			ConstMasks.AddUnique(ConstMask);
		}
		for (uint32 ConstMask : ConstMasks)
		{
			const FTestCase Case = MakeAluCase(Spec, ConstMask, GCapacityColumnLength);
			VVM_CONTEXT(Case.Program.Name);
			const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
			if (!VVM_CHECK(Optimized.ErrorFlags == 0))
			{
				continue;
			}
			const int32 Capacity = FindCapacity(Case, Optimized, GCapacityColumnLength);
			if (Capacity == 0)
			{
				continue;
			}
			for (int32 NumInstances : MakeCapacityCounts(Capacity, GCapacityColumnLength))
			{
				CheckCapacityChunkCount(NumInstances, Capacity, RunAndCompare(Case, Optimized, NumInstances, Spec.Tolerance));
			}
		}
	}
	return true;
}

VVM_AUTOMATION_TEST(FVVMOpsExecIndexTest, "VectorVM.Ops.ExecIndex", GTestFlags)
bool FVVMOpsExecIndexTest::RunTest(const FString& Parameters)
{
	FProgramBuilder Builder(TEXT("exec_index"));
	Builder.Asm.ExecIndex(0);
	Builder.Asm.AcquireIndex(0, Const(GKeepAllConst), 1);
	Builder.OutputAll(1, Reg(0), true);
	const int32 Counts[] = { 1, 3, 4, 5, 37 };
	CheckGolden(TEXT("Ops/exec_index"), OptimizeAndCompare(Builder.Finish(), GExactTolerance, Counts));
	return true;
}

VVM_AUTOMATION_TEST(FVVMOpsBitCastsTest, "VectorVM.Ops.FasiIasfAreBitCasts", GTestFlags)
bool FVVMOpsBitCastsTest::RunTest(const FString& Parameters)
{
	FString GoldenText;
	{
		FProgramBuilder Builder(TEXT("iasf"));
		Builder.AddInput(EV::Int, 0, 0);
		Builder.AddInput(EV::Int, 1, 1);
		Builder.Asm.Op(EOp::iasf, { Reg(0) }, 2);
		Builder.Asm.Op(EOp::add, { Reg(2), Builder.AddConstant(AsBits(0.0f)) }, 3);
		Builder.Asm.AcquireIndex(0, Const(GKeepAllConst), 4);
		Builder.OutputAll(4, Reg(2), false);
		Builder.OutputAll(4, Reg(1), true);
		GoldenText += OptimizeAndCompare(Builder.Finish(), GExactTolerance).MakeSnapshot(TEXT("iasf"));
	}
	{
		FProgramBuilder Builder(TEXT("fasi"));
		Builder.AddInput(EV::Float, 0, 0);
		Builder.Asm.Op(EOp::fasi, { Reg(0) }, 1);
		Builder.Asm.Op(EOp::addi, { Reg(1), Builder.AddConstant(1) }, 2);
		Builder.Asm.AcquireIndex(0, Const(GKeepAllConst), 3);
		Builder.OutputAll(3, Reg(2), true);
		GoldenText += OptimizeAndCompare(Builder.Finish(), GExactTolerance).MakeSnapshot(TEXT("fasi"));
	}
	CheckGoldenText(TEXT("Ops/fasi_iasf"), GoldenText);
	return true;
}

VVM_AUTOMATION_TEST(FVVMOpsStatScopesTest, "VectorVM.Ops.StatScopesHaveNoEffect", GTestFlags)
bool FVVMOpsStatScopesTest::RunTest(const FString& Parameters)
{
	FProgramBuilder Builder(TEXT("stat_scopes"));
	Builder.AddInput(EV::Float, 0, 0);
	Builder.AddInput(EV::Float, 1, 1);
	Builder.Asm.EnterStatScope(3);
	Builder.Asm.Op(EOp::add, { Reg(0), Reg(1) }, 2);
	Builder.Asm.EnterStatScope(4);
	Builder.Asm.Op(EOp::mul, { Reg(2), Reg(1) }, 3);
	Builder.Asm.ExitStatScope();
	Builder.Asm.ExitStatScope();
	Builder.Asm.AcquireIndex(0, Const(GKeepAllConst), 4);
	Builder.OutputAll(4, Reg(3), false);
	CheckGolden(TEXT("Ops/stat_scopes"), OptimizeAndCompare(Builder.Finish(), GExactTolerance));
	return true;
}

VVM_AUTOMATION_TEST(FVVMOpsRandomTest, "VectorVM.Ops.RandomStaysInRange", GTestFlags)
bool FVVMOpsRandomTest::RunTest(const FString& Parameters)
{
	FString GoldenText;
	for (bool bRegisterInput : { false, true })
	{
		const FString Name = bRegisterInput ? TEXT("random_R") : TEXT("random_C");
		VVM_CONTEXT(Name);
		FProgramBuilder Builder(Name);
		const float Scale = 2.0f;
		FOperand Input = Builder.AddConstant(AsBits(Scale));
		if (bRegisterInput)
		{
			Builder.Asm.Input(EOp::inputdata_float, 0, 0, 0);
			TArray<uint32> Column;
			Column.Init(AsBits(Scale), GMaxOpTestInstances);
			Builder.Case.Inputs[0].Floats.Add(Column);
			Input = Reg(0);
		}
		Builder.Asm.Op(EOp::random, { Input }, 1);
		Builder.Asm.AcquireIndex(0, Const(GKeepAllConst), 2);
		Builder.OutputAll(2, Reg(1), false);
		const FTestCase& Case = Builder.Finish();

		const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
		VVM_CHECK(Optimized.ErrorFlags == 0);
		VVM_CHECK((Optimized.Flags & VectorVM::VVMFlag_HasRandInstruction) != 0);
		GoldenText += Optimized.MakeSnapshot(Name);

		FVMInstance Instance(Optimized);
		if (!VVM_CHECK(Instance.IsValid()))
		{
			continue;
		}
		FTestOutput Output;
		if (!Instance.Execute(Case, 37, Output) || !VVM_CHECK(Output.NumOutputInstances[0] == 37))
		{
			continue;
		}
		int32 NumInRange = 0;
		TSet<uint32> Distinct;
		for (int32 Idx = 0; Idx < 37; ++Idx)
		{
			const float Value = AsFloat(Output.DataSets[0].Floats[0][Idx]);
			NumInRange += (Value >= 0.0f && Value < Scale) ? 1 : 0;
			Distinct.Add(Output.DataSets[0].Floats[0][Idx]);
		}
		VVM_CHECK(NumInRange == 37);
		VVM_CHECK(Distinct.Num() > 1);
	}
	CheckGoldenText(TEXT("Ops/random"), GoldenText);
	return true;
}

static FTestCase MakeRandomiCase()
{
	FProgramBuilder Builder(TEXT("randomi_C"));
	Builder.Asm.Op(EOp::randomi, { Builder.AddConstant(AsBits(100.0f)) }, 1);
	Builder.Asm.AcquireIndex(0, Const(GKeepAllConst), 2);
	Builder.OutputAll(2, Reg(1), true);
	return Builder.Finish();
}

VVM_AUTOMATION_TEST(FVVMRandomiTest, "VectorVM.Ops.RandomiWritesItsOutputRegister", GTestFlags)
bool FVVMRandomiTest::RunTest(const FString& Parameters)
{
	const FTestCase Case = MakeRandomiCase();
	const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
	FVMInstance Instance(Optimized);
	if (!VVM_CHECK(Instance.IsValid()))
	{
		return false;
	}
	FTestOutput Output;
	if (!Instance.Execute(Case, 37, Output) || !VVM_CHECK(Output.NumOutputInstances[0] == 37))
	{
		return false;
	}
	for (int32 Idx = 0; Idx < 37; ++Idx)
	{
		const int32 Value = (int32)Output.DataSets[0].Ints[0][Idx];
		VVM_CONTEXT(FString::Printf(TEXT("instance %d value %d"), Idx, Value));
		VVM_CHECK(Value >= 0 && Value < 100);
	}
	return true;
}

VVM_AUTOMATION_TEST(FVVMOpsRandomiPinnedTest, "VectorVM.Ops.RandomiOptimizerOutputIsPinned", GTestFlags)
bool FVVMOpsRandomiPinnedTest::RunTest(const FString& Parameters)
{
	const FOptimizedProgram Optimized = OptimizeProgram(MakeRandomiCase().Program);
	VVM_CHECK(Optimized.ErrorFlags == 0);
	VVM_CHECK(Optimized.ContainsOp(EOp::randomi));
	VVM_CHECK((Optimized.Flags & VectorVM::VVMFlag_HasRandInstruction) != 0);
	CheckGolden(TEXT("Ops/randomi"), Optimized);
	return true;
}

static FTestCase MakeExternalFunctionCase(const FString& Name, bool bUnusedOutput)
{
	FProgramBuilder Builder(Name);
	FTestExternalFunction& Function = Builder.Case.Program.ExternalFunctions.AddDefaulted_GetRef();
	Function.NumInputs = 2;
	Function.NumOutputs = 2;
	Function.Function = [](TConstArrayView<uint32> Inputs, TArrayView<uint32> Outputs)
	{
		Outputs[0] = Inputs[0] + Inputs[1];
		Outputs[1] = Inputs[0] ^ (Inputs[1] * 3u);
	};

	Builder.AddInput(EV::Int, 0, 0);
	Builder.AddInput(EV::Int, 1, 1);
	const FOperand Constant = Builder.AddConstant(1000);
	if (bUnusedOutput)
	{
		// 0xFFFF discards an output; the runtime routes it to a dummy register.
		Builder.Asm.ExternalFunctionCall(0, { Reg(0), Constant }, { 0xFFFF, 3 });
		Builder.Asm.ExternalFunctionCall(0, { Reg(1), Reg(3) }, { 4, 0xFFFF });
		Builder.Asm.AcquireIndex(0, Const(GKeepAllConst), 6);
		Builder.OutputAll(6, Reg(3), true);
		Builder.OutputAll(6, Reg(4), true);
	}
	else
	{
		Builder.Asm.ExternalFunctionCall(0, { Reg(0), Constant }, { 2, 3 });
		Builder.Asm.ExternalFunctionCall(0, { Reg(1), Reg(2) }, { 4, 5 });
		Builder.Asm.AcquireIndex(0, Const(GKeepAllConst), 6);
		Builder.OutputAll(6, Reg(2), true);
		Builder.OutputAll(6, Reg(3), true);
		Builder.OutputAll(6, Reg(4), true);
		Builder.OutputAll(6, Reg(5), true);
	}
	return Builder.Finish();
}

VVM_AUTOMATION_TEST(FVVMOpsExternalFunctionTest, "VectorVM.Ops.ExternalFuncCall", GTestFlags)
bool FVVMOpsExternalFunctionTest::RunTest(const FString& Parameters)
{
	CheckGolden(TEXT("Ops/external_func_call"), OptimizeAndCompare(MakeExternalFunctionCase(TEXT("external_func_call"), false), GExactTolerance));
	return true;
}

VVM_AUTOMATION_TEST(FVVMOpsExternalFunctionUnusedOutputTest, "VectorVM.Ops.ExternalFuncCallUnusedOutput", GTestFlags)
bool FVVMOpsExternalFunctionUnusedOutputTest::RunTest(const FString& Parameters)
{
	const FOptimizedProgram Optimized = OptimizeAndCompare(MakeExternalFunctionCase(TEXT("external_func_call_unused_output"), true), GExactTolerance);
	VVM_CHECK(Optimized.NumDummyRegsReq > 0);
	CheckGolden(TEXT("Ops/external_func_call_unused_output"), Optimized);
	return true;
}

VVM_AUTOMATION_TEST(FVVMOpsExternalFunctionWritesBeforeReadsTest, "VectorVM.Ops.ExternalFuncCallOutputsDoNotShareInputRegisters", GTestFlags)
bool FVVMOpsExternalFunctionWritesBeforeReadsTest::RunTest(const FString& Parameters)
{
	// The call's inputs are temps whose last use is the call, so an allocator that frees the call's output registers
	// before assigning its inputs puts an input in an output's register. The function writes its outputs first.
	FProgramBuilder Builder(TEXT("external_func_call_outputs_before_inputs"));
	FTestExternalFunction& Function = Builder.Case.Program.ExternalFunctions.AddDefaulted_GetRef();
	Function.NumInputs = 2;
	Function.NumOutputs = 2;
	Function.bWritesOutputsBeforeReadingInputs = true;
	Function.Function = [](TConstArrayView<uint32> Inputs, TArrayView<uint32> Outputs)
	{
		Outputs[0] = Inputs[0] + Inputs[1];
		Outputs[1] = Inputs[0] ^ (Inputs[1] * 3u);
	};

	Builder.AddInput(EV::Int, 0, 0);
	Builder.AddInput(EV::Int, 1, 1);
	const FOperand Constant = Builder.AddConstant(1000);
	Builder.Asm.Op(EOp::addi, { Reg(0), Constant }, 2);
	Builder.Asm.Op(EOp::muli, { Reg(1), Constant }, 3);
	Builder.Asm.ExternalFunctionCall(0, { Reg(2), Reg(3) }, { 4, 5 });
	Builder.Asm.AcquireIndex(0, Const(GKeepAllConst), 6);
	Builder.OutputAll(6, Reg(4), true);
	Builder.OutputAll(6, Reg(5), true);
	OptimizeAndCompare(Builder.Finish(), GExactTolerance);
	return true;
}

/** Which lanes acquireindex keeps. */
enum class EKillPattern : uint8
{
	KeepAll,
	KillAll,
	Alternating,
	KeepLastGroup,
	KeepFirst,
};

static const TCHAR* GetKillPatternName(EKillPattern Pattern)
{
	switch (Pattern)
	{
		case EKillPattern::KeepAll:       return TEXT("keep_all");
		case EKillPattern::KillAll:       return TEXT("kill_all");
		case EKillPattern::Alternating:   return TEXT("alternating");
		case EKillPattern::KeepLastGroup: return TEXT("keep_last_group");
		case EKillPattern::KeepFirst:     return TEXT("keep_first");
	}
	return TEXT("");
}

/** Keep mask for instance Idx of NumInstances. KeepLastGroup keeps only the last (possibly partial) group of four lanes. */
static uint32 KeepMask(EKillPattern Pattern, int32 Idx, int32 NumInstances)
{
	switch (Pattern)
	{
		case EKillPattern::KeepAll:       return 0xFFFFFFFFu;
		case EKillPattern::KillAll:       return 0u;
		case EKillPattern::Alternating:   return (Idx & 1) ? 0u : 0xFFFFFFFFu;
		case EKillPattern::KeepLastGroup: return Idx >= ((NumInstances - 1) & ~3) ? 0xFFFFFFFFu : 0u;
		case EKillPattern::KeepFirst:     return Idx == 0 ? 0xFFFFFFFFu : 0u;
	}
	return 0u;
}

static const EKillPattern GAllKillPatterns[] = { EKillPattern::KeepAll, EKillPattern::KillAll, EKillPattern::Alternating, EKillPattern::KeepLastGroup, EKillPattern::KeepFirst };
static const int32 GKillPatternCounts[] = { 1, 3, 4, 5, 7, 8, 37 };

/** Kept lanes are a prefix of every chunk. */
static bool IsPrefixKillPattern(EKillPattern Pattern)
{
	return Pattern == EKillPattern::KeepAll || Pattern == EKillPattern::KillAll || Pattern == EKillPattern::KeepFirst;
}

/**
 * Runs Case for every pattern and count, with the keep mask in int column 0 of data set 0. When Capacity is not 0,
 * also checks the chunk count against it.
 */
static void RunKillPatterns(FTestCase& Case, const FOptimizedProgram& Optimized, TConstArrayView<EKillPattern> Patterns, TConstArrayView<int32> Counts, bool bOnlyPrefixMaxUsedID, int32 Capacity = 0)
{
	const FString BaseName = Case.Program.Name;
	for (EKillPattern Pattern : Patterns)
	{
		Case.Program.Name = FString::Printf(TEXT("%s/%s"), *BaseName, GetKillPatternName(Pattern));
		for (int32 NumInstances : Counts)
		{
			TArray<uint32>& Mask = Case.Inputs[0].Ints[0];
			Mask.SetNum(FMath::Max(Mask.Num(), NumInstances));
			for (int32 Idx = 0; Idx < NumInstances; ++Idx)
			{
				Mask[Idx] = KeepMask(Pattern, Idx, NumInstances);
			}
			const bool bCompareMaxUsedID = !bOnlyPrefixMaxUsedID || IsPrefixKillPattern(Pattern);
			const uint32 MaxInstancesPerChunk = RunAndCompare(Case, Optimized, NumInstances, GExactTolerance, bCompareMaxUsedID);
			if (Capacity > 0)
			{
				CheckCapacityChunkCount(NumInstances, Capacity, MaxInstancesPerChunk);
			}
		}
	}
	Case.Program.Name = BaseName;
}

/** Program: keep mask from an int column, outputs a float input, exec_index, a constant and a half. */
static FTestCase MakeKillPatternCase(const FString& Name, bool bComputedMask, int32 ColumnLength = GMaxOpTestInstances)
{
	FProgramBuilder Builder(Name, ColumnLength);
	Builder.Case.Outputs[0].NumHalfs = 1;
	Builder.AddInput(EV::Float, 0, 0);
	Builder.Asm.Input(EOp::inputdata_int32, 0, 0, 1);
	Builder.Case.Inputs[0].Ints.AddDefaulted();
	FOperand Keep = Reg(1);
	if (bComputedMask)
	{
		Builder.Asm.Op(EOp::cmpneqi, { Reg(1), Builder.AddConstant(0) }, 2);
		Keep = Reg(2);
	}
	Builder.Asm.ExecIndex(3);
	Builder.Asm.AcquireIndex(0, Keep, 4);
	Builder.OutputAll(4, Reg(0), false);
	Builder.OutputAll(4, Reg(3), true);
	Builder.OutputAll(4, Builder.AddConstant(AsBits(-3.5f)), false);
	Builder.Asm.Output(EOp::outputdata_half, 0, 4, Reg(0), 0);
	return Builder.Finish();
}

static FString GetKillPatternCaseName(bool bComputedMask)
{
	return bComputedMask ? TEXT("kill_computed_mask") : TEXT("kill_input_mask");
}

VVM_AUTOMATION_TEST(FVVMOutputKillPatternsTest, "VectorVM.Output.AcquireIndexKillPatterns", GTestFlags)
bool FVVMOutputKillPatternsTest::RunTest(const FString& Parameters)
{
	FString GoldenText;
	for (bool bComputedMask : { false, true })
	{
		const FString Name = GetKillPatternCaseName(bComputedMask);
		FTestCase Case = MakeKillPatternCase(Name, bComputedMask);
		const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
		VVM_CHECK(Optimized.ErrorFlags == 0);
		GoldenText += Optimized.MakeSnapshot(Name);
		RunKillPatterns(Case, Optimized, GAllKillPatterns, GKillPatternCounts, false);
	}
	CheckGoldenText(TEXT("Output/kill_patterns"), GoldenText);
	return true;
}

VVM_AUTOMATION_TEST(FVVMOutputKillPatternsAtCapacityTest, "VectorVM.Output.AcquireIndexKillPatternsAtChunkCapacity", GTestFlags)
bool FVVMOutputKillPatternsAtCapacityTest::RunTest(const FString& Parameters)
{
	for (bool bComputedMask : { false, true })
	{
		FTestCase Case = MakeKillPatternCase(GetKillPatternCaseName(bComputedMask), bComputedMask, GCapacityColumnLength);
		VVM_CONTEXT(Case.Program.Name);
		const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
		VVM_CHECK(Optimized.ErrorFlags == 0);
		const int32 Capacity = FindCapacity(Case, Optimized, GCapacityColumnLength);
		if (Capacity > 0)
		{
			RunKillPatterns(Case, Optimized, GAllKillPatterns, MakeCapacityCounts(Capacity, GCapacityColumnLength), false, Capacity);
		}
	}
	return true;
}

VVM_AUTOMATION_TEST(FVVMOutputAcquireIndexConstantFalseTest, "VectorVM.Output.AcquireIndexConstantFalseKeepsNothing", GTestFlags)
bool FVVMOutputAcquireIndexConstantFalseTest::RunTest(const FString& Parameters)
{
	FProgramBuilder Builder(TEXT("acquireindex_constant_false"));
	Builder.AddInput(EV::Float, 0, 0);
	Builder.Asm.ExecIndex(1);
	Builder.Asm.AcquireIndex(0, Builder.AddConstant(0u), 2);
	Builder.OutputAll(2, Reg(0), false);
	Builder.OutputAll(2, Reg(1), true);
	const FTestCase& Case = Builder.Finish();
	const FOptimizedProgram Optimized = OptimizeAndCompare(Case, GExactTolerance);
	CheckGolden(TEXT("Output/acquireindex_constant_false"), Optimized);

	FVMInstance Instance(Optimized);
	FTestOutput Output;
	if (VVM_CHECK(Instance.IsValid()) && VVM_CHECK(Instance.Execute(Case, 37, Output)))
	{
		VVM_CHECK(Output.NumOutputInstances[0] == 0);
	}
	return true;
}

/** Keep mask from an int column, persistent IDs and tags from two more columns, acquireindex then update_id. */
static FTestCase MakeUpdateIDCase(int32 NumInstances, int32 IDSpace = GIDSpace)
{
	FProgramBuilder Builder(TEXT("update_id"), NumInstances);
	Builder.AddInput(EV::Float, 0, 0);
	FDataSetBuffers& DataSet = Builder.Case.Inputs[0];
	Builder.Asm.Input(EOp::inputdata_int32, 0, 0, 1);
	DataSet.Ints.AddDefaulted();
	Builder.Asm.Input(EOp::inputdata_int32, 0, 1, 2);
	TArray<uint32>& IDColumn = DataSet.Ints.AddDefaulted_GetRef();
	for (int32 Instance = 0; Instance < NumInstances; ++Instance)
	{
		IDColumn.Add((uint32)MakeUniqueID(Instance, IDSpace));
	}
	Builder.Asm.Input(EOp::inputdata_int32, 0, 2, 3);
	DataSet.Ints.Add(MakeColumn(EV::Int, 3, NumInstances));
	Builder.Asm.AcquireIndex(0, Reg(1), 4);
	Builder.OutputAll(4, Reg(0), false);
	Builder.OutputAll(4, Reg(2), true);
	Builder.Asm.UpdateID(0, 2, 3);
	Builder.Case.IDs.Add(MakeIDTables(3, NumInstances + 64, 5, IDSpace));
	return Builder.Finish();
}

/** acquire_id before acquireindex, with the keep mask in int column 0 and NumInstances free IDs. */
static FTestCase MakeAcquireIDCase(int32 NumInstances, int32 IDSpace = GIDSpace)
{
	FProgramBuilder Builder(TEXT("acquire_id"), NumInstances);
	Builder.AddInput(EV::Float, 0, 0);
	Builder.Asm.Input(EOp::inputdata_int32, 0, 0, 1);
	Builder.Case.Inputs[0].Ints.AddDefaulted();
	Builder.Asm.AcquireID(0, 2, 3);
	Builder.Asm.AcquireIndex(0, Reg(1), 4);
	Builder.OutputAll(4, Reg(0), false);
	Builder.OutputAll(4, Reg(2), true);
	Builder.OutputAll(4, Reg(3), true);
	Builder.Case.IDs.Add(MakeIDTables(NumInstances, 2 * NumInstances + 16, INDEX_NONE, IDSpace));
	return Builder.Finish();
}

VVM_AUTOMATION_TEST(FVVMIDsUpdateIDTest, "VectorVM.IDs.UpdateIDKillPatterns", GTestFlags)
bool FVVMIDsUpdateIDTest::RunTest(const FString& Parameters)
{
	FTestCase Case = MakeUpdateIDCase(GMaxOpTestInstances);
	const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
	VVM_CHECK(Optimized.ErrorFlags == 0);
	VVM_CHECK(Optimized.ContainsOp(EOp::update_id));
	CheckGolden(TEXT("IDs/update_id"), Optimized);
	RunKillPatterns(Case, Optimized, GAllKillPatterns, GKillPatternCounts, true);
	return true;
}

VVM_AUTOMATION_TEST(FVVMIDsUpdateIDAtCapacityTest, "VectorVM.IDs.UpdateIDKillPatternsAtChunkCapacity", GTestFlags)
bool FVVMIDsUpdateIDAtCapacityTest::RunTest(const FString& Parameters)
{
	FTestCase Case = MakeUpdateIDCase(GCapacityColumnLength, GCapacityIDSpace);
	const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
	VVM_CHECK(Optimized.ErrorFlags == 0);
	const int32 Capacity = FindCapacity(Case, Optimized, GCapacityColumnLength);
	if (Capacity > 0)
	{
		RunKillPatterns(Case, Optimized, GAllKillPatterns, MakeCapacityCounts(Capacity, GCapacityColumnLength), true, Capacity);
	}
	return true;
}

VVM_AUTOMATION_TEST(FVVMUpdateIDMaxUsedIDTest, "VectorVM.IDs.UpdateIDMaxUsedIDCoversEveryKeptID", GTestFlags)
bool FVVMUpdateIDMaxUsedIDTest::RunTest(const FString& Parameters)
{
	FTestCase Case = MakeUpdateIDCase(GMaxOpTestInstances);
	const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
	RunKillPatterns(Case, Optimized, GAllKillPatterns, GKillPatternCounts, false);
	return true;
}

VVM_AUTOMATION_TEST(FVVMIDsAcquireIDTest, "VectorVM.IDs.AcquireIDKillPatterns", GTestFlags)
bool FVVMIDsAcquireIDTest::RunTest(const FString& Parameters)
{
	FTestCase Case = MakeAcquireIDCase(GMaxOpTestInstances);
	const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
	VVM_CHECK(Optimized.ErrorFlags == 0);
	VVM_CHECK(Optimized.ContainsOp(EOp::acquire_id));
	CheckGolden(TEXT("IDs/acquire_id"), Optimized);
	RunKillPatterns(Case, Optimized, GAllKillPatterns, GKillPatternCounts, false);
	return true;
}

VVM_AUTOMATION_TEST(FVVMIDsAcquireIDAtCapacityTest, "VectorVM.IDs.AcquireIDKillPatternsAtChunkCapacity", GTestFlags)
bool FVVMIDsAcquireIDAtCapacityTest::RunTest(const FString& Parameters)
{
	FTestCase Case = MakeAcquireIDCase(GCapacityColumnLength, GCapacityIDSpace);
	const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
	VVM_CHECK(Optimized.ErrorFlags == 0);
	const int32 Capacity = FindCapacity(Case, Optimized, GCapacityColumnLength);
	if (Capacity > 0)
	{
		RunKillPatterns(Case, Optimized, GAllKillPatterns, MakeCapacityCounts(Capacity, GCapacityColumnLength), false, Capacity);
	}
	return true;
}

VVM_AUTOMATION_TEST(FVVMOutputTwoDataSetsTest, "VectorVM.Output.TwoDataSetsWithDifferentKillPatterns", GTestFlags)
bool FVVMOutputTwoDataSetsTest::RunTest(const FString& Parameters)
{
	FProgramBuilder Builder(TEXT("two_datasets"));
	Builder.Case.Outputs.SetNum(2);
	Builder.Case.Outputs[1].NumFloats = 1;
	Builder.Case.Outputs[1].NumInts = 1;
	Builder.AddInput(EV::Float, 0, 0);
	Builder.Asm.ExecIndex(1);
	Builder.Asm.Op(EOp::bit_and, { Reg(1), Builder.AddConstant(1) }, 2);
	Builder.Asm.Op(EOp::cmpeqi, { Reg(2), Builder.AddConstant(0) }, 3);
	Builder.Asm.Op(EOp::cmpneqi, { Reg(2), Builder.AddConstant(0) }, 4);
	Builder.Asm.AcquireIndex(0, Reg(3), 5);
	Builder.Asm.AcquireIndex(1, Reg(4), 6);
	Builder.OutputAll(5, Reg(0), false);
	Builder.OutputAll(5, Reg(1), true);
	Builder.Asm.Output(EOp::outputdata_float, 1, 6, Reg(0), 0);
	Builder.Asm.Output(EOp::outputdata_int32, 1, 6, Reg(1), 0);
	CheckGolden(TEXT("Output/two_datasets"), OptimizeAndCompare(Builder.Finish(), GExactTolerance));
	return true;
}

VVM_AUTOMATION_TEST(FVVMInputNoAdvanceTest, "VectorVM.Input.NoAdvanceInputsReadInstanceZero", GTestFlags)
bool FVVMInputNoAdvanceTest::RunTest(const FString& Parameters)
{
	FProgramBuilder Builder(TEXT("noadvance_inputs"));
	FDataSetBuffers& DataSet = Builder.Case.Inputs[0];
	DataSet.Floats.Add(MakeColumn(EV::Float, 0, GMaxOpTestInstances));
	DataSet.Floats.Add(MakeColumn(EV::NonZero, 1, GMaxOpTestInstances));
	DataSet.Ints.Add(MakeColumn(EV::Int, 2, GMaxOpTestInstances));
	DataSet.Ints.Add(MakeColumn(EV::Int, 3, GMaxOpTestInstances));
	Builder.Asm.Input(EOp::inputdata_float, 0, 0, 0);
	Builder.Asm.Input(EOp::inputdata_noadvance_float, 0, 1, 1);
	Builder.Asm.Input(EOp::inputdata_int32, 0, 0, 2);
	Builder.Asm.Input(EOp::inputdata_noadvance_int32, 0, 1, 3);
	Builder.Asm.Op(EOp::add, { Reg(0), Reg(1) }, 4);
	Builder.Asm.Op(EOp::addi, { Reg(2), Reg(3) }, 5);
	Builder.Asm.AcquireIndex(0, Const(GKeepAllConst), 6);
	Builder.OutputAll(6, Reg(4), false);
	Builder.OutputAll(6, Reg(5), true);
	Builder.OutputAll(6, Reg(1), false);
	Builder.OutputAll(6, Reg(3), true);
	const int32 Counts[] = { 1, 3, 4, 5, 37 };
	CheckGolden(TEXT("Input/noadvance"), OptimizeAndCompare(Builder.Finish(), GExactTolerance, Counts));
	return true;
}

static TArray<uint16> MakeHalfColumn(int32 NumInstances)
{
	TArray<uint16> Column;
	for (int32 Idx = 0; Idx < NumInstances; ++Idx)
	{
		Column.Add(FloatToHalfRTNE(AsFloat(MakeValue(EV::Float, 0, Idx)) * 0.01f));
	}
	return Column;
}

VVM_AUTOMATION_TEST(FVVMInputHalfTest, "VectorVM.Input.HalfInputsAndOutputs", GTestFlags)
bool FVVMInputHalfTest::RunTest(const FString& Parameters)
{
	FString GoldenText;
	{
		FProgramBuilder Builder(TEXT("half_compute"));
		Builder.Case.Inputs[0].Halfs.Add(MakeHalfColumn(GMaxOpTestInstances));
		Builder.Case.Inputs[0].Floats.Add(MakeColumn(EV::Float, 1, GMaxOpTestInstances));
		Builder.Case.Outputs[0].NumHalfs = 2;
		Builder.Asm.Input(EOp::inputdata_half, 0, 0, 0);
		Builder.Asm.Input(EOp::inputdata_float, 0, 0, 1);
		Builder.Asm.Op(EOp::mul, { Reg(0), Builder.AddConstant(AsBits(3.0f)) }, 2);
		Builder.Asm.Op(EOp::add, { Reg(0), Reg(1) }, 3);
		Builder.Asm.AcquireIndex(0, Const(GKeepAllConst), 4);
		Builder.OutputAll(4, Reg(2), false);
		Builder.OutputAll(4, Reg(3), false);
		Builder.Asm.Output(EOp::outputdata_half, 0, 4, Reg(2), 0);
		Builder.Asm.Output(EOp::outputdata_half, 0, 4, Reg(1), 1);
		GoldenText += OptimizeAndCompare(Builder.Finish(), GExactTolerance).MakeSnapshot(TEXT("half_compute"));
	}
	{
		FProgramBuilder Builder(TEXT("half_noadvance"));
		Builder.Case.Inputs[0].Halfs.Add(MakeHalfColumn(GMaxOpTestInstances));
		Builder.Case.Inputs[0].Floats.Add(MakeColumn(EV::Float, 1, GMaxOpTestInstances));
		Builder.Asm.Input(EOp::inputdata_noadvance_half, 0, 0, 0);
		Builder.Asm.Input(EOp::inputdata_float, 0, 0, 1);
		Builder.Asm.Op(EOp::add, { Reg(0), Reg(1) }, 2);
		Builder.Asm.AcquireIndex(0, Const(GKeepAllConst), 3);
		Builder.OutputAll(3, Reg(2), false);
		GoldenText += OptimizeAndCompare(Builder.Finish(), GExactTolerance).MakeSnapshot(TEXT("half_noadvance"));
	}
	CheckGoldenText(TEXT("Input/half"), GoldenText);
	return true;
}

static FTestCase MakeHalfPassthroughCase()
{
	FProgramBuilder Builder(TEXT("half_passthrough"));
	Builder.Case.Inputs[0].Halfs.Add(MakeHalfColumn(GMaxOpTestInstances));
	Builder.Case.Inputs[0].Floats.Add(MakeColumn(EV::Float, 1, GMaxOpTestInstances));
	Builder.Case.Outputs[0].NumHalfs = 1;
	Builder.Asm.Input(EOp::inputdata_half, 0, 0, 0);
	Builder.Asm.Input(EOp::inputdata_float, 0, 0, 1);
	Builder.Asm.AcquireIndex(0, Const(GKeepAllConst), 2);
	Builder.OutputAll(2, Reg(0), false);
	Builder.Asm.Output(EOp::outputdata_half, 0, 2, Reg(0), 0);
	return Builder.Finish();
}

VVM_AUTOMATION_TEST(FVVMHalfPassthroughTest, "VectorVM.Output.HalfInputPassedStraightToAnOutput", GTestFlags)
bool FVVMHalfPassthroughTest::RunTest(const FString& Parameters)
{
	OptimizeAndCompare(MakeHalfPassthroughCase(), GExactTolerance);
	return true;
}

VVM_AUTOMATION_TEST(FVVMOutputHalfPassthroughPinnedTest, "VectorVM.Output.HalfPassthroughOptimizerOutputIsPinned", GTestFlags)
bool FVVMOutputHalfPassthroughPinnedTest::RunTest(const FString& Parameters)
{
	const FOptimizedProgram Optimized = OptimizeProgram(MakeHalfPassthroughCase().Program);
	VVM_CHECK(Optimized.ErrorFlags == 0);
	CheckGolden(TEXT("Output/half_passthrough"), Optimized);
	return true;
}

struct FFusionSpec
{
	EOp Fused;
	EOp First;
	EV FirstInputs[3];
	EOp Second;
	int32 ChainSlot;
	EV SecondInputs[3];
	bool bIntOutput;
};

static const FFusionSpec GFusionSpecs[] =
{
	{ EOp::cmplt_select,       EOp::cmplt,      { EV::Float, EV::Float },            EOp::select,     0, { EV::Bool, EV::Float, EV::Float },  false },
	{ EOp::cmple_select,       EOp::cmple,      { EV::Float, EV::Float },            EOp::select,     0, { EV::Bool, EV::Float, EV::Float },  false },
	{ EOp::cmpeq_select,       EOp::cmpeq,      { EV::Float, EV::Float },            EOp::select,     0, { EV::Bool, EV::Float, EV::Float },  false },
	{ EOp::cmplti_select,      EOp::cmplti,     { EV::Int, EV::Int },                EOp::select,     0, { EV::Bool, EV::Float, EV::Float },  false },
	{ EOp::cmplei_select,      EOp::cmplei,     { EV::Int, EV::Int },                EOp::select,     0, { EV::Bool, EV::Float, EV::Float },  false },
	{ EOp::cmpeqi_select,      EOp::cmpeqi,     { EV::Int, EV::Int },                EOp::select,     0, { EV::Bool, EV::Float, EV::Float },  false },
	{ EOp::cmplt_logic_and,    EOp::cmplt,      { EV::Float, EV::Float },            EOp::logic_and,  0, { EV::Bool, EV::Bool },              true },
	{ EOp::cmple_logic_and,    EOp::cmple,      { EV::Float, EV::Float },            EOp::logic_and,  0, { EV::Bool, EV::Bool },              true },
	{ EOp::cmpgt_logic_and,    EOp::cmpgt,      { EV::Float, EV::Float },            EOp::logic_and,  0, { EV::Bool, EV::Bool },              true },
	{ EOp::cmpge_logic_and,    EOp::cmpge,      { EV::Float, EV::Float },            EOp::logic_and,  0, { EV::Bool, EV::Bool },              true },
	{ EOp::cmpeq_logic_and,    EOp::cmpeq,      { EV::Float, EV::Float },            EOp::logic_and,  0, { EV::Bool, EV::Bool },              true },
	{ EOp::cmpne_logic_and,    EOp::cmpneq,     { EV::Float, EV::Float },            EOp::logic_and,  0, { EV::Bool, EV::Bool },              true },
	{ EOp::cmplti_logic_and,   EOp::cmplti,     { EV::Int, EV::Int },                EOp::logic_and,  0, { EV::Bool, EV::Bool },              true },
	{ EOp::cmplei_logic_and,   EOp::cmplei,     { EV::Int, EV::Int },                EOp::logic_and,  0, { EV::Bool, EV::Bool },              true },
	{ EOp::cmpgti_logic_and,   EOp::cmpgti,     { EV::Int, EV::Int },                EOp::logic_and,  0, { EV::Bool, EV::Bool },              true },
	{ EOp::cmpgei_logic_and,   EOp::cmpgei,     { EV::Int, EV::Int },                EOp::logic_and,  0, { EV::Bool, EV::Bool },              true },
	{ EOp::cmpeqi_logic_and,   EOp::cmpeqi,     { EV::Int, EV::Int },                EOp::logic_and,  0, { EV::Bool, EV::Bool },              true },
	{ EOp::cmpnei_logic_and,   EOp::cmpneqi,    { EV::Int, EV::Int },                EOp::logic_and,  0, { EV::Bool, EV::Bool },              true },
	{ EOp::cmplt_logic_or,     EOp::cmplt,      { EV::Float, EV::Float },            EOp::logic_or,   0, { EV::Bool, EV::Bool },              true },
	{ EOp::cmple_logic_or,     EOp::cmple,      { EV::Float, EV::Float },            EOp::logic_or,   0, { EV::Bool, EV::Bool },              true },
	{ EOp::cmpgt_logic_or,     EOp::cmpgt,      { EV::Float, EV::Float },            EOp::logic_or,   0, { EV::Bool, EV::Bool },              true },
	{ EOp::cmpge_logic_or,     EOp::cmpge,      { EV::Float, EV::Float },            EOp::logic_or,   0, { EV::Bool, EV::Bool },              true },
	{ EOp::cmpeq_logic_or,     EOp::cmpeq,      { EV::Float, EV::Float },            EOp::logic_or,   0, { EV::Bool, EV::Bool },              true },
	{ EOp::cmpne_logic_or,     EOp::cmpneq,     { EV::Float, EV::Float },            EOp::logic_or,   0, { EV::Bool, EV::Bool },              true },
	{ EOp::cmplti_logic_or,    EOp::cmplti,     { EV::Int, EV::Int },                EOp::logic_or,   0, { EV::Bool, EV::Bool },              true },
	{ EOp::cmplei_logic_or,    EOp::cmplei,     { EV::Int, EV::Int },                EOp::logic_or,   0, { EV::Bool, EV::Bool },              true },
	{ EOp::cmpgti_logic_or,    EOp::cmpgti,     { EV::Int, EV::Int },                EOp::logic_or,   0, { EV::Bool, EV::Bool },              true },
	{ EOp::cmpgei_logic_or,    EOp::cmpgei,     { EV::Int, EV::Int },                EOp::logic_or,   0, { EV::Bool, EV::Bool },              true },
	{ EOp::cmpeqi_logic_or,    EOp::cmpeqi,     { EV::Int, EV::Int },                EOp::logic_or,   0, { EV::Bool, EV::Bool },              true },
	{ EOp::cmpnei_logic_or,    EOp::cmpneqi,    { EV::Int, EV::Int },                EOp::logic_or,   0, { EV::Bool, EV::Bool },              true },
	{ EOp::mad_add,            EOp::mad,        { EV::Float, EV::Float, EV::Float }, EOp::add,        0, { EV::Float, EV::Float },            false },
	{ EOp::mad_sub0,           EOp::mad,        { EV::Float, EV::Float, EV::Float }, EOp::sub,        0, { EV::Float, EV::Float },            false },
	{ EOp::mad_sub1,           EOp::mad,        { EV::Float, EV::Float, EV::Float }, EOp::sub,        1, { EV::Float, EV::Float },            false },
	{ EOp::mad_mul,            EOp::mad,        { EV::Float, EV::Float, EV::Float }, EOp::mul,        0, { EV::Float, EV::Float },            false },
	{ EOp::mad_sqrt,           EOp::mad,        { EV::Positive, EV::Positive, EV::Positive }, EOp::sqrt, 0, { EV::Float },                    false },
	{ EOp::mad_mad0,           EOp::mad,        { EV::Float, EV::Float, EV::Float }, EOp::mad,        2, { EV::Float, EV::Float, EV::Float }, false },
	{ EOp::mad_mad1,           EOp::mad,        { EV::Float, EV::Float, EV::Float }, EOp::mad,        0, { EV::Float, EV::Float, EV::Float }, false },
	{ EOp::mul_mad0,           EOp::mul,        { EV::Float, EV::Float },            EOp::mad,        0, { EV::Float, EV::Float, EV::Float }, false },
	{ EOp::mul_mad1,           EOp::mul,        { EV::Float, EV::Float },            EOp::mad,        2, { EV::Float, EV::Float, EV::Float }, false },
	{ EOp::mul_add,            EOp::mul,        { EV::Float, EV::Float },            EOp::add,        0, { EV::Float, EV::Float },            false },
	{ EOp::mul_sub0,           EOp::mul,        { EV::Float, EV::Float },            EOp::sub,        0, { EV::Float, EV::Float },            false },
	{ EOp::mul_sub1,           EOp::mul,        { EV::Float, EV::Float },            EOp::sub,        1, { EV::Float, EV::Float },            false },
	{ EOp::mul_mul,            EOp::mul,        { EV::Float, EV::Float },            EOp::mul,        0, { EV::Float, EV::Float },            false },
	{ EOp::mul_max,            EOp::mul,        { EV::Float, EV::Float },            EOp::max,        0, { EV::Float, EV::Float },            false },
	{ EOp::add_mad1,           EOp::add,        { EV::Float, EV::Float },            EOp::mad,        2, { EV::Float, EV::Float, EV::Float }, false },
	{ EOp::add_add,            EOp::add,        { EV::Float, EV::Float },            EOp::add,        0, { EV::Float, EV::Float },            false },
	{ EOp::sub_cmplt1,         EOp::sub,        { EV::Float, EV::Float },            EOp::cmplt,      1, { EV::Float, EV::Float },            true },
	{ EOp::sub_neg,            EOp::sub,        { EV::Float, EV::Float },            EOp::neg,        0, { EV::Float },                       false },
	{ EOp::sub_mul,            EOp::sub,        { EV::Float, EV::Float },            EOp::mul,        0, { EV::Float, EV::Float },            false },
	{ EOp::div_mad0,           EOp::div,        { EV::Float, EV::Float },            EOp::mad,        0, { EV::Float, EV::Float, EV::Float }, false },
	{ EOp::div_f2i,            EOp::div,        { EV::Float, EV::Float },            EOp::f2i,        0, { EV::Float },                       true },
	{ EOp::div_mul,            EOp::div,        { EV::Float, EV::Float },            EOp::mul,        0, { EV::Float, EV::Float },            false },
	{ EOp::muli_addi,          EOp::muli,       { EV::Int, EV::Int },                EOp::addi,       0, { EV::Int, EV::Int },                true },
	{ EOp::addi_bit_rshift,    EOp::addi,       { EV::Int, EV::Int },                EOp::bit_rshift, 0, { EV::Int, EV::Shift },              true },
	{ EOp::addi_muli,          EOp::addi,       { EV::Int, EV::Int },                EOp::muli,       0, { EV::Int, EV::Int },                true },
	{ EOp::i2f_div0,           EOp::i2f,        { EV::Int },                         EOp::div,        0, { EV::Float, EV::Float },            false },
	{ EOp::i2f_div1,           EOp::i2f,        { EV::Int },                         EOp::div,        1, { EV::Float, EV::Float },            false },
	{ EOp::i2f_mul,            EOp::i2f,        { EV::Int },                         EOp::mul,        0, { EV::Float, EV::Float },            false },
	{ EOp::i2f_mad0,           EOp::i2f,        { EV::Int },                         EOp::mad,        0, { EV::Float, EV::Float, EV::Float }, false },
	{ EOp::i2f_mad1,           EOp::i2f,        { EV::Int },                         EOp::mad,        2, { EV::Float, EV::Float, EV::Float }, false },
	{ EOp::f2i_select1,        EOp::f2i,        { EV::Float },                       EOp::select,     1, { EV::Bool, EV::Int, EV::Int },      true },
	{ EOp::f2i_maxi,           EOp::f2i,        { EV::Float },                       EOp::maxi,       0, { EV::Int, EV::Int },                true },
	{ EOp::f2i_addi,           EOp::f2i,        { EV::Float },                       EOp::addi,       0, { EV::Int, EV::Int },                true },
	{ EOp::fmod_add,           EOp::fmod,       { EV::Float, EV::NonZero },          EOp::add,        0, { EV::Float, EV::Float },            false },
	{ EOp::bit_and_i2f,        EOp::bit_and,    { EV::Int, EV::Int },                EOp::i2f,        0, { EV::Int },                         false },
	{ EOp::bit_rshift_bit_and, EOp::bit_rshift, { EV::Int, EV::Shift },              EOp::bit_and,    0, { EV::Int, EV::Int },                true },
	{ EOp::neg_cmplt,          EOp::neg,        { EV::Float },                       EOp::cmplt,      0, { EV::Float, EV::Float },            true },
	{ EOp::bit_or_muli,        EOp::bit_or,     { EV::Int, EV::Int },                EOp::muli,       0, { EV::Int, EV::Int },                true },
	{ EOp::bit_lshift_bit_or,  EOp::bit_lshift, { EV::Int, EV::Shift },              EOp::bit_or,     0, { EV::Int, EV::Int },                true },
	{ EOp::max_f2i,            EOp::max,        { EV::Float, EV::Float },            EOp::f2i,        0, { EV::Float },                       true },
	{ EOp::select_mul,         EOp::select,     { EV::Bool, EV::Float, EV::Float },  EOp::mul,        0, { EV::Float, EV::Float },            false },
	{ EOp::select_add,         EOp::select,     { EV::Bool, EV::Float, EV::Float },  EOp::add,        0, { EV::Float, EV::Float },            false },
};

static int32 GetFusionNumOperands(const FFusionSpec& Spec)
{
	return GetOpNumInputs(Spec.First) + GetOpNumInputs(Spec.Second) - 1;
}

/**
 * r10 = First(...), r11 = Second(..., r10 at ChainSlot, ...), r11 to output column 0. Bit k of ConstMask makes
 * operand k a constant: the first op's inputs, then the second op's non-chained inputs.
 */
static FTestCase MakeFusionCase(const FFusionSpec& Spec, uint32 ConstMask, int32 ColumnLength = GMaxOpTestInstances)
{
	const int32 NumFirstInputs = GetOpNumInputs(Spec.First);
	const int32 NumSecondInputs = GetOpNumInputs(Spec.Second);
	FProgramBuilder Builder(FString::Printf(TEXT("%s_%s"), GetOpName(Spec.Fused), *OperandPattern(GetFusionNumOperands(Spec), ConstMask)), ColumnLength);
	int32 OperandIdx = 0;
	auto MakeOperand = [&Builder, &OperandIdx, ConstMask](EV Kind, int32 ValueOperand, uint16 DstReg)
	{
		const bool bConstant = (ConstMask & (1u << OperandIdx++)) != 0;
		return bConstant ? Builder.AddConstant(MakeValue(Kind, ValueOperand, 1)) : Builder.AddInput(Kind, ValueOperand, DstReg);
	};
	TArray<FOperand> FirstOperands;
	for (int32 InputIdx = 0; InputIdx < NumFirstInputs; ++InputIdx)
	{
		FirstOperands.Add(MakeOperand(Spec.FirstInputs[InputIdx], InputIdx, (uint16)InputIdx));
	}
	TArray<FOperand> SecondOperands;
	for (int32 InputIdx = 0; InputIdx < NumSecondInputs; ++InputIdx)
	{
		if (InputIdx == Spec.ChainSlot)
		{
			SecondOperands.Add(Reg(10));
		}
		else
		{
			SecondOperands.Add(MakeOperand(Spec.SecondInputs[InputIdx], 3 + InputIdx, (uint16)(4 + InputIdx)));
		}
	}
	Builder.Asm.Op(Spec.First, FirstOperands, 10);
	Builder.Asm.Op(Spec.Second, SecondOperands, 11);
	Builder.Asm.AcquireIndex(0, Const(GKeepAllConst), 12);
	Builder.OutputAll(12, Reg(11), Spec.bIntOutput);
	return Builder.Finish();
}

/** The spec for Fused, or nullptr after reporting a failure. */
static const FFusionSpec* FindFusionSpec(EOp Fused)
{
	for (const FFusionSpec& Spec : GFusionSpecs)
	{
		if (Spec.Fused == Fused)
		{
			return &Spec;
		}
	}
	AddFailure(FString::Printf(TEXT("no fusion spec for %s"), GetOpName(Fused)));
	return nullptr;
}

VVM_AUTOMATION_TEST(FVVMFusedPairsTest, "VectorVM.Fused.FormedFromUnfusedPairsAndMatchReference", GTestFlags)
bool FVVMFusedPairsTest::RunTest(const FString& Parameters)
{
	for (const FFusionSpec& Spec : GFusionSpecs)
	{
		FString GoldenText;
		for (uint32 ConstMask = 0; ConstMask < (1u << GetFusionNumOperands(Spec)); ++ConstMask)
		{
			const FTestCase Case = MakeFusionCase(Spec, ConstMask);
			const FString& CaseName = Case.Program.Name;
			const FOptimizedProgram Optimized = OptimizeAndCompare(Case, GFewUlpsTolerance);
			const bool bFused = Optimized.ContainsOp(Spec.Fused);
			if (ConstMask == 0)
			{
				VVM_CONTEXT(CaseName);
				VVM_CHECK(bFused);
			}
			GoldenText += FString::Printf(TEXT("FusedOpFormed(%s): %s\n"), *CaseName, bFused ? TEXT("yes") : TEXT("no"));
			GoldenText += Optimized.MakeSnapshot(CaseName);
		}
		CheckGoldenText(FString::Printf(TEXT("Fused/%s"), GetOpName(Spec.Fused)), GoldenText);
	}
	return true;
}

VVM_AUTOMATION_TEST(FVVMFusedAtCapacityTest, "VectorVM.Fused.RepresentativeFusedOpsAtChunkCapacity", GTestFlags)
bool FVVMFusedAtCapacityTest::RunTest(const FString& Parameters)
{
	const EOp FusedOps[] = { EOp::cmplt_select, EOp::cmpgti_logic_and, EOp::mad_add, EOp::mad_sqrt, EOp::mul_mad0, EOp::div_f2i, EOp::muli_addi, EOp::i2f_mad1, EOp::f2i_select1, EOp::bit_lshift_bit_or };
	for (EOp FusedOp : FusedOps)
	{
		const FFusionSpec* Spec = FindFusionSpec(FusedOp);
		if (Spec == nullptr)
		{
			continue;
		}
		const FTestCase Case = MakeFusionCase(*Spec, 0, GCapacityColumnLength);
		VVM_CONTEXT(Case.Program.Name);
		const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
		VVM_CHECK(Optimized.ErrorFlags == 0);
		VVM_CHECK(Optimized.ContainsOp(FusedOp));
		const int32 Capacity = FindCapacity(Case, Optimized, GCapacityColumnLength);
		if (Capacity == 0)
		{
			continue;
		}
		for (int32 NumInstances : MakeCapacityCounts(Capacity, GCapacityColumnLength))
		{
			CheckCapacityChunkCount(NumInstances, Capacity, RunAndCompare(Case, Optimized, NumInstances, GFewUlpsTolerance));
		}
	}
	return true;
}

VVM_AUTOMATION_TEST(FVVMFusedExecIndexTest, "VectorVM.Fused.ExecIndexForms", GTestFlags)
bool FVVMFusedExecIndexTest::RunTest(const FString& Parameters)
{
	const int32 Counts[] = { 1, 3, 4, 5, 37 };
	{
		FProgramBuilder Builder(TEXT("exec_indexf"));
		Builder.Asm.ExecIndex(0);
		Builder.Asm.Op(EOp::i2f, { Reg(0) }, 1);
		Builder.Asm.AcquireIndex(0, Const(GKeepAllConst), 2);
		Builder.OutputAll(2, Reg(1), false);
		const FOptimizedProgram Optimized = OptimizeAndCompare(Builder.Finish(), GExactTolerance, Counts);
		VVM_CHECK(Optimized.ContainsOp(EOp::exec_indexf));
		CheckGolden(TEXT("Fused/exec_indexf"), Optimized);
	}
	{
		FProgramBuilder Builder(TEXT("exec_index_addi"));
		Builder.AddInput(EV::Int, 0, 0);
		Builder.AddInput(EV::Int, 1, 1);
		Builder.Asm.ExecIndex(2);
		Builder.Asm.Op(EOp::addi, { Reg(2), Reg(0) }, 3);
		Builder.Asm.Op(EOp::muli, { Reg(1), Builder.AddConstant(3) }, 4);
		Builder.Asm.AcquireIndex(0, Const(GKeepAllConst), 5);
		Builder.OutputAll(5, Reg(3), true);
		Builder.OutputAll(5, Reg(4), true);
		const FOptimizedProgram Optimized = OptimizeAndCompare(Builder.Finish(), GExactTolerance, Counts);
		VVM_CHECK(Optimized.ContainsOp(EOp::exec_index_addi));
		CheckGolden(TEXT("Fused/exec_index_addi"), Optimized);
	}
	return true;
}

VVM_AUTOMATION_TEST(FVVMFusedRandomAddTest, "VectorVM.Fused.RandomAdd", GTestFlags)
bool FVVMFusedRandomAddTest::RunTest(const FString& Parameters)
{
	FProgramBuilder Builder(TEXT("random_add"));
	Builder.AddInput(EV::Float, 0, 0);
	Builder.AddInput(EV::Float, 1, 1);
	Builder.Asm.Op(EOp::random, { Builder.AddConstant(AsBits(1.0f)) }, 2);
	Builder.Asm.Op(EOp::add, { Reg(2), Reg(0) }, 3);
	Builder.Asm.AcquireIndex(0, Const(GKeepAllConst), 4);
	Builder.OutputAll(4, Reg(3), false);
	Builder.OutputAll(4, Reg(1), false);
	const FTestCase& Case = Builder.Finish();
	const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
	VVM_CHECK(Optimized.ErrorFlags == 0);
	VVM_CHECK(Optimized.ContainsOp(EOp::random_add));
	CheckGolden(TEXT("Fused/random_add"), Optimized);

	FVMInstance Instance(Optimized);
	if (!VVM_CHECK(Instance.IsValid()))
	{
		return false;
	}
	FTestOutput Output;
	if (!Instance.Execute(Case, 37, Output) || !VVM_CHECK(Output.NumOutputInstances[0] == 37))
	{
		return false;
	}
	TSet<uint32> DistinctDeltas;
	int32 NumPositiveDeltas = 0;
	for (int32 Idx = 0; Idx < 37; ++Idx)
	{
		const float Input = AsFloat(Case.Inputs[0].Floats[0][Idx]);
		const float Delta = AsFloat(Output.DataSets[0].Floats[0][Idx]) - Input;
		// Input + r with r in [0, 1) is rounded to half a ULP of the sum; allow a few ULPs of the largest sum.
		const float RoundingSlack = 4.0f * FLT_EPSILON * (FMath::Abs(Input) + 1.0f);
		VVM_CONTEXT(FString::Printf(TEXT("input=%g delta=%g"), Input, Delta));
		VVM_CHECK(Delta >= -RoundingSlack && Delta <= 1.0f + RoundingSlack);
		if (FMath::Abs(Input) <= 100.0f)
		{
			DistinctDeltas.Add(AsBits(Delta));
			NumPositiveDeltas += Delta > 0.0f ? 1 : 0;
		}
	}
	// Large inputs swallow the random term, so the spread is measured on the small ones only.
	VVM_CHECK(DistinctDeltas.Num() > 1);
	VVM_CHECK(NumPositiveDeltas > 0);
	return true;
}

/**
 * Step 13 behaviour (design 9.4). The same-input probe reads Instructions + 1 rather than Ins + 1, and its break
 * leaves the loop over i without recording the pair. So the Type == -1 merges (mul_2x, b2i_2x, random_2x, sin_cos)
 * are never formed, and when the instruction at index 1 is an Op the probe matches and Step 13 stops there.
 */
VVM_AUTOMATION_TEST(FVVMOptimizerStep13SameInputTest, "VectorVM.Optimizer.Step13SameInputMergesAreNeverFormed", GTestFlags)
bool FVVMOptimizerStep13SameInputTest::RunTest(const FString& Parameters)
{
	struct FSameInputSpec
	{
		EOp Fused;
		EOp First;
		EOp Second;
		EV Kind;
		bool bIntOutput;
	};
	const FSameInputSpec Specs[] =
	{
		{ EOp::mul_2x,    EOp::mul, EOp::mul, EV::Float,  false },
		{ EOp::b2i_2x,    EOp::b2i, EOp::b2i, EV::Bool,   true },
		{ EOp::sin_cos,   EOp::sin, EOp::cos, EV::Angle,  false },
		{ EOp::sin_cos,   EOp::cos, EOp::sin, EV::Angle,  false },
	};
	for (const FSameInputSpec& Spec : Specs)
	{
		const FString Name = FString::Printf(TEXT("%s_%s_same_input"), GetOpName(Spec.First), GetOpName(Spec.Second));
		VVM_CONTEXT(Name);
		FProgramBuilder Builder(Name);
		Builder.AddInput(Spec.Kind, 0, 0);
		Builder.AddInput(Spec.Kind, 1, 1);
		const int32 NumInputs = GetOpNumInputs(Spec.First);
		TArray<FOperand> Operands = { Reg(0), Reg(1) };
		Operands.SetNum(NumInputs);
		Builder.Asm.Op(Spec.First, Operands, 2);
		Builder.Asm.Op(Spec.Second, Operands, 3);
		Builder.Asm.AcquireIndex(0, Const(GKeepAllConst), 4);
		Builder.OutputAll(4, Reg(2), Spec.bIntOutput);
		Builder.OutputAll(4, Reg(3), Spec.bIntOutput);
		const FAluSpec* FirstSpec = FindAluSpec(Spec.First);
		const FAluSpec* SecondSpec = FindAluSpec(Spec.Second);
		if (FirstSpec == nullptr || SecondSpec == nullptr)
		{
			continue;
		}
		const FFloatTolerance Tolerance = FFloatTolerance::Ulps(FMath::Max(FirstSpec->Tolerance.MaxUlps, SecondSpec->Tolerance.MaxUlps), FMath::Max(FirstSpec->Tolerance.MaxAbsError, SecondSpec->Tolerance.MaxAbsError));
		const FOptimizedProgram Optimized = OptimizeAndCompare(Builder.Finish(), Tolerance);
		VVM_CHECK(!Optimized.ContainsOp(Spec.Fused));
		CheckGolden(FString::Printf(TEXT("Step13/%s"), *Name), Optimized);
	}

	{
		FProgramBuilder Builder(TEXT("random_random_same_input"));
		const FOperand Scale = Builder.AddConstant(AsBits(1.0f));
		Builder.AddInput(EV::Float, 0, 0);
		Builder.AddInput(EV::Float, 1, 1);
		Builder.Asm.Op(EOp::random, { Scale }, 2);
		Builder.Asm.Op(EOp::random, { Scale }, 3);
		Builder.Asm.AcquireIndex(0, Const(GKeepAllConst), 4);
		Builder.OutputAll(4, Reg(2), false);
		Builder.OutputAll(4, Reg(3), false);
		const FOptimizedProgram Optimized = OptimizeProgram(Builder.Finish().Program);
		VVM_CHECK(Optimized.ErrorFlags == 0);
		VVM_CHECK(!Optimized.ContainsOp(EOp::random_2x));
		CheckGolden(TEXT("Step13/random_random_same_input"), Optimized);
	}
	return true;
}

VVM_AUTOMATION_TEST(FVVMOptimizerStep13FusesTest, "VectorVM.Optimizer.Step13FusesWhenInstructionOneIsAnOp", GTestFlags)
bool FVVMOptimizerStep13FusesTest::RunTest(const FString& Parameters)
{
	// One input: after Step 9 hoists acquireindex and its dependency chain, instruction 1 is the mul.
	// Step 13 used to compare it with itself, match, and stop before recording any pair; it now fuses mul+add.
	{
		FProgramBuilder Builder(TEXT("one_input_chain"));
		Builder.AddInput(EV::Float, 0, 0);
		Builder.Asm.Op(EOp::mul, { Reg(0), Builder.AddConstant(AsBits(2.0f)) }, 1);
		Builder.Asm.Op(EOp::add, { Reg(1), Builder.AddConstant(AsBits(0.5f)) }, 2);
		Builder.Asm.Op(EOp::cmpgt, { Reg(2), Builder.AddConstant(AsBits(-1000.0f)) }, 3);
		Builder.Asm.AcquireIndex(0, Reg(3), 4);
		Builder.OutputAll(4, Reg(2), false);
		const FOptimizedProgram Optimized = OptimizeAndCompare(Builder.Finish(), GExactTolerance);
		VVM_CHECK(Optimized.ContainsOp(EOp::mul_add));
		CheckGolden(TEXT("Step13/one_input_chain"), Optimized);
	}
	// Two inputs: instruction 1 is an input, and mul+add fuses.
	{
		FProgramBuilder Builder(TEXT("two_input_chain"));
		Builder.AddInput(EV::Float, 0, 0);
		Builder.AddInput(EV::Float, 1, 5);
		Builder.Asm.Op(EOp::mul, { Reg(0), Reg(5) }, 1);
		Builder.Asm.Op(EOp::add, { Reg(1), Builder.AddConstant(AsBits(0.5f)) }, 2);
		Builder.Asm.Op(EOp::cmpgt, { Reg(2), Builder.AddConstant(AsBits(-1000.0f)) }, 3);
		Builder.Asm.AcquireIndex(0, Reg(3), 4);
		Builder.OutputAll(4, Reg(2), false);
		const FOptimizedProgram Optimized = OptimizeAndCompare(Builder.Finish(), GFewUlpsTolerance);
		VVM_CHECK(Optimized.ContainsOp(EOp::mul_add));
		CheckGolden(TEXT("Step13/two_input_chain"), Optimized);
	}
	return true;
}

/** r2 = in0 + in1, then NumAccumulations ops that read and write r2. The int form uses subi, which never fuses. */
static FTestCase MakeInPlaceCase(int32 NumAccumulations, bool bInt)
{
	FProgramBuilder Builder(FString::Printf(TEXT("in_place_%s_%d"), bInt ? TEXT("subi") : TEXT("add"), NumAccumulations));
	const EV Kind = bInt ? EV::Int : EV::Float;
	Builder.AddInput(Kind, 0, 0);
	Builder.AddInput(Kind, 1, 1);
	const FOperand One = Builder.AddConstant(bInt ? 1u : AsBits(1.0f));
	Builder.Asm.Op(bInt ? EOp::addi : EOp::add, { Reg(0), Reg(1) }, 2);
	for (int32 Step = 0; Step < NumAccumulations; ++Step)
	{
		Builder.Asm.Op(bInt ? EOp::subi : EOp::add, { Reg(2), (Step & 1) ? One : Reg(1) }, 2);
	}
	Builder.Asm.AcquireIndex(0, Const(GKeepAllConst), 3);
	Builder.OutputAll(3, Reg(2), bInt);
	return Builder.Finish();
}

VVM_AUTOMATION_TEST(FVVMInPlaceTest, "VectorVM.Optimizer.InPlaceRegisterUpdate", GTestFlags)
bool FVVMInPlaceTest::RunTest(const FString& Parameters)
{
	for (int32 NumAccumulations : { 1, 2, 3 })
	{
		OptimizeAndCompare(MakeInPlaceCase(NumAccumulations, false), GExactTolerance);
		OptimizeAndCompare(MakeInPlaceCase(NumAccumulations, true), GExactTolerance);
	}
	return true;
}

VVM_AUTOMATION_TEST(FVVMOptimizerInPlacePinnedTest, "VectorVM.Optimizer.InPlaceRegisterUpdateIsPinned", GTestFlags)
bool FVVMOptimizerInPlacePinnedTest::RunTest(const FString& Parameters)
{
	FString GoldenText;
	for (int32 NumAccumulations : { 1, 2, 3 })
	{
		for (bool bInt : { false, true })
		{
			const FTestCase Case = MakeInPlaceCase(NumAccumulations, bInt);
			const FOptimizedProgram Optimized = OptimizeProgram(Case.Program);
			VVM_CHECK(Optimized.ErrorFlags == 0);
			GoldenText += Optimized.MakeSnapshot(Case.Program.Name);
		}
	}
	CheckGoldenText(TEXT("Optimizer/in_place_accumulate"), GoldenText);
	return true;
}

} // namespace VVMTest::OpTests

#endif // WITH_VECTORVM_TESTS
