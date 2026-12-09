// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundBuilderInterface.h"
#include "MetasoundDataFactory.h"
#include "MetasoundDataReference.h"
#include "MetasoundDynamicInterfaceNodeUpdate.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundExperimentalNodeUpdates.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundParamHelper.h"
#include "MetasoundPrimitives.h"
#include "MetasoundStandardNodesCategories.h"
#include "MetasoundTime.h"
#include "MetasoundTrigger.h"
#include "MetasoundVariantNodeFacade.h"
#include "MetasoundVertex.h"
#include "MetasoundVertexData.h"

#define LOCTEXT_NAMESPACE "MetasoundExperimental_ConfigurableTriggerRouteNode"

namespace Metasound::Experimental
{
	namespace ConfigurableTriggerRouteNodePrivate
	{
		// On Set and Value keep the names, descriptions and category of the TriggerRoute registrations this replaces, so a
		// migrated node keeps those connections. The indexed Set and Value inputs are renamed onto sub-interface instances.
		METASOUND_PARAM(InputTrigger, "Set", "Routes the paired input value to the output value when triggered. The first Set is the default output (Max 32).");
		METASOUND_PARAM(InputValue, "Value", "The input value to route to the output when the paired Set is triggered.");
		METASOUND_PARAM(OutputTrigger, "On Set", "Triggered when any of the input triggers are set.");
		METASOUND_PARAM(OutputValue, "Value", "The output value set by the input triggers.");

		const FLazyName VariantName{ "Type" };
		const FLazyName InputsSubInterfaceName{ "Inputs" };
		const FMetasoundFrontendClassName ClassName{ "UE", "Trigger Route", "" };

		// The data types TriggerRoute shipped a registration for, in the order it declared them, so an unconfigured instance is the
		// int32 node. The variant vertices below have to list the same types, which the facade checks when the node is built.
		using FValueTypes = FVariantTypes<int32, float, FTime, bool, FAudioBuffer>;

		// The pre node configuration versions covered two to eight inputs. The configurable node has no per-count cost, so the
		// ceiling is only there to keep an accidental instance count from producing an unusable node.
		constexpr uint32 MinInputs = 2;
		constexpr uint32 MaxInputs = ConfigurableTriggerNodes::MaxInputs;
		constexpr uint32 DefaultInputs = 2;

		FNodeClassMetadata CreateConfigurableTriggerRouteNodeMetadata()
		{
			// Each instance pairs a Set trigger with the Value it routes, so the instances expand as Set, Value, Set_1, Value_1
			// and so on, the order the old registrations declared their pins in.
			FClassInterface ClassInterface = CreateClassInterface(
				FSubInterfaceDescription
				{
					InputsSubInterfaceName,
					MinInputs,
					MaxInputs,
					DefaultInputs
				},

				FSubInterface
				{
					InputsSubInterfaceName,

					TInputDataVertex<FTrigger>
					{
						METASOUND_GET_PARAM_NAME(InputTrigger),
						METASOUND_GET_PARAM_METADATA(InputTrigger)
					},

					TInputVariantVertex<int32, float, FTime, bool, FAudioBuffer>
					{
						METASOUND_GET_PARAM_NAME(InputValue),
						VariantName,
						METASOUND_GET_PARAM_METADATA(InputValue)
					}
				},

				TOutputDataVertex<FTrigger>
				{
					METASOUND_GET_PARAM_NAME(OutputTrigger),
					METASOUND_GET_PARAM_METADATA(OutputTrigger)
				},

				TOutputVariantVertex<int32, float, FTime, bool, FAudioBuffer>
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
				METASOUND_LOCTEXT("ConfigurableTriggerRouteNodeName", "Trigger Route"),
				METASOUND_LOCTEXT("ConfigurableTriggerRouteNodeDescription", "Allows routing different values to the same output pin depending on trigger inputs."),
				TEXT("UE"),
				METASOUND_LOCTEXT("ConfigurableTriggerRoutePromptIfMissing", "Enable the MetaSoundExperimental Plugin"),
				MoveTemp(ClassInterface),
				{ NodeCategories::Trigger },
				{ METASOUND_LOCTEXT("ConfigurableTriggerRouteKeyword", "select") }
			};
		}
	}

	// Collapses TriggerRoute's registrations per data type and per input count. The variant vertex resolves the value type at
	// operator creation and the Inputs sub-interface sets how many Set and Value pairs there are, so one operator template
	// covers all of them.
	template<typename ValueType>
	class TConfigurableTriggerRouteOperator : public TExecutableOperator<TConfigurableTriggerRouteOperator<ValueType>>
	{
	public:
		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace ConfigurableTriggerRouteNodePrivate;

			TArray<FTriggerReadRef> InputTriggers = InParams.InputData.GetOrCreateDefaultSubInterfaceDataReadReferences<FTrigger>(
				InputsSubInterfaceName, METASOUND_GET_PARAM_NAME(InputTrigger), InParams.OperatorSettings);
			TArray<TDataReadReference<ValueType>> InputValues = InParams.InputData.GetOrCreateDefaultSubInterfaceDataReadReferences<ValueType>(
				InputsSubInterfaceName, METASOUND_GET_PARAM_NAME(InputValue), InParams.OperatorSettings);

			return MakeUnique<TConfigurableTriggerRouteOperator>(InParams.OperatorSettings, MoveTemp(InputTriggers), MoveTemp(InputValues));
		}

		TConfigurableTriggerRouteOperator(const FOperatorSettings& InSettings, TArray<FTriggerReadRef>&& InInputTriggers, TArray<TDataReadReference<ValueType>>&& InInputValues)
			: InputTriggers(MoveTemp(InInputTriggers))
			, InputValues(MoveTemp(InInputValues))
			, OutputTrigger(FTriggerWriteRef::CreateNew(InSettings))
			, OutputValue(TDataWriteReferenceFactory<ValueType>::CreateAny(InSettings))
		{
			check(InputTriggers.Num() == InputValues.Num());
			check(InputValues.Num() > 0);

			// Routes the first value, and fires for any input already set at construction.
			Update();
		}

		virtual ~TConfigurableTriggerRouteOperator() = default;

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableTriggerRouteNodePrivate;
			InOutVertexData.BindSubInterfaceVertices(InputsSubInterfaceName, METASOUND_GET_PARAM_NAME(InputTrigger), InputTriggers);
			InOutVertexData.BindSubInterfaceVertices(InputsSubInterfaceName, METASOUND_GET_PARAM_NAME(InputValue), InputValues);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableTriggerRouteNodePrivate;
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputTrigger), OutputTrigger);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputValue), OutputValue);
		}

		void Execute()
		{
			check(OutputTrigger.Get());
			OutputTrigger->AdvanceBlock();
			Update();
		}

		void Reset(const IOperator::FResetParams& InParams)
		{
			check(OutputTrigger.Get());
			OutputTrigger->Reset();
			CurrentIndex = 0;
			Update();
		}

	private:
		// Walks each input's whole block before the next input's so two inputs set
		// in one block route the higher index whatever their frames, and On Set fires once per set frame.
		void Update()
		{
			for (int32 Index = 0; Index < InputTriggers.Num(); ++Index)
			{
				check(InputTriggers[Index].Get());
				InputTriggers[Index]->ExecuteBlock(
					[](int32 StartFrame, int32 EndFrame)
					{
					},
					[this, Index](int32 StartFrame, int32 EndFrame)
					{
						CurrentIndex = Index;
						check(OutputTrigger.Get());
						OutputTrigger->TriggerFrame(StartFrame);
					});
			}

			// Routing an absent input is absent; a copy would write a block of zeros.
			if constexpr (std::is_same_v<ValueType, FAudioBuffer>)
			{
				if (InputValues[CurrentIndex]->IsAbsent())
				{
					OutputValue->Zero();
					return;
				}
			}
			*OutputValue = *InputValues[CurrentIndex];
		}

		TArray<FTriggerReadRef> InputTriggers;
		TArray<TDataReadReference<ValueType>> InputValues;

		FTriggerWriteRef OutputTrigger;
		TDataWriteReference<ValueType> OutputValue;
		int32 CurrentIndex = 0;
	};

	using FConfigurableTriggerRouteNode = TVariantNodeFacade<
		TConfigurableTriggerRouteOperator,
		ConfigurableTriggerRouteNodePrivate::FValueTypes,
		&ConfigurableTriggerRouteNodePrivate::CreateConfigurableTriggerRouteNodeMetadata>;

	METASOUND_REGISTER_NODE(FConfigurableTriggerRouteNode);

#if WITH_EDITOR
	namespace ConfigurableTriggerRouteNodePrivate
	{
		// The counts TriggerRoute shipped a registration for, as "Trigger Route (<Type>, N)" v1 under Variant <Type>.
		constexpr int32 MinPreNodeConfigInputs = 2;
		constexpr int32 MaxPreNodeConfigInputs = 8;

		// The old inputs were indexed rather than sub-interface numbered, so every one of them is renamed.
		constexpr const TCHAR* OldInputTriggerNameFormat = TEXT("Set {0}");
		constexpr const TCHAR* OldInputValueNameFormat = TEXT("Value {0}");

		// One spec per count for one of the old data types. The type and the count are both in the old class Name and the type
		// is its Variant as well, so each old class is spelled out in full rather than derived.
		template<typename ValueType>
		void AppendTriggerRouteNodeUpdateSpecs(TArray<DynamicInterface::FNodeUpdateSpec>& OutSpecs)
		{
			const FName DataTypeName = GetMetasoundDataTypeName<ValueType>();
			const FString NewInputTriggerBaseName = static_cast<FName>(METASOUND_GET_PARAM_NAME(InputTrigger)).ToString();
			const FString NewInputValueBaseName = static_cast<FName>(METASOUND_GET_PARAM_NAME(InputValue)).ToString();

			for (int32 NumInputs = MinPreNodeConfigInputs; NumInputs <= MaxPreNodeConfigInputs; ++NumInputs)
			{
				DynamicInterface::FNodeUpdateSpec& Spec = OutSpecs.AddDefaulted_GetRef();

				Spec.OldClassName = FMetasoundFrontendClassName{ "TriggerRoute", *FString::Printf(TEXT("Trigger Route (%s, %d)"), *DataTypeName.ToString(), NumInputs), DataTypeName };
				Spec.OldMajorVersion = 1;
				Spec.NewClassName = ClassName;
				Spec.NewMajorVersion = 1;

				// The count has to be set for the remap below to have vertices to land on. Without it the updated node comes up
				// with DefaultInputs pairs and everything past Set_1 and Value_1 is dropped.
				Spec.VariantSelections = { { VariantName, DataTypeName } };
				Spec.SubInterfaceCounts = { { InputsSubInterfaceName, static_cast<uint32>(NumInputs) } };

				// Two counted families share one index, so each is remapped on its own and the two merged.
				Spec.InputVertexRemap = DynamicInterface::MakeIndexedVertexRemap(OldInputTriggerNameFormat, *NewInputTriggerBaseName, NumInputs);
				Spec.InputVertexRemap.Append(DynamicInterface::MakeIndexedVertexRemap(OldInputValueNameFormat, *NewInputValueBaseName, NumInputs));
			}
		}
	}

	// Registered from FMetasoundExperimentalRuntimeModule::StartupModule, see MetasoundExperimentalNodeUpdates.h.
	namespace ConfigurableTriggerRouteNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs()
		{
			using namespace ConfigurableTriggerRouteNodePrivate;

			static const TArray<DynamicInterface::FNodeUpdateSpec> Specs = []()
			{
				static_assert(MaxPreNodeConfigInputs > MinPreNodeConfigInputs);
				static_assert(MinPreNodeConfigInputs >= MinInputs && MaxPreNodeConfigInputs <= MaxInputs);

				TArray<DynamicInterface::FNodeUpdateSpec> Result;
				Result.Reserve(FValueTypes::Num * (MaxPreNodeConfigInputs - MinPreNodeConfigInputs + 1));

				AppendTriggerRouteNodeUpdateSpecs<int32>(Result);
				AppendTriggerRouteNodeUpdateSpecs<float>(Result);
				AppendTriggerRouteNodeUpdateSpecs<FTime>(Result);
				AppendTriggerRouteNodeUpdateSpecs<bool>(Result);
				AppendTriggerRouteNodeUpdateSpecs<FAudioBuffer>(Result);

				return Result;
			}();

			return Specs;
		}
	}
#endif // WITH_EDITOR
}

#undef LOCTEXT_NAMESPACE // MetasoundExperimental_ConfigurableTriggerRouteNode
