// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AbsentInputTestHarness.h"
#include "DSP/FloatArrayMath.h"
#include "MetasoundGenerator.h"
#include "MetasoundStandardNodesNames.h"
#include "NodeTestGraphBuilder.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace Metasound::Test::Nodes::PlateReverb
{
	using namespace AbsentInputs;

	FNodeClassName PlateReverbClass()
	{
		return { StandardNodes::Namespace, TEXT("Plate Reverb"), TEXT("Stereo") };
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FPlateReverbToleratesAbsentSideTest,
		"Audio.Metasound.Nodes.PlateReverb.ToleratesAbsentSide",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FPlateReverbToleratesAbsentSideTest::RunTest(const FString&)
	{
		// Before the generator is built: the lever is read once at graph build.
		const FScopedBufferTableLever Lever(1);
		UTEST_TRUE("au.AudioBuffer.UseTable exists", Lever.IsValid());

		const FName AudioTypeName = GetMetasoundDataTypeName<FAudioBuffer>();

		FNodeTestGraphBuilder Builder;
		const Frontend::FNodeHandle NoiseNode = Builder.AddNode(NoiseClass(), 1);
		UTEST_TRUE("Noise node was created", NoiseNode->IsValid());

		const Frontend::FNodeHandle LeftGain = AddDrivableGain(Builder, "LeftGain");
		UTEST_TRUE("Gain node was created", LeftGain->IsValid());
		UTEST_TRUE("Noise -> gain", FNodeTestGraphBuilder::ConnectNodes(NoiseNode, "Audio", LeftGain, "PrimaryOperand"));

		const Frontend::FNodeHandle Reverb = Builder.AddNode(PlateReverbClass(), 1);
		UTEST_TRUE("Plate reverb node was created", Reverb->IsValid());
		UTEST_TRUE("Gain -> left in", FNodeTestGraphBuilder::ConnectNodes(LeftGain, "Out", Reverb, "In Left"));
		UTEST_TRUE("Noise -> right in", FNodeTestGraphBuilder::ConnectNodes(NoiseNode, "Audio", Reverb, "In Right"));

		const Frontend::FNodeHandle BypassInput = Builder.AddAndConnectDataReferenceInput(
			Reverb, "Bypass", GetMetasoundDataTypeName<bool>(), "ReverbBypass");
		UTEST_TRUE("Bypass input was created", BypassInput->IsValid());

		const Frontend::FNodeHandle LeftOut = Builder.AddOutput("Out Left", AudioTypeName);
		const Frontend::FNodeHandle RightOut = Builder.AddOutput("Out Right", AudioTypeName);
		UTEST_TRUE("Reverb -> left out", FNodeTestGraphBuilder::ConnectNodes(Reverb, "Out Left", LeftOut, "Out Left"));
		UTEST_TRUE("Reverb -> right out", FNodeTestGraphBuilder::ConnectNodes(Reverb, "Out Right", RightOut, "Out Right"));

		// Side data, not a channel: shows the left input really did go absent.
		const Frontend::FNodeHandle AbsentProbe = Builder.AddOutput("Absent", AudioTypeName, false);
		UTEST_TRUE("Gain -> probe", FNodeTestGraphBuilder::ConnectNodes(LeftGain, "Out", AbsentProbe, "Absent"));

		const TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator();
		UTEST_NOT_NULL("Created generator", Generator.Get());

		const int32 NumFramesPerBlock = Generator->OperatorSettings.GetNumFramesPerBlock();

		Generator->SetInputValue<bool>("ReverbBypass", false);
		Generator->SetInputValue<float>("LeftGain", 1.0f);
		RenderBlocks(*Generator, 4);

		const TOptional<TDataReadReference<FAudioBuffer>> Left = Generator->GetOutputReadReference<FAudioBuffer>("Out Left");
		const TOptional<TDataReadReference<FAudioBuffer>> Right = Generator->GetOutputReadReference<FAudioBuffer>("Out Right");
		UTEST_TRUE("Got both outputs", Left.IsSet() && Right.IsSet());

		Generator->SetInputValue<float>("LeftGain", 0.0f);
		RenderBlocks(*Generator, 4);

		const TOptional<TDataReadReference<FAudioBuffer>> Absent = Generator->GetOutputReadReference<FAudioBuffer>("Absent");
		UTEST_TRUE("The left input went absent", Absent.IsSet() && (*Absent)->GetView().IsEmpty());

		UTEST_EQUAL("Left still carries the tail", (*Left)->GetView().Num(), NumFramesPerBlock);
		UTEST_TRUE("Left is still sounding", Audio::ArrayMaxAbsValue((*Left)->GetView()) > UE_SMALL_NUMBER);
		UTEST_EQUAL("Right still carries the tail", (*Right)->GetView().Num(), NumFramesPerBlock);

		Generator->SetInputValue<bool>("ReverbBypass", true);
		RenderBlocks(*Generator, 4);

		AddInfo(FString::Printf(TEXT("Bypassed: left %d frames, right %d, block is %d."),
			(*Left)->GetView().Num(), (*Right)->GetView().Num(), NumFramesPerBlock));

		UTEST_TRUE("Bypassed, an absent side stays absent", (*Left)->GetView().IsEmpty());
		UTEST_EQUAL("Bypassed, the driven side is still a full block", (*Right)->GetView().Num(), NumFramesPerBlock);

		return true;
	}
}
#endif
