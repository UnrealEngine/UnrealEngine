// Copyright Epic Games, Inc. All Rights Reserved.


#include "MetasoundChannelAgnosticType.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundFacade.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundPrimitives.h"
#include "MetasoundStandardNodesNames.h"
#include "MetasoundVertex.h"
#include "TypeFamily/ChannelTypeFamily.h"

#define LOCTEXT_NAMESPACE "MetasoundStandardNodes_CatTestingNode"

namespace Metasound
{
	namespace FCatTestingNodePrivate
	{
		METASOUND_PARAM(InputNumChannels, "NumChannels", "Number of cat channels to generate");
		METASOUND_PARAM(OutputCat, "Output", "Channel Agnostic Output");
	}

	class FCatTestingOperator final : public TExecutableOperator<FCatTestingOperator>
	{
	public:
		FCatTestingOperator(const FBuildOperatorParams& InParams, FInt32ReadRef&& InNumChannels)
			: NumChannels(MoveTemp(InNumChannels))
			, SampleRate(InParams.OperatorSettings.GetSampleRate())
			, NumFramesPerBlock(InParams.OperatorSettings.GetNumFramesPerBlock())
			, Outputs(FChannelAgnosticTypeWriteRef::CreateNew(InParams.OperatorSettings))	// Default create until we bind.
			, Settings(InParams.OperatorSettings)
		{}
		virtual ~FCatTestingOperator() override = default;

		static const FVertexInterface& GetDefaultInterface()
		{
			using namespace FCatTestingNodePrivate;
			
			auto CreateDefaultInterface = []()-> FVertexInterface
			{
				// inputs
				FInputVertexInterface InputInterface;

				InputInterface.Add(TInputConstructorVertex<int32>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputNumChannels)));

				// outputs
				FOutputVertexInterface OutputInterface;
				OutputInterface.Add(TOutputDataVertex<FChannelAgnosticType>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputCat)));

				return FVertexInterface(InputInterface, OutputInterface);
			}; // end lambda: CreateDefaultInterface()

			static const FVertexInterface DefaultInterface = CreateDefaultInterface();
			return DefaultInterface;
		}

		static const FVertexInterface& DeclareVertexInterface()
		{
			auto CreateDefaultInterface = []()-> FVertexInterface
			{
				using namespace FCatTestingNodePrivate;
				static constexpr int32 DefaultNumChannels = 1;

				const FInputVertexInterface InputInterface(
					TInputDataVertex<int32>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputNumChannels), DefaultNumChannels)
				);
				const FOutputVertexInterface OutputInterface;
				return FVertexInterface(InputInterface, OutputInterface);
			};

			static const FVertexInterface DefaultInterface = CreateDefaultInterface();
			return DefaultInterface;
		}

		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace FCatTestingNodePrivate;
			const FInputVertexInterfaceData& InputData = InParams.InputData;
			return MakeUnique<FCatTestingOperator>(
				InParams,
				InputData.GetOrCreateDefaultDataReadReference<int32>(FName(METASOUND_GET_PARAM_NAME(InputNumChannels)), InParams.OperatorSettings)
			);
		}

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace FCatTestingNodePrivate;
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputNumChannels), NumChannels);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace FCatTestingNodePrivate;

			// Find the matching format in registry. This should really use an FName chooser
			// TODO: switch this over, in mean time, use channel count to find appropriate format
			if (const Audio::FChannelTypeFamily* Type = Audio::GetChannelRegistry().FindChannelType(*NumChannels))
			{
				Outputs = FChannelAgnosticTypeWriteRef::CreateNew(Settings, Type->GetName().ToString());
			}
			
			InOutVertexData.BindWriteVertex(METASOUND_GET_PARAM_NAME(OutputCat), Outputs);
		}

		void Reset(const FResetParams&)
		{
			Execute();
		}

		float MakeTone(TArrayView<float> InBuffer, const int32 InFreq) const
		{
			float* Dst = InBuffer.GetData();
			const float PhaseStep = SampleRate / InFreq;;
			float Phase = 0.f;

			for (int32 Remaining = InBuffer.Num(); Remaining > 0; Remaining--)
			{
				*Dst++ = FMath::Sin(Phase * UE_TWO_PI);
				Phase += PhaseStep;
				Phase = Phase - static_cast<int32>(Phase);
			}
			return Phase;
		}
		
		void Execute()
		{
			check(*NumChannels == Outputs->NumChannels());
			check(NumFramesPerBlock == Outputs->NumFrames());

			// Create N channels of increasing frequency tones.
			for (int32 i = 0, Freq = 110; i < *NumChannels; ++i, Freq *=2)
			{
				MakeTone(Outputs->GetChannel(i),Freq);
			}
		}

		static const FNodeClassMetadata& GetNodeInfo()
		{
			// used if NumChannels > 2
			auto CreateNodeClassMetadataMultiChan = []() -> FNodeClassMetadata
			{
				const FName OperatorName = TEXT("Cat Testing Node");
				const FText NodeDisplayName = METASOUND_LOCTEXT("CatTestingNodeDisplayName", "Cat Testing Node");
				const FText NodeDescription = METASOUND_LOCTEXT("CatTestingNodeDescriptiong", "Cat Testing Node");
				const FVertexInterface NodeInterface = GetDefaultInterface();
				return  CreateNodeClassMetadata(OperatorName, NodeDisplayName, NodeDescription, NodeInterface);
			};
			static const FNodeClassMetadata Metadata = CreateNodeClassMetadataMultiChan();
			return Metadata;
		}


	private:
		FInt32ReadRef NumChannels;
		float SampleRate = 0.f;
		int32 NumFramesPerBlock = 0;
		FChannelAgnosticTypeWriteRef Outputs;
		FOperatorSettings Settings;

		static FNodeClassMetadata CreateNodeClassMetadata(const FName& InOperatorName, const FText& InDisplayName, const FText& InDescription, const FVertexInterface& InDefaultInterface)
		{
			FNodeClassMetadata Metadata
			{
				FNodeClassName { StandardNodes::Namespace, InOperatorName, StandardNodes::AudioVariant },
				1, // Major Version
				0, // Minor Version
				InDisplayName,
				InDescription,
				PluginAuthor,
				PluginNodeMissingPrompt,
				InDefaultInterface,
				{},
				{ METASOUND_LOCTEXT("Metasound_CatTestingNode", "Cat Testing") },
				FNodeDisplayStyle{}
			};

			return Metadata;
		}
	}; // class FCatMixerOperator

	using FCatTestingNode = TNodeFacade<FCatTestingOperator>;
	METASOUND_REGISTER_NODE(FCatTestingNode);

} // namespace Metasound

#undef LOCTEXT_NAMESPACE // "MetasoundStandardNodes_CatMixerNode"
