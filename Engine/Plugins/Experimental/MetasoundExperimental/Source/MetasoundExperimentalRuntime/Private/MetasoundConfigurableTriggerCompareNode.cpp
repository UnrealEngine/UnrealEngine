// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Internationalization/Text.h"
#include "MetasoundDataReference.h"
#include "MetasoundDynamicInterfaceNodeUpdate.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundExperimentalNodeUpdates.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundParamHelper.h"
#include "MetasoundPrimitives.h"
#include "MetasoundStandardNodesCategories.h"
#include "MetasoundTrigger.h"
#include "MetasoundTriggerCompareNode.h"
#include "MetasoundVariantNodeFacade.h"
#include "MetasoundVertex.h"
#include "MetasoundVertexData.h"

#define LOCTEXT_NAMESPACE "MetasoundExperimental_ConfigurableTriggerCompareNode"

namespace Metasound::Experimental
{
	namespace ConfigurableTriggerCompareNodePrivate
	{
		// Names, descriptions and category match the TriggerCompare.Clamp registrations this replaces, so a migrated
		// node keeps its connections and reads the same in the editor.
		METASOUND_PARAM(InputCompare, "Compare", "Trigger to compare A and B.");
		METASOUND_PARAM(InputParamA, "A", "The first value, A, to compare against.");
		METASOUND_PARAM(InputParamB, "B", "The first value, B, to compare against.");
		METASOUND_PARAM(InputCompareType, "Type", "How to compare A and B.");
		METASOUND_PARAM(OutputOnTrue, "True", "Output trigger for when the comparison is true.");
		METASOUND_PARAM(OutputOnFalse, "False", "Output trigger for when the comparison is false.");

		// Not "Type" like the other configurable nodes: that is already the name of the comparison input.
		const FLazyName VariantName{ "DataType" };
		const FMetasoundFrontendClassName ClassName{ "UE", "Trigger Compare", "" };

		FNodeClassMetadata CreateConfigurableTriggerCompareNodeMetadata()
		{
			FClassInterface ClassInterface = CreateClassInterface(
				TInputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputCompare)),

				// A and B share the one variant, so they are always compared as the same type.
				TInputVariantVertex<int32, float, bool>
				{
					METASOUND_GET_PARAM_NAME(InputParamA),
					VariantName,
					METASOUND_GET_PARAM_METADATA(InputParamA)
				},

				TInputVariantVertex<int32, float, bool>
				{
					METASOUND_GET_PARAM_NAME(InputParamB),
					VariantName,
					METASOUND_GET_PARAM_METADATA(InputParamB)
				},

				// Not part of the variant: the comparison enum is shared with the registrations this replaces.
				TInputDataVertex<FEnumTriggerComparisonType>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputCompareType), (int32)ETriggerComparisonType::Equals),

				TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputOnTrue)),
				TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputOnFalse))
			);

			return FNodeClassMetadata
			{
				ClassName.ToNodeClassName(),
				1, // Major version
				0, // Minor version
				METASOUND_LOCTEXT("ConfigurableTriggerCompareNodeName", "Trigger Compare"),
				METASOUND_LOCTEXT("ConfigurableTriggerCompareNodeDescription", "Output triggers (True or False) based on comparing inputs, A and B."),
				TEXT("UE"),
				METASOUND_LOCTEXT("ConfigurableTriggerComparePromptIfMissing", "Enable the MetaSoundExperimental Plugin"),
				MoveTemp(ClassInterface),
				{ NodeCategories::Trigger },
				{
					METASOUND_LOCTEXT("ConfigurableTriggerCompareEqualsKeyword", "="), METASOUND_LOCTEXT("ConfigurableTriggerCompareNotEqualsKeyword", "!="),
					METASOUND_LOCTEXT("ConfigurableTriggerCompareLessThanKeyword", "<"), METASOUND_LOCTEXT("ConfigurableTriggerCompareGreaterThanKeyword", ">"),
					METASOUND_LOCTEXT("ConfigurableTriggerCompareLessEqualsKeyword", "<="), METASOUND_LOCTEXT("ConfigurableTriggerCompareGreaterEqualsKeyword", ">="),
					METASOUND_LOCTEXT("ConfigurableTriggerCompareEqualsTextKeyword", "equal"), METASOUND_LOCTEXT("ConfigurableTriggerCompareInequalsKeyword", "inequal"),
					METASOUND_LOCTEXT("ConfigurableTriggerCompareNotKeyword", "not"),
					METASOUND_LOCTEXT("ConfigurableTriggerCompareLessThanTextKeyword", "less"),
					METASOUND_LOCTEXT("ConfigurableTriggerCompareGreaterThanTextKeyword", "greater"),
					METASOUND_LOCTEXT("ConfigurableTriggerCompareIfKeyword", "if"), METASOUND_LOCTEXT("ConfigurableTriggerCompareBranchKeyword", "branch")
				}
			};
		}
	}

	// Collapses TriggerCompare.Clamp's three per-data-type registrations. The variant vertex resolves the type at
	// operator creation, so one operator template covers all of them.
	template<typename ValueType>
	class TConfigurableTriggerCompareOperator : public TExecutableOperator<TConfigurableTriggerCompareOperator<ValueType>>
	{
	public:
		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace ConfigurableTriggerCompareNodePrivate;

			const FInputVertexInterfaceData& InputData = InParams.InputData;

			FTriggerReadRef InputCompare = InputData.GetOrCreateDefaultDataReadReference<FTrigger>(METASOUND_GET_PARAM_NAME(InputCompare), InParams.OperatorSettings);
			TDataReadReference<ValueType> InputA = InputData.GetOrCreateDefaultDataReadReference<ValueType>(METASOUND_GET_PARAM_NAME(InputParamA), InParams.OperatorSettings);
			TDataReadReference<ValueType> InputB = InputData.GetOrCreateDefaultDataReadReference<ValueType>(METASOUND_GET_PARAM_NAME(InputParamB), InParams.OperatorSettings);
			FEnumTriggerComparisonTypeReadRef InputComparisonType = InputData.GetOrCreateDefaultDataReadReference<FEnumTriggerComparisonType>(METASOUND_GET_PARAM_NAME(InputCompareType), InParams.OperatorSettings);

			return MakeUnique<TConfigurableTriggerCompareOperator>(InParams.OperatorSettings, InputCompare, InputA, InputB, InputComparisonType);
		}

		TConfigurableTriggerCompareOperator(
			const FOperatorSettings& InSettings,
			const FTriggerReadRef& InInputCompare,
			const TDataReadReference<ValueType>& InInputA,
			const TDataReadReference<ValueType>& InInputB,
			const FEnumTriggerComparisonTypeReadRef& InInputComparisonType)
			: InputCompare(InInputCompare)
			, InputA(InInputA)
			, InputB(InInputB)
			, InputComparisonType(InInputComparisonType)
			, OutputOnTrue(FTriggerWriteRef::CreateNew(InSettings))
			, OutputOnFalse(FTriggerWriteRef::CreateNew(InSettings))
		{
		}

		virtual ~TConfigurableTriggerCompareOperator() = default;

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableTriggerCompareNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputCompare), InputCompare);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputParamA), InputA);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputParamB), InputB);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputCompareType), InputComparisonType);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableTriggerCompareNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputOnTrue), OutputOnTrue);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputOnFalse), OutputOnFalse);
		}

		void Execute()
		{
			OutputOnTrue->AdvanceBlock();
			OutputOnFalse->AdvanceBlock();

			InputCompare->ExecuteBlock(
				[](int32 StartFrame, int32 EndFrame)
				{
				},
				[this](int32 StartFrame, int32 EndFrame)
				{
					if (Compare(*InputA, *InputB))
					{
						OutputOnTrue->TriggerFrame(StartFrame);
					}
					else
					{
						OutputOnFalse->TriggerFrame(StartFrame);
					}
				}
			);
		}

		void Reset(const IOperator::FResetParams& InParams)
		{
			OutputOnTrue->Reset();
			OutputOnFalse->Reset();
		}

	private:
		// Exact comparison, including for float, to match the registrations this replaces.
		bool Compare(ValueType InValueA, ValueType InValueB) const
		{
			switch (*InputComparisonType)
			{
				case ETriggerComparisonType::Equals:
					return InValueA == InValueB;

				case ETriggerComparisonType::NotEquals:
					return InValueA != InValueB;

				case ETriggerComparisonType::LessThan:
					return InValueA < InValueB;

				case ETriggerComparisonType::GreaterThan:
					return InValueA > InValueB;

				case ETriggerComparisonType::LessThanOrEquals:
					return InValueA <= InValueB;

				case ETriggerComparisonType::GreaterThanOrEquals:
					return InValueA >= InValueB;

				default:
					return false;
			}
		}

		FTriggerReadRef InputCompare;
		TDataReadReference<ValueType> InputA;
		TDataReadReference<ValueType> InputB;
		FEnumTriggerComparisonTypeReadRef InputComparisonType;

		FTriggerWriteRef OutputOnTrue;
		FTriggerWriteRef OutputOnFalse;
	};

	using FConfigurableTriggerCompareNode = TVariantNodeFacade<
		TConfigurableTriggerCompareOperator,
		FVariantTypes<int32, float, bool>,
		&ConfigurableTriggerCompareNodePrivate::CreateConfigurableTriggerCompareNodeMetadata>;

	METASOUND_REGISTER_NODE(FConfigurableTriggerCompareNode);

#if WITH_EDITOR
	namespace ConfigurableTriggerCompareNodePrivate
	{
		template<typename ValueType>
		DynamicInterface::FVariantNodeUpdateEntry MakeTriggerCompareNodeUpdateEntry()
		{
			const FName DataTypeName = GetMetasoundDataTypeName<ValueType>();

			return DynamicInterface::FVariantNodeUpdateEntry
			{
				// The registrations this replaces were named "Clamp", see TTriggerCompareNodeOperator::GetNodeInfo.
				FMetasoundFrontendClassName{ "TriggerCompare", "Clamp", DataTypeName },
				1, // Old major version
				{ { VariantName, DataTypeName } }
			};
		}
	}

	// Registered from FMetasoundExperimentalRuntimeModule::StartupModule, see MetasoundExperimentalNodeUpdates.h.
	namespace ConfigurableTriggerCompareNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs()
		{
			using namespace ConfigurableTriggerCompareNodePrivate;

			// The replacement keeps every vertex name, so no remap is needed.
			static const TArray<DynamicInterface::FNodeUpdateSpec> Specs = DynamicInterface::MakeVariantNodeUpdateSpecs(
				ClassName, /*NewMajorVersion*/ 1,
				{
					MakeTriggerCompareNodeUpdateEntry<int32>(),
					MakeTriggerCompareNodeUpdateEntry<float>(),
					MakeTriggerCompareNodeUpdateEntry<bool>()
				});

			return Specs;
		}
	}
#endif // WITH_EDITOR
}

#undef LOCTEXT_NAMESPACE // MetasoundExperimental_ConfigurableTriggerCompareNode
