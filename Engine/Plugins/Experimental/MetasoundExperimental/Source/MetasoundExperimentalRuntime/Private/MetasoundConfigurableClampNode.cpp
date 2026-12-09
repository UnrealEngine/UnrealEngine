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
#include "MetasoundVariantNodeFacade.h"
#include "MetasoundVertex.h"
#include "MetasoundVertexData.h"

#define LOCTEXT_NAMESPACE "MetasoundExperimental_ConfigurableClampNode"

namespace Metasound::Experimental
{
	namespace ConfigurableClampNodePrivate
	{
		// Names, descriptions and category match the Clamp.Clamp registrations this replaces, so a migrated
		// node keeps its connections and reads the same in the editor.
		METASOUND_PARAM(InputValue, "In", "Input value to clamp.");
		METASOUND_PARAM(InputMinValue, "Min", "The min value to clamp.");
		METASOUND_PARAM(InputMaxValue, "Max", "The max value to clamp.");
		METASOUND_PARAM(OutputValue, "Value", "The clamped value.");

		const FLazyName VariantName{ "Type" };
		const FMetasoundFrontendClassName ClassName{ "UE", "Clamp", "" };

		FNodeClassMetadata CreateConfigurableClampNodeMetadata()
		{
			FClassInterface ClassInterface = CreateClassInterface(
				TInputVariantVertex<int32, float, FAudioBuffer>
				{
					METASOUND_GET_PARAM_NAME(InputValue),
					VariantName,
					METASOUND_GET_PARAM_METADATA(InputValue)
				},

				TInputVariantVertex<int32, float, FAudioBuffer>
				{
					METASOUND_GET_PARAM_NAME(InputMinValue),
					VariantName,
					METASOUND_GET_PARAM_METADATA(InputMinValue)
				},

				TInputVariantVertex<int32, float, FAudioBuffer>
				{
					METASOUND_GET_PARAM_NAME(InputMaxValue),
					VariantName,
					METASOUND_GET_PARAM_METADATA(InputMaxValue)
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
				METASOUND_LOCTEXT("ConfigurableClampNodeName", "Clamp"),
				METASOUND_LOCTEXT("ConfigurableClampNodeDescription", "Returns the clamped value of the input within the given value range."),
				TEXT("UE"),
				METASOUND_LOCTEXT("ConfigurableClampPromptIfMissing", "Enable the MetaSoundExperimental Plugin"),
				MoveTemp(ClassInterface),
				{ NodeCategories::Math },
				{ METASOUND_LOCTEXT("ConfigurableClampKeyword", "Clamp") }
			};
		}
	}

	// Collapses Clamp.Clamp's three per-data-type registrations. The variant vertex resolves the type at operator
	// creation, so one operator template covers all of them. All four vertices share the one variant, so the range
	// operands are always the same type as the value being clamped.
	template<typename ValueType>
	class TConfigurableClampOperator : public TExecutableOperator<TConfigurableClampOperator<ValueType>>
	{
	public:
		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace ConfigurableClampNodePrivate;

			TDataReadReference<ValueType> InputValue = InParams.InputData.GetOrCreateDefaultDataReadReference<ValueType>(
				METASOUND_GET_PARAM_NAME(InputValue), InParams.OperatorSettings);
			TDataReadReference<ValueType> InputMinValue = InParams.InputData.GetOrCreateDefaultDataReadReference<ValueType>(
				METASOUND_GET_PARAM_NAME(InputMinValue), InParams.OperatorSettings);
			TDataReadReference<ValueType> InputMaxValue = InParams.InputData.GetOrCreateDefaultDataReadReference<ValueType>(
				METASOUND_GET_PARAM_NAME(InputMaxValue), InParams.OperatorSettings);

			return MakeUnique<TConfigurableClampOperator>(InParams.OperatorSettings, InputValue, InputMinValue, InputMaxValue);
		}

		TConfigurableClampOperator(const FOperatorSettings& InSettings,
			const TDataReadReference<ValueType>& InInputValue,
			const TDataReadReference<ValueType>& InInputMinValue,
			const TDataReadReference<ValueType>& InInputMaxValue)
			: InputValue(InInputValue)
			, InputMinValue(InInputMinValue)
			, InputMaxValue(InInputMaxValue)
			, OutputValue(TDataWriteReferenceFactory<ValueType>::CreateAny(InSettings))
		{
			EvaluateClamp();
		}

		virtual ~TConfigurableClampOperator() = default;

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableClampNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputValue), InputValue);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputMinValue), InputMinValue);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputMaxValue), InputMaxValue);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableClampNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputValue), OutputValue);
		}

		void Execute()
		{
			EvaluateClamp();
		}

		void Reset(const IOperator::FResetParams& InParams)
		{
			EvaluateClamp();
		}

	private:
		// Writes the clamped input to the output, called from the constructor so the output is valid before the first Execute.
		void EvaluateClamp()
		{
			if constexpr (std::is_same_v<ValueType, FAudioBuffer>)
			{
				// Clamp(0, Min, Max) is 0 exactly when Min <= 0 <= Max. An absent bound is 0, so it always qualifies.
				if (InputValue->IsAbsent() && Audio::ArrayBoundsContain(InputMinValue->GetViewOrSilence(), InputMaxValue->GetViewOrSilence(), 0.0f))
				{
					OutputValue->Zero();
					return;
				}

				// An absent input is silence, and a clamp of silence still has to honour the bounds.
				const TArrayView<const float> InView = InputValue->GetViewOrSilence();
				const TArrayView<const float> MinView = InputMinValue->GetViewOrSilence();
				const TArrayView<const float> MaxView = InputMaxValue->GetViewOrSilence();
				const TArrayView<float> OutView = OutputValue->GetOrCreateView();
				const int32 NumSamples = InView.Num();

				// The loop below walks every buffer to the input's length, so a shorter operand would read or write
				// out of bounds rather than produce a wrong sample.
				ensure(MinView.Num() == NumSamples);
				ensure(MaxView.Num() == NumSamples);
				ensure(OutView.Num() == NumSamples);

				// Views give the lengths, raw pointers walk the samples: TArrayView::operator[] range checks on
				// every access, which is not worth paying per sample in a render loop.
				float* OutPtr = OutView.GetData();
				const float* InPtr = InView.GetData();
				const float* MinPtr = MinView.GetData();
				const float* MaxPtr = MaxView.GetData();

				for (int32 Index = 0; Index < NumSamples; ++Index)
				{
					OutPtr[Index] = FMath::Clamp(InPtr[Index], MinPtr[Index], MaxPtr[Index]);
				}
			}
			else
			{
				*OutputValue = FMath::Clamp(*InputValue, *InputMinValue, *InputMaxValue);
			}
		}

		TDataReadReference<ValueType> InputValue;
		TDataReadReference<ValueType> InputMinValue;
		TDataReadReference<ValueType> InputMaxValue;
		TDataWriteReference<ValueType> OutputValue;
	};

	using FConfigurableClampNode = TVariantNodeFacade<
		TConfigurableClampOperator,
		FVariantTypes<int32, float, FAudioBuffer>,
		&ConfigurableClampNodePrivate::CreateConfigurableClampNodeMetadata>;

	METASOUND_REGISTER_NODE(FConfigurableClampNode);

#if WITH_EDITOR
	namespace ConfigurableClampNodePrivate
	{
		template<typename ValueType>
		DynamicInterface::FVariantNodeUpdateEntry MakeClampNodeUpdateEntry()
		{
			const FName DataTypeName = GetMetasoundDataTypeName<ValueType>();

			return DynamicInterface::FVariantNodeUpdateEntry
			{
				FMetasoundFrontendClassName{ "Clamp", "Clamp", DataTypeName },
				1, // Old major version
				{ { VariantName, DataTypeName } }
			};
		}
	}

	// Registered from FMetasoundExperimentalRuntimeModule::StartupModule, see MetasoundExperimentalNodeUpdates.h.
	namespace ConfigurableClampNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs()
		{
			using namespace ConfigurableClampNodePrivate;

			// The replacement keeps every vertex name, so no remap is needed.
			static const TArray<DynamicInterface::FNodeUpdateSpec> Specs = DynamicInterface::MakeVariantNodeUpdateSpecs(
				ClassName, /*NewMajorVersion*/ 1,
				{
					MakeClampNodeUpdateEntry<int32>(),
					MakeClampNodeUpdateEntry<float>(),
					MakeClampNodeUpdateEntry<FAudioBuffer>()
				});

			return Specs;
		}
	}
#endif // WITH_EDITOR
}

#undef LOCTEXT_NAMESPACE // MetasoundExperimental_ConfigurableClampNode
