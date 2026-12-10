// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundCatMixerNode.h"

#include "Algo/MaxElement.h"
#include "DSP/FloatArrayMath.h"
#include "MetasoundCatBreakNode.h"
#include "MetasoundChannelAgnosticType.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundFacade.h"
#include "MetasoundNodeConfigurationTestOptions.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundPrimitives.h"
#include "MetasoundStandardNodesCategories.h"
#include "MetasoundVertex.h"
#include "ChannelAgnostic/ChannelAgnosticTypeUtils.h"
#include "TypeFamily/ChannelTypeFamily.h"

#define LOCTEXT_NAMESPACE "MetasoundStandardNodes_CatMixerNode"

namespace Metasound
{
	namespace CatMixerPrivate
	{
		METASOUND_PARAM(OutputCat,			"Cat Out", "Channel Agnostic Output");
		
		class FCatMixerOperatorData final : public TOperatorData<FCatMixerOperatorData>
		{
		public:
			static const FLazyName OperatorDataTypeName;
			FCatMixerOperatorData(const FName InToMixType, const int32 InNumInputs, const EMetasoundChannelAgnosticNodeFormatChooser InFormatChosingMethod)
				: ToMixType(InToMixType)
				, NumInputs(InNumInputs)
				, FormatChoosingMethod(InFormatChosingMethod)
			{}
			FName ToMixType;
			int32 NumInputs = 1;
			EMetasoundChannelAgnosticNodeFormatChooser FormatChoosingMethod = EMetasoundChannelAgnosticNodeFormatChooser::Auto;
		};

		// Linkage.
		const FLazyName FCatMixerOperatorData::OperatorDataTypeName = TEXT("FCatMixerOperatorData");

		const FLazyName CatInputBaseName{"In"};
		const FLazyName GainInputBaseName{ "Gain" };

		static FName MakeCatInputVertexName(const int32 InIndex)
		{
			FName Name = CatInputBaseName;
			Name.SetNumber(InIndex);
			return Name;
		}

		static FName MakeGainInputVertexName(const int32 InIndex)
		{
			FName Name = GainInputBaseName;
			Name.SetNumber(InIndex);
			return Name;
		}

		static FInputDataVertex MakeInputCatVertex(const int32 InIndex, const FName InName, const FString& InFriendlyName)
		{
			const FName InputName = MakeCatInputVertexName(InIndex);
			const FText InputDisplayName = METASOUND_LOCTEXT_FORMAT("In_DisplayName", "{0}", FText::FromString(FString::Printf(TEXT("%s %d"), *InName.ToString(), InIndex)));
			return TInputDataVertex<FChannelAgnosticType>{InputName, FDataVertexMetadata{FText::FromString(*InFriendlyName), InputDisplayName}};
		}

		static FInputDataVertex MakeInputGainVertex(const int32 InIndex, const FName InName, const FString& InFriendlyName)
		{
			const FName InputName = MakeGainInputVertexName(InIndex);
			const FText InputDisplayName = METASOUND_LOCTEXT_FORMAT("In_DisplayName", "{0}", FText::FromString(FString::Printf(TEXT("%s %d"), *InName.ToString(), InIndex)));
			return TInputDataVertex<float>{InputName, FDataVertexMetadata{ FText::FromString(*InFriendlyName), InputDisplayName }, 1.0f};
		}

		static FVertexInterface GetVertexInterface(const int32 InNumInputs, const FName InOutputFormat)
		{
			FInputVertexInterface InputInterface;
			for (int32 i = 0; i < InNumInputs; i++)
			{
				InputInterface.Add(MakeInputCatVertex(i,CatInputBaseName, TEXT("Cat Input") ));
				InputInterface.Add(MakeInputGainVertex(i, GainInputBaseName, TEXT("Gain Input")));
			}

			FOutputVertexInterface OutputInterface;
			using namespace CatMixerPrivate;

			// Add base form as we can mix anything baby.
			OutputInterface.Add(
				TOutputDataVertex<FChannelAgnosticType>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputCat))
			);

			return FVertexInterface
				{
					MoveTemp(InputInterface),
					MoveTemp(OutputInterface)
				};
		}

		static const Audio::FChannelTypeFamily* FindHighestInputType(const TArray<FChannelAgnosticTypeReadRef>& Inputs)
		{
			if (const FChannelAgnosticTypeReadRef* Found = Algo::MaxElementBy(Inputs, [](const FChannelAgnosticTypeReadRef& i) { return i->NumChannels(); }) )
			{
				return &(*Found)->GetType();
			}
			return nullptr;
		}
		static const Audio::FChannelTypeFamily* FindLowestInputType(const TArray<FChannelAgnosticTypeReadRef>& Inputs)
		{
			if (const FChannelAgnosticTypeReadRef* Found = Algo::MinElementBy(Inputs, [](const FChannelAgnosticTypeReadRef& i) { return i->NumChannels(); }) )
			{
				return &(*Found)->GetType();
			}
			return nullptr;
		}
		
		static const Audio::FChannelTypeFamily* ChooseOutputFormat(
			const TArray<FChannelAgnosticTypeReadRef>& InOutputs, const Audio::IChannelTypeRegistry& InRegistry, const FCatMixerOperatorData& InOperatorData, const FMetasoundEnvironment& InEnvironment)
		{
			using enum EMetasoundChannelAgnosticNodeFormatChooser;
			switch (InOperatorData.FormatChoosingMethod)
			{
			case Source:
			{
				ensure(InEnvironment.Contains<FName>(Frontend::SourceInterface::Environment::SourceFormatName));
				return InRegistry.FindChannel(InEnvironment.GetValue<FName>(Frontend::SourceInterface::Environment::SourceFormatName));
			}
			case Auto:		return FindHighestInputType(InOutputs);
			case Custom:	return InRegistry.FindChannel(InOperatorData.ToMixType);
			default:		checkNoEntry();
			}
			return nullptr;
		}
		static const Audio::FChannelTypeFamily* ResolveOutputFormat(
		const TArray<FChannelAgnosticTypeReadRef>& InOutputs, const Audio::IChannelTypeRegistry& InRegistry, const FCatMixerOperatorData& InOperatorData, const FMetasoundEnvironment& InEnvironment)
		{
			if (const Audio::FChannelTypeFamily* Found = ChooseOutputFormat(InOutputs, InRegistry, InOperatorData, InEnvironment ))
			{
				return InRegistry.FindConcreteChannel(Found->GetName());
			}
			return nullptr;
		}
	}
	
	class FCatMixerOperator final : public TExecutableOperator<FCatMixerOperator>
	{
	public:
		FCatMixerOperator(TArray<FFloatReadRef>&& InGains, TArray<FChannelAgnosticTypeReadRef>&& InInputCat,
			FChannelAgnosticTypeWriteRef&& InOutputCat, FChannelAgnosticTypeWriteRef&& InTranscodeScratch,
			const FOperatorSettings& InSettings, const CatMixerPrivate::FCatMixerOperatorData& InOpData)
			: Gains(MoveTemp(InGains))
			, Inputs(MoveTemp(InInputCat))
			, Outputs(MoveTemp(InOutputCat))
			, Settings(InSettings)
			, TranscodeScratch(MoveTemp(InTranscodeScratch))
		{
			PrevGains.Reset(Gains.Num());
			for (FFloatReadRef& Gain : Gains)
			{
				PrevGains.Add(*Gain);
			}
			UpdateTranscoders();
		}
		virtual ~FCatMixerOperator() override = default;

		static const FNodeClassMetadata& GetNodeInfo()
		{
			static const FName DefaultOutputFormat = TEXT("Cat");
			static const FNodeClassMetadata Metadata = CreateNodeClassMetadata
			(
				FName(TEXT("CAT Mixer Node")),
				METASOUND_LOCTEXT("Metasound_CatMixerNodeDisplayName", "CAT Mixer Node"),
				METASOUND_LOCTEXT("Metasound_CatMixerNodeDescription", "Mixes audio inputs of any channel format"),
				CatMixerPrivate::GetVertexInterface(1, DefaultOutputFormat)
			);
			return Metadata;
		}
				
		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace CatMixerPrivate;

			const FCatMixerOperatorData* OperatorData = CastOperatorData<const FCatMixerOperatorData>(InParams.Node.GetOperatorData().Get());
			if (!OperatorData)
			{
				return MakeUnique<FNoOpOperator>();
			}
			
			// inputs.
			TArray<FChannelAgnosticTypeReadRef> Inputs;
			TArray<FFloatReadRef> Gains;
			for (int32 i = 0; i < OperatorData->NumInputs; ++i)
			{
				Inputs.Emplace(InParams.InputData.GetOrCreateDefaultDataReadReference<FChannelAgnosticType>(MakeCatInputVertexName(i), InParams.OperatorSettings));
				Gains.Emplace(InParams.InputData.GetOrCreateDefaultDataReadReference<float>(MakeGainInputVertexName(i), InParams.OperatorSettings));
			}

			// output.
			const Audio::FChannelTypeFamily* Resolved = ResolveOutputFormat(Inputs,Audio::GetChannelRegistry(), *OperatorData, InParams.Environment);
			if (!Resolved)
			{
				return MakeUnique<FNoOpOperator>();
			}

			TDataWriteReference<FChannelAgnosticType> CatOut = FChannelAgnosticTypeWriteRef::CreateNew(InParams.OperatorSettings, Resolved->GetName());
			TDataWriteReference<FChannelAgnosticType> TranscodeScratch = FChannelAgnosticTypeWriteRef::CreateNew(InParams.OperatorSettings, Resolved->GetName());

			// Make the node.
			return MakeUnique<FCatMixerOperator>(
				MoveTemp(Gains),
				MoveTemp(Inputs),
				MoveTemp(CatOut),
				MoveTemp(TranscodeScratch),
				InParams.OperatorSettings,
				*OperatorData
			);
		}

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace CatMixerPrivate;
			for (int32 i = 0; i < Inputs.Num(); i++)
			{
				InOutVertexData.BindReadVertex(MakeCatInputVertexName(i), Inputs[i]);
				InOutVertexData.BindReadVertex(MakeGainInputVertexName(i), Gains[i]);
			}

			// The output format was chosen at build and stays, so only the inputs decide the transcoders.
			UpdateTranscoders();
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace CatMixerPrivate;
			InOutVertexData.BindWriteVertex(METASOUND_GET_PARAM_NAME(OutputCat), Outputs);
		}

		void Reset(const FResetParams& InParams)
		{
			TranscodeScratch->SetAudioBufferTable(InParams.OperatorSettings.GetAudioBufferTable());

			Outputs->Zero();
			for (int32 i = 0; i < Inputs.Num(); i++)
			{
				PrevGains[i] = 0.f;
			}
		}

		// A transcoder is built for one input format, so an input rebound to another format needs a new one.
		void UpdateTranscoders()
		{
			Transcoders.SetNum(Inputs.Num());
			TranscoderInputFormats.SetNum(Inputs.Num());
			for (int32 i = 0; i < Inputs.Num(); ++i)
			{
				const FName InputFormat = Inputs[i]->GetType().GetName();
				if (TranscoderInputFormats[i] == InputFormat)
				{
					continue;
				}
				TranscoderInputFormats[i] = InputFormat;

				Transcoders[i] = Audio::FTranscoderResolver::Resolve(
					Inputs[i]->GetType(),
					{
						.ToType = Outputs->GetType(),
						.TranscodeMethod = Audio::EChannelTranscodeMethod::MixUpOrDown,
						.MixMethod = Audio::EChannelMapMonoUpmixMethod::EqualPower
					});

				// Not every pair of formats has a transcoder (nothing converts to composite yet). Execute
				// skips the ones that don't, rather than calling an unbound TFunction.
				UE_CLOGF(!Transcoders[i], LogMetaSound, Warning, "No transcoder from %ls to %ls; that input will not be mixed.",
					*InputFormat.ToString(), *Outputs->GetType().GetName().ToString());
			}
		}

		static void MixInDiscreteCat(const FChannelAgnosticType& InSrc, FChannelAgnosticType& InDst, const float InStartGain, const float InEndGain)
		{
			// these are the same format now as they've been transcoded.
			check(InSrc.NumChannels() == InDst.NumChannels());
			check(InSrc.IsA(InDst.GetType().GetName()));
			
			const int32 NumChannels = InSrc.NumChannels();
			for (int32 i = 0; i < NumChannels; ++i)
			{
				const TArrayView<const float> Src = InSrc.GetChannel(i);
				if (Src.IsEmpty())
				{
					continue;
				}

				const TArrayView<float> Dst = InDst.GetOrCreateChannel(i);
				Audio::ArrayMixIn(Src, Dst, InStartGain, InEndGain);
			}
		}
		
		void Execute()
		{
			using namespace Audio;

			// Always zero the output to start.
			Outputs->Zero();

			for (int32 i = 0; i < Inputs.Num(); i++)
			{
				if (!Transcoders[i])
				{
					// Kept current, so an input that becomes mixable again doesn't fade in from a stale gain.
					PrevGains[i] = *Gains[i];
					continue;
				}

				const FChannelAgnosticTypeReadRef& Input = Inputs[i];
				const float PrevGainValue = PrevGains[i];
				const float GainValue = *Gains[i];

				// Silent now and last block, or absent, so nothing to transcode or mix. A transcode of an absent input
				// would write zeros and stop the absence propagating.
				if ((PrevGainValue == 0.0f && GainValue == 0.0f) || Input->IsFullyAbsent())
				{
					PrevGains[i] = GainValue;
					continue;
				}
				{
					FChannelAgnosticUtils::Transcode(Transcoders[i], *Input, *TranscodeScratch);
				}

				// Mix scratch buffer into results. (lerp previous gain and current to avoid zippering).
				MixInDiscreteCat(*TranscodeScratch, *Outputs , PrevGainValue, GainValue);

				// When the formats match, the transcode lends the scratch this input's own rows rather than copying them.
				// Give them back now: writing into a borrowed row for the next input would force a copy, and holding it stops
				// a downstream node taking the row over. Rows the transcode wrote itself stay for the next input to reuse.
				if (TranscodeScratch->SharesAnyRow())
				{
					TranscodeScratch->Zero();
				}

				PrevGains[i] = GainValue;
			}
		}
		
	private:

		TArray<FFloatReadRef> Gains;
		TArray<float> PrevGains;
		TArray<FChannelAgnosticTypeReadRef> Inputs;
		FChannelAgnosticTypeWriteRef Outputs;
		FOperatorSettings Settings;
		TArray<Audio::ChannelAgnosticTranscoder::FTranscoder> Transcoders;
		TArray<FName> TranscoderInputFormats;
		FChannelAgnosticTypeWriteRef TranscodeScratch;

		static FNodeClassMetadata CreateNodeClassMetadata(const FName& InOperatorName, const FText& InDisplayName, const FText& InDescription, const FVertexInterface& InDefaultInterface)
		{
			FNodeClassMetadata Metadata
			{
				FNodeClassName { "CatAudioMixer", InOperatorName, FName() },
				1, // Major Version
				0, // Minor Version
				InDisplayName,
				InDescription,
				PluginAuthor,
				PluginNodeMissingPrompt,
				InDefaultInterface,
				{ NodeCategories::Mix },
				{ METASOUND_LOCTEXT("Metasound_AudioMixerKeyword", "Mixer") },
				FNodeDisplayStyle{}
			};

			EnumAddFlags(Metadata.AccessFlags, Metasound::ENodeClassAccessFlags::Experimental);
			return Metadata;
		}
	}; // class FCatMixerOperator

	using FCatMixerNode = TNodeFacade<FCatMixerOperator>;

	// register node config.	
	METASOUND_REGISTER_NODE_AND_CONFIGURATION(FCatMixerNode, FMetaSoundCatMixingNodeConfiguration);
	
} // namespace Metasound

TInstancedStruct<FMetasoundFrontendClassInterface> FMetaSoundCatMixingNodeConfiguration::OverrideDefaultInterface(const FMetasoundFrontendClass& InNodeClass) const
{
	using namespace Metasound;
	using namespace CatMixerPrivate;
	return TInstancedStruct<FMetasoundFrontendClassInterface>::Make(
		FMetasoundFrontendClassInterface::GenerateClassInterface(
				GetVertexInterface(NumInputs, CustomMixFormat )
				));
}

TSharedPtr<const Metasound::IOperatorData> FMetaSoundCatMixingNodeConfiguration::GetOperatorData() const
{
	using namespace Metasound::CatMixerPrivate;
	return MakeShared<FCatMixerOperatorData>(CustomMixFormat, NumInputs, FormatChoosingMethod);
}

#if WITH_DEV_AUTOMATION_TESTS
TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> FMetaSoundCatMixingNodeConfiguration::CreateTestConfigurations(const FMetasoundFrontendClass& InNodeClass) const
{
	// Two independent axes: NumInputs reshapes the interface (In N / Gain N pairs), and every format
	// the Custom dropdown offers should mix. Cover the formats at a real mix width and the widths at
	// the default format rather than crossing them. Custom pins the format so operator creation does
	// not depend on the source environment.
	FMetaSoundCatMixingNodeConfiguration Seed;
	Seed.FormatChoosingMethod = EMetasoundChannelAgnosticNodeFormatChooser::Custom;
	Seed.NumInputs = 2;

	TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> Configurations =
		Metasound::Experimental::Test::CreateChooserOptionConfigurations(GET_MEMBER_NAME_CHECKED(FMetaSoundCatMixingNodeConfiguration, CustomMixFormat), Seed);

#if WITH_EDITORONLY_DATA
	// Hidden formats aren't offered, but saved graphs can still mix in them.
	for (const TSharedRef<const Audio::FChannelTypeFamily>& Format : Audio::GetChannelRegistry().GetAllChannelFormats())
	{
		if (Format->IsHiddenInEditor() && !Format->IsAbstract())
		{
			Configurations.Add_GetRef(TInstancedStruct<FMetaSoundFrontendNodeConfiguration>::Make<FMetaSoundCatMixingNodeConfiguration>(Seed))
				.GetMutable<FMetaSoundCatMixingNodeConfiguration>().CustomMixFormat = Format->GetName();
		}
	}
#endif // WITH_EDITORONLY_DATA

	for (const int32 NumInputsToTest : { 1, 3 })
	{
		FMetaSoundCatMixingNodeConfiguration& Value = Configurations.Add_GetRef(TInstancedStruct<FMetaSoundFrontendNodeConfiguration>::Make<FMetaSoundCatMixingNodeConfiguration>(Seed))
			.GetMutable<FMetaSoundCatMixingNodeConfiguration>();
		Value.NumInputs = NumInputsToTest;
	}

	return Configurations;
}
#endif // WITH_DEV_AUTOMATION_TESTS

#undef LOCTEXT_NAMESPACE // "MetasoundStandardNodes_CatMixerNode"
