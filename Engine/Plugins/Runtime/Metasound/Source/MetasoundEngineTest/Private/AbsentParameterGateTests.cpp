// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AbsentInputTestHarness.h"
#include "CatNodeTestHelpers.h"
#include "DSP/FloatArrayMath.h"
#include "DSP/WaveShaper.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetasoundFrontendLiteral.h"
#include "MetasoundGenerator.h"
#include "MetasoundPrimitives.h"
#include "MetasoundStandardNodesNames.h"
#include "MetasoundTrigger.h"
#include "NodeTestGraphBuilder.h"

#include "Misc/AutomationTest.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

namespace Metasound::Test::AbsentInputs::ParameterGate
{
	constexpr int32 NumDrivenBlocks = 4;
	constexpr int32 NumAbsentBlocks = 8;

	const FNodeClassName FloatToAudio { StandardNodes::Namespace, TEXT("ConversionFloatToAudio"), TEXT("") };
	const FNodeClassName Square { StandardNodes::Namespace, TEXT("Square"), StandardNodes::AudioVariant };

	enum class ESource : uint8
	{
		Float,
		// Through a Float to Audio node, for nodes whose bounds are audio.
		Audio,
		// A narrow bipolar pulse, so every block is mostly below zero with a few samples above it.
		Pulse,
	};

	struct FSetting
	{
		FName Pin;
		float Value = 0.0f;
		ESource Source = ESource::Float;
	};

	struct FGateCase
	{
		FString Name;
		FNodeClassName NodeClass;
		bool bConfigureAudioVariant = false;
		FName OutputPin;
		TArray<FSetting> Settings;
		bool bExpectAbsent = false;

		// Pinned on the node itself, for enum inputs a graph input can't set.
		int32 TypeLiteral = INDEX_NONE;

		// The present output is not silence, so the table comparison means something. Off where the output is NaN.
		bool bExpectSoundingTail = true;
	};

	TArray<FGateCase> MakeGateCases()
	{
		const FNodeClassName Clamp { TEXT("Clamp"), TEXT("Clamp"), GetMetasoundDataTypeName<FAudioBuffer>() };
		const FNodeClassName ConfigurableClamp { TEXT("UE"), TEXT("Clamp"), NAME_None };
		const FNodeClassName MapRange { TEXT("MapRange"), TEXT("MapRange"), TEXT("Audio") };
		const FNodeClassName WaveShaper { StandardNodes::Namespace, TEXT("WaveShaper"), StandardNodes::AudioVariant };

		TArray<FGateCase> Cases
		{
			{ TEXT("ClampNoBounds"),                 Clamp, false, "Value", {}, true },
			{ TEXT("ClampMinAtZero"),                Clamp, false, "Value", { { "Min", 0.0f, ESource::Audio } }, true },
			{ TEXT("ClampMaxAtZero"),                Clamp, false, "Value", { { "Max", 0.0f, ESource::Audio } }, true },
			{ TEXT("ClampMinAboveZero"),             Clamp, false, "Value", { { "Min", 0.25f, ESource::Audio } }, false },
			{ TEXT("ClampMaxBelowZero"),             Clamp, false, "Value", { { "Min", -1.0f, ESource::Audio }, { "Max", -0.25f, ESource::Audio } }, false },
			{ TEXT("ClampMinAboveZeroForAFewSamples"), Clamp, false, "Value", { { "Min", 0.0f, ESource::Pulse }, { "Max", 1.0f, ESource::Audio } }, false },
			{ TEXT("ClampMaxNaN"),                   Clamp, false, "Value", { { "Max", std::numeric_limits<float>::quiet_NaN(), ESource::Audio } }, false, INDEX_NONE, false },
			{ TEXT("ConfigurableClampMinAtZero"),    ConfigurableClamp, true, "Value", { { "Min", 0.0f, ESource::Audio } }, true },
			{ TEXT("ConfigurableClampMaxAtZero"),    ConfigurableClamp, true, "Value", { { "Max", 0.0f, ESource::Audio } }, true },
			{ TEXT("ConfigurableClampMinAboveZero"), ConfigurableClamp, true, "Value", { { "Min", 0.25f, ESource::Audio } }, false },
			{ TEXT("ConfigurableClampMaxBelowZero"), ConfigurableClamp, true, "Value", { { "Min", -1.0f, ESource::Audio }, { "Max", -0.25f, ESource::Audio } }, false },
			{ TEXT("ConfigurableClampMaxNaN"),       ConfigurableClamp, true, "Value", { { "Max", std::numeric_limits<float>::quiet_NaN(), ESource::Audio } }, false, INDEX_NONE, false },
			{ TEXT("MapRangeDefault"),               MapRange, false, "Out Value", {}, true },
			{ TEXT("MapRangeZeroAtRangeEdge"),       MapRange, false, "Out Value", { { "In Range A", 0.0f }, { "Out Range A", 0.0f } }, true },
			{ TEXT("MapRangeZeroMapsAboveZero"),     MapRange, false, "Out Value", { { "Out Range A", 0.0f } }, false },
			// Maps 0 to 0 on paper, but not in float32.
			{ TEXT("MapRangeZeroMissesByRounding"),  MapRange, false, "Out Value", { { "In Range A", -0.48f }, { "In Range B", 0.4f }, { "Out Range A", -0.48f }, { "Out Range B", 0.4f } }, false },
			{ TEXT("WaveShaperBias"),                WaveShaper, false, "Out", { { "Bias", 0.001f } }, false },
			{ TEXT("WaveShaperInfiniteAmount"),      WaveShaper, false, "Out", { { "Bias", 0.0f }, { "Amount", std::numeric_limits<float>::infinity() } }, false, INDEX_NONE, false },
			{ TEXT("WaveShaperNaNGain"),             WaveShaper, false, "Out", { { "Bias", 0.0f }, { "OutputGain", std::numeric_limits<float>::quiet_NaN() } }, false, INDEX_NONE, false },
		};

		const TPair<const TCHAR*, Audio::EWaveShaperType> Shapes[] =
		{
			{ TEXT("Sin"), Audio::EWaveShaperType::Sin },
			{ TEXT("ATan"), Audio::EWaveShaperType::ATan },
			{ TEXT("Tanh"), Audio::EWaveShaperType::Tanh },
			{ TEXT("Cubic"), Audio::EWaveShaperType::Cubic },
			{ TEXT("HardClip"), Audio::EWaveShaperType::HardClip },
		};
		for (const TPair<const TCHAR*, Audio::EWaveShaperType>& Shape : Shapes)
		{
			Cases.Add({ FString::Printf(TEXT("WaveShaperNoBias%s"), Shape.Key), WaveShaper, false, "Out", { { "Bias", 0.0f } }, true, static_cast<int32>(Shape.Value) });
		}
		return Cases;
	}

	const TArray<FGateCase>& GateCases()
	{
		static const TArray<FGateCase> Cases = MakeGateCases();
		return Cases;
	}

	// NaN matches NaN: a guard that keeps NaN rendering only has to render the same NaN the old world did.
	bool SameSamples(FAutomationTestBase& InTest, const TArray<float>& InA, const TArray<float>& InB, const FString& InWhat)
	{
		if (InA.IsEmpty() || InA.Num() != InB.Num())
		{
			InTest.AddError(FString::Printf(TEXT("%s: rendered %d and %d samples."), *InWhat, InA.Num(), InB.Num()));
			return false;
		}

		float WorstDelta = 0.0f;
		for (int32 Index = 0; Index < InA.Num(); ++Index)
		{
			const bool bANaN = FMath::IsNaN(InA[Index]);
			if (bANaN != FMath::IsNaN(InB[Index]))
			{
				InTest.AddError(FString::Printf(TEXT("%s: only one render is NaN at sample %d."), *InWhat, Index));
				return false;
			}
			if (!bANaN)
			{
				WorstDelta = FMath::Max(WorstDelta, FMath::Abs(InA[Index] - InB[Index]));
			}
		}
		InTest.AddInfo(FString::Printf(TEXT("%s: %d samples, worst delta %.9f."), *InWhat, InA.Num(), WorstDelta));
		return WorstDelta <= UE_SMALL_NUMBER;
	}

	float PeakFrom(const TArray<float>& InSamples, const int32 InFirst)
	{
		float Peak = 0.0f;
		for (int32 Index = InFirst; Index < InSamples.Num(); ++Index)
		{
			Peak = FMath::Max(Peak, FMath::Abs(InSamples[Index]));
		}
		return Peak;
	}

	// The second cut block onwards; the first still carries the gain's fade.
	int32 FirstAbsentSample(const TArray<float>& InRendered)
	{
		return InRendered.Num() * (NumDrivenBlocks + 1) / (NumDrivenBlocks + NumAbsentBlocks);
	}

	bool IsOutputAbsent(FMetasoundGenerator& InGenerator, const FName InOutput)
	{
		const TOptional<TDataReadReference<FAudioBuffer>> Buffer = InGenerator.GetOutputReadReference<FAudioBuffer>(InOutput);
		return Buffer.IsSet() && (*Buffer)->IsAbsent();
	}

	template<typename ValueType>
	bool SetNodeLiteral(const Frontend::FNodeHandle& InNode, const FName InPin, const ValueType InValue)
	{
		FMetasoundFrontendLiteral Literal;
		Literal.Set(InValue);
		const Frontend::FInputHandle Input = InNode->GetInputWithVertexName(InPin);
		Input->SetLiteral(Literal);
		const FMetasoundFrontendLiteral* Stored = Input->GetLiteral();
		return Stored != nullptr && Stored->IsEqual(Literal);
	}

	bool ConfigureAudioVariant(FAutomationTestBase& InTest, const Frontend::FNodeHandle& InNode, const FName InVariant)
	{
		return InNode->IsValid() && CatNodeTest::ConfigureNode(InTest, InNode, [InVariant](const UScriptStruct& InStruct, void* InMemory)
			{
				if (!InStruct.IsChildOf(FMetaSoundDynamicInterfaceNodeConfiguration::StaticStruct()))
				{
					return false;
				}
				static_cast<FMetaSoundDynamicInterfaceNodeConfiguration*>(InMemory)->VariantSelections = { { InVariant, GetMetasoundDataTypeName<FAudioBuffer>() } };
				return true;
			});
	}

	// Noise into a gain that gets cut, so whatever reads the gain goes absent once the cut lands.
	Frontend::FNodeHandle AddDrivenNoise(FNodeTestGraphBuilder& InBuilder)
	{
		const Frontend::FNodeHandle Noise = InBuilder.AddNode(NoiseClass(), 1);
		const Frontend::FNodeHandle Gain = AddDrivableGain(InBuilder, "DriveGain");
		if (!Noise->IsValid() || !Gain->IsValid()
			|| !FNodeTestGraphBuilder::ConnectNodes(Noise, "Audio", Gain, "PrimaryOperand")
			|| !InBuilder.AddAndConnectDataReferenceInput(Noise, "Seed", GetMetasoundDataTypeName<int32>(), "NoiseSeed")->IsValid())
		{
			return Frontend::INodeController::GetInvalidHandle();
		}
		return Gain;
	}

	TArray<float> RenderDrivenThenCut(FMetasoundGenerator& InGenerator)
	{
		InGenerator.SetInputValue<int32>("NoiseSeed", NoiseSeedValue);
		InGenerator.SetInputValue<float>("DriveGain", 1.0f);
		TArray<float> Rendered = RenderAndCapture(InGenerator, NumDrivenBlocks);
		InGenerator.SetInputValue<float>("DriveGain", 0.0f);
		Rendered.Append(RenderAndCapture(InGenerator, NumAbsentBlocks));
		return Rendered;
	}

	IMPLEMENT_COMPLEX_AUTOMATION_TEST(
		FAbsentParameterGateTest,
		"Audio.Metasound.AbsentInputs.ParameterGate",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	void FAbsentParameterGateTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
	{
		for (const FGateCase& Case : GateCases())
		{
			OutBeautifiedNames.Add(Case.Name);
			OutTestCommands.Add(Case.Name);
		}
	}

	bool FAbsentParameterGateTest::RunTest(const FString& InParameters)
	{
		const FGateCase* Case = GateCases().FindByPredicate([&InParameters](const FGateCase& InCase) { return InParameters == InCase.Name; });
		UTEST_NOT_NULL("Found the case", Case);

		auto Render = [this, Case](const int32 InLever, bool& bOutInputAbsent, bool& bOutOutputAbsent) -> TArray<float>
		{
			const FScopedBufferTableLever Lever(InLever);
			if (!Lever.IsValid())
			{
				AddError(TEXT("au.AudioBuffer.UseTable does not exist."));
				return {};
			}

			FNodeTestGraphBuilder Builder;
			const Frontend::FNodeHandle Gain = AddDrivenNoise(Builder);
			const Frontend::FNodeHandle Node = Builder.AddNode(Case->NodeClass, 1);
			const bool bConfigured = !Case->bConfigureAudioVariant || ConfigureAudioVariant(*this, Node, "Type");
			if (!Gain->IsValid() || !Node->IsValid() || !bConfigured
				|| !FNodeTestGraphBuilder::ConnectNodes(Gain, "Out", Node, "In")
				|| (Case->TypeLiteral != INDEX_NONE && !SetNodeLiteral<int32>(Node, "Type", Case->TypeLiteral)))
			{
				AddError(FString::Printf(TEXT("Could not build noise -> gain -> %s."), *Case->Name));
				return {};
			}

			for (const FSetting& Setting : Case->Settings)
			{
				bool bConnected = false;
				switch (Setting.Source)
				{
				case ESource::Audio:
				{
					const Frontend::FNodeHandle Converter = Builder.AddNode(FloatToAudio, 1);
					bConnected = Converter->IsValid()
						&& Builder.AddAndConnectDataReferenceInput(Converter, "In", GetMetasoundDataTypeName<float>(), Setting.Pin)->IsValid()
						&& FNodeTestGraphBuilder::ConnectNodes(Converter, "Out", Node, Setting.Pin);
					break;
				}
				case ESource::Pulse:
				{
					// 400 Hz is 120 samples a period, so every 256-frame block holds at least two pulses of 12 samples.
					const Frontend::FNodeHandle Pulse = Builder.AddNode(Square, 1);
					bConnected = Pulse->IsValid()
						&& SetNodeLiteral(Pulse, "Frequency", 400.0f)
						&& SetNodeLiteral(Pulse, "Pulse Width", 0.1f)
						&& FNodeTestGraphBuilder::ConnectNodes(Pulse, "Audio", Node, Setting.Pin);
					break;
				}
				default:
					bConnected = Builder.AddAndConnectDataReferenceInput(Node, Setting.Pin, GetMetasoundDataTypeName<float>(), Setting.Pin)->IsValid();
					break;
				}
				if (!bConnected)
				{
					AddError(FString::Printf(TEXT("Could not connect %s."), *Setting.Pin.ToString()));
					return {};
				}
			}

			const Frontend::FNodeHandle Out = Builder.AddOutput(Case->OutputPin, GetMetasoundDataTypeName<FAudioBuffer>());
			const Frontend::FNodeHandle Probe = Builder.AddOutput("Absent", GetMetasoundDataTypeName<FAudioBuffer>(), false);
			if (!FNodeTestGraphBuilder::ConnectNodes(Node, Case->OutputPin, Out, Case->OutputPin)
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
			for (const FSetting& Setting : Case->Settings)
			{
				if (Setting.Source != ESource::Pulse)
				{
					Generator->SetInputValue<float>(Setting.Pin, Setting.Value);
				}
			}

			TArray<float> Rendered = RenderDrivenThenCut(*Generator);
			bOutInputAbsent = IsOutputAbsent(*Generator, "Absent");
			bOutOutputAbsent = IsOutputAbsent(*Generator, Case->OutputPin);
			return Rendered;
		};

		bool bInputAbsent = false;
		bool bOutputAbsent = false;
		bool bUnusedInputAbsent = false;
		bool bUnusedOutputAbsent = false;
		const TArray<float> WithTable = Render(1, bInputAbsent, bOutputAbsent);
		const TArray<float> WithoutTable = Render(0, bUnusedInputAbsent, bUnusedOutputAbsent);

		UTEST_TRUE("The input went absent", bInputAbsent);
		UTEST_EQUAL("The output is absent exactly when the parameters map silence to silence", bOutputAbsent, Case->bExpectAbsent);
		if (!Case->bExpectAbsent && Case->bExpectSoundingTail)
		{
			UTEST_TRUE("The present output is not silence", PeakFrom(WithoutTable, FirstAbsentSample(WithoutTable)) > 0.0f);
		}
		UTEST_TRUE("The table renders what the old world renders", SameSamples(*this, WithTable, WithoutTable, Case->Name));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FConfigurableDelayAbsentDelayTimeTest,
		"Audio.Metasound.AbsentInputs.ConfigurableDelayAbsentDelayTime",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FConfigurableDelayAbsentDelayTimeTest::RunTest(const FString&)
	{
		// An audio-rate delay time that is driven, then cut, under a feedback loop that keeps ringing through the cut.
		const FNodeClassName Delay { TEXT("UE"), TEXT("Delay"), NAME_None };
		auto Render = [this, &Delay](const int32 InLever, bool& bOutDelayTimeAbsent) -> TArray<float>
		{
			const FScopedBufferTableLever Lever(InLever);
			if (!Lever.IsValid())
			{
				AddError(TEXT("au.AudioBuffer.UseTable does not exist."));
				return {};
			}

			FNodeTestGraphBuilder Builder;
			const Frontend::FNodeHandle Noise = Builder.AddNode(NoiseClass(), 1);
			const Frontend::FNodeHandle DelayTime = Builder.AddNode(FloatToAudio, 1);
			const Frontend::FNodeHandle Gain = AddDrivableGain(Builder, "DriveGain");
			const Frontend::FNodeHandle Node = Builder.AddNode(Delay, 1);
			if (!Noise->IsValid() || !DelayTime->IsValid() || !Gain->IsValid() || !ConfigureAudioVariant(*this, Node, "Type")
				|| !Builder.AddAndConnectDataReferenceInput(Noise, "Seed", GetMetasoundDataTypeName<int32>(), "NoiseSeed")->IsValid()
				|| !FNodeTestGraphBuilder::ConnectNodes(Noise, "Audio", Node, "In")
				|| !Builder.AddAndConnectDataReferenceInput(DelayTime, "In", GetMetasoundDataTypeName<float>(), "DelaySeconds")->IsValid()
				|| !FNodeTestGraphBuilder::ConnectNodes(DelayTime, "Out", Gain, "PrimaryOperand")
				|| !FNodeTestGraphBuilder::ConnectNodes(Gain, "Out", Node, "Delay Time")
				|| !Builder.AddAndConnectDataReferenceInput(Node, "Feedback", GetMetasoundDataTypeName<float>(), "Feedback")->IsValid())
			{
				AddError(TEXT("Could not build noise -> configurable delay (audio-rate delay time)."));
				return {};
			}
			const Frontend::FNodeHandle Out = Builder.AddOutput("Out", GetMetasoundDataTypeName<FAudioBuffer>());
			const Frontend::FNodeHandle Probe = Builder.AddOutput("Absent", GetMetasoundDataTypeName<FAudioBuffer>(), false);
			if (!FNodeTestGraphBuilder::ConnectNodes(Node, "Out", Out, "Out")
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
			Generator->SetInputValue<float>("DelaySeconds", 0.01f);
			Generator->SetInputValue<float>("Feedback", 0.5f);
			TArray<float> Rendered = RenderDrivenThenCut(*Generator);
			bOutDelayTimeAbsent = IsOutputAbsent(*Generator, "Absent");
			return Rendered;
		};

		bool bDelayTimeAbsent = false;
		bool bUnusedDelayTimeAbsent = false;
		const TArray<float> WithTable = Render(1, bDelayTimeAbsent);
		const TArray<float> WithoutTable = Render(0, bUnusedDelayTimeAbsent);

		UTEST_TRUE("The delay time went absent", bDelayTimeAbsent);
		UTEST_TRUE("The delay still sounds once its delay time is absent", PeakFrom(WithoutTable, FirstAbsentSample(WithoutTable)) > 1.0e-4f);
		UTEST_TRUE("An absent delay time renders what a zero delay time renders", SameSamples(*this, WithTable, WithoutTable, TEXT("ConfigurableDelay")));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FConfigurableDelaySameFrameResetsTest,
		"Audio.Metasound.AbsentInputs.ConfigurableDelaySameFrameResetsOnAbsentDelayTime",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FConfigurableDelaySameFrameResetsTest::RunTest(const FString&)
	{
		// The delay time jumps from 10 ms to absent on the block where two resets land on one frame, then comes back long.
		// The first reset's segment is empty, so it must not zero the delay: that turns the second reset's fade into a
		// full clear, and the long delay would read silence where the faded reset still holds the audio before it.
		const FNodeClassName Delay { TEXT("UE"), TEXT("Delay"), NAME_None };
		const FNodeClassName TriggerRoute { TEXT("TriggerRoute"), TEXT("Trigger Route (Audio, 2)"), GetMetasoundDataTypeName<FAudioBuffer>() };
		auto Render = [this, &Delay, &TriggerRoute](const int32 InLever, bool& bOutDelayTimeAbsent, int32& OutFirstReplaySample) -> TArray<float>
		{
			const FScopedBufferTableLever Lever(InLever);
			if (!Lever.IsValid())
			{
				AddError(TEXT("au.AudioBuffer.UseTable does not exist."));
				return {};
			}

			FNodeTestGraphBuilder Builder;
			const Frontend::FNodeHandle Noise = AddDrivenNoise(Builder);
			const Frontend::FNodeHandle DelayTime = Builder.AddNode(FloatToAudio, 1);
			const Frontend::FNodeHandle Route = Builder.AddNode(TriggerRoute, 1);
			const Frontend::FNodeHandle Node = Builder.AddNode(Delay, 1);
			if (!Noise->IsValid() || !DelayTime->IsValid() || !Route->IsValid() || !ConfigureAudioVariant(*this, Node, "Type")
				|| !FNodeTestGraphBuilder::ConnectNodes(Noise, "Out", Node, "In")
				|| !Builder.AddAndConnectDataReferenceInput(DelayTime, "In", GetMetasoundDataTypeName<float>(), "DelaySeconds")->IsValid()
				|| !FNodeTestGraphBuilder::ConnectNodes(DelayTime, "Out", Route, "Value 0")
				|| !Builder.AddAndConnectDataReferenceInput(Route, "Set 0", GetMetasoundDataTypeName<FTrigger>(), "ToPresent")->IsValid()
				|| !Builder.AddAndConnectDataReferenceInput(Route, "Set 1", GetMetasoundDataTypeName<FTrigger>(), "ToAbsent")->IsValid()
				|| !FNodeTestGraphBuilder::ConnectNodes(Route, "Value", Node, "Delay Time")
				|| !Builder.AddAndConnectDataReferenceInput(Node, "Feedback", GetMetasoundDataTypeName<float>(), "Feedback")->IsValid()
				|| !Builder.AddAndConnectDataReferenceInput(Node, "Reset", GetMetasoundDataTypeName<FTrigger>(), "Reset")->IsValid())
			{
				AddError(TEXT("Could not build noise -> configurable delay, its delay time through a trigger route."));
				return {};
			}
			const Frontend::FNodeHandle Out = Builder.AddOutput("Out", GetMetasoundDataTypeName<FAudioBuffer>());
			const Frontend::FNodeHandle Probe = Builder.AddOutput("Absent", GetMetasoundDataTypeName<FAudioBuffer>(), false);
			if (!FNodeTestGraphBuilder::ConnectNodes(Node, "Out", Out, "Out")
				|| !FNodeTestGraphBuilder::ConnectNodes(Route, "Value", Probe, "Absent"))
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
			const TOptional<FTriggerWriteRef> ToPresent = Generator->GetInputWriteReference<FTrigger>("ToPresent");
			const TOptional<FTriggerWriteRef> ToAbsent = Generator->GetInputWriteReference<FTrigger>("ToAbsent");
			const TOptional<FTriggerWriteRef> Reset = Generator->GetInputWriteReference<FTrigger>("Reset");
			if (!ToPresent.IsSet() || !ToAbsent.IsSet() || !Reset.IsSet())
			{
				AddError(TEXT("Could not find the route and reset triggers."));
				return {};
			}
			Generator->SetInputValue<int32>("NoiseSeed", NoiseSeedValue);
			Generator->SetInputValue<float>("DriveGain", 1.0f);
			Generator->SetInputValue<float>("DelaySeconds", 0.01f);
			Generator->SetInputValue<float>("Feedback", 0.5f);
			TArray<float> Rendered = RenderAndCapture(*Generator, NumDrivenBlocks);

			// The input is cut with the resets, so anything after the reset block comes out of the delay line.
			Generator->SetInputValue<float>("DriveGain", 0.0f);
			(*ToAbsent)->TriggerFrame(0);
			(*Reset)->TriggerFrame(0);
			(*Reset)->TriggerFrame(0);
			Rendered.Append(RenderAndCapture(*Generator, 1));
			bOutDelayTimeAbsent = IsOutputAbsent(*Generator, "Absent");

			// Long enough to reach back past the reset block into the driven blocks, beyond the 10 ms window the reset faded.
			const int32 NumFramesPerBlock = Generator->OperatorSettings.GetNumFramesPerBlock();
			Generator->SetInputValue<float>("DelaySeconds", 4.5f * NumFramesPerBlock / Generator->OperatorSettings.GetSampleRate());
			(*ToPresent)->TriggerFrame(0);
			OutFirstReplaySample = Rendered.Num();
			Rendered.Append(RenderAndCapture(*Generator, NumAbsentBlocks - 1));
			return Rendered;
		};

		bool bDelayTimeAbsent = false;
		bool bUnusedDelayTimeAbsent = false;
		int32 FirstReplaySample = 0;
		int32 UnusedFirstReplaySample = 0;
		const TArray<float> WithTable = Render(1, bDelayTimeAbsent, FirstReplaySample);
		const TArray<float> WithoutTable = Render(0, bUnusedDelayTimeAbsent, UnusedFirstReplaySample);

		UTEST_TRUE("The delay time went absent on the reset block", bDelayTimeAbsent);
		UTEST_TRUE("The long delay replays audio from before the resets", PeakFrom(WithoutTable, FirstReplaySample) > 1.0e-4f);
		UTEST_TRUE("Same-frame resets on an absent delay time render what they render on a zero delay time", SameSamples(*this, WithTable, WithoutTable, TEXT("ConfigurableDelaySameFrameResets")));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FArrayBoundsContainTest,
		"Audio.Metasound.AbsentInputs.ArrayBoundsContain",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FArrayBoundsContainTest::RunTest(const FString&)
	{
		const float NaN = std::numeric_limits<float>::quiet_NaN();
		UTEST_TRUE("Empty bounds contain anything", Audio::ArrayBoundsContain({}, {}, 0.0f));

		// Lengths below, at and past a vector width, so a bad sample lands in the vector loop and in the scalar tail.
		for (const int32 Num : { 1, 3, 4, 7, 16, 19 })
		{
			TArray<float> Min;
			TArray<float> Max;
			Min.Init(-1.0f, Num);
			Max.Init(1.0f, Num);
			Min[Num / 2] = 0.0f;
			Max[Num - 1] = 0.0f;
			UTEST_TRUE(FString::Printf(TEXT("%d: bounds touching the value contain it"), Num), Audio::ArrayBoundsContain(Min, Max, 0.0f));
			UTEST_FALSE(FString::Printf(TEXT("%d: a NaN value is never contained"), Num), Audio::ArrayBoundsContain(Min, Max, NaN));

			for (int32 Index = 0; Index < Num; ++Index)
			{
				const struct { const TCHAR* What; TArray<float>& Bounds; float Bad; } Breaks[] =
				{
					{ TEXT("a min above the value"), Min, 0.5f },
					{ TEXT("a max below the value"), Max, -0.5f },
					{ TEXT("a NaN min"), Min, NaN },
					{ TEXT("a NaN max"), Max, NaN },
				};
				for (const auto& Break : Breaks)
				{
					const float Saved = Break.Bounds[Index];
					Break.Bounds[Index] = Break.Bad;
					UTEST_FALSE(FString::Printf(TEXT("%d: %s at %d"), Num, Break.What, Index), Audio::ArrayBoundsContain(Min, Max, 0.0f));
					Break.Bounds[Index] = Saved;
				}
			}
		}
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
