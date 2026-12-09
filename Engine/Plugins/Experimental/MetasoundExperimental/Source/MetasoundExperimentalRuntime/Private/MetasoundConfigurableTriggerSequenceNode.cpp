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

#define LOCTEXT_NAMESPACE "MetasoundExperimental_ConfigurableTriggerSequenceNode"

namespace Metasound::Experimental
{
	namespace ConfigurableTriggerSequenceNodePrivate
	{
		// In, Reset and Loop keep the names, descriptions and category of the Trigger Sequence registrations this replaces,
		// so a migrated node keeps those connections. The indexed outputs are renamed onto sub-interface instances.
		METASOUND_PARAM(InputTrigger, "In", "Input trigger.");
		METASOUND_PARAM(InputReset, "Reset", "Resets the sequence. When triggered, the next trigger will be Out 0.");
		METASOUND_PARAM(InputLoop, "Loop", "Whether the sequence will automatically loop back to Out 0 after all triggers have been called.");
		METASOUND_PARAM(OutputTrigger, "Out", "Trigger output in the sequence (Max 32).");

		const FLazyName OutputsSubInterfaceName{ "Outputs" };
		const FMetasoundFrontendClassName ClassName{ "UE", "Trigger Sequence", "" };

		// The pre node configuration versions covered two to eight outputs.
		constexpr uint32 MinOutputs = 2;
		constexpr uint32 MaxOutputs = ConfigurableTriggerNodes::MaxOutputs;
		constexpr uint32 DefaultOutputs = 2;

		FNodeClassMetadata CreateConfigurableTriggerSequenceNodeMetadata()
		{
			FClassInterface ClassInterface = CreateClassInterface(
				TInputDataVertex<FTrigger>
				{
					METASOUND_GET_PARAM_NAME(InputTrigger),
					METASOUND_GET_PARAM_METADATA(InputTrigger)
				},

				TInputDataVertex<FTrigger>
				{
					METASOUND_GET_PARAM_NAME(InputReset),
					METASOUND_GET_PARAM_METADATA(InputReset)
				},

				TInputDataVertex<bool>
				{
					METASOUND_GET_PARAM_NAME(InputLoop),
					METASOUND_GET_PARAM_METADATA(InputLoop),
					true
				},

				FSubInterfaceDescription
				{
					OutputsSubInterfaceName,
					MinOutputs,
					MaxOutputs,
					DefaultOutputs
				},

				FSubInterface
				{
					OutputsSubInterfaceName,

					TOutputDataVertex<FTrigger>
					{
						METASOUND_GET_PARAM_NAME(OutputTrigger),
						METASOUND_GET_PARAM_METADATA(OutputTrigger)
					}
				}
			);

			return FNodeClassMetadata
			{
				ClassName.ToNodeClassName(),
				1, // Major version
				0, // Minor version
				METASOUND_LOCTEXT("ConfigurableTriggerSequenceNodeName", "Trigger Sequence"),
				METASOUND_LOCTEXT("ConfigurableTriggerSequenceNodeDescription", "Each time this node is triggered, it sends the next output trigger in the sequence."),
				TEXT("UE"),
				METASOUND_LOCTEXT("ConfigurableTriggerSequencePromptIfMissing", "Enable the MetaSoundExperimental Plugin"),
				MoveTemp(ClassInterface),
				{ NodeCategories::Trigger }
			};
		}

		// Output data is not available at operator creation, so the count is read off the configured instance interface.
		uint32 GetNumOutputs(const FBuildOperatorParams& InParams)
		{
			uint32 NumOutputs = 0;
			InParams.Node.GetVertexInterface().GetOutputInterface().ForEachSubInterfaceInstance(OutputsSubInterfaceName,
				[&NumOutputs](TConstArrayView<FOutputDataVertex>) { ++NumOutputs; });

			return NumOutputs;
		}
	}

	class FConfigurableTriggerSequenceOperator : public TExecutableOperator<FConfigurableTriggerSequenceOperator>
	{
	public:
		static const FNodeClassMetadata& GetNodeInfo()
		{
			static const FNodeClassMetadata Metadata = ConfigurableTriggerSequenceNodePrivate::CreateConfigurableTriggerSequenceNodeMetadata();

			return Metadata;
		}

		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace ConfigurableTriggerSequenceNodePrivate;

			FTriggerReadRef TriggerIn = InParams.InputData.GetOrCreateDefaultDataReadReference<FTrigger>(
				METASOUND_GET_PARAM_NAME(InputTrigger), InParams.OperatorSettings);
			FTriggerReadRef ResetIn = InParams.InputData.GetOrCreateDefaultDataReadReference<FTrigger>(
				METASOUND_GET_PARAM_NAME(InputReset), InParams.OperatorSettings);
			FBoolReadRef LoopIn = InParams.InputData.GetOrCreateDefaultDataReadReference<bool>(
				METASOUND_GET_PARAM_NAME(InputLoop), InParams.OperatorSettings);

			return MakeUnique<FConfigurableTriggerSequenceOperator>(InParams.OperatorSettings, TriggerIn, ResetIn, LoopIn, GetNumOutputs(InParams));
		}

		FConfigurableTriggerSequenceOperator(const FOperatorSettings& InSettings, const FTriggerReadRef& InTrigger, const FTriggerReadRef& InReset,
			const FBoolReadRef& InLoop, uint32 InNumOutputs)
			: TriggerInput(InTrigger)
			, TriggerResetInput(InReset)
			, bLoopInput(InLoop)
		{
			TriggerOutputs.Reserve(InNumOutputs);
			for (uint32 Index = 0; Index < InNumOutputs; ++Index)
			{
				TriggerOutputs.Add(FTriggerWriteRef::CreateNew(InSettings));
			}
		}

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableTriggerSequenceNodePrivate;
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputTrigger), TriggerInput);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputReset), TriggerResetInput);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputLoop), bLoopInput);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableTriggerSequenceNodePrivate;
			InOutVertexData.BindSubInterfaceVertices(OutputsSubInterfaceName, METASOUND_GET_PARAM_NAME(OutputTrigger), TriggerOutputs);
		}

		void Execute()
		{
			for (const FTriggerWriteRef& TriggerOutput : TriggerOutputs)
			{
				TriggerOutput->AdvanceBlock();
			}

			// Reset is handled for the whole block before In, as the pre node configuration versions did, so a reset and
			// a trigger in the same block always restart the sequence first regardless of their frames.
			TriggerResetInput->ExecuteBlock(
				[](int32 StartFrame, int32 EndFrame)
				{
				},
				[this](int32 StartFrame, int32 EndFrame)
				{
					CurrentIndex = 0;
				});

			TriggerInput->ExecuteBlock(
				[](int32 StartFrame, int32 EndFrame)
				{
				},
				[this](int32 StartFrame, int32 EndFrame)
				{
					if (CurrentIndex < TriggerOutputs.Num())
					{
						TriggerOutputs[CurrentIndex]->TriggerFrame(StartFrame);
						++CurrentIndex;
					}

					if (*bLoopInput && CurrentIndex >= TriggerOutputs.Num())
					{
						CurrentIndex = 0;
					}
				});
		}

		void Reset(const IOperator::FResetParams& InParams)
		{
			for (const FTriggerWriteRef& TriggerOutput : TriggerOutputs)
			{
				TriggerOutput->Reset();
			}

			CurrentIndex = 0;
		}

	private:
		FTriggerReadRef TriggerInput;
		FTriggerReadRef TriggerResetInput;
		FBoolReadRef bLoopInput;

		TArray<FTriggerWriteRef> TriggerOutputs;

		int32 CurrentIndex = 0;
	};

	using FConfigurableTriggerSequenceNode = TNodeFacade<FConfigurableTriggerSequenceOperator>;

	METASOUND_REGISTER_NODE(FConfigurableTriggerSequenceNode);

#if WITH_EDITOR
	namespace ConfigurableTriggerSequenceNodePrivate
	{
		// The counts Trigger Sequence shipped a registration for, as "Trigger Sequence (N)" v1.
		constexpr int32 MinPreNodeConfigOutputs = 2;
		constexpr int32 MaxPreNodeConfigOutputs = 8;

		// The old outputs were indexed rather than sub-interface numbered, so every one of them is renamed.
		constexpr const TCHAR* OldOutputNameFormat = TEXT("Out {0}");
	}

	// Registered from FMetasoundExperimentalRuntimeModule::StartupModule, see MetasoundExperimentalNodeUpdates.h.
	namespace ConfigurableTriggerSequenceNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs()
		{
			using namespace ConfigurableTriggerSequenceNodePrivate;

			static const TArray<DynamicInterface::FNodeUpdateSpec> Specs = []()
			{
				const FString NewOutputBaseName = static_cast<FName>(METASOUND_GET_PARAM_NAME(OutputTrigger)).ToString();

				TArray<DynamicInterface::FNodeUpdateSpec> Result;
				Result.Reserve(MaxPreNodeConfigOutputs - MinPreNodeConfigOutputs + 1);

				static_assert(MaxPreNodeConfigOutputs > MinPreNodeConfigOutputs);
				static_assert(MinPreNodeConfigOutputs >= MinOutputs && MaxPreNodeConfigOutputs <= MaxOutputs);

				for (int32 NumOutputs = MinPreNodeConfigOutputs; NumOutputs <= MaxPreNodeConfigOutputs; ++NumOutputs)
				{
					DynamicInterface::FNodeUpdateSpec& Spec = Result.AddDefaulted_GetRef();

					// The output count is in the class Name, so each count is its own old class.
					Spec.OldClassName = FMetasoundFrontendClassName{ "UE", *FString::Printf(TEXT("Trigger Sequence (%d)"), NumOutputs), "" };
					Spec.OldMajorVersion = 1;
					Spec.NewClassName = ClassName;
					Spec.NewMajorVersion = 1;

					// The count has to be set for the remap below to have vertices to land on. Without it the
					// updated node comes up with DefaultOutputs outputs and everything past Out_1 is dropped.
					Spec.SubInterfaceCounts = { { OutputsSubInterfaceName, static_cast<uint32>(NumOutputs) } };
					Spec.OutputVertexRemap = DynamicInterface::MakeIndexedVertexRemap(OldOutputNameFormat, *NewOutputBaseName, NumOutputs);
				}

				return Result;
			}();

			return Specs;
		}
	}
#endif // WITH_EDITOR
}

#undef LOCTEXT_NAMESPACE // MetasoundExperimental_ConfigurableTriggerSequenceNode
