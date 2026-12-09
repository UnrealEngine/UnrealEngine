// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundDataFactory.h"
#include "MetasoundDataReference.h"
#include "MetasoundDynamicInterfaceNodeUpdate.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundExperimentalNodeUpdates.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundParamHelper.h"
#include "MetasoundPrimitives.h"
#include "MetasoundStandardNodesCategories.h"
#include "MetasoundTrigger.h"
#include "MetasoundVariantNodeFacade.h"
#include "MetasoundVertex.h"
#include "MetasoundVertexData.h"

#define LOCTEXT_NAMESPACE "MetasoundExperimental_ConfigurableValueNode"

namespace Metasound::Experimental
{
	namespace ConfigurableValueNodePrivate
	{
		// Names, descriptions and category match the Value.Value registrations this replaces, so a
		// migrated node keeps its connections and reads the same in the editor.
		METASOUND_PARAM(InputSetTrigger, "Set", "Trigger to write the set value to the output.");
		METASOUND_PARAM(InputResetTrigger, "Reset", "Trigger to reset the value to the initial value.");
		METASOUND_PARAM(InputInitValue, "Init Value", "Value to initialize the output value to.");
		METASOUND_PARAM(InputTargetValue, "Target Value", "Value to immediately set the output to when triggered.");
		METASOUND_PARAM(OutputOnSet, "On Set", "Triggered when the set input is triggered.");
		METASOUND_PARAM(OutputOnReset, "On Reset", "Triggered when the reset input is triggered.");
		METASOUND_PARAM(OutputValue, "Output Value", "The current output value.");

		const FLazyName VariantName{ "Type" };
		const FMetasoundFrontendClassName ClassName{ "UE", "Value", "" };

		FNodeClassMetadata CreateConfigurableValueNodeMetadata()
		{
			FClassInterface ClassInterface = CreateClassInterface(
				TInputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputSetTrigger)),
				TInputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputResetTrigger)),

				TInputVariantVertex<int32, float, bool, FString>
				{
					METASOUND_GET_PARAM_NAME(InputInitValue),
					VariantName,
					METASOUND_GET_PARAM_METADATA(InputInitValue)
				},
				TInputVariantVertex<int32, float, bool, FString>
				{
					METASOUND_GET_PARAM_NAME(InputTargetValue),
					VariantName,
					METASOUND_GET_PARAM_METADATA(InputTargetValue)
				},

				TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputOnSet)),
				TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputOnReset)),
				
				TOutputVariantVertex<int32, float, bool, FString>
				{
					METASOUND_GET_PARAM_NAME(OutputValue),
					VariantName,
					METASOUND_GET_PARAM_METADATA(OutputValue)
				}
			);

			return FNodeClassMetadata
			{
				ClassName.ToNodeClassName(),
				1, // Major version
				0, // Minor version
				METASOUND_LOCTEXT("ConfigurableValueNodeName", "Value"),
				METASOUND_LOCTEXT("ConfigurableValueNodeDescription", "Allows setting a value to output on trigger."),
				TEXT("UE"),
				METASOUND_LOCTEXT("ConfigurableValuePromptIfMissing", "Enable the MetaSoundExperimental Plugin"),
				MoveTemp(ClassInterface),
				{ METASOUND_LOCTEXT("ValueCategory", "Value") }
			};
		}
	}

	// Collapses Value.Value's four per-data-type registrations. The variant vertex resolves the type at
	// operator creation, so one operator template covers all of them.  All value operands share the one variant,
	// so they are always the same type as each other and as the output.
	template<typename ValueType>
	class TConfigurableValueOperator : public TExecutableOperator<TConfigurableValueOperator<ValueType>>
	{
	public:
		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace ConfigurableValueNodePrivate;

			TDataReadReference<FTrigger> InputSetTrigger = InParams.InputData.GetOrCreateDefaultDataReadReference<FTrigger>(METASOUND_GET_PARAM_NAME(InputSetTrigger), InParams.OperatorSettings);
			TDataReadReference<FTrigger> InputResetTrigger = InParams.InputData.GetOrCreateDefaultDataReadReference<FTrigger>(METASOUND_GET_PARAM_NAME(InputResetTrigger), InParams.OperatorSettings);

			TDataReadReference<ValueType> InputInitValue = InParams.InputData.GetOrCreateDefaultDataReadReference<ValueType>(
				METASOUND_GET_PARAM_NAME(InputInitValue), InParams.OperatorSettings);

			TDataReadReference<ValueType> InputTargetValue = InParams.InputData.GetOrCreateDefaultDataReadReference<ValueType>(
				METASOUND_GET_PARAM_NAME(InputTargetValue), InParams.OperatorSettings);

			return MakeUnique<TConfigurableValueOperator>(InParams.OperatorSettings, InputSetTrigger, InputResetTrigger, InputInitValue, InputTargetValue);
		}

		TConfigurableValueOperator(
				const FOperatorSettings& InSettings,
				const TDataReadReference<FTrigger>& InInputSetTrigger,
				const TDataReadReference<FTrigger>& InInputResetTrigger,
				const TDataReadReference<ValueType>& InInputInitValue,
				const TDataReadReference<ValueType>& InInputTargetValue)
			: SetTrigger(InInputSetTrigger)
			, ResetTrigger(InInputResetTrigger)
			, InitValue(InInputInitValue)
			, TargetValue(InInputTargetValue)
			, TriggerOnSet(TDataWriteReference<FTrigger>::CreateNew(InSettings))
			, TriggerOnReset(TDataWriteReference<FTrigger>::CreateNew(InSettings))
			, OutputValue(TDataWriteReferenceFactory<ValueType>::CreateAny(InSettings))
		{
			*OutputValue = *InitValue;
		}

		virtual ~TConfigurableValueOperator() = default;

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableValueNodePrivate;
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputSetTrigger), SetTrigger);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputResetTrigger), ResetTrigger);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputInitValue), InitValue);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputTargetValue), TargetValue);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableValueNodePrivate;
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputOnSet), TriggerOnSet);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputOnReset), TriggerOnReset);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputValue), OutputValue);
		}

		void Execute()
		{
			TriggerOnReset->AdvanceBlock();
			TriggerOnSet->AdvanceBlock();

			if (*ResetTrigger)
			{
				*OutputValue = *InitValue;
			}
			if (*SetTrigger)
			{
				*OutputValue = *TargetValue;
			}

			ResetTrigger->ExecuteBlock(
				[&](int32 StartFrame, int32 EndFrame)
				{
				},
				[this](int32 StartFrame, int32 EndFrame)
				{
					TriggerOnReset->TriggerFrame(StartFrame);
				}
			);

			SetTrigger->ExecuteBlock(
				[&](int32 StartFrame, int32 EndFrame)
				{
				},
				[this](int32 StartFrame, int32 EndFrame)
				{
					TriggerOnSet->TriggerFrame(StartFrame);
				}
			);
		}

		void Reset(const IOperator::FResetParams& InParams)
		{
			TriggerOnReset->Reset();
			TriggerOnSet->Reset();
			*OutputValue = *InitValue;
		}

	private:
		TDataReadReference<FTrigger> SetTrigger;
		TDataReadReference<FTrigger> ResetTrigger;
		TDataReadReference<ValueType> InitValue;
		TDataReadReference<ValueType> TargetValue;
		TDataWriteReference<FTrigger> TriggerOnSet;
		TDataWriteReference<FTrigger> TriggerOnReset;
		TDataWriteReference<ValueType> OutputValue;
	};

	using FConfigurableValueNode = TVariantNodeFacade<
		TConfigurableValueOperator,
		FVariantTypes<int32, float, bool, FString>,
		&ConfigurableValueNodePrivate::CreateConfigurableValueNodeMetadata>;

	METASOUND_REGISTER_NODE(FConfigurableValueNode);

#if WITH_EDITOR
	namespace ConfigurableValueNodePrivate
	{
		template<typename ValueType>
		DynamicInterface::FVariantNodeUpdateEntry MakeValueNodeUpdateEntry()
		{
			const FName DataTypeName = GetMetasoundDataTypeName<ValueType>();

			return DynamicInterface::FVariantNodeUpdateEntry
			{
				FMetasoundFrontendClassName{ "Value", "Value", DataTypeName },
				1, // Old major version
				{ { VariantName, DataTypeName } }
			};
		}
	}

	// Registered from FMetasoundExperimentalRuntimeModule::StartupModule, see MetasoundExperimentalNodeUpdates.h.
	namespace ConfigurableValueNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs()
		{
			using namespace ConfigurableValueNodePrivate;

			// The replacement keeps every vertex name, so no remap is needed.
			static const TArray<DynamicInterface::FNodeUpdateSpec> Specs = DynamicInterface::MakeVariantNodeUpdateSpecs(
				ClassName, /*NewMajorVersion*/ 1,
				{
					MakeValueNodeUpdateEntry<int32>(),
					MakeValueNodeUpdateEntry<float>(),
					MakeValueNodeUpdateEntry<bool>(),
					MakeValueNodeUpdateEntry<FString>()
				});

			return Specs;
		}
	}
#endif // WITH_EDITOR
}

#undef LOCTEXT_NAMESPACE // MetasoundExperimental_ConfigurableValueNode