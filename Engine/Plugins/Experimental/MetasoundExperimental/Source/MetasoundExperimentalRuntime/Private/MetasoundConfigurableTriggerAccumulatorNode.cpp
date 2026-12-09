// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "MetasoundBuilderInterface.h"
#include "MetasoundDynamicInterfaceNodeUpdate.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundExperimentalNodeUpdates.h"
#include "MetasoundFacade.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundParamHelper.h"
#include "MetasoundPrimitives.h"
#include "MetasoundStandardNodesCategories.h"
#include "MetasoundTrigger.h"
#include "MetasoundVertex.h"
#include "MetasoundVertexData.h"

#define LOCTEXT_NAMESPACE "MetasoundExperimental_ConfigurableTriggerAccumulatorNode"

namespace Metasound::Experimental
{
	namespace ConfigurableTriggerAccumulatorNodePrivate
	{
		// Auto Reset and Out keep the names, descriptions and category of the TriggerAccumulator registrations this replaces,
		// so a migrated node keeps those connections. The indexed inputs are renamed onto sub-interface instances.
		METASOUND_PARAM(InputTrigger, "In", "Trigger input. All trigger inputs must be triggered before the output trigger is hit (Max 32).");
		METASOUND_PARAM(InputAutoReset, "Auto Reset", "Input trigger resets the trigger accumulation count.");
		METASOUND_PARAM(OutputTrigger, "Out", "Triggered when all input triggers have been triggered. Call Reset to reset the state or use \"Auto Reset\".");

		const FLazyName InputsSubInterfaceName{ "Inputs" };
		const FMetasoundFrontendClassName ClassName{ "UE", "Trigger Accumulate", "" };

		// The pre node configuration versions covered one to eight inputs. The configurable node has no per-count cost, so the
		// ceiling is only there to keep an accidental instance count from producing an unusable node.
		constexpr uint32 MinInputs = 1;
		constexpr uint32 MaxInputs = ConfigurableTriggerNodes::MaxInputs;
		constexpr uint32 DefaultInputs = 2;

		FNodeClassMetadata CreateConfigurableTriggerAccumulatorNodeMetadata()
		{
			// Declared ahead of Auto Reset so the inputs sit in the same order as on the old registrations.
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
					}
				},

				TInputDataVertex<bool>
				{
					METASOUND_GET_PARAM_NAME(InputAutoReset),
					METASOUND_GET_PARAM_METADATA(InputAutoReset)
				},

				TOutputDataVertex<FTrigger>
				{
					METASOUND_GET_PARAM_NAME(OutputTrigger),
					METASOUND_GET_PARAM_METADATA(OutputTrigger)
				}
			);

			return FNodeClassMetadata
			{
				ClassName.ToNodeClassName(),
				1, // Major version
				0, // Minor version
				METASOUND_LOCTEXT("ConfigurableTriggerAccumulatorNodeName", "Trigger Accumulate"),
				METASOUND_LOCTEXT("ConfigurableTriggerAccumulatorNodeDescription", "Will trigger output once all input triggers have been hit at some point in the past."),
				TEXT("UE"),
				METASOUND_LOCTEXT("ConfigurableTriggerAccumulatorPromptIfMissing", "Enable the MetaSoundExperimental Plugin"),
				MoveTemp(ClassInterface),
				{ NodeCategories::Trigger }
			};
		}
	}

	class FConfigurableTriggerAccumulatorOperator : public TExecutableOperator<FConfigurableTriggerAccumulatorOperator>
	{
	public:
		static const FNodeClassMetadata& GetNodeInfo()
		{
			static const FNodeClassMetadata Metadata = ConfigurableTriggerAccumulatorNodePrivate::CreateConfigurableTriggerAccumulatorNodeMetadata();

			return Metadata;
		}

		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace ConfigurableTriggerAccumulatorNodePrivate;

			TArray<FTriggerReadRef> InputTriggers = InParams.InputData.GetOrCreateDefaultSubInterfaceDataReadReferences<FTrigger>(
				InputsSubInterfaceName, METASOUND_GET_PARAM_NAME(InputTrigger), InParams.OperatorSettings);
			FBoolReadRef AutoReset = InParams.InputData.GetOrCreateDefaultDataReadReference<bool>(
				METASOUND_GET_PARAM_NAME(InputAutoReset), InParams.OperatorSettings);

			return MakeUnique<FConfigurableTriggerAccumulatorOperator>(InParams.OperatorSettings, AutoReset, MoveTemp(InputTriggers));
		}

		FConfigurableTriggerAccumulatorOperator(const FOperatorSettings& InSettings, const FBoolReadRef& InAutoReset, TArray<FTriggerReadRef>&& InInputTriggers)
			: bAutoReset(InAutoReset)
			, InputTriggers(MoveTemp(InInputTriggers))
			, OutputTrigger(FTriggerWriteRef::CreateNew(InSettings))
		{
			ResetTriggerState();
		}

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableTriggerAccumulatorNodePrivate;
			InOutVertexData.BindSubInterfaceVertices(InputsSubInterfaceName, METASOUND_GET_PARAM_NAME(InputTrigger), InputTriggers);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputAutoReset), bAutoReset);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableTriggerAccumulatorNodePrivate;
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputTrigger), OutputTrigger);
		}

		void Execute()
		{
			OutputTrigger->AdvanceBlock();

			if (bOutputTriggered && !*bAutoReset)
			{
				return;
			}

			// Walks each input's whole block before the next input's, as the pre node configuration versions did, so a trigger
			// is counted in input order rather than frame order.
			for (int32 Index = 0; Index < InputTriggers.Num(); ++Index)
			{
				InputTriggers[Index]->ExecuteBlock(
					[](int32 StartFrame, int32 EndFrame)
					{
					},
					[this, Index](int32 StartFrame, int32 EndFrame)
					{
						bInputWasTriggered[Index] = true;
						TriggerOutputIfReady(StartFrame);
					});
			}
		}

		void Reset(const IOperator::FResetParams& InParams)
		{
			OutputTrigger->Reset();
			ResetTriggerState();
		}

	private:
		void TriggerOutputIfReady(int32 InStartFrame)
		{
			for (bool bWasTriggered : bInputWasTriggered)
			{
				if (!bWasTriggered)
				{
					return;
				}
			}

			if (*bAutoReset)
			{
				ResetTriggerState();
			}

			if (!bOutputTriggered)
			{
				OutputTrigger->TriggerFrame(InStartFrame);
				bOutputTriggered = true;
			}
		}

		void ResetTriggerState()
		{
			bOutputTriggered = false;
			bInputWasTriggered.Reset();
			bInputWasTriggered.AddDefaulted(InputTriggers.Num());
		}

		FBoolReadRef bAutoReset;
		TArray<FTriggerReadRef> InputTriggers;
		FTriggerWriteRef OutputTrigger;

		TArray<bool> bInputWasTriggered;
		bool bOutputTriggered = false;
	};

	using FConfigurableTriggerAccumulatorNode = TNodeFacade<FConfigurableTriggerAccumulatorOperator>;

	METASOUND_REGISTER_NODE(FConfigurableTriggerAccumulatorNode);

#if WITH_EDITOR
	namespace ConfigurableTriggerAccumulatorNodePrivate
	{
		// The counts TriggerAccumulator shipped a registration for, as "Trigger Accumulate (N)" v1.
		constexpr int32 MinPreNodeConfigInputs = 1;
		constexpr int32 MaxPreNodeConfigInputs = 8;

		// The old inputs were indexed rather than sub-interface numbered, so every one of them is renamed.
		constexpr const TCHAR* OldInputNameFormat = TEXT("In {0}");
	}

	// Registered from FMetasoundExperimentalRuntimeModule::StartupModule, see MetasoundExperimentalNodeUpdates.h.
	namespace ConfigurableTriggerAccumulatorNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs()
		{
			using namespace ConfigurableTriggerAccumulatorNodePrivate;

			static const TArray<DynamicInterface::FNodeUpdateSpec> Specs = []()
			{
				const FString NewInputBaseName = static_cast<FName>(METASOUND_GET_PARAM_NAME(InputTrigger)).ToString();

				TArray<DynamicInterface::FNodeUpdateSpec> Result;
				Result.Reserve(MaxPreNodeConfigInputs - MinPreNodeConfigInputs + 1);

				static_assert(MaxPreNodeConfigInputs > MinPreNodeConfigInputs);
				static_assert(MinPreNodeConfigInputs >= MinInputs && MaxPreNodeConfigInputs <= MaxInputs);

				for (int32 NumInputs = MinPreNodeConfigInputs; NumInputs <= MaxPreNodeConfigInputs; ++NumInputs)
				{
					DynamicInterface::FNodeUpdateSpec& Spec = Result.AddDefaulted_GetRef();

					// The input count is in the class Name, so each count is its own old class.
					Spec.OldClassName = FMetasoundFrontendClassName{ "TriggerAccumulator", *FString::Printf(TEXT("Trigger Accumulate (%d)"), NumInputs), "" };
					Spec.OldMajorVersion = 1;
					Spec.NewClassName = ClassName;
					Spec.NewMajorVersion = 1;

					// The count has to be set for the remap below to have vertices to land on. Without it the
					// updated node comes up with DefaultInputs inputs and everything past In_1 is dropped.
					Spec.SubInterfaceCounts = { { InputsSubInterfaceName, static_cast<uint32>(NumInputs) } };
					Spec.InputVertexRemap = DynamicInterface::MakeIndexedVertexRemap(OldInputNameFormat, *NewInputBaseName, NumInputs);
				}

				return Result;
			}();

			return Specs;
		}
	}
#endif // WITH_EDITOR
}

#undef LOCTEXT_NAMESPACE // MetasoundExperimental_ConfigurableTriggerAccumulatorNode
