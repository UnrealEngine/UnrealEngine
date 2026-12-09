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
#include "MetasoundStandardNodesCategories.h"
#include "MetasoundTrigger.h"
#include "MetasoundVertex.h"
#include "MetasoundVertexData.h"

#define LOCTEXT_NAMESPACE "MetasoundExperimental_ConfigurableTriggerAnyNode"

namespace Metasound::Experimental
{
	namespace ConfigurableTriggerAnyNodePrivate
	{
		METASOUND_PARAM(InputTrigger, "In", "Trigger input. The output trigger is hit when any of the input triggers are hit (Max 32).");
		METASOUND_PARAM(OutputTrigger, "Out", "Triggered when any of the input triggers have been triggered. ");

		const FLazyName InputsSubInterfaceName{ "Inputs" };
		const FMetasoundFrontendClassName ClassName{ "UE", "Trigger Any", "" };

		// The pre node configuration versions stopped at eight input triggers. The configurable node has no per-count cost, so the
		// ceiling is only there to keep an accidental instance count from producing an unusable node.
		constexpr uint32 MinInputs = 2;
		constexpr uint32 MaxInputs = ConfigurableTriggerNodes::MaxInputs;
		constexpr uint32 DefaultInputs = 2;

		FNodeClassMetadata CreateConfigurableTriggerAnyNodeMetadata()
		{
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
				METASOUND_LOCTEXT("ConfigurableTriggerAnyNodeName", "Trigger Any"),
				METASOUND_LOCTEXT("ConfigurableTriggerAnyNodeDescription", "Will trigger output on any of the input triggers."),
				TEXT("UE"),
				METASOUND_LOCTEXT("ConfigurableTriggerAnyPromptIfMissing", "Enable the MetaSoundExperimental Plugin"),
				MoveTemp(ClassInterface),
				{ NodeCategories::Trigger }
			};
		}
	}

	class FConfigurableTriggerAnyOperator : public TExecutableOperator<FConfigurableTriggerAnyOperator>
	{
	public:
		static const FNodeClassMetadata& GetNodeInfo()
		{
			static const FNodeClassMetadata Metadata = ConfigurableTriggerAnyNodePrivate::CreateConfigurableTriggerAnyNodeMetadata();

			return Metadata;
		}

		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace ConfigurableTriggerAnyNodePrivate;

			TArray<FTriggerReadRef> InputTriggers = InParams.InputData.GetOrCreateDefaultSubInterfaceDataReadReferences<FTrigger>(
				InputsSubInterfaceName, METASOUND_GET_PARAM_NAME(InputTrigger), InParams.OperatorSettings);

			return MakeUnique<FConfigurableTriggerAnyOperator>(InParams.OperatorSettings, MoveTemp(InputTriggers));
		}

		FConfigurableTriggerAnyOperator(const FOperatorSettings& InSettings, TArray<FTriggerReadRef>&& InInputTriggers)
			: InputTriggers(MoveTemp(InInputTriggers))
			, OutputTrigger(FTriggerWriteRef::CreateNew(InSettings))
		{
		}

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableTriggerAnyNodePrivate;
			InOutVertexData.BindSubInterfaceVertices(InputsSubInterfaceName, METASOUND_GET_PARAM_NAME(InputTrigger), InputTriggers);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableTriggerAnyNodePrivate;
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputTrigger), OutputTrigger);
		}

		void Execute()
		{
			OutputTrigger->AdvanceBlock();

			// Two inputs firing on the same frame fire the output twice, matching what the pre node configuration versions did.
			for (const FTriggerReadRef& InputTrigger : InputTriggers)
			{
				InputTrigger->ExecuteBlock(
					[](int32 StartFrame, int32 EndFrame)
					{
					},
					[this](int32 StartFrame, int32 EndFrame)
					{
						OutputTrigger->TriggerFrame(StartFrame);
					});
			}
		}

		void Reset(const IOperator::FResetParams& InParams)
		{
			OutputTrigger->Reset();
		}

	private:
		TArray<FTriggerReadRef> InputTriggers;
		FTriggerWriteRef OutputTrigger;
	};

	using FConfigurableTriggerAnyNode = TNodeFacade<FConfigurableTriggerAnyOperator>;

	METASOUND_REGISTER_NODE(FConfigurableTriggerAnyNode);

#if WITH_EDITOR
	namespace ConfigurableTriggerAnyNodePrivate
	{
		// The counts TriggerAny shipped a registration for, as "Trigger Any (N)" v1.
		constexpr int32 MinPreNodeConfigInputs = 2;
		constexpr int32 MaxPreNodeConfigInputs = 8;

		// The old inputs were indexed rather than sub-interface numbered, so every one of them is renamed.
		constexpr const TCHAR* OldInputNameFormat = TEXT("In {0}");
	}

	// Registered from FMetasoundExperimentalRuntimeModule::StartupModule, see MetasoundExperimentalNodeUpdates.h.
	namespace ConfigurableTriggerAnyNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs()
		{
			using namespace ConfigurableTriggerAnyNodePrivate;

			static const TArray<DynamicInterface::FNodeUpdateSpec> Specs = []()
			{
				const FString NewInputBaseName = static_cast<FName>(METASOUND_GET_PARAM_NAME(InputTrigger)).ToString();

				TArray<DynamicInterface::FNodeUpdateSpec> Result;
				Result.Reserve(MaxPreNodeConfigInputs - MinPreNodeConfigInputs + 1);

				static_assert(MaxPreNodeConfigInputs > MinPreNodeConfigInputs);

				for (int32 NumInputs = MinPreNodeConfigInputs; NumInputs <= MaxPreNodeConfigInputs; ++NumInputs)
				{
					DynamicInterface::FNodeUpdateSpec& Spec = Result.AddDefaulted_GetRef();

					// The input count is in the class Name, so each count is its own old class.
					Spec.OldClassName = FMetasoundFrontendClassName{ "TriggerAny", *FString::Printf(TEXT("Trigger Any (%d)"), NumInputs), "" };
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

#undef LOCTEXT_NAMESPACE // MetasoundExperimental_ConfigurableTriggerAnyNode
