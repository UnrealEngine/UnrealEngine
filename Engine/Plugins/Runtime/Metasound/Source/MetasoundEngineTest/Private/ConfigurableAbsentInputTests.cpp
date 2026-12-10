// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AbsentInputTestHarness.h"
#include "BufferTableLeverScope.h"
#include "CatNodeTestHelpers.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundGenerator.h"
#include "MetasoundTrigger.h"
#include "NodeTestGraphBuilder.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace Metasound::Test::ConfigurableAbsentInputs
{
	namespace Private
	{
		using namespace Metasound::Test::CatNodeTest;

		constexpr FSampleRate SampleRate = 48000;
		constexpr int32 BlockSize = 256;
		constexpr int32 NumBlocks = 4;

		const FNodeClassName ConfigurableConversion { TEXT("UE"), TEXT("Conversion"), NAME_None };
		const FNodeClassName ConfigurableTriggerRoute { TEXT("UE"), TEXT("Trigger Route"), NAME_None };

		bool IsRegistered(const FNodeClassName& InClass)
		{
			return Frontend::INodeClassRegistry::Get()->IsNodeRegistered(Frontend::FNodeClassRegistryKey(EMetasoundFrontendClassType::External, InClass, 1, 0));
		}

		bool Select(FAutomationTestBase& InTest, const Frontend::FNodeHandle& InNode, const TMap<FName, FName>& InVariants, const TMap<FName, uint32>& InSubInterfaces)
		{
			return ConfigureNode(InTest, InNode, [&InVariants, &InSubInterfaces](const UScriptStruct& InStruct, void* InMemory)
				{
					if (!InStruct.IsChildOf(FMetaSoundDynamicInterfaceNodeConfiguration::StaticStruct()))
					{
						return false;
					}
					FMetaSoundDynamicInterfaceNodeConfiguration& Configuration = *static_cast<FMetaSoundDynamicInterfaceNodeConfiguration*>(InMemory);
					Configuration.VariantSelections = InVariants;
					Configuration.SubInterfaceCounts = InSubInterfaces;
					return true;
				});
		}

		// Sub-interface pins: the first takes the bare name, the rest are numbered from _1.
		FName Indexed(const TCHAR* InBase, const int32 InIndex)
		{
			FName Name(InBase);
			if (InIndex > 0)
			{
				Name.SetNumber(InIndex + 1);
			}
			return Name;
		}

		void Render(FMetasoundGenerator& InGenerator, const int32 InNumBlocks)
		{
			TArray<float> Interleaved;
			Interleaved.SetNumZeroed(BlockSize * InGenerator.GetNumChannels());
			for (int32 Block = 0; Block < InNumBlocks; ++Block)
			{
				InGenerator.OnGenerateAudio(Interleaved.GetData(), Interleaved.Num());
			}
		}

		bool IsOutputAbsent(FMetasoundGenerator& InGenerator, const FName InOutput)
		{
			const TOptional<TDataReadReference<FAudioBuffer>> Buffer = InGenerator.GetOutputReadReference<FAudioBuffer>(InOutput);
			return Buffer.IsSet() && (*Buffer)->IsAbsent();
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FConfigurableConversionAbsentTest,
		"Audio.Metasound.AbsentInputs.Configurable.ConversionLeavesOutputAbsent",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FConfigurableConversionAbsentTest::RunTest(const FString&)
	{
		using namespace Private;

		if (!IsRegistered(ConfigurableConversion))
		{
			AddInfo(TEXT("The configurable Conversion is not registered, so MetasoundExperimental is off."));
			return true;
		}

		// Before the generator is built: the lever is read once at graph build.
		const EngineTest::FScopedBufferTableLever Lever(1);
		UTEST_TRUE("au.AudioBuffer.UseTable exists", Lever.IsValid());

		// Sine -> Gain -> Conversion (Audio to Audio) -> Converted. The sine is also an audio output, so the graph renders.
		FNodeTestGraphBuilder Builder;
		const FName AudioType = GetMetasoundDataTypeName<FAudioBuffer>();
		const Frontend::FNodeHandle Sine = Builder.AddNode(SineAudio, 1);
		const Frontend::FNodeHandle Gain = AbsentInputs::AddDrivableGain(Builder, "DriveGain");
		const Frontend::FNodeHandle Conversion = Builder.AddNode(ConfigurableConversion, 1);
		UTEST_TRUE("Configure Audio to Audio", Conversion->IsValid() && Select(*this, Conversion, { { TEXT("From"), AudioType }, { TEXT("To"), AudioType } }, {}));
		UTEST_TRUE("Wire the chain", Gain->IsValid()
			&& FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Gain, TEXT("PrimaryOperand"))
			&& FNodeTestGraphBuilder::ConnectNodes(Gain, TEXT("Out"), Conversion, TEXT("In")));
		Builder.AddAndConnectDataReferenceOutput(Conversion, TEXT("Out"), AudioType, TEXT("Converted"));
		Builder.AddAndConnectDataReferenceOutput(Sine, TEXT("Audio"), AudioType, TEXT("Source"));

		const TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator(SampleRate, BlockSize);
		UTEST_NOT_NULL("Built the generator", Generator.Get());

		Generator->SetInputValue<float>("DriveGain", 1.0f);
		Render(*Generator, NumBlocks);
		UTEST_FALSE("Driven, the conversion writes its output", IsOutputAbsent(*Generator, TEXT("Converted")));

		// The first block after the cut fades out; the gain releases its output from the next one.
		Generator->SetInputValue<float>("DriveGain", 0.0f);
		Render(*Generator, NumBlocks);
		UTEST_TRUE("An absent input converts to an absent output", IsOutputAbsent(*Generator, TEXT("Converted")));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FConfigurableTriggerRouteAbsentTest,
		"Audio.Metasound.AbsentInputs.Configurable.TriggerRouteLeavesOutputAbsent",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FConfigurableTriggerRouteAbsentTest::RunTest(const FString&)
	{
		using namespace Private;

		if (!IsRegistered(ConfigurableTriggerRoute))
		{
			AddInfo(TEXT("The configurable Trigger Route is not registered, so MetasoundExperimental is off."));
			return true;
		}

		// Before the generator is built: the lever is read once at graph build.
		const EngineTest::FScopedBufferTableLever Lever(1);
		UTEST_TRUE("au.AudioBuffer.UseTable exists", Lever.IsValid());

		// Sine into Value 0 and a never-written input into Value 1, routed to Routed.
		FNodeTestGraphBuilder Builder;
		const FName AudioType = GetMetasoundDataTypeName<FAudioBuffer>();
		const Frontend::FNodeHandle Sine = Builder.AddNode(SineAudio, 1);
		const Frontend::FNodeHandle Silent = Builder.AddInput("Silent", AudioType);
		const Frontend::FNodeHandle Route = Builder.AddNode(ConfigurableTriggerRoute, 1);
		UTEST_TRUE("Configure Audio, two inputs", Route->IsValid() && Select(*this, Route, { { TEXT("Type"), AudioType } }, { { TEXT("Inputs"), 2u } }));
		UTEST_TRUE("Wire the route", FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Route, Indexed(TEXT("Value"), 0))
			&& FNodeTestGraphBuilder::ConnectNodes(Silent, TEXT("Silent"), Route, Indexed(TEXT("Value"), 1))
			&& Builder.AddAndConnectDataReferenceInput(Route, Indexed(TEXT("Set"), 1), GetMetasoundDataTypeName<FTrigger>(), TEXT("ToSilent"))->IsValid());
		Builder.AddAndConnectDataReferenceOutput(Route, TEXT("Value"), AudioType, TEXT("Routed"));
		Builder.AddAndConnectDataReferenceOutput(Sine, TEXT("Audio"), AudioType, TEXT("Source"));

		const TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator(SampleRate, BlockSize);
		UTEST_NOT_NULL("Built the generator", Generator.Get());
		const TOptional<FTriggerWriteRef> ToSilent = Generator->GetInputWriteReference<FTrigger>("ToSilent");
		UTEST_TRUE("Got the trigger", ToSilent.IsSet());

		Render(*Generator, NumBlocks);
		UTEST_FALSE("Routing the sine writes the output", IsOutputAbsent(*Generator, TEXT("Routed")));

		(*ToSilent)->TriggerFrame(0);
		Render(*Generator, 1);
		UTEST_TRUE("Routing a never-written input leaves the output absent", IsOutputAbsent(*Generator, TEXT("Routed")));
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
