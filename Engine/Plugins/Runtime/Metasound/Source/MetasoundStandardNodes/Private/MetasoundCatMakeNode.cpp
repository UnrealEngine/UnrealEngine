// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundCatMakeNode.h"

#include "MetasoundChannelAgnosticType.h"
#include "MetasoundDataReference.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundFacade.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundVertex.h"
#include "TypeFamily/ChannelTypeFamily.h"

#define LOCTEXT_NAMESPACE "MetasoundStandardNodes_CatMakeNode"

namespace Metasound
{
	class FChannelAgnosticType;
	struct FBuildOperatorParams;
	class FNodeFacade;

	namespace CatMakeNodePrivate
	{
		METASOUND_PARAM(InputFromCat,			"Input", "Audio to cast");
		METASOUND_PARAM(OutputToCat,			"Output", "Audio result");

		FInputDataVertex MakeInputDataVertex(const FName InName, const FText& InDisplayName)
		{

			const FText Tooltip = METASOUND_LOCTEXT_FORMAT(
				"Tooltip_{0}", "Channel {0}", FText::FromName(InName));
			
			return FInputDataVertex
			{
				InName,
				GetMetasoundDataTypeName<FAudioBuffer>(),
				FDataVertexMetadata
				{
					.Description = Tooltip,
					.DisplayName = InDisplayName,
					.bIsAdvancedDisplay = false
				}
			};
		}
		
		static FVertexInterface MakeClassInterface(const FName Format)
		{
			const Audio::FChannelTypeFamily* Found = Audio::GetChannelRegistry().FindConcreteChannel(Format);
			if (!Found)
			{
				return {};
			}
			const int32 NumChannels = Found->NumChannels();

			FInputVertexInterface InputInterface;
			for (int32 ChannelIndex = 0; ChannelIndex < NumChannels; ++ChannelIndex )
			{
				if (TOptional<Audio::FChannelTypeFamily::FChannelName> Name = Found->GetChannelName(ChannelIndex); Name.IsSet())
				{
					InputInterface.Add(MakeInputDataVertex(Name->Name, Name->FriendlyName));
				}
				else
				{
					const FName Input("In", ChannelIndex);
					InputInterface.Add(MakeInputDataVertex(Input, FText::AsNumber(ChannelIndex)));	
				}
			}
			
			// outputs
			FOutputVertexInterface OutputInterface;
			OutputInterface.Add(
				FOutputDataVertex(
					METASOUND_GET_PARAM_NAME(OutputToCat),
					Format,
					METASOUND_GET_PARAM_METADATA(OutputToCat),
					EVertexAccessType::Reference
				)
			);
			return{
				MoveTemp(InputInterface),
				MoveTemp(OutputInterface)
			};
		}

		static bool IsSettableVertex(FName InVertexName, EVertexDirection InDirection)
		{
			return (InDirection == EVertexDirection::Output) && (InVertexName == METASOUND_GET_PARAM_NAME(OutputToCat));
		}

		class FCatMakeOperatorData final : public TOperatorData<FCatMakeOperatorData>
		{
		public:
			// The OperatorDataTypeName is used when downcasting an IOperatorData to ensure
			// that the downcast is valid.
			static const FLazyName OperatorDataTypeName;

			explicit FCatMakeOperatorData(const FName& InToTypeName)
				: ToTypeName(InToTypeName)
			{}
			const FName& GetToType() const
			{
				return ToTypeName;
			}
		private:
			FName ToTypeName;
		};

		// Linkage.
		const FLazyName FCatMakeOperatorData::OperatorDataTypeName = TEXT("FCatMakeOperatorData");
	}
	
	class FCatMakeOperator final : public TExecutableOperator<FCatMakeOperator>
	{
	public:
		FCatMakeOperator(const FBuildOperatorParams& InParams, TArray<TDataReadReference<FAudioBuffer>>&& InInputs, FChannelAgnosticTypeWriteRef&& InOutputCat)
			: InputAudioVertices(MoveTemp(InInputs))
			, OutputCat(MoveTemp(InOutputCat))
			, Settings(InParams.OperatorSettings)
		{
		}
		virtual ~FCatMakeOperator() override = default;

		static FName GetPinName(const int32 InIndex, const Audio::FChannelTypeFamily& InFormat)
		{
			if (auto Names = InFormat.GetChannelName(InIndex))
			{
				return Names->Name;
			}
			FName Input;
			Input.SetNumber(InIndex);
			return Input;
		}
		
		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace CatMakeNodePrivate;

			const FCatMakeOperatorData* CatMakeData = CastOperatorData<const FCatMakeOperatorData>(InParams.Node.GetOperatorData().Get());
			if (!CatMakeData)
			{
				return MakeUnique<FNoOpOperator>();
			}
			const FName OutputFormat = CatMakeData->GetToType();
			const FInputVertexInterfaceData& InputData = InParams.InputData;
			const Audio::FChannelTypeFamily* ConcreteToType = Audio::GetChannelRegistry().FindConcreteChannel(OutputFormat);
			if (!ConcreteToType)
			{
				return MakeUnique<FNoOpOperator>();
			}

			// Set the number of inputs pins to match the output format.
			TArray<TDataReadReference<FAudioBuffer>> InputAudioVertices;
			for (int32 i = 0; i < ConcreteToType->NumChannels(); ++i)
			{
				InputAudioVertices.Emplace(InputData.GetOrCreateDefaultDataReadReference<FAudioBuffer>(GetPinName(i, *ConcreteToType), InParams.OperatorSettings));
			}
						
			// Make output CAT to match our configs settings. (use concrete form).
			FChannelAgnosticTypeWriteRef OutputPin = FChannelAgnosticTypeWriteRef::CreateNew(InParams.OperatorSettings, ConcreteToType->GetName());
			
			return MakeUnique<FCatMakeOperator>(
				InParams,
				MoveTemp(InputAudioVertices),
				MoveTemp(OutputPin)
			);
		}

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace CatMakeNodePrivate;
			for (int32 i = 0; i < InputAudioVertices.Num(); i++)
			{
				InOutVertexData.BindReadVertex(GetPinName(i, OutputCat->GetType()), InputAudioVertices[i]);
			}
		}
		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace CatMakeNodePrivate;
			InOutVertexData.BindWriteVertex(METASOUND_GET_PARAM_NAME(OutputToCat),OutputCat);
		}

		void Reset(const FResetParams& InParams)
		{
			// The operator cache resets with no table before pooling, and the output has no rows to write.
			if (InParams.OperatorSettings.GetAudioBufferTable())
			{
				Execute();
			}
		}

		void Execute()
		{
			for (int32 Index = 0; Index < InputAudioVertices.Num(); Index++)
			{
				if (OutputCat->ForwardChannelFrom(*InputAudioVertices[Index], Index))
				{
					continue;
				}

				// An inline input has no row to share, so copy it into one of our own. CAT channels only live on a table, so
				// an output without one fails the check below whatever the input.
				const TArrayView<const float> Src = InputAudioVertices[Index]->GetViewOrSilence();
				TArrayView<float> Dst = OutputCat->GetOrCreateChannel(Index);
				// Equality rather than <= on purpose: a short source would leave the tail of Dst holding the previous block.
				check(Src.Num() == Dst.Num());
				FMemory::Memcpy(Dst.GetData(), Src.GetData(), Src.Num() * sizeof(float));
			}
		}
		static FNodeClassMetadata GetNodeInfo()
		{
			using namespace CatMakeNodePrivate;
			static FName DefaultFormat = Metasound::FDiscreteChannelAgnosticType::GetDefaultCatFormatName();
			FNodeClassMetadata Metadata
			{
				FNodeClassName{ "Experimental", "CatMakeOperator", "" },
				1, // Major version
				0, // Minor version
				METASOUND_LOCTEXT("CatMakeNodeName", "CAT Make Node"),	
				METASOUND_LOCTEXT("CatMakeNodeNameDescription", "A Node that builds CATs"),	
				TEXT("UE"), // Author
				PluginNodeMissingPrompt, // Prompt if missing
				MakeClassInterface(DefaultFormat),
				{}
			};
			EnumAddFlags(Metadata.AccessFlags, Metasound::ENodeClassAccessFlags::Experimental);
			return Metadata;
		}
	private:
		TArray<TDataReadReference<FAudioBuffer>> InputAudioVertices;
		FChannelAgnosticTypeWriteRef OutputCat;
		FOperatorSettings Settings;
	}; // class FCatCastingOperator
		
	using FCatMakeNode = TNodeFacade<FCatMakeOperator>;

	// register node config.	
	METASOUND_REGISTER_NODE_AND_CONFIGURATION(FCatMakeNode, FMetaSoundCatMakeNodeConfiguration);
} // namespace Metasound


TInstancedStruct<FMetasoundFrontendClassInterface> FMetaSoundCatMakeNodeConfiguration::OverrideDefaultInterface(
	const FMetasoundFrontendClass& InNodeClass) const
{
	return TInstancedStruct<FMetasoundFrontendClassInterface>::Make(CreateClassInterface(Format));
}

FMetasoundFrontendClassInterface FMetaSoundCatMakeNodeConfiguration::CreateClassInterface(FName InFormat)
{
	return FMetasoundFrontendClassInterface::GenerateClassInterface(Metasound::CatMakeNodePrivate::MakeClassInterface(InFormat));
}

TSharedPtr<const Metasound::IOperatorData> FMetaSoundCatMakeNodeConfiguration::GetOperatorData() const
{
	return MakeShared<Metasound::CatMakeNodePrivate::FCatMakeOperatorData>(Format);
}

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
FMetaSoundFrontendSettableDataTypes FMetaSoundCatMakeNodeConfiguration::GetSettableVertexDataTypes(const FMetasoundFrontendClass& /*InClass*/,
	const FMetasoundFrontendNode& /*InNode*/, FName InVertexName, Metasound::EVertexDirection InDirection) const
{
	using namespace Metasound;

	if (!CatMakeNodePrivate::IsSettableVertex(InVertexName, InDirection))
	{
		return FMetaSoundFrontendSettableDataTypes::MakeFixed();
	}

	return FMetaSoundFrontendSettableDataTypes::MakePolymorphicConcrete(GetMetasoundDataTypeName<FChannelAgnosticType>());
}

bool FMetaSoundCatMakeNodeConfiguration::ResolveVertexDataType(const FMetasoundFrontendClass& InClass, const FMetasoundFrontendNode& InNode,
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

bool FMetaSoundCatMakeNodeConfiguration::ApplyVertexDataType(const FMetasoundFrontendClass& /*InClass*/, const FMetasoundFrontendNode& /*InNode*/,
	FName /*InVertexName*/, Metasound::EVertexDirection /*InDirection*/, const FMetaSoundFrontendVertexDataTypeResolution& InResolution)
{
	Format = InResolution.DataType;
	return true;
}
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#undef LOCTEXT_NAMESPACE // 
