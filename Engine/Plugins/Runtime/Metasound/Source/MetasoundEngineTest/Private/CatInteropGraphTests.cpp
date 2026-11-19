// Copyright Epic Games, Inc. All Rights Reserved.

#include "BufferTableLeverScope.h"
#include "DSP/AudioBufferLifetime.h"
#include "DSP/FloatArrayMath.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundGenerator.h"
#include "MetasoundStandardNodesNames.h"
#include "NodeTestGraphBuilder.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace Metasound::Test::CatInterop
{
	namespace Private
	{
		const FNodeClassName SineAudio { StandardNodes::Namespace, TEXT("Sine"), StandardNodes::AudioVariant };
		const FNodeClassName CatMake { TEXT("Experimental"), TEXT("CatMakeOperator"), NAME_None };
		const FNodeClassName CatBreak { TEXT("Experimental"), TEXT("CatBreakOperator"), NAME_None };

		// Mono's single channel is front centre, so that is what both nodes call its pin.
		const FName MonoFormat = TEXT("Cat:Mono1Dot0");
		const FName MonoChannel = TEXT("FC");

		constexpr FSampleRate SampleRate = 48000;
		constexpr int32 BlockSize = 256;
		constexpr int32 NumBlocks = 8;

		// Break defaults to stereo. Its config struct is private to MetasoundStandardNodes, hence reflection.
		bool SetCatNodeFormat(FAutomationTestBase& InTest, const Frontend::FNodeHandle& InNode, const FName InFormat)
		{
			using namespace Frontend;

			const FNodeClassRegistryKey Key { InNode->GetClassMetadata() };
			TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Config =
				INodeClassRegistry::Get()->CreateFrontendNodeConfiguration(Key);
			if (!Config.IsValid())
			{
				InTest.AddError(FString::Printf(TEXT("%s carries no node configuration to set a format on."), *Key.ToString()));
				return false;
			}

			const FNameProperty* FormatProperty = FindFProperty<FNameProperty>(Config.GetScriptStruct(), TEXT("Format"));
			if (FormatProperty == nullptr)
			{
				InTest.AddError(FString::Printf(TEXT("%s has no Format property."), *Key.ToString()));
				return false;
			}

			FormatProperty->SetPropertyValue_InContainer(Config.GetMutableMemory(), InFormat);
			InNode->SetNodeConfiguration(MoveTemp(Config));

			return true;
		}

		// Sine -> Make -> Break -> out, all mono. Null if the build failed.
		TUniquePtr<FMetasoundGenerator> BuildMakeBreakGenerator(FAutomationTestBase& InTest)
		{
			FNodeTestGraphBuilder Builder;

			const Frontend::FNodeHandle Sine = Builder.AddNode(SineAudio, 1);
			const Frontend::FNodeHandle Make = Builder.AddNode(CatMake, 1);
			const Frontend::FNodeHandle Break = Builder.AddNode(CatBreak, 1);
			if (!Make->IsValid() || !Break->IsValid())
			{
				InTest.AddError(TEXT("CAT nodes are not registered."));
				return nullptr;
			}

			// Set before connecting, since the format decides the pins.
			if (!Sine->IsValid()
				|| !SetCatNodeFormat(InTest, Break, MonoFormat)
				|| !FNodeTestGraphBuilder::ConnectNodes(Sine, TEXT("Audio"), Make, MonoChannel)
				|| !FNodeTestGraphBuilder::ConnectNodes(Make, TEXT("Output"), Break, TEXT("Input")))
			{
				InTest.AddError(TEXT("Could not build Sine -> Make -> Break."));
				return nullptr;
			}

			Builder.AddAndConnectDataReferenceOutput(Break, MonoChannel, GetMetasoundDataTypeName<FAudioBuffer>());

			TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator(SampleRate, BlockSize);
			if (!Generator.IsValid())
			{
				InTest.AddError(TEXT("Could not create the generator."));
			}
			return Generator;
		}

		float RenderPeak(FMetasoundGenerator& InGenerator)
		{
			TArray<float> Output;
			Output.SetNumZeroed(BlockSize);

			float Peak = 0.0f;
			for (int32 BlockIndex = 0; BlockIndex < NumBlocks; ++BlockIndex)
			{
				InGenerator.OnGenerateAudio(Output.GetData(), Output.Num());

				Peak = FMath::Max(Peak, Audio::ArrayMaxAbsValue(Output));
			}
			return Peak;
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatInteropMakeBreakForwardsTest,
		"Audio.Metasound.CatInterop.MakeBreakForwardsOneRow",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatInteropMakeBreakForwardsTest::RunTest(const FString&)
	{
		using namespace Private;

		const EngineTest::FScopedBufferTableLever Lever(1);

		TUniquePtr<FMetasoundGenerator> Generator = BuildMakeBreakGenerator(*this);
		if (!Generator.IsValid())
		{
			return !HasAnyErrors();
		}

		const Audio::FAudioBufferTable* Table = Generator->GetBufferTable();
		UTEST_NOT_NULL("The graph built a buffer table", Table);

		const float Peak = RenderPeak(*Generator);

		AddInfo(FString::Printf(TEXT("Peak %d row(s), materialised %d over %d block(s), %d clone(s)."),
			Table->GetPeakResidentRows(), Table->GetNumRowsMaterialized(), Table->GetNumBlocks(), Table->GetNumClones()));

		UTEST_TRUE(FString::Printf(TEXT("The chain produced audio (peak %f)"), Peak), Peak > 0.0f);

		// Make and Break forward, so one row serves all three vertices.
		UTEST_EQUAL("Sine, CAT channel and graph output share one row", Table->GetPeakResidentRows(), 1);
		UTEST_EQUAL("Nothing copied a shared row", Table->GetNumClones(), 0);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatInteropMakeBreakInlineTest,
		"Audio.Metasound.CatInterop.MakeBreakWithInlineBuffers",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatInteropMakeBreakInlineTest::RunTest(const FString&)
	{
		using namespace Private;

		// Lever off: the audio buffers are inline, so Make and Break have to copy.
		const EngineTest::FScopedBufferTableLever Lever(0);

		TUniquePtr<FMetasoundGenerator> Generator = BuildMakeBreakGenerator(*this);
		if (!Generator.IsValid())
		{
			return !HasAnyErrors();
		}

		// CAT has no storage without a table, so the graph gets one even with the lever off.
		const Audio::FAudioBufferTable* Table = Generator->GetBufferTable();
		UTEST_NOT_NULL("A graph using CAT built a buffer table", Table);

		const float Peak = RenderPeak(*Generator);
		UTEST_TRUE(FString::Printf(TEXT("The chain produced audio (peak %f)"), Peak), Peak > 0.0f);
		UTEST_TRUE("The CAT channel wrote a row", Table->GetNumRowsMaterialized() > 0);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatInteropNoCatUnusedTableTest,
		"Audio.Metasound.CatInterop.GraphWithoutCatLeavesTableUnused",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatInteropNoCatUnusedTableTest::RunTest(const FString&)
	{
		const EngineTest::FScopedBufferTableLever Lever(0);

		FNodeTestGraphBuilder Builder;
		const Frontend::FNodeHandle Sine = Builder.AddNode(Private::SineAudio, 1);
		UTEST_TRUE("Added a sine", Sine->IsValid());
		Builder.AddAndConnectDataReferenceOutput(Sine, TEXT("Audio"), GetMetasoundDataTypeName<FAudioBuffer>());

		TUniquePtr<FMetasoundGenerator> Generator = Builder.BuildGenerator(Private::SampleRate, Private::BlockSize);
		UTEST_TRUE("Created the generator", Generator.IsValid());

		UTEST_TRUE("The sine still plays", Private::RenderPeak(*Generator) > 0.0f);

		const Audio::FAudioBufferTable* Table = Generator->GetBufferTable();
		UTEST_NOT_NULL("Every generator leases a buffer table, even with tables off", Table);
		UTEST_EQUAL("Without CAT nothing wrote a row", Table->GetNumRowsMaterialized(), 0);

		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
