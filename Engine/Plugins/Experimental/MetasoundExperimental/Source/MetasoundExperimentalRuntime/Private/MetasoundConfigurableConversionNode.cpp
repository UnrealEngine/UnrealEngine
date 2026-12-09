// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/UnrealMemory.h"
#include "Internationalization/Text.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundBasicNode.h"
#include "MetasoundBuilderInterface.h"
#include "MetasoundDataFactory.h"
#include "MetasoundDataReference.h"
#include "MetasoundDynamicInterfaceNodeUpdate.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundExperimentalNodeUpdates.h"
#include "MetasoundFrontendModuleRegistrationMacros.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendNodesCategories.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundLog.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundOperatorInterface.h"
#include "MetasoundParamHelper.h"
#include "MetasoundPrimitives.h"
#include "MetasoundTime.h"
#include "MetasoundVertex.h"
#include "MetasoundVertexData.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

#define LOCTEXT_NAMESPACE "MetasoundExperimental_ConfigurableConversionNode"

namespace Metasound::Experimental
{
	namespace ConfigurableConversionNodePrivate
	{
		// Names and category match the Conversion<From>To<To> registrations this replaces, so a migrated node keeps
		// its connections and reads the same in the editor.
		METASOUND_PARAM(InputValue, "In", "Input value to convert.");
		METASOUND_PARAM(OutputValue, "Out", "The converted value.");

		// Unlike the single-variant configurable nodes, the input and output types vary independently, so each
		// vertex carries its own variant.
		const FLazyName FromVariantName{ "From" };
		const FLazyName ToVariantName{ "To" };
		const FMetasoundFrontendClassName ClassName{ "UE", "Conversion", "" };

		template<typename InFromType, typename InToType>
		struct TConversion
		{
			using FromType = InFromType;
			using ToType = InToType;
		};

		template<typename... ConversionTypes>
		struct TConversionList
		{
		};

		// Every combination the two variants can be set to, so no selection the editor offers, and none the automated
		// node tests enumerate, is left without an operator. The first six are the Conversion<From>To<To>
		// registrations this replaces. The rest follow the nearest existing rule: identical types pass through,
		// Float and Int32 cast as the primitive auto-converters do, and Int32 and Time reach Audio the way Float
		// does. The first entry is the default for an instance with no types bound, and has to match slot 0 of both
		// variants below.
		using FSupportedConversions = TConversionList<
			TConversion<float, FTime>,
			TConversion<FTime, float>,
			TConversion<int32, FTime>,
			TConversion<FTime, int32>,
			TConversion<float, FAudioBuffer>,
			TConversion<FAudioBuffer, float>,
			TConversion<float, float>,
			TConversion<int32, int32>,
			TConversion<FTime, FTime>,
			TConversion<FAudioBuffer, FAudioBuffer>,
			TConversion<float, int32>,
			TConversion<int32, float>,
			TConversion<int32, FAudioBuffer>,
			TConversion<FAudioBuffer, int32>,
			TConversion<FTime, FAudioBuffer>,
			TConversion<FAudioBuffer, FTime>>;

		// The Conversion<From>To<To> registrations this node replaces, which the node update maps across. Only these
		// ever shipped as their own classes, so the rest of FSupportedConversions has nothing to update from.
		using FReplacedConversions = TConversionList<
			TConversion<float, FTime>,
			TConversion<FTime, float>,
			TConversion<int32, FTime>,
			TConversion<FTime, int32>,
			TConversion<float, FAudioBuffer>,
			TConversion<FAudioBuffer, float>>;

		FNodeClassMetadata CreateConfigurableConversionNodeMetadata()
		{
			FClassInterface ClassInterface = CreateClassInterface(
				TInputVariantVertex<float, int32, FTime, FAudioBuffer>
				{
					METASOUND_GET_PARAM_NAME(InputValue),
					FromVariantName,
					METASOUND_GET_PARAM_METADATA(InputValue)
				},

				TOutputVariantVertex<FTime, float, int32, FAudioBuffer>
				{
					METASOUND_GET_PARAM_NAME(OutputValue),
					ToVariantName,
					METASOUND_GET_PARAM_METADATA(OutputValue)
				}
			);

			FNodeDisplayStyle DisplayStyle;
			DisplayStyle.bShowName = false;
			DisplayStyle.ImageName = TEXT("MetasoundEditor.Graph.Node.Conversion");
			DisplayStyle.bShowInputNames = false;
			DisplayStyle.bShowOutputNames = false;

			return FNodeClassMetadata
			{
				ClassName.ToNodeClassName(),
				1, // Major version
				0, // Minor version
				METASOUND_LOCTEXT("ConfigurableConversionNodeName", "Conversion"),
				METASOUND_LOCTEXT("ConfigurableConversionNodeDescription", "Converts the input value from one data type to another. Converting to Audio sets every sample to the value, converting from Audio averages the samples over the buffer."),
				TEXT("UE"),
				METASOUND_LOCTEXT("ConfigurableConversionPromptIfMissing", "Enable the MetaSoundExperimental Plugin"),
				MoveTemp(ClassInterface),
				{ NodeCategories::Conversions },
				{ METASOUND_LOCTEXT("ConfigurableConversionKeyword", "Convert") },
				DisplayStyle
			};
		}

		// Returns NAME_None while the vertex's variant has not been given a concrete type.
		FName GetBoundDataTypeName(const FVertexInterface& InInstanceInterface, const FVertexName& InVertexName, bool bInIsInput)
		{
			FName DataTypeName = NAME_None;
			if (bInIsInput)
			{
				if (const FInputDataVertex* Vertex = InInstanceInterface.GetInputInterface().Find(InVertexName))
				{
					DataTypeName = Vertex->DataTypeName;
				}
			}
			else
			{
				if (const FOutputDataVertex* Vertex = InInstanceInterface.GetOutputInterface().Find(InVertexName))
				{
					DataTypeName = Vertex->DataTypeName;
				}
			}

			return (DataTypeName == GVariantDataTypeName) ? FName(NAME_None) : DataTypeName;
		}
	}

	// Collapses the six Conversion<From>To<To> registrations, and covers the remaining combinations of the two
	// variants. The variant vertices resolve both types at operator creation, so one operator template covers all
	// of them.
	template<typename FromType, typename ToType>
	class TConfigurableConversionOperator : public TExecutableOperator<TConfigurableConversionOperator<FromType, ToType>>
	{
	public:
		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace ConfigurableConversionNodePrivate;

			TDataReadReference<FromType> InputValue = InParams.InputData.GetOrCreateDefaultDataReadReference<FromType>(
				METASOUND_GET_PARAM_NAME(InputValue), InParams.OperatorSettings);

			return MakeUnique<TConfigurableConversionOperator>(InParams.OperatorSettings, InputValue);
		}

		TConfigurableConversionOperator(const FOperatorSettings& InSettings, const TDataReadReference<FromType>& InInputValue)
			: InputValue(InInputValue)
			, OutputValue(TDataWriteReferenceFactory<ToType>::CreateAny(InSettings))
		{
			UpdateConverted();
		}

		virtual ~TConfigurableConversionOperator() = default;

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableConversionNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputValue), InputValue);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableConversionNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputValue), OutputValue);
		}

		void Execute()
		{
			UpdateConverted();
		}

		void Reset(const IOperator::FResetParams& InParams)
		{
			UpdateConverted();
		}

	private:
		void UpdateConverted()
		{
			if constexpr (std::is_same_v<FromType, FAudioBuffer> && std::is_same_v<ToType, FAudioBuffer>)
			{
				// An absent input converts to an absent output; a copy would write a block of zeros.
				if (InputValue->IsAbsent())
				{
					OutputValue->Zero();
					return;
				}

				const TArrayView<const float> InView = InputValue->GetView();
				const TArrayView<float> OutView = OutputValue->GetOrCreateView();

				// Both buffers are sized from the same operator settings, so a mismatch means the copy below would
				// read or write out of bounds rather than produce a wrong sample.
				if (ensure(InView.Num() == OutView.Num()))
				{
					FMemory::Memcpy(OutView.GetData(), InView.GetData(), InView.Num() * sizeof(float));
				}
			}
			else if constexpr (std::is_same_v<FromType, ToType>)
			{
				*OutputValue = *InputValue;
			}
			else if constexpr (std::is_same_v<ToType, FAudioBuffer>)
			{
				FillBuffer(*OutputValue, ToSampleValue(*InputValue));
			}
			else if constexpr (std::is_same_v<FromType, FAudioBuffer>)
			{
				const float Average = GetBufferAverage(*InputValue);

				if constexpr (std::is_same_v<ToType, float>)
				{
					*OutputValue = Average;
				}
				else if constexpr (std::is_same_v<ToType, int32>)
				{
					// Truncates toward zero, as the Float to Int32 auto-converter does.
					*OutputValue = static_cast<int32>(Average);
				}
				else if constexpr (std::is_same_v<ToType, FTime>)
				{
					*OutputValue = FTime(Average);
				}
				else
				{
					static_assert(sizeof(ToType) == 0, "Conversion pair is listed in FSupportedConversions but not implemented.");
				}
			}
			else if constexpr (std::is_same_v<FromType, float> && std::is_same_v<ToType, FTime>)
			{
				*OutputValue = FTime(*InputValue);
			}
			else if constexpr (std::is_same_v<FromType, int32> && std::is_same_v<ToType, FTime>)
			{
				*OutputValue = FTime(static_cast<float>(*InputValue));
			}
			else if constexpr (std::is_same_v<FromType, FTime> && std::is_same_v<ToType, float>)
			{
				*OutputValue = InputValue->GetSeconds();
			}
			else if constexpr (std::is_same_v<FromType, FTime> && std::is_same_v<ToType, int32>)
			{
				// Truncates toward zero, as ConversionTimeToInt32 did.
				*OutputValue = static_cast<int32>(InputValue->GetSeconds());
			}
			else if constexpr (std::is_same_v<FromType, float> && std::is_same_v<ToType, int32>)
			{
				// Truncates toward zero, as the Float to Int32 auto-converter does.
				*OutputValue = static_cast<int32>(*InputValue);
			}
			else if constexpr (std::is_same_v<FromType, int32> && std::is_same_v<ToType, float>)
			{
				*OutputValue = static_cast<float>(*InputValue);
			}
			else
			{
				static_assert(sizeof(FromType) == 0, "Conversion pair is listed in FSupportedConversions but not implemented.");
			}
		}

		static float ToSampleValue(float InValue)
		{
			return InValue;
		}

		static float ToSampleValue(int32 InValue)
		{
			return static_cast<float>(InValue);
		}

		static float ToSampleValue(const FTime& InValue)
		{
			return static_cast<float>(InValue.GetSeconds());
		}

		static void FillBuffer(FAudioBuffer& OutBuffer, float InValue)
		{
			const TArrayView<float> OutView = OutBuffer.GetOrCreateView();
			const int32 NumSamples = OutView.Num();

			// Raw pointer rather than the view: TArrayView::operator[] range checks on every access, which is not
			// worth paying per sample in a render loop.
			float* OutPtr = OutView.GetData();

			for (int32 Index = 0; Index < NumSamples; ++Index)
			{
				OutPtr[Index] = InValue;
			}
		}

		// Zero for an absent buffer rather than a sum of silence, or a division by zero, as ConversionAudioToFloat did.
		static float GetBufferAverage(const FAudioBuffer& InBuffer)
		{
			if (InBuffer.IsAbsent())
			{
				return 0.0f;
			}
			const TArrayView<const float> InView = InBuffer.GetView();

			float Sum = 0.0f;
			for (const float Sample : InView)
			{
				Sum += Sample;
			}

			return Sum / InView.Num();
		}

		TDataReadReference<FromType> InputValue;
		TDataWriteReference<ToType> OutputValue;
	};

	// TVariantNodeFacade dispatches on a single variant, so this node does the same job for its two: it reads the
	// type bound to each vertex and picks the operator for that pair.
	class FConfigurableConversionNode : public FBasicNode
	{
		class FFactory : public IOperatorFactory
		{
		public:
			virtual TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults) override
			{
				using namespace ConfigurableConversionNodePrivate;

				const FVertexInterface& InstanceInterface = InParams.Node.GetVertexInterface();
				FName FromTypeName = GetBoundDataTypeName(InstanceInterface, METASOUND_GET_PARAM_NAME(InputValue), /*bInIsInput*/ true);
				FName ToTypeName = GetBoundDataTypeName(InstanceInterface, METASOUND_GET_PARAM_NAME(OutputValue), /*bInIsInput*/ false);

				if (FromTypeName.IsNone() || ToTypeName.IsNone())
				{
					GetDefaultTypeNames(FromTypeName, ToTypeName, FSupportedConversions{});
					UE_LOGF(LogMetaSound, Verbose,
						"'%ls': no data type bound on one or both variants; falling back to '%ls' to '%ls'.",
						*InParams.Node.GetMetadata().ClassName.ToString(),
						*FromTypeName.ToString(),
						*ToTypeName.ToString());
				}

				TUniquePtr<IOperator> Result = CreateOperatorForTypes(FromTypeName, ToTypeName, InParams, OutResults, FSupportedConversions{});
				if (!Result)
				{
					UE_LOGF(LogMetaSound, Warning,
						"'%ls': no conversion from '%ls' to '%ls'; returning null operator.",
						*InParams.Node.GetMetadata().ClassName.ToString(),
						*FromTypeName.ToString(),
						*ToTypeName.ToString());
				}

				return Result;
			}

		private:
			// Fills only the names that are unbound, so a half-configured instance keeps the type it does have.
			template<typename FirstConversion, typename... RestConversions>
			static void GetDefaultTypeNames(FName& InOutFromTypeName, FName& InOutToTypeName, ConfigurableConversionNodePrivate::TConversionList<FirstConversion, RestConversions...>)
			{
				if (InOutFromTypeName.IsNone())
				{
					InOutFromTypeName = GetMetasoundDataTypeName<typename FirstConversion::FromType>();
				}
				if (InOutToTypeName.IsNone())
				{
					InOutToTypeName = GetMetasoundDataTypeName<typename FirstConversion::ToType>();
				}
			}

			template<typename... ConversionTypes>
			static TUniquePtr<IOperator> CreateOperatorForTypes(
				FName InFromTypeName,
				FName InToTypeName,
				const FBuildOperatorParams& InParams,
				FBuildResults& OutResults,
				ConfigurableConversionNodePrivate::TConversionList<ConversionTypes...>)
			{
				TUniquePtr<IOperator> Result;

				auto TryCreate = [&]<typename ConversionType>() -> bool
				{
					using FromType = typename ConversionType::FromType;
					using ToType = typename ConversionType::ToType;

					if (GetMetasoundDataTypeName<FromType>() == InFromTypeName && GetMetasoundDataTypeName<ToType>() == InToTypeName)
					{
						Result = TConfigurableConversionOperator<FromType, ToType>::CreateOperator(InParams, OutResults);
						return true;
					}
					return false;
				};
				(TryCreate.template operator()<ConversionTypes>() || ...);

				return Result;
			}
		};

	public:
		static FNodeClassMetadata CreateNodeClassMetadata()
		{
			return ConfigurableConversionNodePrivate::CreateConfigurableConversionNodeMetadata();
		}

		FConfigurableConversionNode(const FNodeData& InNodeData, const TSharedRef<const FNodeClassMetadata>& InClassMetadata)
			: FBasicNode(InNodeData, InClassMetadata)
			, Factory(MakeShared<FFactory, ESPMode::ThreadSafe>())
		{
		}

		virtual ~FConfigurableConversionNode() = default;

		virtual FOperatorFactorySharedRef GetDefaultOperatorFactory() const override
		{
			return Factory;
		}

	private:
		TSharedRef<IOperatorFactory, ESPMode::ThreadSafe> Factory;
	};

	METASOUND_REGISTER_NODE(FConfigurableConversionNode);

	namespace ConfigurableConversionNodePrivate
	{
		// Converters this node took the pairs over from, so unregistering hands them back.
		TArray<TPair<Frontend::FConverterNodeClassRegistryKey, Frontend::FConverterNodeClassInfo>> DisplacedConverters;

		template<typename... ConversionTypes>
		TArray<Frontend::FConverterNodeClassRegistryKey> MakeConverterKeys(TConversionList<ConversionTypes...>)
		{
			TArray<Frontend::FConverterNodeClassRegistryKey> Keys;
			auto AddKey = [&Keys]<typename ConversionType>()
			{
				using FromType = typename ConversionType::FromType;
				using ToType = typename ConversionType::ToType;

				// Identical types connect directly, so the editor never asks for a converter between them.
				if constexpr (!std::is_same_v<FromType, ToType>)
				{
					Keys.Add({ GetMetasoundDataTypeName<FromType>(), GetMetasoundDataTypeName<ToType>() });
				}
			};
			(AddKey.template operator()<ConversionTypes>(), ...);

			return Keys;
		}

		Frontend::FConverterNodeClassInfo GetConverterInfo()
		{
			return
			{
				METASOUND_GET_PARAM_NAME(InputValue),
				METASOUND_GET_PARAM_NAME(OutputValue),
				Frontend::FNodeClassRegistryKey(CreateConfigurableConversionNodeMetadata())
			};
		}

		bool RegisterConverters(const Frontend::FModuleInfo&)
		{
			using namespace Frontend;

			INodeClassRegistry& Registry = INodeClassRegistry::GetChecked();
			const FConverterNodeClassInfo ConverterInfo = GetConverterInfo();

			bool bRegistered = true;
			for (const FConverterNodeClassRegistryKey& Key : MakeConverterKeys(FSupportedConversions{}))
			{
				// The editor inserts the first candidate that connects, so anything registered earlier for the pair
				// would win over this node.
				for (const FConverterNodeClassInfo& Existing : Registry.GetPossibleConverterNodes(Key.FromDataType, Key.ToDataType))
				{
					if (Registry.UnregisterConversionNode(Key, Existing.NodeKey))
					{
						DisplacedConverters.Emplace(Key, Existing);
					}
				}

				bRegistered &= Registry.RegisterConversionNode(Key, ConverterInfo);
			}

			return bRegistered;
		}

		bool UnregisterConverters(const Frontend::FModuleInfo&)
		{
			using namespace Frontend;

			INodeClassRegistry& Registry = INodeClassRegistry::GetChecked();
			const FNodeClassRegistryKey NodeKey = GetConverterInfo().NodeKey;

			bool bUnregistered = true;
			for (const FConverterNodeClassRegistryKey& Key : MakeConverterKeys(FSupportedConversions{}))
			{
				bUnregistered &= Registry.UnregisterConversionNode(Key, NodeKey);
			}

			for (const TPair<FConverterNodeClassRegistryKey, FConverterNodeClassInfo>& Displaced : DisplacedConverters)
			{
				Registry.RegisterConversionNode(Displaced.Key, Displaced.Value);
			}
			DisplacedConverters.Empty();

			return bUnregistered;
		}

		METASOUND_IMPLEMENT_REGISTRATION_ACTION(ConfigurableConversionConverters, (&RegisterConverters), (&UnregisterConverters));
	}

#if WITH_EDITOR
	namespace ConfigurableConversionNodePrivate
	{
		// The replaced registrations carry both types in the class Name, e.g. {"UE", "ConversionFloatToTime", ""}.
		template<typename ConversionType>
		DynamicInterface::FVariantNodeUpdateEntry MakeConversionNodeUpdateEntry()
		{
			using FromType = typename ConversionType::FromType;
			using ToType = typename ConversionType::ToType;

			const FName OldName = *FString::Format(TEXT("Conversion{0}To{1}"), { GetMetasoundDataTypeString<FromType>(), GetMetasoundDataTypeString<ToType>() });

			return DynamicInterface::FVariantNodeUpdateEntry
			{
				FMetasoundFrontendClassName{ "UE", OldName, "" },
				1, // Old major version
				{
					{ FromVariantName, GetMetasoundDataTypeName<FromType>() },
					{ ToVariantName, GetMetasoundDataTypeName<ToType>() }
				}
			};
		}

		template<typename... ConversionTypes>
		TArray<DynamicInterface::FVariantNodeUpdateEntry> MakeConversionNodeUpdateEntries(TConversionList<ConversionTypes...>)
		{
			return { MakeConversionNodeUpdateEntry<ConversionTypes>()... };
		}
	}

	// Registered from FMetasoundExperimentalRuntimeModule::StartupModule, see MetasoundExperimentalNodeUpdates.h.
	namespace ConfigurableConversionNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs()
		{
			using namespace ConfigurableConversionNodePrivate;

			// The replacement keeps every vertex name, so no remap is needed.
			static const TArray<DynamicInterface::FNodeUpdateSpec> Specs = DynamicInterface::MakeVariantNodeUpdateSpecs(
				ClassName, /*NewMajorVersion*/ 1, MakeConversionNodeUpdateEntries(FReplacedConversions{}));

			return Specs;
		}
	}
#endif // WITH_EDITOR
}

#undef LOCTEXT_NAMESPACE // MetasoundExperimental_ConfigurableConversionNode
