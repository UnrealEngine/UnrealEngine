// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AbsentInputTestHarness.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundGenerator.h"
#include "MetasoundPrimitives.h"
#include "MetasoundStandardNodesNames.h"
#include "NodeTestGraphBuilder.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace Metasound::Test::AbsentInputs
{
	constexpr float PinnedNodeSeed = 0.25f;
	constexpr int32 NumDrivenBlocks = 4;
	constexpr int32 NumAbsentBlocks = 8;

	FNodeClassName PerlinNoiseAudioClass()
	{
		return { StandardNodes::Namespace, TEXT("Perlin Noise (audio)"), StandardNodes::AudioVariant };
	}

	FNodeClassName SuperOscillatorMonoClass()
	{
		return { StandardNodes::Namespace, TEXT("SuperOscillatorMono"), StandardNodes::AudioVariant };
	}

	FNodeClassName SineOscillatorClass()
	{
		return { StandardNodes::Namespace, TEXT("Sine"), StandardNodes::AudioVariant };
	}

	FNodeClassName SquareOscillatorClass()
	{
		return { StandardNodes::Namespace, TEXT("Square"), StandardNodes::AudioVariant };
	}

	FNodeClassName DynamicFilterClass()
	{
		return { StandardNodes::Namespace, TEXT("DynamicFilter"), StandardNodes::AudioVariant };
	}

	FNodeClassName SwitchAndRampClass()
	{
		return { StandardNodes::Namespace, TEXT("SwitchAndRamp"), TEXT("") };
	}

	FNodeClassName AbsAudioClass()
	{
		return { TEXT("AbsoluteValue"), TEXT("Abs"), GetMetasoundDataTypeName<FAudioBuffer>() };
	}

	FNodeClassName CrossfadeAudioClass()
	{
		return { TEXT("Crossfade"), TEXT("Trigger Route (Audio, 2)"), GetMetasoundDataTypeName<FAudioBuffer>() };
	}

	FNodeClassName PlateReverbStereoClass()
	{
		return { StandardNodes::Namespace, TEXT("Plate Reverb"), TEXT("Stereo") };
	}

	FNodeClassName MinAudioClass()
	{
		return { TEXT("Min"), TEXT("Min"), GetMetasoundDataTypeName<FAudioBuffer>() };
	}

	FNodeClassName MaxAudioClass()
	{
		return { TEXT("Max"), TEXT("Max"), GetMetasoundDataTypeName<FAudioBuffer>() };
	}

	FNodeClassName BandSplitterMonoClass()
	{
		return { TEXT("BandSplitter"), TEXT("Band Splitter (Mono, 2)"), NAME_None };
	}

	struct FAbsentInputCase
	{
		FString Name;
		FNodeClassName NodeClass;

		FName AbsentInput;

		FName Output;

		FName DrivenInput = NAME_None;

		FName SeedInput = NAME_None;

		bool bRendersWithoutATrigger = true;

		// False for a node with no tail, whose truly absent blocks are silent in both runs.
		bool bSoundsWhileAbsent = true;

		// False for a node whose output is absent too while its input is.
		bool bWritesWhileAbsent = true;
	};

	const TArray<FAbsentInputCase>& AbsentInputCases()
	{
		static const TArray<FAbsentInputCase> Cases
		{
			{ TEXT("GrainDelay"),             GrainDelayClass(),          "In Audio",   "Out Audio", NAME_None, NAME_None, false },
			{ TEXT("PerlinNoise"),            PerlinNoiseAudioClass(),    "X",          "Output",    NAME_None, "Seed" },
			{ TEXT("SuperOscillatorFM"),      SuperOscillatorMonoClass(), "Modulation", "Audio" },
			{ TEXT("SineOscillatorFM"),       SineOscillatorClass(),      "Modulation", "Audio" },
			{ TEXT("SquareOscillatorFM"),     SquareOscillatorClass(),    "Modulation", "Audio" },
			{ TEXT("DynamicFilterSidechain"), DynamicFilterClass(),       "Sidechain",  "Audio", "Audio" },
			{ TEXT("SwitchAndRamp"),          SwitchAndRampClass(),       "In Audio",   "Out Audio", NAME_None, NAME_None, true, false, false },
			// In Right is never connected. Skipping the absent dry path must not change the tail.
			{ TEXT("PlateReverb"),            PlateReverbStereoClass(),   "In Left",    "Out Left" },
			// B is never connected, so once A goes absent both operands are.
			{ TEXT("MinBothAbsent"),          MinAudioClass(),            "A",          "Value",     NAME_None, NAME_None, true, false, false },
			{ TEXT("MaxBothAbsent"),          MaxAudioClass(),            "A",          "Value",     NAME_None, NAME_None, true, false, false },
			{ TEXT("Abs"),                    AbsAudioClass(),            "Input",      "Value",     NAME_None, NAME_None, true, false, false },
			{ TEXT("Crossfade"),              CrossfadeAudioClass(),      "In 0",       "Out",       NAME_None, NAME_None, true, false, false },
			{ TEXT("BandSplitter"),           BandSplitterMonoClass(),    "In",         "Band 0 Out", NAME_None, NAME_None, true, false },
		};

		return Cases;
	}

	struct FAbsentInputRun
	{
		TUniquePtr<FMetasoundGenerator> Generator;
		TOptional<TDataReadReference<FAudioBuffer>> Output;
		TOptional<TDataReadReference<FAudioBuffer>> AbsentInput;
	};

	TUniquePtr<FMetasoundGenerator> BuildAbsentInputGraph(FAutomationTestBase& InTest, const FAbsentInputCase& InCase)
	{
		const FName AudioTypeName = GetMetasoundDataTypeName<FAudioBuffer>();

		FNodeTestGraphBuilder Builder;

		const Frontend::FNodeHandle NoiseNode = Builder.AddNode(NoiseClass(), 1);
		const Frontend::FNodeHandle DrivingGain = AddDrivableGain(Builder, "DriveGain");
		if (!NoiseNode->IsValid() || !DrivingGain->IsValid()
			|| !FNodeTestGraphBuilder::ConnectNodes(NoiseNode, "Audio", DrivingGain, "PrimaryOperand"))
		{
			InTest.AddError(TEXT("Could not build the noise -> gain source."));
			return {};
		}

		if (!Builder.AddAndConnectDataReferenceInput(NoiseNode, "Seed", GetMetasoundDataTypeName<int32>(), "NoiseSeed")->IsValid())
		{
			InTest.AddError(TEXT("Could not expose the noise seed."));
			return {};
		}

		const Frontend::FNodeHandle NodeUnderTest = Builder.AddNode(InCase.NodeClass, 1);
		if (!NodeUnderTest->IsValid()
			|| !FNodeTestGraphBuilder::ConnectNodes(DrivingGain, "Out", NodeUnderTest, InCase.AbsentInput))
		{
			InTest.AddError(FString::Printf(TEXT("Could not connect the gain to %s."), *InCase.AbsentInput.ToString()));
			return {};
		}

		if (!InCase.DrivenInput.IsNone()
			&& !FNodeTestGraphBuilder::ConnectNodes(NoiseNode, "Audio", NodeUnderTest, InCase.DrivenInput))
		{
			InTest.AddError(FString::Printf(TEXT("Could not connect the noise to %s."), *InCase.DrivenInput.ToString()));
			return {};
		}

		if (!InCase.SeedInput.IsNone())
		{
			const Frontend::FNodeHandle SeedNode = Builder.AddConstructorInput<float>(InCase.SeedInput, PinnedNodeSeed);
			if (!FNodeTestGraphBuilder::ConnectNodes(SeedNode, InCase.SeedInput, NodeUnderTest, InCase.SeedInput))
			{
				InTest.AddError(FString::Printf(TEXT("Could not pin %s."), *InCase.SeedInput.ToString()));
				return {};
			}
		}

		const Frontend::FNodeHandle GraphOut = Builder.AddOutput(InCase.Output, AudioTypeName);

		// Side data, not a channel: the test reads this to show the input really did go absent.
		const Frontend::FNodeHandle AbsentProbe = Builder.AddOutput("Absent", AudioTypeName, false);
		if (!FNodeTestGraphBuilder::ConnectNodes(NodeUnderTest, InCase.Output, GraphOut, InCase.Output)
			|| !FNodeTestGraphBuilder::ConnectNodes(DrivingGain, "Out", AbsentProbe, "Absent"))
		{
			InTest.AddError(TEXT("Could not connect the graph outputs."));
			return {};
		}

		return Builder.BuildGenerator();
	}

	FAbsentInputRun RunWithAbsentInput(FAutomationTestBase& InTest, const FAbsentInputCase& InCase)
	{
		FAbsentInputRun Run;
		Run.Generator = BuildAbsentInputGraph(InTest, InCase);
		if (!Run.Generator.IsValid())
		{
			InTest.AddError(TEXT("Could not build the generator."));
			return Run;
		}

		Run.Generator->SetInputValue<int32>("NoiseSeed", NoiseSeedValue);
		Run.Generator->SetInputValue<float>("DriveGain", 1.0f);
		RenderBlocks(*Run.Generator, NumDrivenBlocks);

		Run.Output = Run.Generator->GetOutputReadReference<FAudioBuffer>(InCase.Output);
		Run.AbsentInput = Run.Generator->GetOutputReadReference<FAudioBuffer>("Absent");

		// More than one block of it, because the first only fades to zero and still writes.
		Run.Generator->SetInputValue<float>("DriveGain", 0.0f);
		RenderBlocks(*Run.Generator, 4);

		return Run;
	}

	TArray<float> RenderCaseUnderLever(FAutomationTestBase& InTest, const FAbsentInputCase& InCase, int32 InLeverValue)
	{
		const FScopedBufferTableLever Lever(InLeverValue);
		if (!Lever.IsValid())
		{
			InTest.AddError(TEXT("au.AudioBuffer.UseTable does not exist."));
			return {};
		}

		const TUniquePtr<FMetasoundGenerator> Generator = BuildAbsentInputGraph(InTest, InCase);
		if (!Generator.IsValid())
		{
			InTest.AddError(TEXT("Could not build the generator."));
			return {};
		}

		Generator->SetInputValue<int32>("NoiseSeed", NoiseSeedValue);
		Generator->SetInputValue<float>("DriveGain", 1.0f);
		TArray<float> Rendered = RenderAndCapture(*Generator, NumDrivenBlocks);

		Generator->SetInputValue<float>("DriveGain", 0.0f);
		Rendered.Append(RenderAndCapture(*Generator, NumAbsentBlocks));

		return Rendered;
	}

	IMPLEMENT_COMPLEX_AUTOMATION_TEST(
		FAbsentInputsStatefulNodesTest,
		"Audio.Metasound.AbsentInputs.StatefulNodesKeepRunning",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	void FAbsentInputsStatefulNodesTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
	{
		for (const FAbsentInputCase& Case : AbsentInputCases())
		{
			OutBeautifiedNames.Add(Case.Name);
			OutTestCommands.Add(Case.Name);
		}
	}

	bool FAbsentInputsStatefulNodesTest::RunTest(const FString& InParameters)
	{
		// Before the generator is built: the lever is read once at graph build.
		const FScopedBufferTableLever Lever(1);
		UTEST_TRUE("au.AudioBuffer.UseTable exists", Lever.IsValid());

		const FAbsentInputCase* Case = AbsentInputCases().FindByPredicate(
			[&InParameters](const FAbsentInputCase& InCase) { return InCase.Name == InParameters; });
		UTEST_NOT_NULL("Found the case", Case);

		FAbsentInputRun Run = RunWithAbsentInput(*this, *Case);
		UTEST_NOT_NULL("Created generator", Run.Generator.Get());
		UTEST_TRUE("Got the output and the probe", Run.Output.IsSet() && Run.AbsentInput.IsSet());

		AddInfo(FString::Printf(TEXT("%s: input %d frames, output %d."),
			*Case->Name, (*Run.AbsentInput)->GetView().Num(), (*Run.Output)->GetView().Num()));

		UTEST_TRUE("The input went absent", (*Run.AbsentInput)->GetView().IsEmpty());
		if (Case->bWritesWhileAbsent)
		{
			UTEST_EQUAL("The node kept writing a full block",
				(*Run.Output)->GetView().Num(), Run.Generator->OperatorSettings.GetNumFramesPerBlock());
		}
		else
		{
			UTEST_TRUE("The output went absent with its input", (*Run.Output)->GetView().IsEmpty());
		}

		return true;
	}

	IMPLEMENT_COMPLEX_AUTOMATION_TEST(
		FAbsentInputsMatchTheOldWorldTest,
		"Audio.Metasound.AbsentInputs.SilenceRendersLikeTheOldWorld",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	void FAbsentInputsMatchTheOldWorldTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
	{
		for (const FAbsentInputCase& Case : AbsentInputCases())
		{
			OutBeautifiedNames.Add(Case.Name);
			OutTestCommands.Add(Case.Name);
		}
	}

	bool FAbsentInputsMatchTheOldWorldTest::RunTest(const FString& InParameters)
	{
		const FAbsentInputCase* Case = AbsentInputCases().FindByPredicate(
			[&InParameters](const FAbsentInputCase& InCase) { return InCase.Name == InParameters; });
		UTEST_NOT_NULL("Found the case", Case);

		if (!Case->bRendersWithoutATrigger)
		{
			AddInfo(FString::Printf(
				TEXT("%s renders silence until something triggers it, so comparing samples here would prove ")
				TEXT("nothing. Audio.Metasound.Nodes.GrainDelay.CarriesItsTail is the comparison that ")
				TEXT("covers it."), *Case->Name));
			return true;
		}

		const TArray<float> WithTable = RenderCaseUnderLever(*this, *Case, 1);
		const TArray<float> WithoutTable = RenderCaseUnderLever(*this, *Case, 0);

		UTEST_FALSE("Rendered something", WithTable.IsEmpty());
		UTEST_EQUAL("Both runs rendered the same length", WithTable.Num(), WithoutTable.Num());

		// From the second block after the drive stops: the first still carries the gain's fade, so is not absent.
		const int32 FirstAbsentSample = WithTable.Num() * (NumDrivenBlocks + 1) / (NumDrivenBlocks + NumAbsentBlocks);
		float AbsentPeak = 0.0f;
		float WorstDelta = 0.0f;
		int32 WorstIndex = INDEX_NONE;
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
				WorstIndex = Index;
			}
		}

		AddInfo(FString::Printf(TEXT("%s: %d samples, absent peak %.6f, worst delta %.9f at sample %d."),
			*Case->Name, WithTable.Num(), AbsentPeak, WorstDelta, WorstIndex));

		UTEST_TRUE("The table renders what the old world renders", WorstDelta <= UE_SMALL_NUMBER);
		if (Case->bSoundsWhileAbsent)
		{
			UTEST_TRUE("The comparison is not silence against silence", AbsentPeak > UE_SMALL_NUMBER);
		}

		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
