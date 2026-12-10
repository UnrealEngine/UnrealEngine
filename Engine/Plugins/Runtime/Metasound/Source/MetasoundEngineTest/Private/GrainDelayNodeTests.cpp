// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AbsentInputTestHarness.h"
#include "MetasoundGenerator.h"
#include "MetasoundStandardNodesNames.h"
#include "MetasoundTrigger.h"
#include "NodeTestGraphBuilder.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace Metasound::Test::Nodes::GrainDelay
{
	using namespace AbsentInputs;

	// Short enough that a grain spawned four blocks in reaches back into audio the test has already rendered.
	constexpr float GrainDelayMsec = 10.0f;

	constexpr int32 NumPrimingBlocks = 4;
	constexpr int32 NumSoundingBlocks = 4;
	constexpr int32 NumAbsentBlocks = 8;

	TArray<float> RenderUnderLever(FAutomationTestBase& InTest, int32 InLeverValue)
	{
		const FScopedBufferTableLever Lever(InLeverValue);
		if (!Lever.IsValid())
		{
			InTest.AddError(TEXT("au.AudioBuffer.UseTable does not exist."));
			return {};
		}

		FNodeTestGraphBuilder Builder;
		const Frontend::FNodeHandle NoiseNode = Builder.AddNode(NoiseClass(), 1);
		const Frontend::FNodeHandle DrivingGain = AddDrivableGain(Builder, "DriveGain");
		if (!NoiseNode->IsValid() || !DrivingGain->IsValid()
			|| !FNodeTestGraphBuilder::ConnectNodes(NoiseNode, "Audio", DrivingGain, "PrimaryOperand"))
		{
			InTest.AddError(TEXT("Could not build the noise -> gain source."));
			return {};
		}

		// An unseeded noise seeds from the clock, so the two lever runs would render different input.
		if (!Builder.AddAndConnectDataReferenceInput(NoiseNode, "Seed", GetMetasoundDataTypeName<int32>(), "NoiseSeed")->IsValid())
		{
			InTest.AddError(TEXT("Could not expose the noise seed."));
			return {};
		}

		const Frontend::FNodeHandle GrainDelayNode = Builder.AddNode(GrainDelayClass(), 1);
		if (!GrainDelayNode->IsValid()
			|| !FNodeTestGraphBuilder::ConnectNodes(DrivingGain, "Out", GrainDelayNode, "In Audio"))
		{
			InTest.AddError(TEXT("Could not connect the gain to the grain delay."));
			return {};
		}

		if (!Builder.AddAndConnectDataReferenceInput(GrainDelayNode, "Grain Spawn", GetMetasoundDataTypeName<FTrigger>(), "Spawn")->IsValid()
			|| !Builder.AddAndConnectDataReferenceInput(GrainDelayNode, "Grain Delay", GetMetasoundDataTypeName<float>(), "DelayMsec")->IsValid())
		{
			InTest.AddError(TEXT("Could not expose the grain spawn and delay inputs."));
			return {};
		}

		const Frontend::FNodeHandle GraphOut = Builder.AddOutput("Out Audio", GetMetasoundDataTypeName<FAudioBuffer>());
		const Frontend::FNodeHandle AbsentProbe = Builder.AddOutput("Absent", GetMetasoundDataTypeName<FAudioBuffer>(), false);
		if (!FNodeTestGraphBuilder::ConnectNodes(GrainDelayNode, "Out Audio", GraphOut, "Out Audio")
			|| !FNodeTestGraphBuilder::ConnectNodes(DrivingGain, "Out", AbsentProbe, "Absent"))
		{
			InTest.AddError(TEXT("Could not connect the grain delay to the graph output."));
			return {};
		}

		const TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator();
		if (!Generator.IsValid())
		{
			InTest.AddError(TEXT("Could not build the generator."));
			return {};
		}

		Generator->SetInputValue<int32>("NoiseSeed", NoiseSeedValue);
		Generator->SetInputValue<float>("DelayMsec", GrainDelayMsec);
		Generator->SetInputValue<float>("DriveGain", 1.0f);

		// Fill the delay line before the grain reaches back into it.
		TArray<float> Rendered = RenderAndCapture(*Generator, NumPrimingBlocks);

		const TOptional<FTriggerWriteRef> Spawn = Generator->GetInputWriteReference<FTrigger>("Spawn");
		if (!Spawn.IsSet())
		{
			InTest.AddError(TEXT("Could not find the spawn trigger."));
			return {};
		}

		(*Spawn)->TriggerFrame(0);
		Rendered.Append(RenderAndCapture(*Generator, NumSoundingBlocks));

		Generator->SetInputValue<float>("DriveGain", 0.0f);
		Rendered.Append(RenderAndCapture(*Generator, NumAbsentBlocks));

		// Otherwise both runs take the same legacy path and the comparison proves nothing.
		if (InLeverValue != 0)
		{
			const TOptional<TDataReadReference<FAudioBuffer>> Absent = Generator->GetOutputReadReference<FAudioBuffer>("Absent");
			if (Generator->GetBufferTable() == nullptr || !Absent.IsSet() || !(*Absent)->GetView().IsEmpty())
			{
				InTest.AddError(TEXT("The table run never left the grain delay's input absent."));
				return {};
			}
		}

		return Rendered;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FGrainDelayCarriesItsTailTest,
		"Audio.Metasound.Nodes.GrainDelay.CarriesItsTail",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FGrainDelayCarriesItsTailTest::RunTest(const FString&)
	{
		const TArray<float> WithTable = RenderUnderLever(*this, 1);
		const TArray<float> WithoutTable = RenderUnderLever(*this, 0);

		UTEST_FALSE("Rendered something", WithTable.IsEmpty());
		UTEST_EQUAL("Both runs rendered the same length", WithTable.Num(), WithoutTable.Num());

		// From the second block after the drive stops: the first still carries the gain's fade, so is not absent.
		const int32 NumSamplesPerBlock = WithTable.Num() / (NumPrimingBlocks + NumSoundingBlocks + NumAbsentBlocks);
		const int32 FirstAbsentSample = NumSamplesPerBlock * (NumPrimingBlocks + NumSoundingBlocks + 1);

		float AbsentPeak = 0.0f;
		float WorstDelta = 0.0f;
		for (int32 Index = 0; Index < WithTable.Num(); ++Index)
		{
			if (Index >= FirstAbsentSample)
			{
				AbsentPeak = FMath::Max(AbsentPeak, FMath::Abs(WithoutTable[Index]));
			}

			const float Delta = FMath::Abs(WithTable[Index] - WithoutTable[Index]);
			if (FMath::IsNaN(Delta) || Delta > WorstDelta)
			{
				WorstDelta = Delta;
			}
		}

		AddInfo(FString::Printf(TEXT("%d samples, peak %.6f after the input went absent, worst delta %.9f."),
			WithTable.Num(), AbsentPeak, WorstDelta));

		UTEST_TRUE("The table renders what the old world renders", WorstDelta <= UE_SMALL_NUMBER);
		UTEST_TRUE("The grain was still sounding after the input went absent", AbsentPeak > UE_SMALL_NUMBER);

		return true;
	}
}
#endif
