// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IAudioProxyInitializer.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundEngineNodesNames.h"
#include "MetasoundGenerator.h"
#include "MetasoundPrimitives.h"
#include "MetasoundTrigger.h"
#include "MetasoundWave.h"
#include "NodeTestGraphBuilder.h"
#include "Sound/SoundWave.h"

#include "Misc/AutomationTest.h"
#include "Misc/ScopedCVar.h"

#if WITH_DEV_AUTOMATION_TESTS

//////////////////////////////////////////////////////////////////////////
// The wave player is the only node that turns an asset into samples, so the property worth pinning is that a
// valid wave produces audio and an absent one produces silence - both of which look identical from the outside
// if the decode quietly fails.
//
// These render the graph through a real generator rather than driving the operator directly, which is what
// keeps them working across the node's move to a headerless implementation.
//////////////////////////////////////////////////////////////////////////

namespace Metasound::Test::Nodes::WavePlayer
{
	namespace Private
	{
		const FNodeClassName MonoWavePlayer { EngineNodes::Namespace, TEXT("Wave Player"), EngineNodes::MonoVariant };

		// EngineTest content: one second of 440Hz mono. Failing to load it is a failure and not a skip - these
		// tests only run against EngineTest, and a missing wave means the content moved and the path needs
		// updating rather than that there is nothing to test.
		const TCHAR* TestWavePath = TEXT("/Game/Audio/SoundWaves/sine_tone_440Hz_-6dB_1s_loop.sine_tone_440Hz_-6dB_1s_loop");

		constexpr FSampleRate SampleRate = 48000;
		constexpr int32 BlockSize = 256;

		// A second of a one-second asset, with headroom.
		constexpr int32 MaxBlocksToRender = 400;

		// Renders until it finds a non-zero sample or runs out of blocks, and returns the largest it saw.
		float RenderAndFindPeak(FMetasoundGenerator& InGenerator, int32 InNumBlocks)
		{
			TArray<float> Output;
			Output.SetNumZeroed(BlockSize);

			float Peak = 0.0f;
			for (int32 BlockIndex = 0; BlockIndex < InNumBlocks && Peak <= 0.0f; ++BlockIndex)
			{
				InGenerator.OnGenerateAudio(Output.GetData(), Output.Num());

				for (const float Sample : Output)
				{
					Peak = FMath::Max(Peak, FMath::Abs(Sample));
				}
			}

			return Peak;
		}
	}

	// A wave player handed a real asset renders it. Without the peak check this test passes on a graph that
	// decodes nothing, which is the failure mode it exists to catch.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMetasoundWavePlayerPlaysSoundWaveTest,
		"Audio.Metasound.Nodes.WavePlayer.PlaysSoundWave",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMetasoundWavePlayerPlaysSoundWaveTest::RunTest(const FString&)
	{
		using namespace Private;

		// Tests render without an audio wall clock, so they produce silence while waiting on the DDC, and the
		// shared DDC is often unprimed. Flipping this cvar blocks on those loads, for these tests only.
		const FScopedCVar<int32> BlockingChunkLoads(TEXT("au.streamcaching.ForceBlockForLoad"), 1);

		USoundWave* Wave = LoadObject<USoundWave>(nullptr, TestWavePath);
		UTEST_NOT_NULL(FString::Printf(TEXT("Loaded '%s'"), TestWavePath), Wave);

#if WITH_EDITOR
		// An uncooked wave has no runtime format until one is built, and the wave player decodes from that
		// format: skip this and the graph runs perfectly happily and renders silence.
		Wave->CachePlatformData();
#endif // WITH_EDITOR

		// Note the shared proxy: FWaveAsset will not take the unique one the deprecated CreateNewProxyData
		// hands back.
		const Audio::FProxyDataInitParams ProxyParams { "MetasoundEngineTest" };
		const FWaveAsset WaveAsset(TSharedPtr<const Audio::IProxyData>(Wave->CreateProxyData(ProxyParams)));
		UTEST_TRUE("The wave produced a usable proxy", WaveAsset.IsSoundWaveValid());

		TUniquePtr<FMetasoundGenerator> Generator;
		{
			FNodeTestGraphBuilder Builder;

			const Frontend::FNodeHandle Player = Builder.AddNode(MonoWavePlayer, 1);
			Builder.AddAndConnectDataReferenceInput(Player, "Play", GetMetasoundDataTypeName<FTrigger>());
			Builder.AddAndConnectDataReferenceInput(Player, "Wave Asset", GetMetasoundDataTypeName<FWaveAsset>());
			Builder.AddAndConnectDataReferenceOutput(Player, "Out Mono", GetMetasoundDataTypeName<FAudioBuffer>());

			Generator = Builder.BuildGenerator(SampleRate, BlockSize);
		}
		UTEST_NOT_NULL("Created generator", Generator.Get());

		// SetInputValue does nothing at all when the name does not resolve, so read it back rather than
		// discovering it from a silent render.
		Generator->SetInputValue<FWaveAsset>("Wave Asset", WaveAsset);
		bool bWaveAssetTook = false;
		Generator->ApplyToInputValue<FWaveAsset>("Wave Asset", [&bWaveAssetTook](const FWaveAsset& InValue)
		{
			bWaveAssetTook = InValue.IsSoundWaveValid();
		});
		UTEST_TRUE("The wave asset reached the graph's input", bWaveAssetTook);

		const TOptional<FTriggerWriteRef> Play = Generator->GetInputWriteReference<FTrigger>("Play");
		UTEST_TRUE("Found the play trigger", Play.IsSet());
		(*Play)->TriggerFrame(0);

		const float Peak = RenderAndFindPeak(*Generator, MaxBlocksToRender);
		UTEST_TRUE(FString::Printf(TEXT("The wave player decoded something (peak %f)"), Peak), Peak > 0.0f);

		return true;
	}

	// An unconnected wave asset pin is a default one, and a wave player holding it has nothing to decode. It
	// still has to render its blocks: a node that stops writing its output leaves the previous block's samples
	// in place and repeats them.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMetasoundWavePlayerDefaultMakesSilenceTest,
		"Audio.Metasound.Nodes.WavePlayer.DefaultMakesSilence",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMetasoundWavePlayerDefaultMakesSilenceTest::RunTest(const FString&)
	{
		using namespace Private;

		TUniquePtr<FMetasoundGenerator> Generator;
		{
			FNodeTestGraphBuilder Builder;

			const Frontend::FNodeHandle Player = Builder.AddNode(MonoWavePlayer, 1);
			Builder.AddAndConnectDataReferenceInput(Player, "Play", GetMetasoundDataTypeName<FTrigger>());
			Builder.AddAndConnectDataReferenceOutput(Player, "Out Mono", GetMetasoundDataTypeName<FAudioBuffer>());

			Generator = Builder.BuildGenerator(SampleRate, BlockSize);
		}
		UTEST_NOT_NULL("Created generator", Generator.Get());

		const TOptional<FTriggerWriteRef> Play = Generator->GetInputWriteReference<FTrigger>("Play");
		UTEST_TRUE("Found the play trigger", Play.IsSet());
		(*Play)->TriggerFrame(0);

		const float Peak = RenderAndFindPeak(*Generator, 8);
		UTEST_EQUAL("Playing nothing is silent", Peak, 0.0f);

		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
