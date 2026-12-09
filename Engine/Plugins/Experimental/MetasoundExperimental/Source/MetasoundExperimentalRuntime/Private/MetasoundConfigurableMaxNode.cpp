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
#include "MetasoundVariantNodeFacade.h"
#include "MetasoundVertex.h"
#include "MetasoundVertexData.h"

#define LOCTEXT_NAMESPACE "MetasoundExperimental_ConfigurableMaxNode"

namespace Metasound::Experimental
{
	namespace ConfigurableMaxNodePrivate
	{
		// Names, descriptions and category match the Max.Max registrations this replaces, so a migrated node
		// keeps its connections and reads the same in the editor.
		METASOUND_PARAM(InputAValue, "A", "Input value A.");
		METASOUND_PARAM(InputBValue, "B", "Input value B.");
		METASOUND_PARAM(OutputValue, "Value", "The max of A and B.");

		const FLazyName VariantName{ "Type" };
		const FMetasoundFrontendClassName ClassName{ "UE", "Max", "" };

		FNodeClassMetadata CreateConfigurableMaxNodeMetadata()
		{
			FClassInterface ClassInterface = CreateClassInterface(
				TInputVariantVertex<int32, float, FAudioBuffer>
				{
					METASOUND_GET_PARAM_NAME(InputAValue),
					VariantName,
					METASOUND_GET_PARAM_METADATA(InputAValue)
				},

				TInputVariantVertex<int32, float, FAudioBuffer>
				{
					METASOUND_GET_PARAM_NAME(InputBValue),
					VariantName,
					METASOUND_GET_PARAM_METADATA(InputBValue)
				},

				TOutputVariantVertex<int32, float, FAudioBuffer>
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
				METASOUND_LOCTEXT("ConfigurableMaxNodeName", "Max"),
				METASOUND_LOCTEXT("ConfigurableMaxNodeDescription", "Returns the max of A and B."),
				TEXT("UE"),
				METASOUND_LOCTEXT("ConfigurableMaxPromptIfMissing", "Enable the MetaSoundExperimental Plugin"),
				MoveTemp(ClassInterface),
				{ NodeCategories::Math }
			};
		}
	}

	// Collapses Max.Max's three per-data-type registrations. The variant vertex resolves the type at operator
	// creation, so one operator template covers all of them. Both operands share the one variant, so they are
	// always the same type as each other and as the output.
	template<typename ValueType>
	class TConfigurableMaxOperator : public TExecutableOperator<TConfigurableMaxOperator<ValueType>>
	{
	public:
		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace ConfigurableMaxNodePrivate;

			TDataReadReference<ValueType> InputA = InParams.InputData.GetOrCreateDefaultDataReadReference<ValueType>(
				METASOUND_GET_PARAM_NAME(InputAValue), InParams.OperatorSettings);
			TDataReadReference<ValueType> InputB = InParams.InputData.GetOrCreateDefaultDataReadReference<ValueType>(
				METASOUND_GET_PARAM_NAME(InputBValue), InParams.OperatorSettings);

			return MakeUnique<TConfigurableMaxOperator>(InParams.OperatorSettings, InputA, InputB);
		}

		TConfigurableMaxOperator(const FOperatorSettings& InSettings,
			const TDataReadReference<ValueType>& InInputA,
			const TDataReadReference<ValueType>& InInputB)
			: InputA(InInputA)
			, InputB(InInputB)
			, OutputValue(TDataWriteReferenceFactory<ValueType>::CreateAny(InSettings))
		{
			EvaluateMax();
		}

		virtual ~TConfigurableMaxOperator() = default;

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableMaxNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputAValue), InputA);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputBValue), InputB);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableMaxNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputValue), OutputValue);
		}

		void Execute()
		{
			EvaluateMax();
		}

		void Reset(const IOperator::FResetParams& InParams)
		{
			EvaluateMax();
		}

	private:
		// Writes the larger of the two inputs to the output, called from the constructor so the output is valid before the first Execute.
		void EvaluateMax()
		{
			if constexpr (std::is_same_v<ValueType, FAudioBuffer>)
			{
				// An absent input is silence, and silence still takes part in the comparison.
				const TArrayView<const float> AView = InputA->GetViewOrSilence();
				const TArrayView<const float> BView = InputB->GetViewOrSilence();
				const TArrayView<float> OutView = OutputValue->GetOrCreateView();
				const int32 NumSamples = AView.Num();

				// The loop below walks every buffer to A's length, so a shorter operand would read or write out of
				// bounds rather than produce a wrong sample.
				ensure(BView.Num() == NumSamples);
				ensure(OutView.Num() == NumSamples);

				// Views give the lengths, raw pointers walk the samples: TArrayView::operator[] range checks on
				// every access, which is not worth paying per sample in a render loop.
				float* OutPtr = OutView.GetData();
				const float* APtr = AView.GetData();
				const float* BPtr = BView.GetData();

				for (int32 Index = 0; Index < NumSamples; ++Index)
				{
					OutPtr[Index] = FMath::Max(APtr[Index], BPtr[Index]);
				}
			}
			else
			{
				*OutputValue = FMath::Max(*InputA, *InputB);
			}
		}

		TDataReadReference<ValueType> InputA;
		TDataReadReference<ValueType> InputB;
		TDataWriteReference<ValueType> OutputValue;
	};

	using FConfigurableMaxNode = TVariantNodeFacade<
		TConfigurableMaxOperator,
		FVariantTypes<int32, float, FAudioBuffer>,
		&ConfigurableMaxNodePrivate::CreateConfigurableMaxNodeMetadata>;

	METASOUND_REGISTER_NODE(FConfigurableMaxNode);

#if WITH_EDITOR
	namespace ConfigurableMaxNodePrivate
	{
		template<typename ValueType>
		DynamicInterface::FVariantNodeUpdateEntry MakeMaxNodeUpdateEntry()
		{
			const FName DataTypeName = GetMetasoundDataTypeName<ValueType>();

			return DynamicInterface::FVariantNodeUpdateEntry
			{
				FMetasoundFrontendClassName{ "Max", "Max", DataTypeName },
				1, // Old major version
				{ { VariantName, DataTypeName } }
			};
		}
	}

	// Registered from FMetasoundExperimentalRuntimeModule::StartupModule, see MetasoundExperimentalNodeUpdates.h.
	namespace ConfigurableMaxNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs()
		{
			using namespace ConfigurableMaxNodePrivate;

			// The replacement keeps every vertex name, so no remap is needed.
			static const TArray<DynamicInterface::FNodeUpdateSpec> Specs = DynamicInterface::MakeVariantNodeUpdateSpecs(
				ClassName, /*NewMajorVersion*/ 1,
				{
					MakeMaxNodeUpdateEntry<int32>(),
					MakeMaxNodeUpdateEntry<float>(),
					MakeMaxNodeUpdateEntry<FAudioBuffer>()
				});

			return Specs;
		}
	}
#endif // WITH_EDITOR
}

#undef LOCTEXT_NAMESPACE // MetasoundExperimental_ConfigurableMaxNode
