// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AbsentInputTestHarness.h"
#include "BufferTableLeverScope.h"
#include "DSP/AudioBufferLifetime.h"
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

namespace Metasound::Test::BufferLifetimeGraphs
{
	namespace Private
	{
		FNodeClassName MonoWavePlayerClass()
		{
			return { EngineNodes::Namespace, TEXT("Wave Player"), EngineNodes::MonoVariant };
		}
		const FNodeClassName ThreeInputMonoMixer { TEXT("AudioMixer"), TEXT("Audio Mixer (Mono, 3)"), NAME_None };

		const TCHAR* TestWavePath = TEXT("/Game/Audio/SoundWaves/sine_tone_440Hz_-6dB_1s_loop.sine_tone_440Hz_-6dB_1s_loop");

		constexpr int32 NumPlayers = 3;
		constexpr FSampleRate SampleRate = 48000;
		constexpr int32 BlockSize = 256;

		constexpr int32 MaxBlocksToRender = 400;

		// Long enough that residency is a steady state rather than whatever the first block happened to do.
		constexpr int32 SettleBlocks = 64;

		using AbsentInputs::RenderBlocks;

		// Waits on each player's own flag rather than the mix, so cold streaming only changes how long this takes.
		bool RenderUntilPlaying(FMetasoundGenerator& InGenerator, int32 InNumPlayers)
		{
			TArray<float> Output;
			Output.SetNumZeroed(BlockSize);

			for (int32 BlockIndex = 0; BlockIndex < MaxBlocksToRender; ++BlockIndex)
			{
				InGenerator.OnGenerateAudio(Output.GetData(), Output.Num());

				bool bAllPlaying = true;
				for (int32 PlayerIndex = 0; PlayerIndex < InNumPlayers && bAllPlaying; ++PlayerIndex)
				{
					const TOptional<TDataReadReference<bool>> Playing = InGenerator.GetOutputReadReference<bool>(*FString::Printf(TEXT("Playing %d"), PlayerIndex));
					bAllPlaying = Playing.IsSet() && **Playing;
				}

				if (bAllPlaying)
				{
					return true;
				}
			}

			return false;
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FBufferLifetimeIdlePlayersCostNothingTest,
		"Audio.Metasound.BufferLifetimes.IdlePlayersCostNothing",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FBufferLifetimeIdlePlayersCostNothingTest::RunTest(const FString&)
	{
		using namespace Private;

		// Before the generator is built: the lever is read once at graph build.
		const EngineTest::FScopedBufferTableLever Lever(1);
		// No audio wall clock here, so a cold DDC leaves the players silent for longer than any block budget.
		const FScopedCVar<int32> BlockingChunkLoads(TEXT("au.streamcaching.ForceBlockForLoad"), 1);
		// Rows held between blocks are the measure here, and the end-of-block sweep would leave only the graph output's.
		const FScopedCVar<bool> NoEndOfBlockSweep(TEXT("au.AudioBuffer.SweepAtEndOfBlock"), false, "IdlePlayersCostNothing");

		USoundWave* Wave = LoadObject<USoundWave>(nullptr, TestWavePath);
		UTEST_NOT_NULL(FString::Printf(TEXT("Loaded '%s'"), TestWavePath), Wave);

#if WITH_EDITOR
		Wave->CachePlatformData();
#endif // WITH_EDITOR

		const Audio::FProxyDataInitParams ProxyParams { "MetasoundEngineTest" };
		const FWaveAsset WaveAsset(TSharedPtr<const Audio::IProxyData>(Wave->CreateProxyData(ProxyParams)));
		UTEST_TRUE("The wave produced a usable proxy", WaveAsset.IsSoundWaveValid());

		TUniquePtr<FMetasoundGenerator> Generator;
		{
			FNodeTestGraphBuilder Builder;

			const Frontend::FNodeHandle WaveIn = Builder.AddInput("Wave", GetMetasoundDataTypeName<FWaveAsset>());
			// Looping, so a slow start can't let the one-shot end before residency is measured.
			const Frontend::FNodeHandle LoopIn = Builder.AddInput("Loop", GetMetasoundDataTypeName<bool>());

			TArray<Frontend::FNodeHandle> Players;
			for (int32 PlayerIndex = 0; PlayerIndex < NumPlayers; ++PlayerIndex)
			{
				const Frontend::FNodeHandle Player = Builder.AddNode(MonoWavePlayerClass(), 1);
				UTEST_TRUE("Wave player was created", Player->IsValid());

				Builder.AddAndConnectDataReferenceInput(Player, "Play", GetMetasoundDataTypeName<FTrigger>(),
					*FString::Printf(TEXT("Play %d"), PlayerIndex));
				UTEST_TRUE("Wave -> Player", FNodeTestGraphBuilder::ConnectNodes(WaveIn, "Wave", Player, "Wave Asset"));
				UTEST_TRUE("Loop -> Player", FNodeTestGraphBuilder::ConnectNodes(LoopIn, "Loop", Player, "Loop"));
				Builder.AddAndConnectDataReferenceOutput(Player, "Is Playing Audio", GetMetasoundDataTypeName<bool>(),
					*FString::Printf(TEXT("Playing %d"), PlayerIndex), /*bIsAudioOutput=*/false);

				Players.Add(Player);
			}

			const Frontend::FNodeHandle Mixer = Builder.AddNode(ThreeInputMonoMixer, 1);
			UTEST_TRUE("Mixer was created", Mixer->IsValid());

			for (int32 PlayerIndex = 0; PlayerIndex < NumPlayers; ++PlayerIndex)
			{
				UTEST_TRUE("Player -> Mixer", FNodeTestGraphBuilder::ConnectNodes(
					Players[PlayerIndex], "Out Mono", Mixer, *FString::Printf(TEXT("In %d"), PlayerIndex)));
			}

			Builder.AddAndConnectDataReferenceOutput(Mixer, "Out", GetMetasoundDataTypeName<FAudioBuffer>());

			Generator = Builder.BuildGenerator(SampleRate, BlockSize);
		}
		UTEST_NOT_NULL("Created generator", Generator.Get());

		Generator->SetInputValue<FWaveAsset>("Wave", WaveAsset);
		Generator->SetInputValue<bool>("Loop", true);
		bool bWaveAssetTook = false;
		Generator->ApplyToInputValue<FWaveAsset>("Wave", [&bWaveAssetTook](const FWaveAsset& InValue)
		{
			bWaveAssetTook = InValue.IsSoundWaveValid();
		});
		UTEST_TRUE("The wave asset reached the graph's input", bWaveAssetTook);

		const Audio::FAudioBufferTable* Table = Generator->GetBufferTable();
		UTEST_NOT_NULL("The graph built a buffer table", Table);

		// One playing, two idle.
		const TOptional<FTriggerWriteRef> FirstPlay = Generator->GetInputWriteReference<FTrigger>("Play 0");
		UTEST_TRUE("Found the first play trigger", FirstPlay.IsSet());
		(*FirstPlay)->TriggerFrame(0);

		UTEST_TRUE("The first player is playing audio", RenderUntilPlaying(*Generator, 1));

		RenderBlocks(*Generator, SettleBlocks);
		const int32 SoloRows = Table->GetNumResidentRows();

		// Now the other two.
		for (int32 PlayerIndex = 1; PlayerIndex < NumPlayers; ++PlayerIndex)
		{
			const TOptional<FTriggerWriteRef> Play = Generator->GetInputWriteReference<FTrigger>(*FString::Printf(TEXT("Play %d"), PlayerIndex));
			UTEST_TRUE("Found a play trigger", Play.IsSet());
			(*Play)->TriggerFrame(0);
		}

		UTEST_TRUE("All three players are playing audio", RenderUntilPlaying(*Generator, NumPlayers));

		RenderBlocks(*Generator, SettleBlocks);
		const int32 AllPlayingRows = Table->GetNumResidentRows();

		AddInfo(FString::Printf(
			TEXT("Resident rows once settled: %d with one player, %d with three. Materialised %d over %d blocks, %d clone(s)."),
			SoloRows, AllPlayingRows, Table->GetNumRowsMaterialized(), Table->GetNumBlocks(), Table->GetNumClones()));

		UTEST_TRUE("Two idle players cost fewer rows than three playing ones", AllPlayingRows > SoloRows);

		// A clone means a node wrote to a row something else still held, which nothing in this graph should do.
		UTEST_EQUAL("Nothing had to copy a shared row", Table->GetNumClones(), 0);

		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
