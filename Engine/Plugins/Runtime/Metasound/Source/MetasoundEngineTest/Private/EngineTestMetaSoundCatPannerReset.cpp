// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BufferTableLeverScope.h"
#include "DSP/AudioBufferLifetime.h"
#include "EngineTestMetaSoundAutomatedNodeTest.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundCatPannerNode.h"
#include "MetasoundFrontendGraphBuilder.h"
#include "MetasoundChannelAgnosticType.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundGraph.h"
#include "MetasoundOperatorBuilder.h"
#include "MetasoundOperatorBuilderSettings.h"
#include "MetasoundPrimitives.h"
#include "MetasoundVertexData.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA

namespace Metasound::Test::Nodes::CatPannerReset
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatPannerResetForgetsLastPanTest,
		"Audio.Metasound.Cat.PannerResetForgetsLastPan",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatPannerResetForgetsLastPanTest::RunTest(const FString&)
	{
		using namespace Frontend;

		const FVertexName AudioInput = TEXT("Input");
		const FVertexName AzimuthInput = TEXT("Azimuth");
		const FVertexName AudioOutput = TEXT("Output");
		constexpr float HardLeft = 0.0f;
		constexpr float HardRight = 1.0f;

		const EngineTest::FScopedBufferTableLever Lever(1);
		UTEST_TRUE("au.AudioBuffer.UseTable exists", Lever.IsValid());

		const FNodeClassRegistryKey Key(EMetasoundFrontendClassType::External, FNodeClassName{ TEXT("Experimental"), TEXT("CatPannerOperator"), NAME_None }, 1, 0);
		const TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = INodeClassRegistry::Get()->CreateFrontendNodeConfiguration(Key);
		const TUniquePtr<INode> Node = NodeTest::CreateConfiguredNode(Key, Configuration, TEXT("CatPanner"), FGuid::NewGuid());
		UTEST_TRUE("Created the CAT Panner", Node.IsValid());

		const FOperatorSettings DefaultSettings{48000, 100.f};
		const Audio::FAudioBufferTableRef Table = Audio::FAudioBufferTableRef::Acquire(64, DefaultSettings.GetNumFramesPerBlock());
		FOperatorSettings Settings = DefaultSettings;
		Settings.SetAudioBufferTable(Table.Get());

		FGraph Graph{FName("CatPanner.ResetForgetsLastPan"), FGuid::NewGuid()};
		Graph.AddInputDataDestination(*Node, AudioInput);
		Graph.AddInputDataDestination(*Node, AzimuthInput);
		Graph.AddOutputDataSource(*Node, AudioOutput);

		// Inline, so the panner copies it into its own rows rather than forwarding a row this test would have to refill.
		const FAudioBufferWriteRef InputAudio = FAudioBufferWriteRef::CreateNew(DefaultSettings);
		const FFloatWriteRef Azimuth = FFloatWriteRef::CreateNew(HardLeft);
		FAudioBufferReadRef AudioRead{InputAudio};
		FFloatReadRef AzimuthRead{Azimuth};
		FInputVertexInterfaceData GraphInputData{Graph.GetVertexInterface().GetInputInterface()};
		GraphInputData.BindReadVertex(AudioInput, AudioRead);
		GraphInputData.BindReadVertex(AzimuthInput, AzimuthRead);

		for (float& Sample : InputAudio->GetOrCreateView())
		{
			Sample = 1.0f;
		}

		const FMetasoundEnvironment Environment = EngineTest::GetSourceEnvironmentForTest();
		FBuildResults BuildResults;
		FOperatorBuilder Builder{FOperatorBuilderSettings::GetDefaultSettings()};
		const TUniquePtr<IOperator> GraphOperator = Builder.BuildGraphOperator(FBuildGraphOperatorParams{Graph, Settings, GraphInputData, Environment}, BuildResults);
		UTEST_TRUE("Built the CAT Panner graph", GraphOperator.IsValid());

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

		auto PeakOf = [&Output](const int32 InChannel)
		{
			float Peak = 0.0f;
			for (const float Sample : Output->GetChannel(InChannel))
			{
				Peak = FMath::Max(Peak, FMath::Abs(Sample));
			}
			return Peak;
		};

		// Long enough for the fade in to settle on a hard left pan.
		for (int32 Block = 0; Block < 4; ++Block)
		{
			Table->RecycleAllRows();
			Execute(GraphOperator.Get());
		}

		int32 LeftChannel = INDEX_NONE;
		for (int32 Channel = 0; Channel < Output->NumChannels(); ++Channel)
		{
			if (PeakOf(Channel) > 0.99f)
			{
				LeftChannel = Channel;
			}
		}
		UTEST_NOT_EQUAL("A hard left pan settles on one channel", LeftChannel, static_cast<int32>(INDEX_NONE));

		// The next voice arrives panned the other way. Reset renders its first block, so that block is what a fresh
		// operator would render: silence on the left, not a fade out from the last voice's gain of 1.
		*Azimuth = HardRight;
		Table->RecycleAllRows();

		// Delivery skips a buffer already on the same table, so a row written here keeps the input present through Reset.
		InputAudio->SetAudioBufferTable(Table.Get());
		for (float& Sample : InputAudio->GetOrCreateView())
		{
			Sample = 1.0f;
		}

		Reset(GraphOperator.Get(), IOperator::FResetParams{Settings, Environment});
		UTEST_TRUE("The input stayed present through Reset", !InputAudio->IsAbsent());
		UTEST_TRUE("The block Reset renders does not fade from the last voice's pan", PeakOf(LeftChannel) < 1.0e-4f);
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA
