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

#define LOCTEXT_NAMESPACE "MetasoundExperimental_ConfigurableMinNode"

namespace Metasound::Experimental
{
	namespace ConfigurableMinNodePrivate
	{
		// Names, descriptions and category match the Min.Min registrations this replaces, so a migrated node
		// keeps its connections and reads the same in the editor.
		METASOUND_PARAM(InputAValue, "A", "Input value A.");
		METASOUND_PARAM(InputBValue, "B", "Input value B.");
		METASOUND_PARAM(OutputValue, "Value", "The min of A and B.");

		const FLazyName VariantName{ "Type" };
		const FMetasoundFrontendClassName ClassName{ "UE", "Min", "" };

		FNodeClassMetadata CreateConfigurableMinNodeMetadata()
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
				METASOUND_LOCTEXT("ConfigurableMinNodeName", "Min"),
				METASOUND_LOCTEXT("ConfigurableMinNodeDescription", "Returns the min of A and B."),
				TEXT("UE"),
				METASOUND_LOCTEXT("ConfigurableMinPromptIfMissing", "Enable the MetaSoundExperimental Plugin"),
				MoveTemp(ClassInterface),
				{ NodeCategories::Math }
			};
		}
	}

	// Collapses Min.Min's three per-data-type registrations. The variant vertex resolves the type at operator
	// creation, so one operator template covers all of them. Both operands share the one variant, so they are
	// always the same type as each other and as the output.
	template<typename ValueType>
	class TConfigurableMinOperator : public TExecutableOperator<TConfigurableMinOperator<ValueType>>
	{
	public:
		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace ConfigurableMinNodePrivate;

			TDataReadReference<ValueType> InputA = InParams.InputData.GetOrCreateDefaultDataReadReference<ValueType>(
				METASOUND_GET_PARAM_NAME(InputAValue), InParams.OperatorSettings);
			TDataReadReference<ValueType> InputB = InParams.InputData.GetOrCreateDefaultDataReadReference<ValueType>(
				METASOUND_GET_PARAM_NAME(InputBValue), InParams.OperatorSettings);

			return MakeUnique<TConfigurableMinOperator>(InParams.OperatorSettings, InputA, InputB);
		}

		TConfigurableMinOperator(const FOperatorSettings& InSettings,
			const TDataReadReference<ValueType>& InInputA,
			const TDataReadReference<ValueType>& InInputB)
			: InputA(InInputA)
			, InputB(InInputB)
			, OutputValue(TDataWriteReferenceFactory<ValueType>::CreateAny(InSettings))
		{
			EvaluateMin();
		}

		virtual ~TConfigurableMinOperator() = default;

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableMinNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputAValue), InputA);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputBValue), InputB);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableMinNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputValue), OutputValue);
		}

		void Execute()
		{
			EvaluateMin();
		}

		void Reset(const IOperator::FResetParams& InParams)
		{
			EvaluateMin();
		}

	private:
		// Writes the smaller of the two inputs to the output, called from the constructor so the output is valid before the first Execute.
		void EvaluateMin()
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
					OutPtr[Index] = FMath::Min(APtr[Index], BPtr[Index]);
				}
			}
			else
			{
				*OutputValue = FMath::Min(*InputA, *InputB);
			}
		}

		TDataReadReference<ValueType> InputA;
		TDataReadReference<ValueType> InputB;
		TDataWriteReference<ValueType> OutputValue;
	};

	using FConfigurableMinNode = TVariantNodeFacade<
		TConfigurableMinOperator,
		FVariantTypes<int32, float, FAudioBuffer>,
		&ConfigurableMinNodePrivate::CreateConfigurableMinNodeMetadata>;

	METASOUND_REGISTER_NODE(FConfigurableMinNode);

#if WITH_EDITOR
	namespace ConfigurableMinNodePrivate
	{
		template<typename ValueType>
		DynamicInterface::FVariantNodeUpdateEntry MakeMinNodeUpdateEntry()
		{
			const FName DataTypeName = GetMetasoundDataTypeName<ValueType>();

			return DynamicInterface::FVariantNodeUpdateEntry
			{
				FMetasoundFrontendClassName{ "Min", "Min", DataTypeName },
				1, // Old major version
				{ { VariantName, DataTypeName } }
			};
		}
	}

	// Registered from FMetasoundExperimentalRuntimeModule::StartupModule, see MetasoundExperimentalNodeUpdates.h.
	namespace ConfigurableMinNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs()
		{
			using namespace ConfigurableMinNodePrivate;

			// The replacement keeps every vertex name, so no remap is needed.
			static const TArray<DynamicInterface::FNodeUpdateSpec> Specs = DynamicInterface::MakeVariantNodeUpdateSpecs(
				ClassName, /*NewMajorVersion*/ 1,
				{
					MakeMinNodeUpdateEntry<int32>(),
					MakeMinNodeUpdateEntry<float>(),
					MakeMinNodeUpdateEntry<FAudioBuffer>()
				});

			return Specs;
		}
	}
#endif // WITH_EDITOR
}

#undef LOCTEXT_NAMESPACE // MetasoundExperimental_ConfigurableMinNode
