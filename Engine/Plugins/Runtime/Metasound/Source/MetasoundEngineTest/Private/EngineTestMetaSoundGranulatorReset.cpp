// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DSP/AudioBufferLifetime.h"
#include "EngineTestMetaSoundAutomatedNodeTest.h"
#include "IAudioProxyInitializer.h"
#include "MetasoundChannelAgnosticType.h"
#include "MetasoundFrontendGraphBuilder.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundGraph.h"
#include "MetasoundOperatorBuilder.h"
#include "MetasoundOperatorBuilderSettings.h"
#include "MetasoundTrigger.h"
#include "MetasoundVertexData.h"
#include "MetasoundWave.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopedCVar.h"
#include "Sound/SoundWave.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA

namespace Metasound::Test::Nodes::GranulatorReset
{
	namespace Private
	{
		const FNodeClassName Granulator { TEXT("Experimental"), TEXT("GranulatorOperator"), NAME_None };
		const FVertexName SpawnInput = TEXT("Grain Spawn");
		const FVertexName WaveInput = TEXT("Wave Asset");
		const FVertexName AudioOutput = TEXT("Output");

		// EngineTest content: one second of 440Hz mono.
		const TCHAR* TestWavePath = TEXT("/Game/Audio/SoundWaves/sine_tone_440Hz_-6dB_1s_loop.sine_tone_440Hz_-6dB_1s_loop");

		float FindPeak(const FDiscreteChannelAgnosticType& InAudio)
		{
			float Peak = 0.f;
			for (int32 Channel = 0; Channel < InAudio.NumChannels(); ++Channel)
			{
				for (const float Sample : InAudio.GetChannel(Channel))
				{
					Peak = FMath::Max(Peak, FMath::Abs(Sample));
				}
			}
			return Peak;
		}
	}

	// The operator cache resets a graph with no table before pooling it. Grains still playing then have no rows
	// to render into, and a revived operator must not carry them to its next voice.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMetasoundGranulatorTableLessResetTest,
		"Audio.Metasound.Nodes.Granulator.TableLessReset",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FMetasoundGranulatorTableLessResetTest::RunTest(const FString&)
	{
		using namespace Private;
		using namespace Frontend;

		const FNodeClassRegistryKey Key(EMetasoundFrontendClassType::External, Granulator, 1, 0);
		INodeClassRegistry* NodeRegistry = INodeClassRegistry::Get();
		FMetasoundFrontendClass NodeClass;
		if (!NodeRegistry->FindFrontendClassFromRegistered(Key, NodeClass))
		{
			AddInfo(TEXT("The Granulator isn't registered (MetasoundExperimental is off); nothing to test."));
			return true;
		}

		const FScopedCVar<int32> BlockingChunkLoads(TEXT("au.streamcaching.ForceBlockForLoad"), 1);
		USoundWave* Wave = LoadObject<USoundWave>(nullptr, TestWavePath);
		UTEST_NOT_NULL(FString::Printf(TEXT("Loaded '%s'"), TestWavePath), Wave);
#if WITH_EDITOR
		Wave->CachePlatformData();
#endif // WITH_EDITOR
		const Audio::FProxyDataInitParams ProxyParams { "MetasoundEngineTest" };
		const FWaveAsset WaveAsset(TSharedPtr<const Audio::IProxyData>(Wave->CreateProxyData(ProxyParams)));
		UTEST_TRUE("The wave produced a usable proxy", WaveAsset.IsSoundWaveValid());

		const TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = NodeRegistry->CreateFrontendNodeConfiguration(Key);
		const TUniquePtr<INode> Node = NodeTest::CreateConfiguredNode(Key, Configuration, TEXT("Granulator"), FGuid::NewGuid());
		UTEST_TRUE("Created the Granulator", Node.IsValid());

		const FOperatorSettings DefaultSettings{48000, 100.f};
		const int32 NumFrames = DefaultSettings.GetNumFramesPerBlock();
		const Audio::FAudioBufferTableRef BuiltTable = Audio::FAudioBufferTableRef::Acquire(64, NumFrames);
		const Audio::FAudioBufferTableRef RevivedTable = Audio::FAudioBufferTableRef::Acquire(64, NumFrames);
		FOperatorSettings BuiltSettings = DefaultSettings;
		BuiltSettings.SetAudioBufferTable(BuiltTable.Get());

		FGraph Graph{FName("Granulator.TableLessReset"), FGuid::NewGuid()};
		Graph.AddInputDataDestination(*Node, SpawnInput);
		Graph.AddInputDataDestination(*Node, WaveInput);
		Graph.AddOutputDataSource(*Node, AudioOutput);

		const FTriggerWriteRef Spawn = FTriggerWriteRef::CreateNew(BuiltSettings);
		FTriggerReadRef SpawnRead{Spawn};
		TDataReadReference<FWaveAsset> WaveRead = TDataReadReference<FWaveAsset>::CreateNew(WaveAsset);
		FInputVertexInterfaceData GraphInputData{Graph.GetVertexInterface().GetInputInterface()};
		GraphInputData.BindReadVertex(SpawnInput, SpawnRead);
		GraphInputData.BindReadVertex(WaveInput, WaveRead);

		const FMetasoundEnvironment Environment = EngineTest::GetSourceEnvironmentForTest();
		FBuildResults BuildResults;
		FOperatorBuilder Builder{FOperatorBuilderSettings::GetDefaultSettings()};
		const TUniquePtr<IOperator> GraphOperator = Builder.BuildGraphOperator(FBuildGraphOperatorParams{Graph, BuiltSettings, GraphInputData, Environment}, BuildResults);
		UTEST_TRUE("Built the Granulator graph", GraphOperator.IsValid());

		const IOperator::FExecuteFunction Execute = GraphOperator->GetExecuteFunction();
		const IOperator::FResetFunction Reset = GraphOperator->GetResetFunction();
		if (Execute == nullptr || Reset == nullptr)
		{
			AddError(TEXT("The graph can't execute and reset"));
			return false;
		}

		FVertexInterfaceData GraphData{Graph.GetVertexInterface()};
		GraphOperator->BindOutputs(GraphData.GetOutputs());
		const TDataReadReference<FDiscreteChannelAgnosticType> Output = GraphData.GetOutputs().GetDataReadReference<FDiscreteChannelAgnosticType>(AudioOutput);

		// Grains outlive a block, so some are still playing when the voice is pooled.
		Spawn->TriggerFrame(0);
		float BuiltPeak = 0.f;
		for (int32 Block = 0; Block < 2; ++Block)
		{
			BuiltTable->RecycleAllRows();
			Execute(GraphOperator.Get());
			BuiltPeak = FMath::Max(BuiltPeak, FindPeak(*Output));
			Spawn->AdvanceBlock();
		}
		UTEST_TRUE(FString::Printf(TEXT("The Granulator played the wave before it was pooled (peak %f)"), BuiltPeak), BuiltPeak > 0.f);

		FOperatorSettings HibernateSettings = DefaultSettings;
		HibernateSettings.SetAudioBufferTable(nullptr);
		Reset(GraphOperator.Get(), IOperator::FResetParams{HibernateSettings, Environment});

		FOperatorSettings RevivedSettings = DefaultSettings;
		RevivedSettings.SetAudioBufferTable(RevivedTable.Get());
		Reset(GraphOperator.Get(), IOperator::FResetParams{RevivedSettings, Environment});

		RevivedTable->RecycleAllRows();
		Execute(GraphOperator.Get());
		const float RevivedPeak = FindPeak(*Output);
		UTEST_EQUAL(FString::Printf(TEXT("A revived Granulator starts silent (peak %f)"), RevivedPeak), RevivedPeak, 0.f);

		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA
