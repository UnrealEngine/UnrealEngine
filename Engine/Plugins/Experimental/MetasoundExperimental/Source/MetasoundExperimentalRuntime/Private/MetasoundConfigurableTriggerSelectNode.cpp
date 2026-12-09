// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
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

#define LOCTEXT_NAMESPACE "MetasoundExperimental_ConfigurableTriggerSelectNode"

namespace Metasound::Experimental
{
	namespace ConfigurableTriggerSelectNodePrivate
	{
		// In and Index keep the names, descriptions and category of the Trigger Select registrations this replaces, so a
		// migrated node keeps those connections. The indexed outputs are renamed onto sub-interface instances.
		METASOUND_PARAM(InputTrigger, "In", "Input trigger.");
		METASOUND_PARAM(InputIndex, "Index", "The output index to trigger. Values outside the range are ignored.");
		METASOUND_PARAM(OutputTrigger, "Out", "Trigger output. Triggered when Index selects it (Max 32).");

		const FLazyName OutputsSubInterfaceName{ "Outputs" };
		const FMetasoundFrontendClassName ClassName{ "UE", "Trigger Select", "" };

		// The pre node configuration versions covered two to eight outputs.
		constexpr uint32 MinOutputs = 2;
		constexpr uint32 MaxOutputs = ConfigurableTriggerNodes::MaxOutputs;
		constexpr uint32 DefaultOutputs = 2;

		FNodeClassMetadata CreateConfigurableTriggerSelectNodeMetadata()
		{
			FClassInterface ClassInterface = CreateClassInterface(
				TInputDataVertex<FTrigger>
				{
					METASOUND_GET_PARAM_NAME(InputTrigger),
					METASOUND_GET_PARAM_METADATA(InputTrigger)
				},

				TInputDataVertex<int32>
				{
					METASOUND_GET_PARAM_NAME(InputIndex),
					METASOUND_GET_PARAM_METADATA(InputIndex),
					1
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
				METASOUND_LOCTEXT("ConfigurableTriggerSelectNodeName", "Trigger Select"),
				METASOUND_LOCTEXT("ConfigurableTriggerSelectNodeDescription", "Passes triggers through to the currently selected output trigger."),
				TEXT("UE"),
				METASOUND_LOCTEXT("ConfigurableTriggerSelectPromptIfMissing", "Enable the MetaSoundExperimental Plugin"),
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

	class FConfigurableTriggerSelectOperator : public TExecutableOperator<FConfigurableTriggerSelectOperator>
	{
	public:
		static const FNodeClassMetadata& GetNodeInfo()
		{
			static const FNodeClassMetadata Metadata = ConfigurableTriggerSelectNodePrivate::CreateConfigurableTriggerSelectNodeMetadata();

			return Metadata;
		}

		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace ConfigurableTriggerSelectNodePrivate;

			FTriggerReadRef TriggerIn = InParams.InputData.GetOrCreateDefaultDataReadReference<FTrigger>(
				METASOUND_GET_PARAM_NAME(InputTrigger), InParams.OperatorSettings);
			FInt32ReadRef IndexIn = InParams.InputData.GetOrCreateDefaultDataReadReference<int32>(
				METASOUND_GET_PARAM_NAME(InputIndex), InParams.OperatorSettings);

			return MakeUnique<FConfigurableTriggerSelectOperator>(InParams.OperatorSettings, TriggerIn, IndexIn, GetNumOutputs(InParams));
		}

		FConfigurableTriggerSelectOperator(const FOperatorSettings& InSettings, const FTriggerReadRef& InTrigger, const FInt32ReadRef& InIndex, uint32 InNumOutputs)
			: TriggerInput(InTrigger)
			, IndexInput(InIndex)
		{
			TriggerOutputs.Reserve(InNumOutputs);
			for (uint32 Index = 0; Index < InNumOutputs; ++Index)
			{
				TriggerOutputs.Add(FTriggerWriteRef::CreateNew(InSettings));
			}
		}

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableTriggerSelectNodePrivate;
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputTrigger), TriggerInput);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputIndex), IndexInput);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableTriggerSelectNodePrivate;
			InOutVertexData.BindSubInterfaceVertices(OutputsSubInterfaceName, METASOUND_GET_PARAM_NAME(OutputTrigger), TriggerOutputs);
		}

		void Execute()
		{
			for (const FTriggerWriteRef& TriggerOutput : TriggerOutputs)
			{
				TriggerOutput->AdvanceBlock();
			}

			TriggerInput->ExecuteBlock(
				[](int32 StartFrame, int32 EndFrame)
				{
				},
				[this](int32 StartFrame, int32 EndFrame)
				{
					if (FMath::IsWithin(*IndexInput, 0, TriggerOutputs.Num()))
					{
						TriggerOutputs[*IndexInput]->TriggerFrame(StartFrame);
					}
				});
		}

		void Reset(const IOperator::FResetParams& InParams)
		{
			for (const FTriggerWriteRef& TriggerOutput : TriggerOutputs)
			{
				TriggerOutput->Reset();
			}
		}

	private:
		FTriggerReadRef TriggerInput;
		FInt32ReadRef IndexInput;

		TArray<FTriggerWriteRef> TriggerOutputs;
	};

	using FConfigurableTriggerSelectNode = TNodeFacade<FConfigurableTriggerSelectOperator>;

	METASOUND_REGISTER_NODE(FConfigurableTriggerSelectNode);

#if WITH_EDITOR
	namespace ConfigurableTriggerSelectNodePrivate
	{
		// The counts Trigger Select shipped a registration for, as "Trigger Select (N)" v1.
		constexpr int32 MinPreNodeConfigOutputs = 2;
		constexpr int32 MaxPreNodeConfigOutputs = 8;

		// The old outputs were indexed rather than sub-interface numbered, so every one of them is renamed.
		constexpr const TCHAR* OldOutputNameFormat = TEXT("Out {0}");
	}

	// Registered from FMetasoundExperimentalRuntimeModule::StartupModule, see MetasoundExperimentalNodeUpdates.h.
	namespace ConfigurableTriggerSelectNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs()
		{
			using namespace ConfigurableTriggerSelectNodePrivate;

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
					Spec.OldClassName = FMetasoundFrontendClassName{ "UE", *FString::Printf(TEXT("Trigger Select (%d)"), NumOutputs), "" };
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

#undef LOCTEXT_NAMESPACE // MetasoundExperimental_ConfigurableTriggerSelectNode
