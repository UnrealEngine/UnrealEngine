// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BufferTableLeverScope.h"
#include "DSP/AudioBufferLifetime.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundGenerator.h"
#include "MetasoundPrimitives.h"
#include "MetasoundStandardNodesNames.h"
#include "NodeTestGraphBuilder.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace Metasound::Test::ConsumerCounts
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMetasoundConsumerCountFanOutTest,
		"Audio.Metasound.ConsumerCounts.FanOut",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMetasoundConsumerCountFanOutTest::RunTest(const FString&)
	{
		const FNodeClassName AbsClassName { TEXT("AbsoluteValue"), TEXT("Abs"), GetMetasoundDataTypeName<FAudioBuffer>() };
		const FName AudioTypeName = GetMetasoundDataTypeName<FAudioBuffer>();

		FNodeTestGraphBuilder Builder;

		const Frontend::FNodeHandle InputNode = Builder.AddInput("In", AudioTypeName);
		const Frontend::FNodeHandle FanNode = Builder.AddNode(AbsClassName, 1);
		const Frontend::FNodeHandle LeafANode = Builder.AddNode(AbsClassName, 1);
		const Frontend::FNodeHandle LeafBNode = Builder.AddNode(AbsClassName, 1);

		UTEST_TRUE("Fan node was created", FanNode->IsValid());
		UTEST_TRUE("Leaf nodes were created", LeafANode->IsValid() && LeafBNode->IsValid());

		UTEST_TRUE("In -> Fan", FNodeTestGraphBuilder::ConnectNodes(InputNode, "In", FanNode, "Input"));
		UTEST_TRUE("Fan -> LeafA", FNodeTestGraphBuilder::ConnectNodes(FanNode, "Value", LeafANode, "Input"));
		UTEST_TRUE("Fan -> LeafB", FNodeTestGraphBuilder::ConnectNodes(FanNode, "Value", LeafBNode, "Input"));

		const Frontend::FNodeHandle FanOutput = Builder.AddOutput("Fan", AudioTypeName);
		const Frontend::FNodeHandle LeafAOutput = Builder.AddOutput("LeafA", AudioTypeName);
		const Frontend::FNodeHandle LeafBOutput = Builder.AddOutput("LeafB", AudioTypeName);

		UTEST_TRUE("Fan -> graph out", FNodeTestGraphBuilder::ConnectNodes(FanNode, "Value", FanOutput, "Fan"));
		UTEST_TRUE("LeafA -> graph out", FNodeTestGraphBuilder::ConnectNodes(LeafANode, "Value", LeafAOutput, "LeafA"));
		UTEST_TRUE("LeafB -> graph out", FNodeTestGraphBuilder::ConnectNodes(LeafBNode, "Value", LeafBOutput, "LeafB"));

		const TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator();
		UTEST_NOT_NULL("Created generator", Generator.Get());

		const TOptional<TDataReadReference<FAudioBuffer>> FanBuffer = Generator->GetOutputReadReference<FAudioBuffer>("Fan");
		UTEST_TRUE("Got the fanned-out buffer", FanBuffer.IsSet());

		const TOptional<TDataReadReference<FAudioBuffer>> LeafABuffer = Generator->GetOutputReadReference<FAudioBuffer>("LeafA");
		UTEST_TRUE("Got a leaf buffer", LeafABuffer.IsSet());

		const int32 FanCount = (*FanBuffer)->GetPredictedConsumers();
		const int32 LeafCount = (*LeafABuffer)->GetPredictedConsumers();

		AddInfo(FString::Printf(TEXT("Fan vertex predicted consumers: %d (feeds LeafA, LeafB and a graph output)"), FanCount));
		AddInfo(FString::Printf(TEXT("Leaf vertex predicted consumers: %d (feeds a graph output only)"), LeafCount));

		UTEST_EQUAL("Fanning out to two more inputs is worth two more consumers", FanCount - LeafCount, 2);

		UTEST_TRUE("The leaf vertex was counted at all", LeafCount > 0);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMetasoundConsumerCountForwardedReferenceTest,
		"Audio.Metasound.ConsumerCounts.ForwardedReferenceIsNotClaimed",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMetasoundConsumerCountForwardedReferenceTest::RunTest(const FString&)
	{
		const FName AudioTypeName = GetMetasoundDataTypeName<FAudioBuffer>();
		const FNodeClassName NoiseClassName { StandardNodes::Namespace, TEXT("Noise"), AudioTypeName };
		const FNodeClassName GainClassName { StandardNodes::Namespace, TEXT("Multiply"), TEXT("Audio by Float") };

		// Claiming only exists on the table path, so without this the assertions below hold for a reason
		// that has nothing to do with what the test is named after.
		const EngineTest::FScopedBufferTableLever Lever(1);
		UTEST_TRUE("au.AudioBuffer.UseTable was found", Lever.IsValid());

		FNodeTestGraphBuilder Builder;

		const Frontend::FNodeHandle NoiseNode = Builder.AddNode(NoiseClassName, 1);
		UTEST_TRUE("Noise node was created", NoiseNode->IsValid());

		const Frontend::FGraphHandle Graph = Builder.GetRootGraph();
		const Frontend::FVariableHandle Variable = Graph->AddVariable(AudioTypeName);
		UTEST_TRUE("Audio variable was created", Variable->IsValid());

		const FGuid VariableID = Variable->GetID();
		const Frontend::FNodeHandle Setter = Graph->FindOrAddVariableMutatorNode(VariableID);
		const Frontend::FNodeHandle GetterA = Graph->AddVariableAccessorNode(VariableID);
		const Frontend::FNodeHandle GetterB = Graph->AddVariableAccessorNode(VariableID);
		UTEST_TRUE("Set and both Get nodes were created", Setter->IsValid() && GetterA->IsValid() && GetterB->IsValid());

		UTEST_TRUE("Noise -> Set", FNodeTestGraphBuilder::ConnectNodes(NoiseNode, "Audio", Setter, "Value"));

		const Frontend::FNodeHandle GainA = Builder.AddNode(GainClassName, 1);
		const Frontend::FNodeHandle GainB = Builder.AddNode(GainClassName, 1);
		UTEST_TRUE("Gain nodes were created", GainA->IsValid() && GainB->IsValid());

		Builder.AddAndConnectDataReferenceInput(GainA, "AdditionalOperands", GetMetasoundDataTypeName<float>(), "GainA");
		Builder.AddAndConnectDataReferenceInput(GainB, "AdditionalOperands", GetMetasoundDataTypeName<float>(), "GainB");

		UTEST_TRUE("Get -> gain A", FNodeTestGraphBuilder::ConnectNodes(GetterA, "Value", GainA, "PrimaryOperand"));
		UTEST_TRUE("Get -> gain B", FNodeTestGraphBuilder::ConnectNodes(GetterB, "Value", GainB, "PrimaryOperand"));

		const Frontend::FNodeHandle OutA = Builder.AddOutput("Half", AudioTypeName);
		const Frontend::FNodeHandle OutB = Builder.AddOutput("Quarter", AudioTypeName);
		UTEST_TRUE("Gain A -> graph out", FNodeTestGraphBuilder::ConnectNodes(GainA, "Out", OutA, "Half"));
		UTEST_TRUE("Gain B -> graph out", FNodeTestGraphBuilder::ConnectNodes(GainB, "Out", OutB, "Quarter"));

		const TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator();
		UTEST_NOT_NULL("Created generator", Generator.Get());

		Generator->SetInputValue<float>("GainA", 0.5f);
		Generator->SetInputValue<float>("GainB", 0.25f);

		// Past the fade, so both gains are at their steady scale.
		FAudioBuffer Interleaved{ Generator->OperatorSettings.GetNumFramesPerBlock() * Generator->GetNumChannels() };
		const TArrayView<float> InterleavedView = Interleaved.GetOrCreateView();
		for (int32 Block = 0; Block < 4; ++Block)
		{
			Generator->OnGenerateAudio(InterleavedView.GetData(), InterleavedView.Num());
		}

		const TOptional<TDataReadReference<FAudioBuffer>> Half = Generator->GetOutputReadReference<FAudioBuffer>("Half");
		const TOptional<TDataReadReference<FAudioBuffer>> Quarter = Generator->GetOutputReadReference<FAudioBuffer>("Quarter");
		UTEST_TRUE("Got both outputs", Half.IsSet() && Quarter.IsSet());

		const TArrayView<const float> HalfView = (*Half)->GetView();
		const TArrayView<const float> QuarterView = (*Quarter)->GetView();
		UTEST_EQUAL("Both gains rendered the same length", HalfView.Num(), QuarterView.Num());
		UTEST_TRUE("The gains rendered something", HalfView.Num() > 0);

		float Peak = 0.0f;
		float WorstDelta = 0.0f;
		for (int32 Frame = 0; Frame < HalfView.Num(); ++Frame)
		{
			Peak = FMath::Max(Peak, FMath::Abs(HalfView[Frame]));
			WorstDelta = FMath::Max(WorstDelta, FMath::Abs(QuarterView[Frame] - 0.5f * HalfView[Frame]));
		}

		AddInfo(FString::Printf(TEXT("%d frames, peak %.6f, worst deviation from half %.9f."),
			HalfView.Num(), Peak, WorstDelta));

		UTEST_TRUE("Both gains read the source, so a quarter is half of a half", WorstDelta <= UE_KINDA_SMALL_NUMBER);
		UTEST_TRUE("The comparison is not silence against silence", Peak > UE_SMALL_NUMBER);

		// Positive proof the lever engaged, so the comparison above cannot pass by having run untabled.
		const Audio::FAudioBufferTable* Table = Generator->GetBufferTable();
		UTEST_NOT_NULL("Generator acquired a buffer table", Table);
		UTEST_TRUE("Rows were materialised, so the gains drew from the table", Table->GetNumRowsMaterialized() > 0);

		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
