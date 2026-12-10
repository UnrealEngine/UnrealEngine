// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BufferTableLeverScope.h"
#include "CatNodeTestHelpers.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundGenerator.h"
#include "MetasoundStandardNodesNames.h"
#include "MetasoundTrigger.h"
#include "NodeTestGraphBuilder.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace Metasound::Test::TriggerOnThresholdAbsent
{
	namespace Private
	{
		using namespace Metasound::Test::CatNodeTest;

		constexpr FSampleRate SampleRate = 48000;
		constexpr int32 BlockSize = 256;

		const FNodeClassName StandardThreshold { StandardNodes::Namespace, TEXT("TriggerOnThreshold"), StandardNodes::AudioVariant };
		const FNodeClassName ConfigurableThreshold { TEXT("UE"), TEXT("Trigger On Threshold"), NAME_None };

		const FNodeClassName AudioRoute { TEXT("TriggerRoute"), TEXT("Trigger Route (Audio, 2)"), StandardNodes::AudioVariant };

		// A slow sine (1 Hz from zero) and an undriven input into a Trigger Route, so the threshold node's input switches
		// between signal and absent with no fade between. Rising through 0.01: once in the first block, then held above it, so
		// the block after the cut only fires if the cut reset the last sample.
		bool CheckOnsetAfterCutFires(FAutomationTestBase& InTest, const FNodeClassName& InClass, const bool bConfigure)
		{
			// Before the generator is built: the lever is read once at graph build.
			const EngineTest::FScopedBufferTableLever Lever(1);
			if (!InTest.TestTrue(TEXT("au.AudioBuffer.UseTable exists"), Lever.IsValid()))
			{
				return false;
			}

			FNodeTestGraphBuilder Builder;
			const Frontend::FNodeHandle Sine = Builder.AddNode(SineAudio, 1);
			const Frontend::FNodeHandle Silent = Builder.AddInput("Silent", GetMetasoundDataTypeName<FAudioBuffer>());
			const Frontend::FNodeHandle Route = Builder.AddNode(AudioRoute, 1);
			const Frontend::FNodeHandle Threshold = Builder.AddNode(InClass, 1);
			if (!InTest.TestTrue(TEXT("Nodes were created"), Sine->IsValid() && Route->IsValid() && Threshold->IsValid()))
			{
				return false;
			}
			if (bConfigure && !ConfigureNode(InTest, Threshold, [](const UScriptStruct& InStruct, void* InMemory) { return SetName(InStruct, InMemory, TEXT("DataType"), GetMetasoundDataTypeName<FAudioBuffer>()); }))
			{
				return false;
			}

			const bool bWired = SetFloatInput(Sine, TEXT("Frequency"), 1.f) && SetFloatInput(Threshold, TEXT("Threshold"), 0.01f)
				&& FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Route, TEXT("Value 0"))
				&& FNodeTestGraphBuilder::ConnectNodes(Silent, TEXT("Silent"), Route, TEXT("Value 1"))
				&& FNodeTestGraphBuilder::ConnectNodes(Route, TEXT("Value"), Threshold, TEXT("In"))
				&& Builder.AddAndConnectDataReferenceInput(Route, TEXT("Set 0"), GetMetasoundDataTypeName<FTrigger>(), TEXT("ToSine"))->IsValid()
				&& Builder.AddAndConnectDataReferenceInput(Route, TEXT("Set 1"), GetMetasoundDataTypeName<FTrigger>(), TEXT("ToSilent"))->IsValid();
			if (!InTest.TestTrue(TEXT("Wired the graph"), bWired))
			{
				return false;
			}
			Builder.AddAndConnectDataReferenceOutput(Threshold, TEXT("Out"), GetMetasoundDataTypeName<FTrigger>(), TEXT("Fired"), false);
			Builder.AddAndConnectDataReferenceOutput(Route, TEXT("Value"), GetMetasoundDataTypeName<FAudioBuffer>(), TEXT("Routed"));

			const TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator(SampleRate, BlockSize);
			if (!InTest.TestNotNull(TEXT("Built the generator"), Generator.Get()))
			{
				return false;
			}

			const TOptional<FTriggerWriteRef> ToSine = Generator->GetInputWriteReference<FTrigger>("ToSine");
			const TOptional<FTriggerWriteRef> ToSilent = Generator->GetInputWriteReference<FTrigger>("ToSilent");
			const TOptional<TDataReadReference<FTrigger>> Fired = Generator->GetOutputReadReference<FTrigger>("Fired");
			const TOptional<TDataReadReference<FAudioBuffer>> Routed = Generator->GetOutputReadReference<FAudioBuffer>("Routed");
			if (!InTest.TestTrue(TEXT("Got the triggers and outputs"), ToSine.IsSet() && ToSilent.IsSet() && Fired.IsSet() && Routed.IsSet()))
			{
				return false;
			}

			// High, high, cut, high: the onset after the cut has to fire, as it would after a block of silence.
			const int32 ExpectedPerBlock[] = { 1, 0, 0, 1 };
			TArray<float> Interleaved;
			Interleaved.SetNumZeroed(BlockSize);
			for (int32 Block = 0; Block < UE_ARRAY_COUNT(ExpectedPerBlock); ++Block)
			{
				if (Block == 2)
				{
					(*ToSilent)->TriggerFrame(0);
				}
				else if (Block == 3)
				{
					(*ToSine)->TriggerFrame(0);
				}

				Generator->OnGenerateAudio(Interleaved.GetData(), Interleaved.Num());

				const TArrayView<const float> RoutedView = (*Routed)->GetView();
				if (Block == 2)
				{
					InTest.TestTrue(TEXT("The cut left the routed input absent rather than silent"), (*Routed)->IsAbsent());
				}
				else
				{
					InTest.TestTrue(FString::Printf(TEXT("Block %d routes the sine"), Block), !RoutedView.IsEmpty() && RoutedView.Last() > 0.01f);
				}
				InTest.TestEqual(FString::Printf(TEXT("Triggers in block %d"), Block), (*Fired)->NumTriggeredInBlock(), ExpectedPerBlock[Block]);
			}
			return true;
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTriggerOnThresholdOnsetAfterCutTest,
		"Audio.Metasound.AbsentInputs.TriggerOnThreshold.OnsetAfterCutFires",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTriggerOnThresholdOnsetAfterCutTest::RunTest(const FString&)
	{
		using namespace Private;

		CheckOnsetAfterCutFires(*this, StandardThreshold, false);

		const Frontend::FNodeClassRegistryKey ConfigurableKey(EMetasoundFrontendClassType::External, ConfigurableThreshold, 1, 0);
		if (Frontend::INodeClassRegistry::Get()->IsNodeRegistered(ConfigurableKey))
		{
			CheckOnsetAfterCutFires(*this, ConfigurableThreshold, true);
		}
		else
		{
			AddInfo(TEXT("The configurable Trigger On Threshold is not registered, so MetasoundExperimental is off."));
		}
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
