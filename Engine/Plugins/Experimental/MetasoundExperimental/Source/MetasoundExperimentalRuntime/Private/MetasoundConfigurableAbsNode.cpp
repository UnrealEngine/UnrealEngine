// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DSP/FloatArrayMath.h"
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
#include "MetasoundTime.h"
#include "MetasoundVariantNodeFacade.h"
#include "MetasoundVertex.h"
#include "MetasoundVertexData.h"

#define LOCTEXT_NAMESPACE "MetasoundExperimental_ConfigurableAbsNode"

namespace Metasound::Experimental
{
	namespace ConfigurableAbsNodePrivate
	{
		// Names, descriptions and category match the AbsoluteValue.Abs registrations this replaces, so a
		// migrated node keeps its connections and reads the same in the editor.
		METASOUND_PARAM(InputValue, "Input", "Input value.");
		METASOUND_PARAM(OutputValue, "Value", "The Absolute Value of the input.");

		const FLazyName VariantName{ "DataType" };
		const FMetasoundFrontendClassName ClassName{ "UE", "Abs", "" };

		FNodeClassMetadata CreateConfigurableAbsNodeMetadata()
		{
			FClassInterface ClassInterface = CreateClassInterface(
				TInputVariantVertex<int32, float, FTime, FAudioBuffer>
				{
					METASOUND_GET_PARAM_NAME(InputValue),
					VariantName,
					METASOUND_GET_PARAM_METADATA(InputValue)
				},

				TOutputVariantVertex<int32, float, FTime, FAudioBuffer>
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
				METASOUND_LOCTEXT("ConfigurableAbsNodeName", "Abs"),
				METASOUND_LOCTEXT("ConfigurableAbsNodeDescription", "Returns the Absolute Value of the input."),
				TEXT("UE"),
				METASOUND_LOCTEXT("ConfigurableAbsPromptIfMissing", "Enable the MetaSoundExperimental Plugin"),
				MoveTemp(ClassInterface),
				{ NodeCategories::Math }
			};
		}
	}

	// Collapses AbsoluteValue.Abs's four per-data-type registrations. The variant vertex resolves the type at
	// operator creation, so one operator template covers all of them.
	template<typename ValueType>
	class TConfigurableAbsOperator : public TExecutableOperator<TConfigurableAbsOperator<ValueType>>
	{
	public:
		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace ConfigurableAbsNodePrivate;

			TDataReadReference<ValueType> Input = InParams.InputData.GetOrCreateDefaultDataReadReference<ValueType>(
				METASOUND_GET_PARAM_NAME(InputValue), InParams.OperatorSettings);

			return MakeUnique<TConfigurableAbsOperator>(InParams.OperatorSettings, Input);
		}

		TConfigurableAbsOperator(const FOperatorSettings& InSettings, const TDataReadReference<ValueType>& InInput)
			: Input(InInput)
			, OutputValue(TDataWriteReferenceFactory<ValueType>::CreateAny(InSettings))
		{
			EvaluateAbs();
		}

		virtual ~TConfigurableAbsOperator() = default;

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableAbsNodePrivate;
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputValue), Input);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableAbsNodePrivate;
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputValue), OutputValue);
		}

		void Execute()
		{
			EvaluateAbs();
		}

		void Reset(const IOperator::FResetParams& InParams)
		{
			EvaluateAbs();
		}

	private:
		// Writes the absolute value of the input to the output, called from the constructor so the output is valid before the first Execute.
		void EvaluateAbs()
		{
			if constexpr (std::is_same_v<ValueType, FAudioBuffer>)
			{
				if (Input->IsAbsent())
				{
					OutputValue->Zero();
				}
				else
				{
					Audio::ArrayAbs(Input->GetView(), OutputValue->GetOrCreateView());
				}
			}
			else if constexpr (std::is_same_v<ValueType, FTime>)
			{
				*OutputValue = FTime(FMath::Abs(Input->GetSeconds()));
			}
			else
			{
				*OutputValue = FMath::Abs(*Input);
			}
		}

		TDataReadReference<ValueType> Input;
		TDataWriteReference<ValueType> OutputValue;
	};

	using FConfigurableAbsNode = TVariantNodeFacade<
		TConfigurableAbsOperator,
		FVariantTypes<int32, float, FTime, FAudioBuffer>,
		&ConfigurableAbsNodePrivate::CreateConfigurableAbsNodeMetadata>;

	METASOUND_REGISTER_NODE(FConfigurableAbsNode);

#if WITH_EDITOR
	namespace ConfigurableAbsNodePrivate
	{
		template<typename ValueType>
		DynamicInterface::FVariantNodeUpdateEntry MakeAbsNodeUpdateEntry()
		{
			const FName DataTypeName = GetMetasoundDataTypeName<ValueType>();

			return DynamicInterface::FVariantNodeUpdateEntry
			{
				FMetasoundFrontendClassName{ "AbsoluteValue", "Abs", DataTypeName },
				1, // Old major version
				{ { VariantName, DataTypeName } }
			};
		}
	}

	// Registered from FMetasoundExperimentalRuntimeModule::StartupModule, see MetasoundExperimentalNodeUpdates.h.
	namespace ConfigurableAbsNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs()
		{
			using namespace ConfigurableAbsNodePrivate;

			static const TArray<DynamicInterface::FNodeUpdateSpec> Specs = DynamicInterface::MakeVariantNodeUpdateSpecs(
				ClassName, /*NewMajorVersion*/ 1,
				{
					MakeAbsNodeUpdateEntry<int32>(),
					MakeAbsNodeUpdateEntry<float>(),
					MakeAbsNodeUpdateEntry<FTime>(),
					MakeAbsNodeUpdateEntry<FAudioBuffer>()
				});

			return Specs;
		}
	}
#endif // WITH_EDITOR
}

#undef LOCTEXT_NAMESPACE // MetasoundExperimental_ConfigurableAbsNode
