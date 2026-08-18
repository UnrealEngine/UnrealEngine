// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "AudioTest/AudioTestBufferUtils.h"
#include "AudioTest/AudioTestPerf.h"
#include "AudioTest/AudioTestSignalGenerators.h"
#include "DSP/AlignedBuffer.h"
#include "MetasoundDataReference.h"
#include "MetasoundFrontendGraph.h"
#include "MetasoundNodeDocumentTestUtils.h"
#include "MetasoundNodeDspTestUtils.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundNodeTestHarness.h"
#include "MetasoundOperatorSettings.h"
#include "MetasoundPrimitives.h"
#include "MetasoundVertexData.h"
#include "Templates/UniquePtr.h"

#if WITH_DEV_AUTOMATION_TESTS

//////////////////////////////////////////////////////////////////////////
// Directed node-specific tests: one node driven with a known input and checked against expected values the test computes
// itself, plus per-node CPU comparisons. Add a test here when the expectation only holds for one node. Anything that holds
// for every node belongs in the registry-driven sweep in MetasoundNodeDspTests.cpp instead.
//////////////////////////////////////////////////////////////////////////

namespace MetasoundNodeTestsPrivate
{
	namespace SpecificDspInternal
	{
		// Feeds InNode a generated sine and checks its Value output is the sample-by-sample absolute value of that input.
		// FMetasoundAbsNodeDspTest and FMetasoundAbsNodeDocumentDspTest both call this, so the registry node and the graph built
		// from a document are checked against the same expected values.
		bool AbsAudioOutputMatchesAbsOfInput(FAutomationTestBase& InTest, const Metasound::INode& InNode, const TCHAR* InLabel)
		{
			using namespace Metasound;

			const FOperatorSettings& Settings = GetTestOperatorSettings();
			const int32 NumFrames = Settings.GetNumFramesPerBlock();

			Audio::FAlignedFloatBuffer Signal;
			AudioTest::GenerateSineWave(Signal, NumFrames, MonoChannelCount); // Uses AudioTest::SignalDefaults
			if (!InTest.TestEqual(*FString::Printf(TEXT("%s: generated signal fills exactly one block"), InLabel), Signal.Num(), NumFrames))
			{
				return false;
			}

			// Binds Signal so the operator reads this exact buffer instead of a default. The graph inputs carry the node's own pin
			// names, so the same binder works whether InNode is a registry node or a graph.
			FPreparedOperator Op = PrepareOperator(InTest, InNode, Settings, EInputFuzzMode::Default,
				[&Signal](FInputVertexInterfaceData& InInputData, const FOperatorSettings& InSettings) { return BindAudioSignal(Signal, InInputData, InSettings); });

			if (!Op.IsValid())
			{
				// PrepareOperator already logged the failure.
				return false;
			}

			// Fail gracefully rather than assert if the node ever renames its output or changes its type.
			const FAnyDataReference* OutputRef = Op.VertexData.GetOutputs().FindDataReference(TEXT("Value"));
			if (!InTest.TestNotNull(*FString::Printf(TEXT("%s: exposes a Value output vertex"), InLabel), OutputRef))
			{
				return false;
			}
			if (!InTest.TestTrue(*FString::Printf(TEXT("%s: Value output is a float audio buffer"), InLabel), IsDataReferenceOfType<FAudioBuffer>(*OutputRef)))
			{
				return false;
			}

			const TDataReadReference<FAudioBuffer> OutputBuffer = OutputRef->GetDataReadReference<FAudioBuffer>();

			// One block of DSP, which is NumFrames of audio.
			RunNode(Op, 1);

			Audio::FAlignedFloatBuffer Expected;
			Expected.SetNumUninitialized(NumFrames);
			for (int32 Index = 0; Index < NumFrames; ++Index)
			{
				Expected[Index] = FMath::Abs(Signal[Index]);
			}

			// Length comes from the same view as the pointer, rather than pairing it with the stored Num().
			const TArrayView<const float> OutputView = OutputBuffer->GetView();

			Audio::FAlignedFloatBuffer ActualOutput;
			ActualOutput.Append(OutputView.GetData(), OutputView.Num());

			return InTest.TestTrue(*FString::Printf(TEXT("%s: output equals the absolute value of the input"), InLabel),
				AudioTest::BuffersAreNearlyEqual(ActualOutput, Expected, 0.f));
		}
	}
}

// Abs (Audio) in isolation: feed a known signal, assert the output is its sample-by-sample absolute value.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetasoundAbsNodeDspTest, "Audio.Metasound.Nodes.DSPTests.Abs", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMetasoundAbsNodeDspTest::RunTest(const FString&)
{
	using namespace Metasound;
	using namespace MetasoundNodeTestsPrivate;

	TUniquePtr<INode> Node = CreateNativeNode(*this, AtVersion({ "AbsoluteValue", "Abs", "Audio" }, 1, 0));
	if (!Node.IsValid())
	{
		// CreateNativeNode already logged the failure.
		return false;
	}

	SpecificDspInternal::AbsAudioOutputMatchesAbsOfInput(*this, *Node, TEXT("Abs (Audio) operator"));

	return true;
}

// The same Abs (Audio) check driven through a minimal document instead of a registry node. The graph FGraphBuilder produces is
// itself an INode, so it goes through the same PrepareOperator and RunNode as the isolated case. A failure here that passes in
// FMetasoundAbsNodeDspTest means the document path is not equivalent to the isolated one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetasoundAbsNodeDocumentDspTest, "Audio.Metasound.Nodes.DSPTests.AbsDocument", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMetasoundAbsNodeDocumentDspTest::RunTest(const FString&)
{
	using namespace Metasound;
	using namespace MetasoundNodeTestsPrivate;

	const FSingleNodeGraph NodeGraph = BuildSingleNodeGraph(*this, AtVersion({ "AbsoluteValue", "Abs", "Audio" }, 1, 0));
	if (!NodeGraph.IsValid())
	{
		// BuildSingleNodeGraph already logged the step that failed.
		return false;
	}

	SpecificDspInternal::AbsAudioOutputMatchesAbsOfInput(*this, *NodeGraph.Graph, TEXT("Abs (Audio) through a document"));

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
