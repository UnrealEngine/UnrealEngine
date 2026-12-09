// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/UnrealString.h"
#include "DSP/FloatArrayMath.h"
#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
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
#include "MetasoundVariantNodeFacade.h"
#include "MetasoundVertex.h"
#include "MetasoundVertexData.h"

#define LOCTEXT_NAMESPACE "MetasoundExperimental_ConfigurableCrossfadeNode"

namespace Metasound::Experimental
{
	namespace ConfigurableCrossfadeNodePrivate
	{
		// Crossfade Value and Out keep the names, descriptions and category of the Crossfade registrations this replaces,
		// so a migrated node keeps those connections. The indexed inputs are renamed onto sub-interface instances.
		METASOUND_PARAM(InputCrossfadeValue, "Crossfade Value", "Crossfade value to crossfade across inputs. Output will be the float value between adjacent whole number values.");
		METASOUND_PARAM(InputValue, "In", "Crossfade input. Crossfade Value blends between adjacent inputs (Max 32).");
		METASOUND_PARAM(OutputValue, "Out", "Output value.");

		const FLazyName VariantName{ "Type" };
		const FLazyName InputsSubInterfaceName{ "Inputs" };
		const FMetasoundFrontendClassName ClassName{ "UE", "Crossfade", "" };

		// The pre node configuration versions covered two to eight inputs. Audio only mixes the inputs with a non zero
		// gain, so the ceiling is only there to keep an accidental instance count from producing an unusable node.
		constexpr uint32 MinInputs = 2;
		constexpr uint32 MaxInputs = ConfigurableTriggerNodes::MaxInputs;
		constexpr uint32 DefaultInputs = 2;

		FNodeClassMetadata CreateConfigurableCrossfadeNodeMetadata()
		{
			FClassInterface ClassInterface = CreateClassInterface(
				TInputDataVertex<float>
				{
					METASOUND_GET_PARAM_NAME(InputCrossfadeValue),
					METASOUND_GET_PARAM_METADATA(InputCrossfadeValue)
				},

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

					TInputVariantVertex<float, FAudioBuffer>
					{
						METASOUND_GET_PARAM_NAME(InputValue),
						VariantName,
						METASOUND_GET_PARAM_METADATA(InputValue)
					}
				},

				TOutputVariantVertex<float, FAudioBuffer>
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
				METASOUND_LOCTEXT("ConfigurableCrossfadeNodeName", "Crossfade"),
				METASOUND_LOCTEXT("ConfigurableCrossfadeNodeDescription", "Crossfades inputs to outputs."),
				TEXT("UE"),
				METASOUND_LOCTEXT("ConfigurableCrossfadePromptIfMissing", "Enable the MetaSoundExperimental Plugin"),
				MoveTemp(ClassInterface),
				{ NodeCategories::Envelopes }
			};
		}
	}

	// Collapses Crossfade's per-data-type, per-input-count registrations. The variant vertex resolves the type at
	// operator creation and the sub-interface carries the input count, so one operator template covers all of them.
	template<typename ValueType>
	class TConfigurableCrossfadeOperator : public TExecutableOperator<TConfigurableCrossfadeOperator<ValueType>>
	{
	public:
		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace ConfigurableCrossfadeNodePrivate;

			FFloatReadRef CrossfadeValue = InParams.InputData.GetOrCreateDefaultDataReadReference<float>(
				METASOUND_GET_PARAM_NAME(InputCrossfadeValue), InParams.OperatorSettings);

			TArray<TDataReadReference<ValueType>> InputValues = InParams.InputData.GetOrCreateDefaultSubInterfaceDataReadReferences<ValueType>(
				InputsSubInterfaceName, METASOUND_GET_PARAM_NAME(InputValue), InParams.OperatorSettings);

			return MakeUnique<TConfigurableCrossfadeOperator>(InParams.OperatorSettings, CrossfadeValue, MoveTemp(InputValues));
		}

		TConfigurableCrossfadeOperator(const FOperatorSettings& InSettings, const FFloatReadRef& InCrossfadeValue, TArray<TDataReadReference<ValueType>>&& InInputValues)
			: CrossfadeValue(InCrossfadeValue)
			, InputValues(MoveTemp(InInputValues))
			, OutputValue(TDataWriteReferenceFactory<ValueType>::CreateAny(InSettings))
		{
			if constexpr (std::is_same_v<ValueType, FAudioBuffer>)
			{
				PrevGains.AddZeroed(InputValues.Num());
				CurrentGains.AddZeroed(InputValues.Num());
			}

			PerformCrossfadeOutput();
		}

		virtual ~TConfigurableCrossfadeOperator() = default;

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableCrossfadeNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputCrossfadeValue), CrossfadeValue);
			InOutVertexData.BindSubInterfaceVertices(InputsSubInterfaceName, METASOUND_GET_PARAM_NAME(InputValue), InputValues);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableCrossfadeNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputValue), OutputValue);
		}

		void Execute()
		{
			PerformCrossfadeOutput();
		}

		void Reset(const IOperator::FResetParams& InParams)
		{
			// Forget the previous block so a reset operator does not fade in from stale gains.
			PrevCrossfadeValue = -1.0f;
			if constexpr (std::is_same_v<ValueType, FAudioBuffer>)
			{
				for (float& Gain : PrevGains)
				{
					Gain = 0.0f;
				}
			}

			PerformCrossfadeOutput();
		}

	private:
		void PerformCrossfadeOutput()
		{
			const int32 NumInputs = InputValues.Num();

			// The sub-interface minimum keeps this from happening, but an empty input array would index out of bounds below.
			if (NumInputs == 0)
			{
				// Don't leave the last block's value in the output
				if constexpr (std::is_same_v<ValueType, FAudioBuffer>)
				{
					OutputValue->Zero();
				}
				else
				{
					*OutputValue = 0.0f;
				}
				return;
			}

			const int32 MaxIndex = NumInputs - 1;

			// Clamp the crossfade value based on the number of inputs
			const float CurrentCrossfadeValue = FMath::Clamp(*CrossfadeValue, 0.0f, static_cast<float>(MaxIndex));

			// Always clamp in case num inputs is dynamically adjusted
			IndexA = FMath::Clamp(FMath::FloorToInt32(CurrentCrossfadeValue), 0, MaxIndex);
			IndexB = FMath::Min(IndexA + 1, MaxIndex);

			// Only update the crossfade state if anything has changed
			if (!FMath::IsNearlyEqual(CurrentCrossfadeValue, PrevCrossfadeValue))
			{
				PrevCrossfadeValue = CurrentCrossfadeValue;
				Alpha = CurrentCrossfadeValue - static_cast<float>(IndexA);
			}

			// Need to do this each block in case inputs have changed
			if constexpr (std::is_same_v<ValueType, FAudioBuffer>)
			{
				// Keep both gain arrays sized to the inputs in case of dynamic resizing, so neither loop below can index
				// past them. Added inputs start with a zero previous and current gain so they fade in rather than pop.
				if (CurrentGains.Num() != NumInputs || PrevGains.Num() != NumInputs)
				{
					CurrentGains.SetNumZeroed(NumInputs);
					PrevGains.SetNumZeroed(NumInputs);
				}

				for (int32 Index = 0; Index < NumInputs; ++Index)
				{
					if (Index == IndexA)
					{
						CurrentGains[Index] = 1.0f - Alpha;
					}
					else if (Index == IndexB)
					{
						CurrentGains[Index] = Alpha;
					}
					else
					{
						CurrentGains[Index] = 0.0f;
					}
				}

				// Zero the output buffer so we can mix into it. With every mixed input absent, it stays released.
				OutputValue->Zero();
				bool bAnyInputAudio = false;
				for (int32 Index = 0; Index < NumInputs; ++Index)
				{
					bAnyInputAudio |= (CurrentGains[Index] != 0.0f || PrevGains[Index] != 0.0f) && !InputValues[Index]->IsAbsent();
				}
				if (!bAnyInputAudio)
				{
					PrevGains = CurrentGains;
					return;
				}
				const TArrayView<float> OutView = OutputValue->GetOrCreateView();

				for (int32 Index = 0; Index < NumInputs; ++Index)
				{
					// An input that was and still is silent contributes nothing, so skip mixing it
					if (CurrentGains[Index] != 0.0f || PrevGains[Index] != 0.0f)
					{
						// Mix in and fade to the target gain values
						// An absent input is silence, which mixes in as nothing.
						if (!InputValues[Index]->IsAbsent())
						{
							Audio::ArrayMixIn(InputValues[Index]->GetView(), OutView, PrevGains[Index], CurrentGains[Index]);
						}
					}
				}

				PrevGains = CurrentGains;
			}
			else
			{
				*OutputValue = FMath::Lerp(*InputValues[IndexA], *InputValues[IndexB], Alpha);
			}
		}

		FFloatReadRef CrossfadeValue;
		TArray<TDataReadReference<ValueType>> InputValues;
		TDataWriteReference<ValueType> OutputValue;

		float PrevCrossfadeValue = -1.0f;
		int32 IndexA = 0;
		int32 IndexB = 0;
		float Alpha = 0.0f;

		// Per input gains for the audio-rate instantiation, ramped from the previous block's to the current block's. Empty otherwise.
		TArray<float> PrevGains;
		TArray<float> CurrentGains;
	};

	using FConfigurableCrossfadeNode = TVariantNodeFacade<
		TConfigurableCrossfadeOperator,
		FVariantTypes<float, FAudioBuffer>,
		&ConfigurableCrossfadeNodePrivate::CreateConfigurableCrossfadeNodeMetadata>;

	METASOUND_REGISTER_NODE(FConfigurableCrossfadeNode);

#if WITH_EDITOR
	namespace ConfigurableCrossfadeNodePrivate
	{
		// The counts Crossfade shipped a registration for, per data type, as
		// { "Crossfade", "Trigger Route (<DataType>, N)", <DataType> } v1.
		constexpr int32 MinPreNodeConfigInputs = 2;
		constexpr int32 MaxPreNodeConfigInputs = 8;

		// The old inputs were indexed rather than sub-interface numbered, so every one of them is renamed.
		constexpr const TCHAR* OldInputNameFormat = TEXT("In {0}");

		template<typename ValueType>
		void AddCrossfadeNodeUpdateSpecs(TArray<DynamicInterface::FNodeUpdateSpec>& OutSpecs)
		{
			const FName DataTypeName = GetMetasoundDataTypeName<ValueType>();
			const FString NewInputBaseName = static_cast<FName>(METASOUND_GET_PARAM_NAME(InputValue)).ToString();

			for (int32 NumInputs = MinPreNodeConfigInputs; NumInputs <= MaxPreNodeConfigInputs; ++NumInputs)
			{
				DynamicInterface::FNodeUpdateSpec& Spec = OutSpecs.AddDefaulted_GetRef();

				// Both the data type and the input count are in the old class Name, so each pair is its own old class.
				Spec.OldClassName = FMetasoundFrontendClassName{ "Crossfade", *FString::Printf(TEXT("Trigger Route (%s, %d)"), *DataTypeName.ToString(), NumInputs), DataTypeName };
				Spec.OldMajorVersion = 1;
				Spec.NewClassName = ClassName;
				Spec.NewMajorVersion = 1;

				Spec.VariantSelections = { { VariantName, DataTypeName } };

				// The count has to be set for the remap below to have vertices to land on. Without it the
				// updated node comes up with DefaultInputs inputs and everything past In_1 is dropped.
				Spec.SubInterfaceCounts = { { InputsSubInterfaceName, static_cast<uint32>(NumInputs) } };
				Spec.InputVertexRemap = DynamicInterface::MakeIndexedVertexRemap(OldInputNameFormat, *NewInputBaseName, NumInputs);
			}
		}
	}

	// Registered from FMetasoundExperimentalRuntimeModule::StartupModule, see MetasoundExperimentalNodeUpdates.h.
	namespace ConfigurableCrossfadeNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs()
		{
			using namespace ConfigurableCrossfadeNodePrivate;

			static const TArray<DynamicInterface::FNodeUpdateSpec> Specs = []()
			{
				static_assert(MaxPreNodeConfigInputs > MinPreNodeConfigInputs);
				static_assert(MinPreNodeConfigInputs >= MinInputs);
				static_assert(MaxPreNodeConfigInputs <= MaxInputs);

				TArray<DynamicInterface::FNodeUpdateSpec> Result;
				Result.Reserve(2 * (MaxPreNodeConfigInputs - MinPreNodeConfigInputs + 1));

				AddCrossfadeNodeUpdateSpecs<float>(Result);
				AddCrossfadeNodeUpdateSpecs<FAudioBuffer>(Result);

				return Result;
			}();

			return Specs;
		}
	}
#endif // WITH_EDITOR
}

#undef LOCTEXT_NAMESPACE // MetasoundExperimental_ConfigurableCrossfadeNode
