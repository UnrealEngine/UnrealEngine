// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/Array.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "DSP/Dsp.h"
#include "HAL/UnrealMemory.h"
#include "Internationalization/Text.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundDataReference.h"
#include "MetasoundDynamicInterfaceNodeUpdate.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundExperimentalNodeUpdates.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundParamHelper.h"
#include "MetasoundPrimitives.h"
#include "MetasoundStandardNodesCategories.h"
#include "MetasoundTime.h"
#include "MetasoundTrigger.h"
#include "MetasoundVariantNodeFacade.h"
#include "MetasoundVertex.h"
#include "MetasoundVertexData.h"
#include "MetasoundVertexNumericMetadata.h"
#include "Misc/AssertionMacros.h"

#include <type_traits>

#define LOCTEXT_NAMESPACE "MetasoundExperimental_ConfigurableADEnvelopeNode"

namespace Metasound::Experimental
{
	namespace ConfigurableADEnvelopeNodePrivate
	{
		// Names, descriptions and category match the two AD Envelope registrations this replaces, so a migrated node keeps
		// its connections and reads the same in the editor.
		METASOUND_PARAM(InputTrigger, "Trigger", "Trigger to start the attack phase of the envelope generator.");
		METASOUND_PARAM(InputAttackTime, "Attack Time", "Attack time of the envelope.", NumericUI::DurationSeconds(0.0, 5.0, ENumericScale::Power, 2.0));
		METASOUND_PARAM(InputDecayTime, "Decay Time", "Decay time of the envelope.", NumericUI::DurationSeconds(0.0, 5.0, ENumericScale::Power, 2.0));
		METASOUND_PARAM(InputAttackCurve, "Attack Curve", "The exponential curve factor of the attack. 1.0 = linear growth, < 1.0 logorithmic growth, > 1.0 exponential growth.", NumericUI::Range(0.1, 10.0, ENumericUnit::Unspecified, ENumericScale::Logarithmic));
		METASOUND_PARAM(InputDecayCurve, "Decay Curve", "The exponential curve factor of the decay. 1.0 = linear decay, < 1.0 exponential decay, > 1.0 logarithmic decay.", NumericUI::Range(0.1, 10.0, ENumericUnit::Unspecified, ENumericScale::Logarithmic));
		METASOUND_PARAM(InputLooping, "Looping", "Set to true to enable looping of the envelope. This will allow the envelope to be an LFO or wave generator.");
		METASOUND_PARAM(InputHardReset, "Hard Reset", "Set to true to always reset the envelope level to 0 when triggering.");

		METASOUND_PARAM(OutputOnTrigger, "On Trigger", "Triggers when the envelope is triggered.");
		METASOUND_PARAM(OutputOnDone, "On Done", "Triggers when the envelope finishes or loops back if looping is enabled.");
		METASOUND_PARAM(OutputEnvelopeValue, "Out Envelope", "The output value of the envelope.");

		const FLazyName VariantName{ "Type" };
		const FMetasoundFrontendClassName ClassName{ "UE", "AD Envelope", "" };

		constexpr float DefaultAttackTimeSeconds = 0.01f;
		constexpr float DefaultDecayTimeSeconds = 1.0f;
		constexpr float DefaultCurveFactor = 1.0f;
		constexpr bool bDefaultLooping = false;
		constexpr bool bDefaultHardReset = false;

		FNodeClassMetadata CreateConfigurableADEnvelopeNodeMetadata()
		{
			FClassInterface ClassInterface = CreateClassInterface(
				TInputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputTrigger)),
				TInputDataVertex<FTime>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputAttackTime), DefaultAttackTimeSeconds),
				TInputDataVertex<FTime>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputDecayTime), DefaultDecayTimeSeconds),
				TInputDataVertex<float>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputAttackCurve), DefaultCurveFactor),
				TInputDataVertex<float>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputDecayCurve), DefaultCurveFactor),
				TInputDataVertex<bool>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputLooping), bDefaultLooping),
				TInputDataVertex<bool>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputHardReset), bDefaultHardReset),

				TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputOnTrigger)),
				TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputOnDone)),

				TOutputVariantVertex<float, FAudioBuffer>
				{
					METASOUND_GET_PARAM_NAME(OutputEnvelopeValue),
					VariantName,
					METASOUND_GET_PARAM_METADATA(OutputEnvelopeValue)
				}
			);

			return FNodeClassMetadata
			{
				ClassName.ToNodeClassName(),
				1, // Major version
				0, // Minor version
				METASOUND_LOCTEXT("ConfigurableADEnvelopeNodeName", "AD Envelope"),
				METASOUND_LOCTEXT("ConfigurableADEnvelopeNodeDescription", "Generates an attack-decay envelope value output when triggered."),
				TEXT("UE"),
				METASOUND_LOCTEXT("ConfigurableADEnvelopePromptIfMissing", "Enable the MetaSoundExperimental Plugin"),
				MoveTemp(ClassInterface),
				{ NodeCategories::Envelopes }
			};
		}

		// Where the envelope is within its stages, and the values each stage hands to the next.
		struct FEnvState
		{
			// Where the envelope is. If INDEX_NONE, then the envelope is not triggered
			int32 CurrentSampleIndex = INDEX_NONE;

			// Number of samples for attack
			int32 AttackSampleCount = 1;

			// Number of samples for Decay
			int32 DecaySampleCount = 1;

			// Curve factors for attack/Decay
			float AttackCurveFactor = 0.0f;
			float DecayCurveFactor = 0.0f;

			Audio::FExponentialEase EnvEase;

			// Where the envelope value was when it was triggered
			float StartingEnvelopeValue = 0.0f;
			float CurrentEnvelopeValue = 0.0f;

			bool bLooping = false;
			bool bHardReset = false;

			void Reset()
			{
				CurrentSampleIndex = INDEX_NONE;
				AttackSampleCount = 1;
				DecaySampleCount = 1;

				AttackCurveFactor = 0.0f;
				DecayCurveFactor = 0.0f;

				StartingEnvelopeValue = 0.0f;
				CurrentEnvelopeValue = 0.0f;

				bLooping = false;
				bHardReset = false;
				EnvEase.Init(0.f, 0.01f);
			}
		};

		// Envelope-finished frames for one call: 1 entry at block rate, or one per loop completion at audio rate.
		// 8 covers 8 completions in a block; a loop period under NumFramesPerBlock/8 spills to the heap that block.
		using FFinishedFrames = TArray<int32, TInlineAllocator<8>>;

		template<typename ValueType>
		struct TADEnvelope
		{
		};

		template<>
		struct TADEnvelope<float>
		{
			static void GetNextEnvelopeOutput(FEnvState& InState, int32 StartFrame, int32 EndFrame, FFinishedFrames& OutFinishedFrames, float& OutEnvelopeValue)
			{
				// Don't need to do anything if we're not generating the envelope at the top of the block since this is a block-rate envelope
				if (StartFrame > 0 || InState.CurrentSampleIndex == INDEX_NONE)
				{
					OutEnvelopeValue = 0.0f;
					return;
				}

				// We are in attack
				if (InState.CurrentSampleIndex < InState.AttackSampleCount)
				{
					if (InState.AttackSampleCount > 1)
					{
						const float AttackFraction = static_cast<float>(InState.CurrentSampleIndex++) / InState.AttackSampleCount;
						OutEnvelopeValue = InState.StartingEnvelopeValue + (1.0f - InState.StartingEnvelopeValue) * FMath::Pow(AttackFraction, InState.AttackCurveFactor);
					}
					else
					{
						// Attack is effectively 0, skip Attack fade-in
						InState.CurrentSampleIndex++;
						OutEnvelopeValue = 1.f;
					}
				}
				else
				{
					const int32 TotalEnvSampleCount = (InState.AttackSampleCount + InState.DecaySampleCount);

					// We are in Decay
					if (InState.CurrentSampleIndex < TotalEnvSampleCount)
					{
						const int32 SampleCountInDecayState = InState.CurrentSampleIndex++ - InState.AttackSampleCount;
						const float DecayFraction = static_cast<float>(SampleCountInDecayState) / InState.DecaySampleCount;
						OutEnvelopeValue = 1.0f - FMath::Pow(DecayFraction, InState.DecayCurveFactor);
					}
					// We are looping so reset the sample index
					else if (InState.bLooping)
					{
						InState.CurrentSampleIndex = 0;
						OutFinishedFrames.Add(EndFrame);
					}
					else
					{
						// Envelope is done
						InState.CurrentSampleIndex = INDEX_NONE;
						OutEnvelopeValue = 0.0f;
						OutFinishedFrames.Add(EndFrame);
					}
				}
			}

			static void GetInitialOutputEnvelope(float& OutputEnvelope)
			{
				OutputEnvelope = 0.f;
			}

			static constexpr bool IsAudio() { return false; }
		};

		template<>
		struct TADEnvelope<FAudioBuffer>
		{
			static void GetNextEnvelopeOutput(FEnvState& InState, int32 StartFrame, int32 EndFrame, FFinishedFrames& OutFinishedFrames, FAudioBuffer& OutEnvelopeValue)
			{
				// If we are not active zero the buffer and early exit
				if (InState.CurrentSampleIndex == INDEX_NONE)
				{
					OutEnvelopeValue.Zero();
					return;
				}

				float* OutEnvPtr = OutEnvelopeValue.GetOrCreateView().GetData();
				for (int32 i = StartFrame; i < EndFrame; ++i)
				{
					// We are in attack
					if (InState.CurrentSampleIndex < InState.AttackSampleCount)
					{
						const float AttackFraction = static_cast<float>(InState.CurrentSampleIndex++) / InState.AttackSampleCount;
						const float EnvValue = FMath::Pow(AttackFraction, InState.AttackCurveFactor);
						const float TargetEnvelopeValue = InState.StartingEnvelopeValue + (1.0f - InState.StartingEnvelopeValue) * EnvValue;
						InState.EnvEase.SetValue(TargetEnvelopeValue);
						InState.CurrentEnvelopeValue = InState.EnvEase.GetNextValue();
						OutEnvPtr[i] = InState.CurrentEnvelopeValue;
					}
					else
					{
						const int32 TotalEnvSampleCount = (InState.AttackSampleCount + InState.DecaySampleCount);

						// We are in Decay
						if (InState.CurrentSampleIndex < TotalEnvSampleCount)
						{
							const int32 SampleCountInDecayState = InState.CurrentSampleIndex++ - InState.AttackSampleCount;
							const float DecayFracton = static_cast<float>(SampleCountInDecayState) / InState.DecaySampleCount;
							const float TargetEnvelopeValue = 1.0f - FMath::Pow(DecayFracton, InState.DecayCurveFactor);
							InState.EnvEase.SetValue(TargetEnvelopeValue);
							InState.CurrentEnvelopeValue = InState.EnvEase.GetNextValue();
							OutEnvPtr[i] = InState.CurrentEnvelopeValue;
						}
						// We are looping so reset the sample index
						else if (InState.bLooping)
						{
							InState.StartingEnvelopeValue = 0.0f;
							InState.CurrentEnvelopeValue = InState.AttackSampleCount ? 0.f : 1.f;
							InState.CurrentSampleIndex = 0;
							OutEnvPtr[i] = InState.EnvEase.PeekCurrentValue();
							OutFinishedFrames.Add(i);
						}
						else
						{
							InState.CurrentEnvelopeValue = InState.EnvEase.GetNextValue();
							OutEnvPtr[i] = InState.CurrentEnvelopeValue;

							// Envelope is done
							if (InState.EnvEase.IsDone())
							{
								// Zero out the rest of the envelope
								const int32 NumSamplesLeft = EndFrame - i - 1;
								if (NumSamplesLeft > 0)
								{
									FMemory::Memzero(&OutEnvPtr[i + 1], sizeof(float) * NumSamplesLeft);
								}
								InState.CurrentSampleIndex = INDEX_NONE;
								OutFinishedFrames.Add(i);
								break;
							}
						}
					}
				}
			}

			static void GetInitialOutputEnvelope(FAudioBuffer& OutputEnvelope)
			{
				OutputEnvelope.Zero();
			}

			static constexpr bool IsAudio() { return true; }
		};
	}

	// Collapses type-specific registrations into one..
	template<typename ValueType>
	class TConfigurableADEnvelopeOperator : public TExecutableOperator<TConfigurableADEnvelopeOperator<ValueType>>
	{
		using FEnvelopeClass = std::conditional_t<std::is_same_v<ValueType, FAudioBuffer>,
			ConfigurableADEnvelopeNodePrivate::TADEnvelope<FAudioBuffer>,
			ConfigurableADEnvelopeNodePrivate::TADEnvelope<float>>;

	public:
		struct FInputs
		{
			FTriggerReadRef AttackTrigger;
			FTimeReadRef AttackTime;
			FTimeReadRef DecayTime;
			FFloatReadRef AttackCurveFactor;
			FFloatReadRef DecayCurveFactor;
			FBoolReadRef bLooping;
			FBoolReadRef bHardReset;
		};

		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace ConfigurableADEnvelopeNodePrivate;

			const FOperatorSettings& Settings = InParams.OperatorSettings;
			const FInputVertexInterfaceData& InputData = InParams.InputData;

			FInputs Inputs
			{
				InputData.GetOrCreateDefaultDataReadReference<FTrigger>(METASOUND_GET_PARAM_NAME(InputTrigger), Settings),
				InputData.GetOrCreateDefaultDataReadReference<FTime>(METASOUND_GET_PARAM_NAME(InputAttackTime), Settings),
				InputData.GetOrCreateDefaultDataReadReference<FTime>(METASOUND_GET_PARAM_NAME(InputDecayTime), Settings),
				InputData.GetOrCreateDefaultDataReadReference<float>(METASOUND_GET_PARAM_NAME(InputAttackCurve), Settings),
				InputData.GetOrCreateDefaultDataReadReference<float>(METASOUND_GET_PARAM_NAME(InputDecayCurve), Settings),
				InputData.GetOrCreateDefaultDataReadReference<bool>(METASOUND_GET_PARAM_NAME(InputLooping), Settings),
				InputData.GetOrCreateDefaultDataReadReference<bool>(METASOUND_GET_PARAM_NAME(InputHardReset), Settings)
			};

			return MakeUnique<TConfigurableADEnvelopeOperator>(InParams, MoveTemp(Inputs));
		}

		TConfigurableADEnvelopeOperator(const FBuildOperatorParams& InParams, FInputs&& InInputs)
			: Inputs(MoveTemp(InInputs))
			, OnAttackTrigger(FTriggerWriteRef::CreateNew(InParams.OperatorSettings))
			, OnDone(FTriggerWriteRef::CreateNew(InParams.OperatorSettings))
			, OutputEnvelope(TDataWriteReferenceFactory<ValueType>::CreateAny(InParams.OperatorSettings))
		{
			Reset(InParams);
		}

		virtual ~TConfigurableADEnvelopeOperator() = default;

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableADEnvelopeNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputTrigger), Inputs.AttackTrigger);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputAttackTime), Inputs.AttackTime);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputDecayTime), Inputs.DecayTime);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputAttackCurve), Inputs.AttackCurveFactor);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputDecayCurve), Inputs.DecayCurveFactor);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputLooping), Inputs.bLooping);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputHardReset), Inputs.bHardReset);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableADEnvelopeNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputOnTrigger), OnAttackTrigger);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputOnDone), OnDone);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputEnvelopeValue), OutputEnvelope);
		}

		void Reset(const IOperator::FResetParams& InParams)
		{
			NumFramesPerBlock = InParams.OperatorSettings.GetNumFramesPerBlock();

			if constexpr (ConfigurableADEnvelopeNodePrivate::TADEnvelope<ValueType>::IsAudio())
			{
				SampleRate = InParams.OperatorSettings.GetSampleRate();
			}
			else
			{
				SampleRate = InParams.OperatorSettings.GetActualBlockRate();
			}

			OnAttackTrigger->Reset();
			OnDone->Reset();
			ConfigurableADEnvelopeNodePrivate::TADEnvelope<ValueType>::GetInitialOutputEnvelope(*OutputEnvelope);
			EnvState.Reset();
		}

		void Execute()
		{
			using namespace ConfigurableADEnvelopeNodePrivate;

			OnAttackTrigger->AdvanceBlock();
			OnDone->AdvanceBlock();

			// check for any updates to input params
			UpdateParams();

			Inputs.AttackTrigger->ExecuteBlock(
				// OnPreTrigger
				[&](int32 StartFrame, int32 EndFrame)
				{
					ScratchFinishedFrames.Reset();
					TADEnvelope<ValueType>::GetNextEnvelopeOutput(EnvState, StartFrame, EndFrame, ScratchFinishedFrames, *OutputEnvelope);

					for (int32 FrameFinished : ScratchFinishedFrames)
					{
						OnDone->TriggerFrame(FrameFinished);
					}
				},
				// OnTrigger
				[&](int32 StartFrame, int32 EndFrame)
				{
					// Get latest params
					UpdateParams();

					// Set the sample index to the top of the envelope
					EnvState.CurrentSampleIndex = 0;
					EnvState.StartingEnvelopeValue = EnvState.bHardReset ? 0 : EnvState.CurrentEnvelopeValue;
					EnvState.EnvEase.SetValue(EnvState.StartingEnvelopeValue, true /* bInit */);

					// Generate the output (this will no-op if we're block rate)
					ScratchFinishedFrames.Reset();
					TADEnvelope<ValueType>::GetNextEnvelopeOutput(EnvState, StartFrame, EndFrame, ScratchFinishedFrames, *OutputEnvelope);
					for (int32 FrameFinished : ScratchFinishedFrames)
					{
						OnDone->TriggerFrame(FrameFinished);
					}

					// Forward the trigger
					OnAttackTrigger->TriggerFrame(StartFrame);
				}
			);
		}

	private:
		void UpdateParams()
		{
			float AttackTimeSeconds = Inputs.AttackTime->GetSeconds();
			float DecayTimeSeconds = Inputs.DecayTime->GetSeconds();
			EnvState.AttackSampleCount = FMath::Max(0, SampleRate * AttackTimeSeconds);

			// if our attack phase is zero, force decay phase to be at least a single sample
			const int32 DecaySampleCountMin = (EnvState.AttackSampleCount ? 0 : 1);
			EnvState.DecaySampleCount = FMath::Max(DecaySampleCountMin, SampleRate * DecayTimeSeconds);
			EnvState.AttackCurveFactor = FMath::Max(KINDA_SMALL_NUMBER, *Inputs.AttackCurveFactor);
			EnvState.DecayCurveFactor = FMath::Max(KINDA_SMALL_NUMBER, *Inputs.DecayCurveFactor);
			EnvState.bLooping = *Inputs.bLooping;
			EnvState.bHardReset = *Inputs.bHardReset;
		}

		FInputs Inputs;

		FTriggerWriteRef OnAttackTrigger;
		FTriggerWriteRef OnDone;
		TDataWriteReference<ValueType> OutputEnvelope;

		// This will either be the block rate or sample rate depending on if this is block-rate or audio-rate envelope.
		float SampleRate = 0.0f;
		int32 NumFramesPerBlock = 0;

		ConfigurableADEnvelopeNodePrivate::FEnvState EnvState;

		// Reused each block instead of a fresh local; the Execute lambdas run sequentially, so sharing is safe.
		ConfigurableADEnvelopeNodePrivate::FFinishedFrames ScratchFinishedFrames;
	};

	using FConfigurableADEnvelopeNode = TVariantNodeFacade<
		TConfigurableADEnvelopeOperator,
		FVariantTypes<float, FAudioBuffer>,
		&ConfigurableADEnvelopeNodePrivate::CreateConfigurableADEnvelopeNodeMetadata>;

	METASOUND_REGISTER_NODE(FConfigurableADEnvelopeNode);

#if WITH_EDITOR
	namespace ConfigurableADEnvelopeNodePrivate
	{
		// The old registrations use the data type name as their Variant, so one entry per type names both halves.
		template<typename ValueType>
		DynamicInterface::FVariantNodeUpdateEntry MakeADEnvelopeNodeUpdateEntry()
		{
			const FName DataTypeName = GetMetasoundDataTypeName<ValueType>();

			return DynamicInterface::FVariantNodeUpdateEntry
			{
				FMetasoundFrontendClassName{ "AD Envelope", "AD Envelope", DataTypeName },
				1, // Old major version
				{ { VariantName, DataTypeName } }
			};
		}
	}

	// Registered from FMetasoundExperimentalRuntimeModule::StartupModule, see MetasoundExperimentalNodeUpdates.h.
	namespace ConfigurableADEnvelopeNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs()
		{
			using namespace ConfigurableADEnvelopeNodePrivate;

			// The replacement keeps every vertex name, so no remap is needed.
			static const TArray<DynamicInterface::FNodeUpdateSpec> Specs = DynamicInterface::MakeVariantNodeUpdateSpecs(
				ClassName, /*NewMajorVersion*/ 1,
				{
					MakeADEnvelopeNodeUpdateEntry<float>(),
					MakeADEnvelopeNodeUpdateEntry<FAudioBuffer>()
				});

			return Specs;
		}
	}
#endif // WITH_EDITOR
}

#undef LOCTEXT_NAMESPACE // MetasoundExperimental_ConfigurableADEnvelopeNode