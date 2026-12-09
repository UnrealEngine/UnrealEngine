// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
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

#define LOCTEXT_NAMESPACE "MetasoundExperimental_ConfigurableTriggerOnValueChangeNode"

namespace Metasound::Experimental
{
	namespace ConfigurableTriggerOnValueChangeNodePrivate
	{
		// Names, descriptions and category match the UE.Trigger On Value Change registrations this replaces, so a
		// migrated node keeps its connections and reads the same in the editor.
		METASOUND_PARAM(InputValue, "Value", "The input value to watch. Whenever this changes, the output trigger is sent.");
		METASOUND_PARAM(OutputOnChange, "Trigger", "The output trigger.");

		const FLazyName VariantName{ "Type" };
		const FMetasoundFrontendClassName ClassName{ "UE", "Trigger On Value Change", "" };

		template<typename ValueType>
		bool IsValueEqual(ValueType InValueA, ValueType InValueB)
		{
			return InValueA == InValueB;
		}

		bool IsValueEqual(float InValueA, float InValueB)
		{
			return FMath::IsNearlyEqual(InValueA, InValueB);
		}

		FNodeClassMetadata CreateConfigurableTriggerOnValueChangeNodeMetadata()
		{
			FClassInterface ClassInterface = CreateClassInterface(
				TInputVariantVertex<int32, float, bool>
				{
					METASOUND_GET_PARAM_NAME(InputValue),
					VariantName,
					METASOUND_GET_PARAM_METADATA(InputValue),
					1, 1.0f, true
				},

				// Not part of the variant: every registration this replaces output a trigger.
				TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputOnChange))
			);

			return FNodeClassMetadata
			{
				ClassName.ToNodeClassName(),
				1, // Major version
				0, // Minor version
				METASOUND_LOCTEXT("ConfigurableTriggerOnValueChangeNodeName", "Trigger On Value Change"),
				METASOUND_LOCTEXT("ConfigurableTriggerOnValueChangeNodeDescription", "Triggers when a given value changes."),
				TEXT("UE"),
				METASOUND_LOCTEXT("ConfigurableTriggerOnValueChangePromptIfMissing", "Enable the MetaSoundExperimental Plugin"),
				MoveTemp(ClassInterface),
				{ NodeCategories::Trigger }
			};
		}
	}

	// Collapses UE.Trigger On Value Change's three per-data-type registrations. The variant vertex resolves the type
	// at operator creation, so one operator template covers all of them.
	template<typename ValueType>
	class TConfigurableTriggerOnValueChangeOperator : public TExecutableOperator<TConfigurableTriggerOnValueChangeOperator<ValueType>>
	{
	public:
		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace ConfigurableTriggerOnValueChangeNodePrivate;

			TDataReadReference<ValueType> InputValue = InParams.InputData.GetOrCreateDefaultDataReadReference<ValueType>(
				METASOUND_GET_PARAM_NAME(InputValue), InParams.OperatorSettings);

			return MakeUnique<TConfigurableTriggerOnValueChangeOperator>(InParams.OperatorSettings, InputValue);
		}

		TConfigurableTriggerOnValueChangeOperator(const FOperatorSettings& InSettings, const TDataReadReference<ValueType>& InInputValue)
			: InputValue(InInputValue)
			, OutputOnChange(FTriggerWriteRef::CreateNew(InSettings))
			, PrevValue(*InInputValue)
		{
		}

		virtual ~TConfigurableTriggerOnValueChangeOperator() = default;

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableTriggerOnValueChangeNodePrivate;
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputValue), InputValue);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableTriggerOnValueChangeNodePrivate;
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputOnChange), OutputOnChange);
		}

		void Execute()
		{
			using namespace ConfigurableTriggerOnValueChangeNodePrivate;

			OutputOnChange->AdvanceBlock();

			// The value is only sampled once per block, so a change fires the trigger at the start of the block.
			if (!IsValueEqual(*InputValue, PrevValue))
			{
				PrevValue = *InputValue;
				OutputOnChange->TriggerFrame(0);
			}
		}

		void Reset(const IOperator::FResetParams& InParams)
		{
			OutputOnChange->Reset();
			PrevValue = *InputValue;
		}

	private:
		TDataReadReference<ValueType> InputValue;
		FTriggerWriteRef OutputOnChange;
		ValueType PrevValue;
	};

	using FConfigurableTriggerOnValueChangeNode = TVariantNodeFacade<
		TConfigurableTriggerOnValueChangeOperator,
		FVariantTypes<int32, float, bool>,
		&ConfigurableTriggerOnValueChangeNodePrivate::CreateConfigurableTriggerOnValueChangeNodeMetadata>;

	METASOUND_REGISTER_NODE(FConfigurableTriggerOnValueChangeNode);

#if WITH_EDITOR
	namespace ConfigurableTriggerOnValueChangeNodePrivate
	{
		template<typename ValueType>
		DynamicInterface::FVariantNodeUpdateEntry MakeTriggerOnValueChangeNodeUpdateEntry()
		{
			const FName DataTypeName = GetMetasoundDataTypeName<ValueType>();

			return DynamicInterface::FVariantNodeUpdateEntry
			{
				FMetasoundFrontendClassName{ "UE", "Trigger On Value Change", DataTypeName },
				1, // Old major version
				{ { VariantName, DataTypeName } }
			};
		}
	}

	// Registered from FMetasoundExperimentalRuntimeModule::StartupModule, see MetasoundExperimentalNodeUpdates.h.
	namespace ConfigurableTriggerOnValueChangeNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs()
		{
			using namespace ConfigurableTriggerOnValueChangeNodePrivate;

			// The replacement keeps every vertex name, so no remap is needed.
			static const TArray<DynamicInterface::FNodeUpdateSpec> Specs = DynamicInterface::MakeVariantNodeUpdateSpecs(
				ClassName, /*NewMajorVersion*/ 1,
				{
					MakeTriggerOnValueChangeNodeUpdateEntry<int32>(),
					MakeTriggerOnValueChangeNodeUpdateEntry<float>(),
					MakeTriggerOnValueChangeNodeUpdateEntry<bool>()
				});

			return Specs;
		}
	}
#endif // WITH_EDITOR
}

#undef LOCTEXT_NAMESPACE // MetasoundExperimental_ConfigurableTriggerOnValueChangeNode
