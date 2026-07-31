// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "AudioTest/AudioTestBufferUtils.h"
#include "AudioTest/AudioTestPerf.h"
#include "AudioTest/AudioTestSignalGenerators.h"
#include "DSP/AlignedBuffer.h"
#include "MetasoundDataReference.h"
#include "MetasoundNodeDspTestUtils.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundNodeTestHarness.h"
#include "MetasoundOperatorSettings.h"
#include "MetasoundPrimitives.h"
#include "MetasoundVertexData.h"
#include "Templates/UniquePtr.h"

#if WITH_DEV_AUTOMATION_TESTS

//////////////////////////////////////////////////////////////////////////
// Directed node-specific tests: one node driven with a known input and checked against a hand-written oracle, plus per-node
// CPU comparisons. Add a test here when the expectation only holds for one node. Anything that holds for every node belongs
// in the registry-driven sweep in MetasoundNodeDspTests.cpp instead.
//////////////////////////////////////////////////////////////////////////

// Abs (Audio) in isolation: feed a known signal, assert the output is its sample-by-sample absolute value.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetasoundAbsNodeDspTest, "Audio.Metasound.Nodes.DSPTests.Abs", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMetasoundAbsNodeDspTest::RunTest(const FString&)
{
	using namespace Metasound;
	using namespace MetasoundNodeTestsPrivate;

	const FOperatorSettings& Settings = GetTestOperatorSettings();
	const int32 NumFrames = Settings.GetNumFramesPerBlock();

	TUniquePtr<INode> Node = CreateNativeNode(*this, AtVersion({ "AbsoluteValue", "Abs", "Audio" }, 1, 0));
	if (!Node.IsValid())
	{
		// CreateNativeNode already logged the failure.
		return false;
	}

	Audio::FAlignedFloatBuffer Signal;
	AudioTest::GenerateSineWave(Signal, NumFrames, MonoChannelCount); // Uses AudioTest::SignalDefaults
	if (!TestEqual(TEXT("Generated signal fills exactly one block"), Signal.Num(), NumFrames))
	{
		return false;
	}

	// Bind our signal so the operator reads this exact buffer instead of a default, then let the harness build it.
	FPreparedOperator Op = PrepareOperator(*this, *Node, Settings, EInputFuzzMode::Default,
		[&Signal](FInputVertexInterfaceData& InInputData, const FOperatorSettings& InSettings) { return BindAudioSignal(Signal, InInputData, InSettings); });

	if (!Op.IsValid())
	{
		// PrepareOperator already logged the failure.
		return false;
	}

	// Fail gracefully rather than assert if the node ever renames its output or changes its type.
	const FAnyDataReference* OutputRef = Op.VertexData.GetOutputs().FindDataReference(TEXT("Value"));
	if (!TestNotNull(TEXT("Abs node exposes a Value output vertex"), OutputRef))
	{
		return false;
	}
	if (!TestTrue(TEXT("Abs Value output is a float audio buffer"), IsDataReferenceOfType<FAudioBuffer>(*OutputRef)))
	{
		return false;
	}

	const TDataReadReference<FAudioBuffer> OutputBuffer = OutputRef->GetDataReadReference<FAudioBuffer>();

	// Run one block of DSP (one block is equal to NumFrames).
	RunNode(Op, 1);

	// Independent oracle, compared sample for sample.
	Audio::FAlignedFloatBuffer Expected;
	Expected.SetNumUninitialized(NumFrames);
	for (int32 Index = 0; Index < NumFrames; ++Index)
	{
		Expected[Index] = FMath::Abs(Signal[Index]);
	}

	Audio::FAlignedFloatBuffer ActualOutput;
	ActualOutput.Append(OutputBuffer->GetData(), OutputBuffer->Num());

	TestTrue(TEXT("Abs output equals the absolute value of the input"), AudioTest::BuffersAreNearlyEqual(ActualOutput, Expected, 0.f));

	return true;
}

// The same harness on a scalar variant: Abs (Int32) of a negative input returns its magnitude.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetasoundAbsInt32NodeDspTest, "Audio.Metasound.Nodes.DSPTests.AbsInt32", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMetasoundAbsInt32NodeDspTest::RunTest(const FString&)
{
	using namespace Metasound;
	using namespace MetasoundNodeTestsPrivate;

	const FOperatorSettings& Settings = GetTestOperatorSettings();

	TUniquePtr<INode> Node = CreateNativeNode(*this, AtVersion({ "AbsoluteValue", "Abs", "Int32" }, 1, 0));
	if (!Node.IsValid())
	{
		// CreateNativeNode already logged the failure.
		return false;
	}

	constexpr int32 NegativeInput = -5;
	FPreparedOperator Op = PrepareOperator(*this, *Node, Settings, EInputFuzzMode::Default,
		[NegativeInput](FInputVertexInterfaceData& InInputData, const FOperatorSettings& /* InSettings */)
		{
			TDataWriteReference<int32> InputRef = TDataWriteReference<int32>::CreateNew(NegativeInput);
			InInputData.BindReadVertex(TEXT("Input"), InputRef);

			return InInputData.IsVertexBound(TEXT("Input"));
		});

	if (!Op.IsValid())
	{
		return false;
	}

	RunNode(Op, 1);

	// Fail gracefully rather than assert if the node ever renames its output or changes its type.
	const FAnyDataReference* OutputRef = Op.VertexData.GetOutputs().FindDataReference(TEXT("Value"));
	if (!TestNotNull(TEXT("Abs (Int32) node exposes a Value output vertex"), OutputRef))
	{
		return false;
	}
	if (!TestTrue(TEXT("Abs (Int32) Value output is an int32"), IsDataReferenceOfType<int32>(*OutputRef)))
	{
		return false;
	}

	const TDataReadReference<int32> Output = OutputRef->GetDataReadReference<int32>();
	TestEqual(TEXT("Abs (Int32) returns the input magnitude"), *Output, FMath::Abs(NegativeInput));

	return true;
}

// CPU A/B of candidate vs baseline (both the old Abs node until the replacement exists, so a failure now is just timing
// noise). Grading ratios are CVar-driven (au.PerfTest.Cpu*).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetasoundAbsNodePerfTest, "Audio.Metasound.Nodes.DSPTests.Perf.Abs", EAutomationTestFlags::EditorContext | EAutomationTestFlags::PerfFilter)
bool FMetasoundAbsNodePerfTest::RunTest(const FString&)
{
	using namespace Metasound;
	using namespace MetasoundNodeTestsPrivate;

	const FOperatorSettings& Settings = GetTestOperatorSettings();
	const int32 NumFrames = Settings.GetNumFramesPerBlock();

	TUniquePtr<INode> BaselineNode = CreateNativeNode(*this, AtVersion({ "AbsoluteValue", "Abs", "Audio" }, 1, 0));
	TUniquePtr<INode> CandidateNode = CreateNativeNode(*this, AtVersion({ "AbsoluteValue", "Abs", "Audio" }, 1, 0));

	if (!BaselineNode.IsValid() || !CandidateNode.IsValid())
	{
		// CreateNativeNode already logged the failure.
		return false;
	}

	// Identical input so the two workloads are comparable.
	Audio::FAlignedFloatBuffer Signal;
	AudioTest::GenerateSineWave(Signal, NumFrames, MonoChannelCount); // Uses AudioTest::SignalDefaults

	// Build once so the benchmark measures steady-state Execute, not construction. A fresh binder per node since the initializer is move-only.
	FPreparedOperator BaselineOp = PrepareOperator(*this, *BaselineNode, Settings, EInputFuzzMode::Default,
		[&Signal](FInputVertexInterfaceData& InInputData, const FOperatorSettings& InSettings) { return BindAudioSignal(Signal, InInputData, InSettings); });
	FPreparedOperator CandidateOp = PrepareOperator(*this, *CandidateNode, Settings, EInputFuzzMode::Default,
		[&Signal](FInputVertexInterfaceData& InInputData, const FOperatorSettings& InSettings) { return BindAudioSignal(Signal, InInputData, InSettings); });
	if (!BaselineOp.IsValid() || !CandidateOp.IsValid())
	{
		return false;
	}

	// Size the batch off the baseline, same count for both so the ratio is fair.
	const int32 BlocksPerIteration = CalibrateBlockCount([&BaselineOp]() { RunNode(BaselineOp, 1); });

	// Both sides replay the same hot block, which makes the absolute timings optimistic, but the candidate-versus-baseline
	// ratio holds since the advantage is shared.
	const AudioTest::FAudioPerfVerdict Verdict = AudioTest::RunAndCompare(PerfNumIterations, PerfNumWarmupIterations,
		[&BaselineOp, BlocksPerIteration]() { RunNode(BaselineOp, BlocksPerIteration); },
		[&CandidateOp, BlocksPerIteration]() { RunNode(CandidateOp, BlocksPerIteration); });

	AddInfo(FString::Printf(TEXT("Abs node perf (%d blocks/iteration): %s"), BlocksPerIteration, *AudioTest::ToReportString(Verdict)));

	TestTrue(TEXT("Candidate node is not a CPU regression versus the baseline"), Verdict.IsAcceptable());

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
