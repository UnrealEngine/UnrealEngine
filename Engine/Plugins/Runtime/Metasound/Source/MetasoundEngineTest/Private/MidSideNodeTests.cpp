// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AbsentInputTestHarness.h"
#include "MetasoundGenerator.h"
#include "MetasoundStandardNodesNames.h"
#include "NodeTestGraphBuilder.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace Metasound::Test::Nodes::MidSide
{
	using namespace AbsentInputs;

	// The registered names are swapped: "Mid-Side Encode" is the decoder, so this covers decode only.
	FNodeClassName MidSideEncodeClass()
	{
		return { StandardNodes::Namespace, TEXT("Mid-Side Encode"), StandardNodes::AudioVariant };
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidSideEncodeToleratesAbsentMidTest,
		"Audio.Metasound.Nodes.MidSideEncode.ToleratesAbsentMid",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMidSideEncodeToleratesAbsentMidTest::RunTest(const FString&)
	{
		// Before the generator is built: the lever is read once at graph build.
		const FScopedBufferTableLever Lever(1);
		UTEST_TRUE("au.AudioBuffer.UseTable exists", Lever.IsValid());

		const FName AudioTypeName = GetMetasoundDataTypeName<FAudioBuffer>();

		FNodeTestGraphBuilder Builder;
		const Frontend::FNodeHandle NoiseNode = Builder.AddNode(NoiseClass(), 1);
		UTEST_TRUE("Noise node was created", NoiseNode->IsValid());

		const Frontend::FNodeHandle MidGain = AddDrivableGain(Builder, "MidGain");
		UTEST_TRUE("Gain node was created", MidGain->IsValid());
		UTEST_TRUE("Noise -> gain", FNodeTestGraphBuilder::ConnectNodes(NoiseNode, "Audio", MidGain, "PrimaryOperand"));

		const Frontend::FNodeHandle MidSide = Builder.AddNode(MidSideEncodeClass(), 1);
		UTEST_TRUE("Mid-side node was created", MidSide->IsValid());
		UTEST_TRUE("Gain -> mid", FNodeTestGraphBuilder::ConnectNodes(MidGain, "Out", MidSide, "In Mid"));
		UTEST_TRUE("Noise -> side", FNodeTestGraphBuilder::ConnectNodes(NoiseNode, "Audio", MidSide, "In Side"));

		const Frontend::FNodeHandle LeftOut = Builder.AddOutput("Out Left", AudioTypeName);
		const Frontend::FNodeHandle RightOut = Builder.AddOutput("Out Right", AudioTypeName);
		UTEST_TRUE("Mid-side -> left out", FNodeTestGraphBuilder::ConnectNodes(MidSide, "Out Left", LeftOut, "Out Left"));
		UTEST_TRUE("Mid-side -> right out", FNodeTestGraphBuilder::ConnectNodes(MidSide, "Out Right", RightOut, "Out Right"));

		const Frontend::FNodeHandle MidProbe = Builder.AddOutput("Mid", AudioTypeName, false);
		UTEST_TRUE("Gain -> mid probe", FNodeTestGraphBuilder::ConnectNodes(MidGain, "Out", MidProbe, "Mid"));

		const TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator();
		UTEST_NOT_NULL("Created generator", Generator.Get());

		const int32 NumFramesPerBlock = Generator->OperatorSettings.GetNumFramesPerBlock();

		Generator->SetInputValue<float>("MidGain", 1.0f);
		RenderBlocks(*Generator, 4);

		const TOptional<TDataReadReference<FAudioBuffer>> Left = Generator->GetOutputReadReference<FAudioBuffer>("Out Left");
		const TOptional<TDataReadReference<FAudioBuffer>> Right = Generator->GetOutputReadReference<FAudioBuffer>("Out Right");
		const TOptional<TDataReadReference<FAudioBuffer>> Mid = Generator->GetOutputReadReference<FAudioBuffer>("Mid");
		UTEST_TRUE("Got all three outputs", Left.IsSet() && Right.IsSet() && Mid.IsSet());

		UTEST_FALSE("The mid operand drives audio to begin with", (*Mid)->GetView().IsEmpty());

		Generator->SetInputValue<float>("MidGain", 0.0f);
		RenderBlocks(*Generator, 4);

		AddInfo(FString::Printf(TEXT("Mid %d frames, left %d, right %d, block is %d."),
			(*Mid)->GetView().Num(), (*Left)->GetView().Num(), (*Right)->GetView().Num(), NumFramesPerBlock));

		UTEST_TRUE("The mid operand went absent", (*Mid)->GetView().IsEmpty());
		UTEST_EQUAL("Left is still a full block", (*Left)->GetView().Num(), NumFramesPerBlock);
		UTEST_EQUAL("Right is still a full block", (*Right)->GetView().Num(), NumFramesPerBlock);

		return true;
	}
}
#endif
