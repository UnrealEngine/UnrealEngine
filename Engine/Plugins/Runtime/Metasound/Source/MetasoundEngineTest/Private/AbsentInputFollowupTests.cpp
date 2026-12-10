// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AbsentInputTestHarness.h"
#include "CatNodeTestHelpers.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundGenerator.h"
#include "MetasoundPrimitives.h"
#include "MetasoundStandardNodesNames.h"
#include "MetasoundTime.h"
#include "MetasoundTrigger.h"
#include "NodeTestGraphBuilder.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace Metasound::Test::AbsentInputs::Followup
{
	constexpr int32 NumDrivenBlocks = 4;
	constexpr int32 NumAbsentBlocks = 8;
	constexpr float PinnedSeed = 0.25f;

	const FNodeClassName SwitchAndRamp { StandardNodes::Namespace, TEXT("SwitchAndRamp"), TEXT("") };
	const FNodeClassName FloatToAudio { StandardNodes::Namespace, TEXT("ConversionFloatToAudio"), TEXT("") };
	const FNodeClassName ConfigurablePerlin { TEXT("UE"), TEXT("Perlin Noise"), NAME_None };

	float PeakFrom(const TArray<float>& InSamples, const int32 InFirst)
	{
		float Peak = 0.0f;
		for (int32 Index = InFirst; Index < InSamples.Num(); ++Index)
		{
			Peak = FMath::Max(Peak, FMath::Abs(InSamples[Index]));
		}
		return Peak;
	}

	bool SameSamples(FAutomationTestBase& InTest, const TArray<float>& InA, const TArray<float>& InB, const FString& InWhat)
	{
		if (InA.IsEmpty() || InA.Num() != InB.Num())
		{
			InTest.AddError(FString::Printf(TEXT("%s: rendered %d and %d samples."), *InWhat, InA.Num(), InB.Num()));
			return false;
		}

		float WorstDelta = 0.0f;
		int32 WorstIndex = INDEX_NONE;
		for (int32 Index = 0; Index < InA.Num(); ++Index)
		{
			const float Delta = FMath::Abs(InA[Index] - InB[Index]);
			if (FMath::IsNaN(Delta) || Delta > WorstDelta)
			{
				WorstDelta = Delta;
				WorstIndex = Index;
			}
		}
		InTest.AddInfo(FString::Printf(TEXT("%s: %d samples, worst delta %.9f at %d."), *InWhat, InA.Num(), WorstDelta, WorstIndex));
		return WorstDelta <= UE_SMALL_NUMBER;
	}

	// Noise into a driven gain: every graph here cuts the gain to make its node's input absent.
	Frontend::FNodeHandle AddDrivenNoise(FAutomationTestBase& InTest, FNodeTestGraphBuilder& InBuilder)
	{
		const Frontend::FNodeHandle Noise = InBuilder.AddNode(NoiseClass(), 1);
		const Frontend::FNodeHandle Gain = AddDrivableGain(InBuilder, "DriveGain");
		if (!Noise->IsValid() || !Gain->IsValid()
			|| !FNodeTestGraphBuilder::ConnectNodes(Noise, "Audio", Gain, "PrimaryOperand")
			|| !InBuilder.AddAndConnectDataReferenceInput(Noise, "Seed", GetMetasoundDataTypeName<int32>(), "NoiseSeed")->IsValid())
		{
			InTest.AddError(TEXT("Could not build the noise -> gain source."));
			return Frontend::INodeController::GetInvalidHandle();
		}
		return Gain;
	}

	// Driven for a few blocks, then cut: the first cut block still fades, the rest are absent.
	TArray<float> RenderDrivenThenCut(FMetasoundGenerator& InGenerator, TFunctionRef<void()> InOnCut)
	{
		InGenerator.SetInputValue<int32>("NoiseSeed", NoiseSeedValue);
		InGenerator.SetInputValue<float>("DriveGain", 1.0f);
		TArray<float> Rendered = RenderAndCapture(InGenerator, NumDrivenBlocks);

		InGenerator.SetInputValue<float>("DriveGain", 0.0f);
		InOnCut();
		Rendered.Append(RenderAndCapture(InGenerator, NumAbsentBlocks));
		return Rendered;
	}

	bool IsProbeAbsent(FMetasoundGenerator& InGenerator, const FName InProbe)
	{
		const TOptional<TDataReadReference<FAudioBuffer>> Buffer = InGenerator.GetOutputReadReference<FAudioBuffer>(InProbe);
		return Buffer.IsSet() && (*Buffer)->IsAbsent();
	}

	// The second cut block onwards; the first still carries the gain's fade.
	int32 FirstAbsentSample(const TArray<float>& InRendered)
	{
		return InRendered.Num() * (NumDrivenBlocks + 1) / (NumDrivenBlocks + NumAbsentBlocks);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FSwitchAndRampRampSpansAbsentBlocksTest,
		"Audio.Metasound.AbsentInputs.SwitchAndRampRampSpansAbsentBlocks",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSwitchAndRampRampSpansAbsentBlocksTest::RunTest(const FString&)
	{
		// The ramp starts on the cut, from the last driven sample, and runs longer than the absent blocks.
		auto Render = [this](const int32 InLever, bool& bOutInputAbsent) -> TArray<float>
		{
			const FScopedBufferTableLever Lever(InLever);
			if (!Lever.IsValid())
			{
				AddError(TEXT("au.AudioBuffer.UseTable does not exist."));
				return {};
			}

			FNodeTestGraphBuilder Builder;
			const Frontend::FNodeHandle Gain = AddDrivenNoise(*this, Builder);
			const Frontend::FNodeHandle Ramp = Builder.AddNode(SwitchAndRamp, 1);
			if (!Gain->IsValid() || !Ramp->IsValid()
				|| !FNodeTestGraphBuilder::ConnectNodes(Gain, "Out", Ramp, "In Audio")
				|| !Builder.AddAndConnectDataReferenceInput(Ramp, "Trigger", GetMetasoundDataTypeName<FTrigger>(), "Ramp")->IsValid()
				|| !Builder.AddAndConnectDataReferenceInput(Ramp, "Smooth Time", GetMetasoundDataTypeName<FTime>(), "SmoothTime")->IsValid())
			{
				AddError(TEXT("Could not build noise -> gain -> SwitchAndRamp."));
				return {};
			}
			const Frontend::FNodeHandle Out = Builder.AddOutput("Out Audio", GetMetasoundDataTypeName<FAudioBuffer>());
			const Frontend::FNodeHandle Probe = Builder.AddOutput("Absent", GetMetasoundDataTypeName<FAudioBuffer>(), false);
			if (!FNodeTestGraphBuilder::ConnectNodes(Ramp, "Out Audio", Out, "Out Audio")
				|| !FNodeTestGraphBuilder::ConnectNodes(Gain, "Out", Probe, "Absent"))
			{
				AddError(TEXT("Could not connect the graph outputs."));
				return {};
			}

			const TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator();
			if (!Generator.IsValid())
			{
				AddError(TEXT("Could not build the generator."));
				return {};
			}
			Generator->SetInputValue<FTime>("SmoothTime", FTime(1.0f));
			const TOptional<FTriggerWriteRef> Trigger = Generator->GetInputWriteReference<FTrigger>("Ramp");
			if (!Trigger.IsSet())
			{
				AddError(TEXT("Could not find the ramp trigger."));
				return {};
			}

			TArray<float> Rendered = RenderDrivenThenCut(*Generator, [&Trigger]() { (*Trigger)->TriggerFrame(0); });
			bOutInputAbsent = IsProbeAbsent(*Generator, "Absent");
			return Rendered;
		};

		bool bInputAbsentWithTable = false;
		bool bInputAbsentWithoutTable = false;
		const TArray<float> WithTable = Render(1, bInputAbsentWithTable);
		const TArray<float> WithoutTable = Render(0, bInputAbsentWithoutTable);

		UTEST_TRUE("The input went absent", bInputAbsentWithTable);
		UTEST_TRUE("The ramp still sounds while its input is absent", PeakFrom(WithoutTable, FirstAbsentSample(WithoutTable)) > 1.0e-4f);
		UTEST_TRUE("The table renders the ramp the old world renders", SameSamples(*this, WithTable, WithoutTable, TEXT("SwitchAndRamp")));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FConfigurablePerlinAbsentXTest,
		"Audio.Metasound.AbsentInputs.ConfigurablePerlinAbsentXRendersLikeTheOldWorld",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FConfigurablePerlinAbsentXTest::RunTest(const FString&)
	{
		if (!Frontend::INodeClassRegistry::Get()->IsNodeRegistered(Frontend::FNodeClassRegistryKey(EMetasoundFrontendClassType::External, ConfigurablePerlin, 1, 0)))
		{
			AddInfo(TEXT("The configurable Perlin Noise is not registered, so MetasoundExperimental is off."));
			return true;
		}

		auto Render = [this](const int32 InLever, bool& bOutInputAbsent) -> TArray<float>
		{
			const FScopedBufferTableLever Lever(InLever);
			if (!Lever.IsValid())
			{
				AddError(TEXT("au.AudioBuffer.UseTable does not exist."));
				return {};
			}

			FNodeTestGraphBuilder Builder;
			const Frontend::FNodeHandle Gain = AddDrivenNoise(*this, Builder);
			const Frontend::FNodeHandle Perlin = Builder.AddNode(ConfigurablePerlin, 1);
			const bool bConfigured = Perlin->IsValid() && CatNodeTest::ConfigureNode(*this, Perlin, [](const UScriptStruct& InStruct, void* InMemory)
				{
					if (!InStruct.IsChildOf(FMetaSoundDynamicInterfaceNodeConfiguration::StaticStruct()))
					{
						return false;
					}
					static_cast<FMetaSoundDynamicInterfaceNodeConfiguration*>(InMemory)->VariantSelections = { { TEXT("Type"), GetMetasoundDataTypeName<FAudioBuffer>() } };
					return true;
				});
			if (!Gain->IsValid() || !bConfigured
				|| !FNodeTestGraphBuilder::ConnectNodes(Gain, "Out", Perlin, "X")
				|| !FNodeTestGraphBuilder::ConnectNodes(Builder.AddConstructorInput<float>("Seed", PinnedSeed), "Seed", Perlin, "Seed"))
			{
				AddError(TEXT("Could not build noise -> gain -> configurable Perlin (audio)."));
				return {};
			}
			const Frontend::FNodeHandle Out = Builder.AddOutput("Output", GetMetasoundDataTypeName<FAudioBuffer>());
			const Frontend::FNodeHandle Probe = Builder.AddOutput("Absent", GetMetasoundDataTypeName<FAudioBuffer>(), false);
			if (!FNodeTestGraphBuilder::ConnectNodes(Perlin, "Output", Out, "Output")
				|| !FNodeTestGraphBuilder::ConnectNodes(Gain, "Out", Probe, "Absent"))
			{
				AddError(TEXT("Could not connect the graph outputs."));
				return {};
			}

			const TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator();
			if (!Generator.IsValid())
			{
				AddError(TEXT("Could not build the generator."));
				return {};
			}
			TArray<float> Rendered = RenderDrivenThenCut(*Generator, []() {});
			bOutInputAbsent = IsProbeAbsent(*Generator, "Absent");
			return Rendered;
		};

		bool bInputAbsentWithTable = false;
		bool bInputAbsentWithoutTable = false;
		const TArray<float> WithTable = Render(1, bInputAbsentWithTable);
		const TArray<float> WithoutTable = Render(0, bInputAbsentWithoutTable);

		UTEST_TRUE("The input went absent", bInputAbsentWithTable);
		UTEST_TRUE("The comparison is not silence against silence", PeakFrom(WithoutTable, FirstAbsentSample(WithoutTable)) > UE_SMALL_NUMBER);
		UTEST_TRUE("An absent X renders what a silent X renders", SameSamples(*this, WithTable, WithoutTable, TEXT("ConfigurablePerlin")));
		return true;
	}

	struct FUnwrittenPinCase
	{
		const TCHAR* Name;
		FNodeClassName NodeClass;
		FName DrivenPin;
		FName UnwrittenPin;
		FName Output;
	};

	const TArray<FUnwrittenPinCase>& UnwrittenPinCases()
	{
		static const TArray<FUnwrittenPinCase> Cases
		{
			{ TEXT("Max"),         { TEXT("Max"), TEXT("Max"), GetMetasoundDataTypeName<FAudioBuffer>() }, "A", "B", "Value" },
			{ TEXT("Min"),         { TEXT("Min"), TEXT("Min"), GetMetasoundDataTypeName<FAudioBuffer>() }, "A", "B", "Value" },
			{ TEXT("PlateReverb"), { StandardNodes::Namespace, TEXT("Plate Reverb"), TEXT("Stereo") }, "In Left", "In Right", "Out Left" },
		};
		return Cases;
	}

	IMPLEMENT_COMPLEX_AUTOMATION_TEST(
		FUnwrittenPinMatchesSilentSourceTest,
		"Audio.Metasound.AbsentInputs.UnwrittenPinMatchesASilentSource",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	void FUnwrittenPinMatchesSilentSourceTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
	{
		for (const FUnwrittenPinCase& Case : UnwrittenPinCases())
		{
			OutBeautifiedNames.Add(Case.Name);
			OutTestCommands.Add(Case.Name);
		}
	}

	bool FUnwrittenPinMatchesSilentSourceTest::RunTest(const FString& InParameters)
	{
		const FUnwrittenPinCase* Case = UnwrittenPinCases().FindByPredicate([&InParameters](const FUnwrittenPinCase& InCase) { return InParameters == InCase.Name; });
		UTEST_NOT_NULL("Found the case", Case);

		// The same node, its second pin either never connected or fed by a source that writes zeros every block.
		const FScopedBufferTableLever Lever(1);
		UTEST_TRUE("au.AudioBuffer.UseTable exists", Lever.IsValid());

		auto Render = [this, Case](const bool bWireSilence, bool& bOutSilencePresent) -> TArray<float>
		{
			FNodeTestGraphBuilder Builder;
			const Frontend::FNodeHandle Gain = AddDrivenNoise(*this, Builder);
			const Frontend::FNodeHandle Node = Builder.AddNode(Case->NodeClass, 1);
			if (!Gain->IsValid() || !Node->IsValid() || !FNodeTestGraphBuilder::ConnectNodes(Gain, "Out", Node, Case->DrivenPin))
			{
				AddError(FString::Printf(TEXT("Could not build noise -> gain -> %s."), Case->Name));
				return {};
			}

			const Frontend::FNodeHandle Out = Builder.AddOutput(Case->Output, GetMetasoundDataTypeName<FAudioBuffer>());
			if (!FNodeTestGraphBuilder::ConnectNodes(Node, Case->Output, Out, Case->Output))
			{
				AddError(TEXT("Could not connect the graph output."));
				return {};
			}

			if (bWireSilence)
			{
				const Frontend::FNodeHandle Silence = Builder.AddNode(FloatToAudio, 1);
				const Frontend::FNodeHandle Probe = Builder.AddOutput("Silence", GetMetasoundDataTypeName<FAudioBuffer>(), false);
				if (!Silence->IsValid()
					|| !FNodeTestGraphBuilder::ConnectNodes(Silence, "Out", Node, Case->UnwrittenPin)
					|| !FNodeTestGraphBuilder::ConnectNodes(Silence, "Out", Probe, "Silence"))
				{
					AddError(TEXT("Could not wire the silent source."));
					return {};
				}
			}

			const TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator();
			if (!Generator.IsValid())
			{
				AddError(TEXT("Could not build the generator."));
				return {};
			}
			TArray<float> Rendered = RenderDrivenThenCut(*Generator, []() {});
			bOutSilencePresent = bWireSilence && !IsProbeAbsent(*Generator, "Silence");
			return Rendered;
		};

		bool bUnusedPresent = false;
		bool bSilencePresent = false;
		const TArray<float> Unwritten = Render(false, bUnusedPresent);
		const TArray<float> Silent = Render(true, bSilencePresent);

		UTEST_TRUE("The silent source really writes its buffer", bSilencePresent);
		UTEST_TRUE("A never-written pin renders what a silent source renders", SameSamples(*this, Unwritten, Silent, Case->Name));
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
