// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/Array.h"
#include "DSP/AudioBufferLifetime.h"
#include "DSP/Vbap.h"
#include "EngineTestMetaSoundAutomatedNodeTest.h"
#include "IAudioProxyInitializer.h"
#include "MetasoundCatPannerNode.h"
#include "MetasoundChannelAgnosticType.h"
#include "MetasoundFrontendGraphBuilder.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundGraph.h"
#include "MetasoundOperatorBuilder.h"
#include "MetasoundOperatorBuilderSettings.h"
#include "MetasoundPrimitives.h"
#include "MetasoundTrigger.h"
#include "MetasoundVertexData.h"
#include "MetasoundWave.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopedCVar.h"
#include "Sound/SoundWave.h"
#include "TypeFamily/ChannelTypeFamily.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA

namespace Metasound::Test::Nodes::GranulatorPanning
{
	namespace Private
	{
		const FNodeClassName Granulator { TEXT("Experimental"), TEXT("GranulatorOperator"), NAME_None };
		const FVertexName SpawnInput = TEXT("Grain Spawn");
		const FVertexName WaveInput = TEXT("Wave Asset");
		const FVertexName PanInput = TEXT("Grain Pan");
		const FVertexName AudioOutput = TEXT("Output");

		// EngineTest content: one second of 440Hz mono.
		const TCHAR* TestWavePath = TEXT("/Game/Audio/SoundWaves/sine_tone_440Hz_-6dB_1s_loop.sine_tone_440Hz_-6dB_1s_loop");

		constexpr int32 NumBlocks = 8;

		// Renders one grain at InPan into InFormat and returns each output channel's energy, or an empty array on failure.
		TArray<float> RenderGrainEnergy(FAutomationTestBase& InTest, const Frontend::FNodeClassRegistryKey& InKey, const FWaveAsset& InWave, FName InFormat, float InPan)
		{
			using namespace Frontend;

			TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = INodeClassRegistry::Get()->CreateFrontendNodeConfiguration(InKey);
			const FNameProperty* FormatProperty = Configuration.GetScriptStruct()
				? CastField<FNameProperty>(Configuration.GetScriptStruct()->FindPropertyByName(TEXT("OutputAudioTypeName")))
				: nullptr;
			if (FormatProperty == nullptr)
			{
				InTest.AddError(TEXT("The Granulator configuration has no OutputAudioTypeName"));
				return {};
			}
			FormatProperty->SetPropertyValue_InContainer(Configuration.GetMutableMemory(), InFormat);

			const TUniquePtr<INode> Node = NodeTest::CreateConfiguredNode(InKey, Configuration, TEXT("Granulator"), FGuid::NewGuid());
			if (!Node.IsValid())
			{
				InTest.AddError(FString::Printf(TEXT("Failed to create the Granulator at %s"), *InFormat.ToString()));
				return {};
			}

			const FOperatorSettings DefaultSettings{48000, 100.f};
			const Audio::FAudioBufferTableRef Table = Audio::FAudioBufferTableRef::Acquire(64, DefaultSettings.GetNumFramesPerBlock());
			FOperatorSettings Settings = DefaultSettings;
			Settings.SetAudioBufferTable(Table.Get());

			FGraph Graph{FName("Granulator.Panning"), FGuid::NewGuid()};
			Graph.AddInputDataDestination(*Node, SpawnInput);
			Graph.AddInputDataDestination(*Node, WaveInput);
			Graph.AddInputDataDestination(*Node, PanInput);
			Graph.AddOutputDataSource(*Node, AudioOutput);

			const FTriggerWriteRef Spawn = FTriggerWriteRef::CreateNew(Settings);
			FTriggerReadRef SpawnRead{Spawn};
			TDataReadReference<FWaveAsset> WaveRead = TDataReadReference<FWaveAsset>::CreateNew(InWave);
			FFloatReadRef PanRead = FFloatReadRef::CreateNew(InPan);
			FInputVertexInterfaceData GraphInputData{Graph.GetVertexInterface().GetInputInterface()};
			GraphInputData.BindReadVertex(SpawnInput, SpawnRead);
			GraphInputData.BindReadVertex(WaveInput, WaveRead);
			GraphInputData.BindReadVertex(PanInput, PanRead);

			const FMetasoundEnvironment Environment = EngineTest::GetSourceEnvironmentForTest();
			FBuildResults BuildResults;
			FOperatorBuilder Builder{FOperatorBuilderSettings::GetDefaultSettings()};
			const TUniquePtr<IOperator> GraphOperator = Builder.BuildGraphOperator(FBuildGraphOperatorParams{Graph, Settings, GraphInputData, Environment}, BuildResults);
			if (!GraphOperator.IsValid())
			{
				InTest.AddError(FString::Printf(TEXT("Failed to build the Granulator graph at %s"), *InFormat.ToString()));
				return {};
			}

			const IOperator::FExecuteFunction Execute = GraphOperator->GetExecuteFunction();
			if (Execute == nullptr)
			{
				InTest.AddError(TEXT("The Granulator graph can't execute"));
				return {};
			}

			FVertexInterfaceData GraphData{Graph.GetVertexInterface()};
			GraphOperator->BindOutputs(GraphData.GetOutputs());
			const TDataReadReference<FDiscreteChannelAgnosticType> Output = GraphData.GetOutputs().GetDataReadReference<FDiscreteChannelAgnosticType>(AudioOutput);

			TArray<float> Energy;
			Energy.SetNumZeroed(Output->NumChannels());

			Spawn->TriggerFrame(0);
			for (int32 Block = 0; Block < NumBlocks; ++Block)
			{
				Table->RecycleAllRows();
				Execute(GraphOperator.Get());
				for (int32 Channel = 0; Channel < Output->NumChannels(); ++Channel)
				{
					for (const float Sample : Output->GetChannel(Channel))
					{
						Energy[Channel] += Sample * Sample;
					}
				}
				Spawn->AdvanceBlock();
			}
			return Energy;
		}

		// Each channel's gain from the format's own panner, as the node is meant to use it. Empty if the pan fails.
		TArray<float> ExpectedGains(const Audio::FDiscreteChannelTypeFamily& InFamily, float InPan)
		{
			TArray<float> Gains;
			const Audio::IDiscretePanner* Panner = InFamily.GetPanner();
			Audio::IDiscretePanner::FOutputParams Output;
			if (Panner && Panner->ComputeGains({ .AzimuthDegrees = NormalizedAzimuthToDegrees(InPan), .ElevationDegrees = 0, .bAllowAzimuthMirroring = true }, Output))
			{
				Gains.SetNumZeroed(InFamily.NumChannels());
				for (const Audio::IDiscretePanner::FPanResult& Result : Output.Results)
				{
					const int32 SpeakerIndex = InFamily.FindSpeakerIndex(Result.ChannelID);
					if (Gains.IsValidIndex(SpeakerIndex))
					{
						Gains[SpeakerIndex] += Result.Gain;
					}
				}
			}
			return Gains;
		}
	}

	// Mono used to read a second pan result that a one-speaker panner never returns.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMetasoundGranulatorPansOntoEveryResultTest,
		"Audio.Metasound.Nodes.Granulator.PansOntoEveryResultSpeaker",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FMetasoundGranulatorPansOntoEveryResultTest::RunTest(const FString&)
	{
		using namespace Private;
		using namespace Frontend;

		const FNodeClassRegistryKey Key(EMetasoundFrontendClassType::External, Granulator, 1, 0);
		FMetasoundFrontendClass NodeClass;
		if (!INodeClassRegistry::Get()->FindFrontendClassFromRegistered(Key, NodeClass))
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

		const FName Formats[] = { "Cat:Mono1Dot0", "Cat:Stereo2Dot0", "Cat:Surround5Dot1", "Cat:Surround7Dot1Dot4" };

		// The pin's documented points: left, centre, right, behind.
		const float Pans[] = { 0.f, 0.5f, 1.f, 1.5f };

		for (const FName Format : Formats)
		{
			const Audio::FChannelTypeFamily* Family = Audio::GetChannelRegistry().FindChannel(Format);
			const Audio::FDiscreteChannelTypeFamily* Discrete = Family ? Family->Cast<Audio::FDiscreteChannelTypeFamily>() : nullptr;
			if (Discrete == nullptr)
			{
				AddError(FString::Printf(TEXT("%s isn't a registered discrete format"), *Format.ToString()));
				continue;
			}

			for (const float Pan : Pans)
			{
				const TArray<float> Energy = RenderGrainEnergy(*this, Key, WaveAsset, Format, Pan);
				const TArray<float> Gains = ExpectedGains(*Discrete, Pan);
				if (Gains.Num() != Energy.Num())
				{
					AddError(FString::Printf(TEXT("%s pan %.2f: the panner failed or the channel count is off (%d gains, %d channels)"), *Format.ToString(), Pan, Gains.Num(), Energy.Num()));
					continue;
				}

				float TotalEnergy = 0.f;
				float TotalGainSquared = 0.f;
				for (int32 Channel = 0; Channel < Gains.Num(); ++Channel)
				{
					TotalEnergy += Energy[Channel];
					TotalGainSquared += Gains[Channel] * Gains[Channel];
				}
				if (TotalEnergy <= 0.f || TotalGainSquared <= 0.f)
				{
					AddError(FString::Printf(TEXT("%s pan %.2f rendered nothing or picked no speaker"), *Format.ToString(), Pan));
					continue;
				}

				// Every channel carries the same grain, so its share of the energy is its share of the squared gain.
				for (int32 Channel = 0; Channel < Gains.Num(); ++Channel)
				{
					TestNearlyEqual(FString::Printf(TEXT("%s pan %.2f channel %d energy share"), *Format.ToString(), Pan, Channel),
						Energy[Channel] / TotalEnergy, Gains[Channel] * Gains[Channel] / TotalGainSquared, 1e-3f);
				}
			}
		}

		return !HasAnyErrors();
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA
