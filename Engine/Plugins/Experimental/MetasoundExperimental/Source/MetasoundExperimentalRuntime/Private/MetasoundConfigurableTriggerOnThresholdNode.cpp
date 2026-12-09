// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundConfigurableTriggerOnThresholdNode.h"

#include "Internationalization/Text.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundBasicNode.h"
#include "MetasoundBuilderInterface.h"
#include "MetasoundConfigurableNodeUpdate.h"
#include "MetasoundDataTypeGetTraits.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundExperimentalNodeUpdates.h"
#include "MetasoundLog.h"
#include "MetasoundNodeConfigurationTestOptions.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundParamHelper.h"
#include "MetasoundPrimitives.h"
#include "MetasoundStandardNodesCategories.h"
#include "MetasoundTrigger.h"
#include "MetasoundTriggerOnThresholdTypes.h"
#include "MetasoundVertex.h"
#include "MetasoundVertexData.h"
#include "Templates/Greater.h"
#include "Templates/Less.h"

#define LOCTEXT_NAMESPACE "MetasoundExperimental_ConfigurableTriggerOnThresholdNode"

namespace Metasound::Experimental
{
	namespace ConfigurableTriggerOnThresholdNodePrivate
	{
		// Match UE.TriggerOnThreshold, so migrated nodes keep their connections.
		METASOUND_PARAM(InputValue, "In", "Input");
		METASOUND_PARAM(InputThreshold, "Threshold", "Trigger Threshold");
		METASOUND_PARAM(InputTriggerType, "Type", "Trigger Threshold Type");
		METASOUND_PARAM(OutputTrigger, "Out", "Output");

		const FMetasoundFrontendClassName ClassName{ "UE", "Trigger On Threshold", "" };

		// Threshold type for each In type.
		template<typename ValueType>
		struct TThresholdType
		{
			using Type = ValueType;
		};

		template<>
		struct TThresholdType<FAudioBuffer>
		{
			using Type = float;
		};

		// Calls InFunc for each supported In type until it returns true.
		template<typename FuncType>
		bool ForEachDataType(FuncType&& InFunc)
		{
			return InFunc.template operator()<float>()
				|| InFunc.template operator()<int32>()
				|| InFunc.template operator()<FAudioBuffer>();
		}

		template<typename ValueType>
		FVertexInterface CreatePairingVertexInterface()
		{
			using ThresholdType = typename TThresholdType<ValueType>::Type;

			// A float literal for every type, as UE.TriggerOnThreshold declared it.
			constexpr float DefaultThreshold = std::is_same_v<ThresholdType, int32> ? 1.f : 0.85f;

			// An audio input cannot take a default.
			auto CreateValueVertex = []()
			{
				if constexpr (std::is_same_v<ValueType, FAudioBuffer>)
				{
					return TInputDataVertex<FAudioBuffer>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputValue));
				}
				else
				{
					return TInputDataVertex<ValueType>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputValue), static_cast<ValueType>(0));
				}
			};

			// UE.TriggerOnThreshold's audio pairing declared no default, leaving the enum's own.
			auto CreateTypeVertex = []()
			{
				if constexpr (std::is_same_v<ValueType, FAudioBuffer>)
				{
					return TInputDataVertex<FEnumBufferTriggerType>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputTriggerType));
				}
				else
				{
					return TInputDataVertex<FEnumBufferTriggerType>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputTriggerType), static_cast<int32>(EBufferTriggerType::RisingEdge));
				}
			};

			return FVertexInterface(
				FInputVertexInterface(
					CreateValueVertex(),
					TInputDataVertex<ThresholdType>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputThreshold), DefaultThreshold),
					CreateTypeVertex()
				),
				FOutputVertexInterface(
					TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputTrigger))
				)
			);
		}

		TOptional<FVertexInterface> CreateVertexInterface(FName InDataTypeName)
		{
			TOptional<FVertexInterface> VertexInterface;
			ForEachDataType([&VertexInterface, InDataTypeName]<typename ValueType>()
			{
				if (GetMetasoundDataTypeName<ValueType>() != InDataTypeName)
				{
					return false;
				}

				VertexInterface = CreatePairingVertexInterface<ValueType>();
				return true;
			});

			return VertexInterface;
		}

		static bool IsInputValueVertex(FName InVertexName, EVertexDirection InDirection)
		{
			return InDirection == EVertexDirection::Input && InVertexName == METASOUND_GET_PARAM_NAME(InputValue);
		}
	}

	// Tests int32 and float once per block, and Audio once per frame.
	template<typename ValueType>
	class TConfigurableTriggerOnThresholdOperator : public TExecutableOperator<TConfigurableTriggerOnThresholdOperator<ValueType>>
	{
		using ThresholdType = typename ConfigurableTriggerOnThresholdNodePrivate::TThresholdType<ValueType>::Type;

		static constexpr bool bIsAudio = std::is_same_v<ValueType, FAudioBuffer>;

	public:
		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace ConfigurableTriggerOnThresholdNodePrivate;

			const FInputVertexInterfaceData& InputData = InParams.InputData;
			const FOperatorSettings& Settings = InParams.OperatorSettings;

			return MakeUnique<TConfigurableTriggerOnThresholdOperator>(
				Settings,
				InputData.GetOrCreateDefaultDataReadReference<ValueType>(METASOUND_GET_PARAM_NAME(InputValue), Settings),
				InputData.GetOrCreateDefaultDataReadReference<ThresholdType>(METASOUND_GET_PARAM_NAME(InputThreshold), Settings),
				InputData.GetOrCreateDefaultDataReadReference<FEnumBufferTriggerType>(METASOUND_GET_PARAM_NAME(InputTriggerType), Settings));
		}

		TConfigurableTriggerOnThresholdOperator(const FOperatorSettings& InSettings, const TDataReadReference<ValueType>& InValue,
			const TDataReadReference<ThresholdType>& InThreshold, const FBufferTriggerTypeReadRef& InTriggerType)
			: ValueInput(InValue)
			, ThresholdInput(InThreshold)
			, TriggerTypeInput(InTriggerType)
			, TriggerOutput(FTriggerWriteRef::CreateNew(InSettings))
		{
		}

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableTriggerOnThresholdNodePrivate;
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputValue), ValueInput);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputThreshold), ThresholdInput);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputTriggerType), TriggerTypeInput);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableTriggerOnThresholdNodePrivate;
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputTrigger), TriggerOutput);
		}

		void Execute()
		{
			TriggerOutput->AdvanceBlock();

			switch (*TriggerTypeInput)
			{
				case EBufferTriggerType::RisingEdge:
				default:
					GenerateOnEdge(TGreater<ThresholdType>{});
					break;

				case EBufferTriggerType::FallingEdge:
					GenerateOnEdge(TLess<ThresholdType>{});
					break;

				case EBufferTriggerType::AbsThreshold:
					GenerateOnAbsThreshold();
					break;
			}
		}

		void Reset(const IOperator::FResetParams& InParams)
		{
			TriggerOutput->Reset();
			bIsAboveAbsThreshold = false;
			LastValue = 0;
		}

	private:
		template<typename PredicateType>
		void GenerateOnEdge(const PredicateType& InPassesThreshold)
		{
			const ThresholdType Threshold = *ThresholdInput;

			if constexpr (bIsAudio)
			{
				// An absent input is silence crossing the threshold too, not a block to skip.
				const TArrayView<const float> FrameValues = ValueInput->GetViewOrSilence();
				for (int32 Frame = 0; Frame < FrameValues.Num(); ++Frame)
				{
					if (!InPassesThreshold(LastValue, Threshold) && InPassesThreshold(FrameValues[Frame], Threshold))
					{
						TriggerOutput->TriggerFrame(Frame);
					}

					LastValue = FrameValues[Frame];
				}
			}
			else
			{
				// Read once per block, so a crossing fires on frame 0.
				const ValueType Value = *ValueInput;
				if (!InPassesThreshold(LastValue, Threshold) && InPassesThreshold(Value, Threshold))
				{
					TriggerOutput->TriggerFrame(0);
				}

				LastValue = Value;
			}
		}

		// Fires on rising above the threshold in magnitude, then rearms once below it.
		void GenerateOnAbsThreshold()
		{
			const float Threshold = static_cast<float>(*ThresholdInput);
			const float ThresholdSquared = Threshold * Threshold;

			auto TestValue = [this, ThresholdSquared](float InFrameValue, int32 InFrame)
			{
				const float ValueSquared = InFrameValue * InFrameValue;
				if (ValueSquared > ThresholdSquared && !bIsAboveAbsThreshold)
				{
					bIsAboveAbsThreshold = true;
					TriggerOutput->TriggerFrame(InFrame);
				}
				else if (ValueSquared < ThresholdSquared && bIsAboveAbsThreshold)
				{
					bIsAboveAbsThreshold = false;
				}
			};

			if constexpr (bIsAudio)
			{
				const TArrayView<const float> FrameValues = ValueInput->GetViewOrSilence();
				for (int32 Frame = 0; Frame < FrameValues.Num(); ++Frame)
				{
					TestValue(FrameValues[Frame], Frame);
				}
			}
			else
			{
				TestValue(static_cast<float>(*ValueInput), 0);
			}
		}

		TDataReadReference<ValueType> ValueInput;
		TDataReadReference<ThresholdType> ThresholdInput;
		FBufferTriggerTypeReadRef TriggerTypeInput;

		FTriggerWriteRef TriggerOutput;

		bool bIsAboveAbsThreshold = false;
		ThresholdType LastValue = 0;
	};

	// Picks the operator from In's configured type.
	class FConfigurableTriggerOnThresholdNode : public FBasicNode
	{
		class FFactory : public IOperatorFactory
		{
		public:
			virtual TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults) override
			{
				using namespace ConfigurableTriggerOnThresholdNodePrivate;

				const FVertexInterface& VertexInterface = InParams.Node.GetVertexInterface();
				const FVertexName ValueVertexName = METASOUND_GET_PARAM_NAME(InputValue);
				const FName DataTypeName = VertexInterface.ContainsInputVertex(ValueVertexName)
					? VertexInterface.GetInputVertex(ValueVertexName).DataTypeName
					: FName();

				TUniquePtr<IOperator> Operator;
				ForEachDataType([&]<typename ValueType>()
				{
					if (GetMetasoundDataTypeName<ValueType>() != DataTypeName)
					{
						return false;
					}

					Operator = TConfigurableTriggerOnThresholdOperator<ValueType>::CreateOperator(InParams, OutResults);
					return true;
				});

				if (!Operator)
				{
					UE_LOGF(LogMetaSound, Error, "Trigger On Threshold node '%ls' has no operator for In data type '%ls'.",
						*InParams.Node.GetInstanceName().ToString(), *DataTypeName.ToString());
				}

				return Operator;
			}
		};

	public:
		static FNodeClassMetadata CreateNodeClassMetadata()
		{
			using namespace ConfigurableTriggerOnThresholdNodePrivate;

			return FNodeClassMetadata
			{
				ClassName.ToNodeClassName(),
				1, // Major version
				0, // Minor version
				METASOUND_LOCTEXT("ConfigurableTriggerOnThresholdNodeName", "Trigger On Threshold"),
				METASOUND_LOCTEXT("ConfigurableTriggerOnThresholdNodeDescription", "Trigger when input passes a given threshold."),
				TEXT("UE"),
				METASOUND_LOCTEXT("ConfigurableTriggerOnThresholdPromptIfMissing", "Enable the MetaSoundExperimental Plugin"),
				CreatePairingVertexInterface<float>(), // The configuration's default
				{ NodeCategories::Trigger }
			};
		}

		FConfigurableTriggerOnThresholdNode(const FNodeData& InNodeData, const TSharedRef<const FNodeClassMetadata>& InClassMetadata)
			: FBasicNode(InNodeData, InClassMetadata)
			, Factory(MakeShared<FFactory, ESPMode::ThreadSafe>())
		{
		}

		virtual FOperatorFactorySharedRef GetDefaultOperatorFactory() const override
		{
			return Factory;
		}

	private:
		FOperatorFactorySharedRef Factory;
	};

	METASOUND_REGISTER_NODE_AND_CONFIGURATION(FConfigurableTriggerOnThresholdNode, FMetaSoundTriggerOnThresholdNodeConfiguration);

#if WITH_EDITOR
	// Registered from FMetasoundExperimentalRuntimeModule::StartupModule, see MetasoundExperimentalNodeUpdates.h.
	namespace ConfigurableTriggerOnThresholdNode
	{
		const TArray<NodeUpdate::FNodeUpdateSpec>& GetNodeUpdateSpecs()
		{
			using namespace ConfigurableTriggerOnThresholdNodePrivate;

			static const TArray<NodeUpdate::FNodeUpdateSpec> Specs = []()
			{
				TArray<NodeUpdate::FNodeUpdateSpec> Result;
				ForEachDataType([&Result]<typename ValueType>()
				{
					const FName DataTypeName = GetMetasoundDataTypeName<ValueType>();

					NodeUpdate::FNodeUpdateSpec& Spec = Result.AddDefaulted_GetRef();
					Spec.OldClassName = FMetasoundFrontendClassName{ "UE", "TriggerOnThreshold", DataTypeName };
					Spec.OldMajorVersion = 1;
					Spec.NewClassName = ClassName;
					Spec.NewMajorVersion = 1;
					Spec.ConfigureReplacement = [DataTypeName](TInstancedStruct<FMetaSoundFrontendNodeConfiguration>& InOutConfiguration)
					{
						FMetaSoundTriggerOnThresholdNodeConfiguration* Configuration = InOutConfiguration.GetMutablePtr<FMetaSoundTriggerOnThresholdNodeConfiguration>();
						if (!Configuration)
						{
							return false;
						}

						Configuration->DataType = DataTypeName;

						return true;
					};

					return false;
				});

				return Result;
			}();

			return Specs;
		}
	}
#endif // WITH_EDITOR
}

TArray<FPropertyTextFName> UMetasoundTriggerOnThresholdOptionsHelper::GetDataTypeOptions()
{
	using namespace Metasound;
	using namespace Metasound::Experimental::ConfigurableTriggerOnThresholdNodePrivate;

	TArray<FPropertyTextFName> Options;
	ForEachDataType([&Options]<typename ValueType>()
	{
		Options.Add({ .ValueString = GetMetasoundDataTypeName<ValueType>(), .DisplayName = GetMetasoundDataTypeDisplayText<ValueType>() });
		return false;
	});

	return Options;
}

TInstancedStruct<FMetasoundFrontendClassInterface> FMetaSoundTriggerOnThresholdNodeConfiguration::OverrideDefaultInterface(const FMetasoundFrontendClass& InNodeClass) const
{
	using namespace Metasound;
	using namespace Metasound::Experimental::ConfigurableTriggerOnThresholdNodePrivate;

	const TOptional<FVertexInterface> VertexInterface = CreateVertexInterface(DataType);
	if (!VertexInterface.IsSet())
	{
		UE_LOGF(LogMetaSound, Error, "Trigger On Threshold does not support data type '%ls'. The node keeps its class interface.", *DataType.ToString());
		return {};
	}

	return TInstancedStruct<FMetasoundFrontendClassInterface>::Make(FMetasoundFrontendClassInterface::GenerateClassInterface(*VertexInterface));
}

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
FMetaSoundFrontendSettableDataTypes FMetaSoundTriggerOnThresholdNodeConfiguration::GetSettableVertexDataTypes(
	const FMetasoundFrontendClass& /*InClass*/, const FMetasoundFrontendNode& /*InNode*/, FName InVertexName,
	Metasound::EVertexDirection InDirection) const
{
	using namespace Metasound;
	using namespace Metasound::Experimental::ConfigurableTriggerOnThresholdNodePrivate;

	if (!IsInputValueVertex(InVertexName, InDirection))
	{
		return FMetaSoundFrontendSettableDataTypes::MakeFixed();
	}

	TArray<FName> DataTypes;
	ForEachDataType([&DataTypes]<typename ValueType>()
	{
		DataTypes.Add(GetMetasoundDataTypeName<ValueType>());
		return false;
	});

	return FMetaSoundFrontendSettableDataTypes::MakeListed(MoveTemp(DataTypes));
}

bool FMetaSoundTriggerOnThresholdNodeConfiguration::ResolveVertexDataType(const FMetasoundFrontendClass& InClass,
	const FMetasoundFrontendNode& InNode, FName InVertexName, Metasound::EVertexDirection InDirection, FName InDataType,
	FMetaSoundFrontendVertexDataTypeResolution& OutResolution) const
{
	using namespace Metasound;
	using namespace Metasound::Experimental::ConfigurableTriggerOnThresholdNodePrivate;

	if (!Super::ResolveVertexDataType(InClass, InNode, InVertexName, InDirection, InDataType, OutResolution))
	{
		return false;
	}

	// Threshold follows In, except Audio uses a Float Threshold.
	const TOptional<FVertexInterface> VertexInterface = CreateVertexInterface(OutResolution.DataType);
	if (!VertexInterface.IsSet())
	{
		return false;
	}

	// The interface diff also reports the requested vertex.
	OutResolution.Changes.Reset();
	AddInterfaceChanges(InClass.GetInterfaceForNode(InNode), FMetasoundFrontendClassInterface::GenerateClassInterface(*VertexInterface),
		InVertexName, InDirection, OutResolution.Changes);
	return true;
}

bool FMetaSoundTriggerOnThresholdNodeConfiguration::ApplyVertexDataType(const FMetasoundFrontendClass& /*InClass*/,
	const FMetasoundFrontendNode& /*InNode*/, FName /*InVertexName*/, Metasound::EVertexDirection /*InDirection*/,
	const FMetaSoundFrontendVertexDataTypeResolution& InResolution)
{
	DataType = InResolution.DataType;
	return true;
}
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#if WITH_DEV_AUTOMATION_TESTS
TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> FMetaSoundTriggerOnThresholdNodeConfiguration::CreateTestConfigurations(const FMetasoundFrontendClass& InNodeClass) const
{
	// One per data type the chooser offers.
	return Metasound::Experimental::Test::CreateChooserOptionConfigurations<FMetaSoundTriggerOnThresholdNodeConfiguration>(
		GET_MEMBER_NAME_CHECKED(FMetaSoundTriggerOnThresholdNodeConfiguration, DataType));
}
#endif // WITH_DEV_AUTOMATION_TESTS

#undef LOCTEXT_NAMESPACE // MetasoundExperimental_ConfigurableTriggerOnThresholdNode
