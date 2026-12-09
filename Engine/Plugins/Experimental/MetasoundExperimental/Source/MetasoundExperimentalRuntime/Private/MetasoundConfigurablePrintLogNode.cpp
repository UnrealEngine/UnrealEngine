// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/UnrealString.h"
#include "Interfaces/MetasoundFrontendSourceInterface.h"
#include "Internationalization/Text.h"
#include "MetasoundDataReference.h"
#include "MetasoundDynamicInterfaceNodeUpdate.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundExperimentalNodeUpdates.h"
#include "MetasoundLog.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundParamHelper.h"
#include "MetasoundPrimitives.h"
#include "MetasoundStandardNodesCategories.h"
#include "MetasoundTrigger.h"
#include "MetasoundVariantNodeFacade.h"
#include "MetasoundVertex.h"
#include "MetasoundVertexData.h"

#define LOCTEXT_NAMESPACE "MetasoundExperimental_ConfigurablePrintLogNode"

namespace Metasound::Experimental
{
	namespace ConfigurablePrintLogNodePrivate
	{
		METASOUND_PARAM(InputTrigger, "Trigger", "Trigger to write the set value to the log.");
		METASOUND_PARAM(InputLabel, "Label", "The label to attach to the value that will be logged.");
		METASOUND_PARAM(InputValueToLog, "Value To Log", "The value to record to the log when triggered.");

		const FLazyName VariantName{ "Type" };
		const FMetasoundFrontendClassName ClassName{ "UE", "Print Log", "" };

		FNodeClassMetadata CreateConfigurablePrintLogNodeMetadata()
		{
			FClassInterface ClassInterface = CreateClassInterface(
				TInputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputTrigger)),
				TInputDataVertex<FString>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputLabel)),

				TInputVariantVertex<int32, float, bool, FString>
				{
					METASOUND_GET_PARAM_NAME(InputValueToLog),
					VariantName,
					METASOUND_GET_PARAM_METADATA(InputValueToLog)
				}
			);

			return FNodeClassMetadata
			{
				ClassName.ToNodeClassName(),
				1, // Major version
				0, // Minor version
				METASOUND_LOCTEXT("ConfigurablePrintLogNodeName", "Print Log"),
				METASOUND_LOCTEXT("ConfigurablePrintLogNodeDescription", "Used to record values to the log, on trigger"),
				TEXT("UE"),
				METASOUND_LOCTEXT("ConfigurablePrintLogPromptIfMissing", "Enable the MetaSoundExperimental Plugin"),
				MoveTemp(ClassInterface),
				{ NodeCategories::Debug },
				{ METASOUND_LOCTEXT("ConfigurablePrintLogKeyword", "Debug") }
			};
		}
	}

	// Collapses Print Log's four per-data-type registrations onto the Type variant on "Value To Log".
	template<typename ValueType>
	class TConfigurablePrintLogOperator : public TExecutableOperator<TConfigurablePrintLogOperator<ValueType>>
	{
	public:
		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
// Only logs in Debug and Development
#if UE_BUILD_DEBUG || UE_BUILD_DEVELOPMENT
			using namespace ConfigurablePrintLogNodePrivate;

			const FInputVertexInterfaceData& InputData = InParams.InputData;

			TDataReadReference<FTrigger> Trigger = InputData.GetOrCreateDefaultDataReadReference<FTrigger>(METASOUND_GET_PARAM_NAME(InputTrigger), InParams.OperatorSettings);
			TDataReadReference<FString> Label = InputData.GetOrCreateDefaultDataReadReference<FString>(METASOUND_GET_PARAM_NAME(InputLabel), InParams.OperatorSettings);
			TDataReadReference<ValueType> ValueToLog = InputData.GetOrCreateDefaultDataReadReference<ValueType>(METASOUND_GET_PARAM_NAME(InputValueToLog), InParams.OperatorSettings);

			return MakeUnique<TConfigurablePrintLogOperator>(InParams, Trigger, Label, ValueToLog);
#else	// UE_BUILD_DEBUG || UE_BUILD_DEVELOPMENT
			// Empty binds mark the operator as stateless, so the IOperator defaults don't warn about missing overrides.
			class FPrintLogNoOpOperator : public FNoOpOperator
			{
			public:
				virtual void BindInputs(FInputVertexInterfaceData&) override {}
				virtual void BindOutputs(FOutputVertexInterfaceData&) override {}
			};

			// No outputs and no execute, so the builder drops it from the execution stack.
			return MakeUnique<FPrintLogNoOpOperator>();
#endif // UE_BUILD_DEBUG || UE_BUILD_DEVELOPMENT
		}

		TConfigurablePrintLogOperator(const FBuildOperatorParams& InParams,
			const TDataReadReference<FTrigger>& InTrigger,
			const TDataReadReference<FString>& InLabel,
			const TDataReadReference<ValueType>& InValueToLog)
			: Trigger(InTrigger)
			, Label(InLabel)
			, ValueToLog(InValueToLog)
		{
			Reset(InParams);
		}

		virtual ~TConfigurablePrintLogOperator() = default;

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurablePrintLogNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputTrigger), Trigger);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputLabel), Label);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputValueToLog), ValueToLog);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData&) override
		{
		}

		void Reset(const IOperator::FResetParams& InParams)
		{
			GraphName.Reset();
			InstanceID = INDEX_NONE;

			// Logs the last segment of the graph's dotted path name.
			if (InParams.Environment.Contains<FString>(Frontend::SourceInterface::Environment::GraphName))
			{
				const FString& GraphNameFull = InParams.Environment.GetValue<FString>(Frontend::SourceInterface::Environment::GraphName);
				TArray<FString> ParsedString;
				GraphNameFull.ParseIntoArray(ParsedString, TEXT("."), true);
				if (ParsedString.Num() > 0)
				{
					GraphName = ParsedString.Last();
				}
			}

			if (InParams.Environment.Contains<uint64>(Frontend::SourceInterface::Environment::TransmitterID))
			{
				InstanceID = InParams.Environment.GetValue<uint64>(Frontend::SourceInterface::Environment::TransmitterID);
			}
		}

		void Execute()
		{
			if (*Trigger)
			{
				UE_LOGF(LogMetaSound, Display, "[%ls:%llu]: %ls %ls", *GraphName, InstanceID, **Label, *LexToString(*ValueToLog));
			}
		}

	private:
		TDataReadReference<FTrigger> Trigger;
		TDataReadReference<FString> Label;
		TDataReadReference<ValueType> ValueToLog;

		FString GraphName;
		uint64 InstanceID = INDEX_NONE;
	};

	using FConfigurablePrintLogNode = TVariantNodeFacade<
		TConfigurablePrintLogOperator,
		FVariantTypes<int32, float, bool, FString>,
		&ConfigurablePrintLogNodePrivate::CreateConfigurablePrintLogNodeMetadata>;

	METASOUND_REGISTER_NODE(FConfigurablePrintLogNode);

#if WITH_EDITOR
	namespace ConfigurablePrintLogNodePrivate
	{
		template<typename ValueType>
		DynamicInterface::FVariantNodeUpdateEntry MakePrintLogNodeUpdateEntry()
		{
			const FName DataTypeName = GetMetasoundDataTypeName<ValueType>();

			return DynamicInterface::FVariantNodeUpdateEntry
			{
				FMetasoundFrontendClassName{ "Print Log", "Print Log", DataTypeName },
				1, // Old major version
				{ { VariantName, DataTypeName } }
			};
		}
	}

	// Registered from FMetasoundExperimentalRuntimeModule::StartupModule, see MetasoundExperimentalNodeUpdates.h.
	namespace ConfigurablePrintLogNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs()
		{
			using namespace ConfigurablePrintLogNodePrivate;

			// The replacement keeps every vertex name, so no remap is needed.
			static const TArray<DynamicInterface::FNodeUpdateSpec> Specs = DynamicInterface::MakeVariantNodeUpdateSpecs(
				ClassName, /*NewMajorVersion*/ 1,
				{
					MakePrintLogNodeUpdateEntry<int32>(),
					MakePrintLogNodeUpdateEntry<float>(),
					MakePrintLogNodeUpdateEntry<bool>(),
					MakePrintLogNodeUpdateEntry<FString>()
				});

			return Specs;
		}
	}
#endif // WITH_EDITOR
}

#undef LOCTEXT_NAMESPACE // MetasoundExperimental_ConfigurablePrintLogNode
