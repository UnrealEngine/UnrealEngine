// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundCatBreakNode.h"

#include "ChannelAgnostic/ChannelAgnosticTypeUtils.h"
#include "MetasoundChannelAgnosticType.h"
#include "MetasoundDataReference.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundFacade.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundVertex.h"
#include "Misc/Optional.h"
#include "TypeFamily/ChannelTypeFamily.h"

#define LOCTEXT_NAMESPACE "MetasoundStandardNodes_CatBreakNode"

namespace Metasound
{
	class FChannelAgnosticType;
	struct FBuildOperatorParams;
	class FNodeFacade;

	namespace CatBreakNodePrivate
	{
		METASOUND_PARAM(InputFromCat,			"Input", "Audio to break");

		static FName GetOutputPinName(const int32 InIndex, const Audio::FChannelTypeFamily& InFormat)
		{
			if (TOptional<Audio::FChannelTypeFamily::FChannelName> Names = InFormat.GetChannelName(InIndex); Names.IsSet())
			{
				return Names->Name;
			}
			const FName Output(TEXT("Output"), InIndex);
			return Output;
		}


		FOutputDataVertex MakeOutputDataVertex(const FName InName, const FText& InDisplayName)
		{

			const FText Tooltip = METASOUND_LOCTEXT_FORMAT(
				"Tooltip_{0}", "Channel {0}", FText::FromName(InName));
			
			return FOutputDataVertex
			{
				InName,
				GetMetasoundDataTypeName<FAudioBuffer>(),
				FDataVertexMetadata
				{
					.Description = Tooltip,
					.DisplayName = InDisplayName,
					.bIsAdvancedDisplay = false
				},
				EVertexAccessType::Reference
			};
		}
		
		
		FVertexInterface MakeClassInterface(const FName Format)
		{
			const Audio::FChannelTypeFamily* Found = Audio::GetChannelRegistry().FindConcreteChannel(Format);
			if (!Found)
			{
				return {};
			}
			const int32 NumChannels = Found->NumChannels();

			FInputVertexInterface InputInterface;
            InputInterface.Add(FInputDataVertex(METASOUND_GET_PARAM_NAME(InputFromCat), Format, METASOUND_GET_PARAM_METADATA(InputFromCat), EVertexAccessType::Reference));
			
			FOutputVertexInterface OutputInterface;
			for (int32 ChannelIndex = 0; ChannelIndex < NumChannels; ++ChannelIndex )
			{
				if (TOptional<Audio::FChannelTypeFamily::FChannelName> Name = Found->GetChannelName(ChannelIndex); Name.IsSet())
				{
					OutputInterface.Add(MakeOutputDataVertex(Name->Name, Name->FriendlyName));
				}
				else
				{
					const FName ChannelName(TEXT("Output"), ChannelIndex);
					OutputInterface.Add(MakeOutputDataVertex(ChannelName, FText::AsNumber(ChannelIndex)));	
				}
			}
			return{
				MoveTemp(InputInterface),
				MoveTemp(OutputInterface)
			};
		}

		static bool IsSettableVertex(FName InVertexName, EVertexDirection InDirection)
		{
			return (InDirection == EVertexDirection::Input) && (InVertexName == METASOUND_GET_PARAM_NAME(InputFromCat));
		}

		class FCatBreakOperatorData final : public TOperatorData<FCatBreakOperatorData>
		{
		public:
			// The OperatorDataTypeName is used when downcasting an IOperatorData to ensure
			// that the downcast is valid.
			static const FLazyName OperatorDataTypeName;

			explicit FCatBreakOperatorData(const FName& InToTypeName, const Audio::EChannelTranscodeMethod InMethod, const Audio::EChannelMapMonoUpmixMethod InMixMethod)
				: ToTypeName(InToTypeName)
				, TranscodeMethod(InMethod)
				, MixMethod(InMixMethod)
			{}
			const FName& GetToType() const
			{
				return ToTypeName;
			}
			Audio::EChannelTranscodeMethod GetTranscodeMethod() const
			{
				return TranscodeMethod;
			}
			Audio::EChannelMapMonoUpmixMethod GetMixMethod() const
			{
				return MixMethod;
			}
		private:
			FName ToTypeName;
			Audio::EChannelTranscodeMethod TranscodeMethod = Audio::EChannelTranscodeMethod::ChannelDrop;
			Audio::EChannelMapMonoUpmixMethod MixMethod = Audio::EChannelMapMonoUpmixMethod::EqualPower; 
		};

		// Linkage.
		const FLazyName FCatBreakOperatorData::OperatorDataTypeName = TEXT("FCatBreakOperatorData");

	}
	
	class FCatBreakOperator final : public TExecutableOperator<FCatBreakOperator>
	{
	public:
		using FTranscoder = Audio::ChannelAgnosticTranscoder::FTranscoder; 
		FCatBreakOperator(const FBuildOperatorParams& InParams, FChannelAgnosticTypeReadRef&& InInputCat, TArray<TDataWriteReference<FAudioBuffer>>&& InOutputVerticies,
			FTranscoder&& InTranscoder, const FName InFormat)
			: InputCat(MoveTemp(InInputCat))
			, OutputAudioVertices(MoveTemp(InOutputVerticies))
			, Settings(InParams.OperatorSettings)
			, Transcoder(InTranscoder)
			, Format(InFormat)
			, Scratch(InPlace, Settings, Format)
		{}
		virtual ~FCatBreakOperator() override = default;
		
		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace CatBreakNodePrivate;

			const FCatBreakOperatorData* CatBreakData = CastOperatorData<const FCatBreakOperatorData>(InParams.Node.GetOperatorData().Get());
			if (!CatBreakData)
			{
				return MakeUnique<FNoOpOperator>();
			}
			
			const FName OutputFormat = CatBreakData->GetToType();
			const FInputVertexInterfaceData& InputData = InParams.InputData;
			const Audio::FChannelTypeFamily* ConcreteToType = Audio::GetChannelRegistry().FindConcreteChannel(OutputFormat);
			if (!ConcreteToType)
			{
				// Throw editor error, we don't know the format.
				return MakeUnique<FNoOpOperator>();
			}

			// Create the input pin.
			TDataReadReference<FChannelAgnosticType> InputPin = InputData.GetOrCreateDefaultDataReadReference<FChannelAgnosticType>(
				METASOUND_GET_PARAM_NAME(InputFromCat), InParams.OperatorSettings);

			// Create output based on format.
			TArray<TDataWriteReference<FAudioBuffer>> OutputAudioVertices;
			for (int32 i = 0; i < ConcreteToType->NumChannels(); ++i)
			{
				OutputAudioVertices.Emplace(FAudioBufferWriteRef::CreateNew(InParams.OperatorSettings));
			}

			// Always ask for the transcoder 
			// In the trivial case where we are the same format, this will be just a memcpy.
			FTranscoder Transcoder = Audio::FTranscoderResolver::Resolve(
				InputPin->GetType(),
				{
					.ToType = *ConcreteToType,
					.TranscodeMethod = CatBreakData->GetTranscodeMethod(),
					.MixMethod = CatBreakData->GetMixMethod(),
				});
			
			return MakeUnique<FCatBreakOperator>(
				InParams,
				MoveTemp(InputPin),
				MoveTemp(OutputAudioVertices),
				MoveTemp(Transcoder),
				ConcreteToType->GetName()
			);
		}

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace CatBreakNodePrivate;
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputFromCat),InputCat);
		}
		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace CatBreakNodePrivate;
			for (int32 i = 0; i < OutputAudioVertices.Num(); i++)
			{
				InOutVertexData.BindWriteVertex(GetOutputPinName(i, InputCat->GetType()), OutputAudioVertices[i]);
			}
		}

		void Reset(const FResetParams& InParams)
		{
			// The scratch is on no vertex, so the graph's delivery does not reach it.
			Settings.SetAudioBufferTable(InParams.OperatorSettings.GetAudioBufferTable());
			Scratch->SetAudioBufferTable(Settings.GetAudioBufferTable());

			Execute();
		}

		void Execute()
		{
			using namespace Audio;
			using namespace CatBreakNodePrivate;
			if (Transcoder)
			{
				TArray<FAudioBuffer*, TInlineAllocator<Audio::MaxStackAudioBufferChannels>> Destinations;
				Destinations.Reserve(OutputAudioVertices.Num());
				for (const FAudioBufferWriteRef& Output : OutputAudioVertices)
				{
					Destinations.Add(&*Output);
				}

				if (!InputCat->TranscodeTo(Transcoder, Destinations))
				{
					TranscodeThroughScratch();
				}
			}
		}

		// Outputs are inline while the lever is off, so the transcoder can't write them directly.
		void TranscodeThroughScratch()
		{
			Audio::FChannelAgnosticUtils::Transcode(Transcoder, *InputCat, *Scratch);

			for (int32 Index = 0; Index < OutputAudioVertices.Num(); ++Index)
			{
				const TArrayView<const float> Source = Scratch->GetChannel(Index);
				const TArrayView<float> Destination = OutputAudioVertices[Index]->GetOrCreateView();
				if (Source.Num() == Destination.Num())
				{
					FMemory::Memcpy(Destination.GetData(), Source.GetData(), Destination.NumBytes());
				}
				else
				{
					FMemory::Memzero(Destination.GetData(), Destination.NumBytes());
				}
			}
		}
		
		static FNodeClassMetadata GetNodeInfo()
		{
			using namespace CatBreakNodePrivate;
			FNodeClassMetadata Metadata
			{
				FNodeClassName{ "Experimental", "CatBreakOperator", "" },
				1, // Major version
				0, // Minor version
				METASOUND_LOCTEXT("CatBreakNodeName", "CAT Break Node"),	
				METASOUND_LOCTEXT("CatBreakNodeNameDescription", "A Node that Breaks CATs"),	
				TEXT("UE"), // Author
				PluginNodeMissingPrompt, // Prompt if missing
				MakeClassInterface(Metasound::FDiscreteChannelAgnosticType::GetDefaultStereoCatFormatName()),
				{}
			};
			EnumAddFlags(Metadata.AccessFlags, Metasound::ENodeClassAccessFlags::Experimental);
			return Metadata;
		}
	private:
		FChannelAgnosticTypeReadRef InputCat;
		TArray<TDataWriteReference<FAudioBuffer>> OutputAudioVertices;
		FOperatorSettings Settings;
		FTranscoder Transcoder;
		FName Format;
		TOptional<FChannelAgnosticType> Scratch;
	}; // class FCatCastingOperator
		
	using FCatBreakNode = TNodeFacade<FCatBreakOperator>;

	// register node config.	
	METASOUND_REGISTER_NODE_AND_CONFIGURATION(FCatBreakNode, FMetaSoundCatBreakNodeConfiguration);
} // namespace Metasound


TInstancedStruct<FMetasoundFrontendClassInterface> FMetaSoundCatBreakNodeConfiguration::OverrideDefaultInterface(
	const FMetasoundFrontendClass& InNodeClass) const
{
	return TInstancedStruct<FMetasoundFrontendClassInterface>::Make(CreateClassInterface(Format));
}

FMetasoundFrontendClassInterface FMetaSoundCatBreakNodeConfiguration::CreateClassInterface(FName InFormat)
{
	return FMetasoundFrontendClassInterface::GenerateClassInterface(Metasound::CatBreakNodePrivate::MakeClassInterface(InFormat));
}

TSharedPtr<const Metasound::IOperatorData> FMetaSoundCatBreakNodeConfiguration::GetOperatorData() const
{
	return MakeShared<Metasound::CatBreakNodePrivate::FCatBreakOperatorData>(
		Format,
		static_cast<Audio::EChannelTranscodeMethod>(TranscodeMethod),
		static_cast<Audio::EChannelMapMonoUpmixMethod>(MixMethod)
	);
}

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
FMetaSoundFrontendSettableDataTypes FMetaSoundCatBreakNodeConfiguration::GetSettableVertexDataTypes(const FMetasoundFrontendClass& /*InClass*/,
	const FMetasoundFrontendNode& /*InNode*/, FName InVertexName, Metasound::EVertexDirection InDirection) const
{
	using namespace Metasound;

	if (!CatBreakNodePrivate::IsSettableVertex(InVertexName, InDirection))
	{
		return FMetaSoundFrontendSettableDataTypes::MakeFixed();
	}

	return FMetaSoundFrontendSettableDataTypes::MakePolymorphicConcrete(GetMetasoundDataTypeName<FChannelAgnosticType>());
}

bool FMetaSoundCatBreakNodeConfiguration::ResolveVertexDataType(const FMetasoundFrontendClass& InClass, const FMetasoundFrontendNode& InNode,
	FName InVertexName, Metasound::EVertexDirection InDirection, FName InDataType, FMetaSoundFrontendVertexDataTypeResolution& OutResolution) const
{
	if (!Super::ResolveVertexDataType(InClass, InNode, InVertexName, InDirection, InDataType, OutResolution))
	{
		return false;
	}

	// The format reshapes the interface. The interface diff also reports the requested vertex.
	OutResolution.Changes.Reset();
	AddInterfaceChanges(InClass.GetInterfaceForNode(InNode), CreateClassInterface(OutResolution.DataType), InVertexName, InDirection,
		OutResolution.Changes);
	return true;
}

bool FMetaSoundCatBreakNodeConfiguration::ApplyVertexDataType(const FMetasoundFrontendClass& /*InClass*/, const FMetasoundFrontendNode& /*InNode*/,
	FName /*InVertexName*/, Metasound::EVertexDirection /*InDirection*/, const FMetaSoundFrontendVertexDataTypeResolution& InResolution)
{
	Format = InResolution.DataType;
	return true;
}
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#undef LOCTEXT_NAMESPACE // 
