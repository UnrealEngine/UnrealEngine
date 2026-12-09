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

#define LOCTEXT_NAMESPACE "MetasoundExperimental_ConfigurableADSREnvelopeNode"

namespace Metasound::Experimental
{
	namespace ConfigurableADSREnvelopeNodePrivate
	{
		// Names, descriptions and category match the two ADSR Envelope registrations this replaces, so a migrated node keeps
		// its connections and reads the same in the editor.
		METASOUND_PARAM(InputAttackTrigger, "Trigger Attack", "Trigger to start the attack phase of the envelope generator.");
		METASOUND_PARAM(InputReleaseTrigger, "Trigger Release", "Trigger to start the release phase of the envelope generator.");

		METASOUND_PARAM(InputAttackTime, "Attack Time", "Attack time (seconds) of the envelope. Time to reach 1.0 in the envelope output.", NumericUI::DurationSeconds(0.0, 5.0, ENumericScale::Power, 2.0));
		METASOUND_PARAM(InputDecayTime, "Decay Time", "Decay time (seconds) of the envelope. Time to reach the sustain level in the envelope output.", NumericUI::DurationSeconds(0.0, 5.0, ENumericScale::Power, 2.0));
		METASOUND_PARAM(InputSustainLevel, "Sustain Level", "The sustain level (between 0.0 and 1.0).", NumericUI::Ratio(0.0, 1.0));
		METASOUND_PARAM(InputReleaseTime, "Release Time", "Release time (seconds) of the envelope. Time to reach 0.0 in the envelope output.", NumericUI::DurationSeconds(0.0, 5.0, ENumericScale::Power, 2.0));

		METASOUND_PARAM(InputAttackCurve, "Attack Curve", "The exponential curve factor of the attack. 1.0 = linear growth, < 1.0 logarithmic growth, > 1.0 exponential growth.", NumericUI::Range(0.1, 10.0, ENumericUnit::Unspecified, ENumericScale::Logarithmic));
		METASOUND_PARAM(InputDecayCurve, "Decay Curve", "The exponential curve factor of the decay. 1.0 = linear decay, < 1.0 exponential decay, > 1.0 logarithmic decay.", NumericUI::Range(0.1, 10.0, ENumericUnit::Unspecified, ENumericScale::Logarithmic));
		METASOUND_PARAM(InputReleaseCurve, "Release Curve", "The exponential curve factor of the release. 1.0 = linear release, < 1.0 exponential release, > 1.0 logarithmic release.", NumericUI::Range(0.1, 10.0, ENumericUnit::Unspecified, ENumericScale::Logarithmic));

		METASOUND_PARAM(InputHardReset, "Hard Reset", "Set to true to always reset the envelope level to 0 when triggering.");

		METASOUND_PARAM(OutputOnAttackTrigger, "On Attack Triggered", "Triggers when the envelope attack is triggered.");
		METASOUND_PARAM(OutputOnDecayTrigger, "On Decay Triggered", "Triggers when the envelope decay begins and attack is finished.");
		METASOUND_PARAM(OutputOnSustainTrigger, "On Sustain Triggered", "Triggers when the envelope sustain begins and attack is finished.");
		METASOUND_PARAM(OutputOnReleaseTrigger, "On Release Triggered", "Triggers when the envelope release is triggered.");
		METASOUND_PARAM(OutputOnDone, "On Done", "Triggers when the envelope finishes.");
		METASOUND_PARAM(OutputEnvelopeValue, "Out Envelope", "The output value of the envelope.");

		const FLazyName VariantName{ "Type" };
		const FMetasoundFrontendClassName ClassName{ "UE", "ADSR Envelope", "" };

		constexpr float DefaultAttackTimeSeconds = 0.01f;
		constexpr float DefaultDecayTimeSeconds = 0.2f;
		constexpr float DefaultSustainLevel = 0.5f;
		constexpr float DefaultReleaseTimeSeconds = 1.0f;
		constexpr float DefaultCurveFactor = 1.0f;
		constexpr bool bDefaultHardReset = false;

		FNodeClassMetadata CreateConfigurableADSREnvelopeNodeMetadata()
		{
			FClassInterface ClassInterface = CreateClassInterface(
				TInputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputAttackTrigger)),
				TInputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputReleaseTrigger)),
				TInputDataVertex<FTime>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputAttackTime), DefaultAttackTimeSeconds),
				TInputDataVertex<FTime>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputDecayTime), DefaultDecayTimeSeconds),
				TInputDataVertex<float>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputSustainLevel), DefaultSustainLevel),
				TInputDataVertex<FTime>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputReleaseTime), DefaultReleaseTimeSeconds),
				TInputDataVertex<float>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputAttackCurve), DefaultCurveFactor),
				TInputDataVertex<float>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputDecayCurve), DefaultCurveFactor),
				TInputDataVertex<float>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputReleaseCurve), DefaultCurveFactor),
				TInputDataVertex<bool>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputHardReset), bDefaultHardReset),

				TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputOnAttackTrigger)),
				TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputOnDecayTrigger)),
				TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputOnSustainTrigger)),
				TOutputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputOnReleaseTrigger)),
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
				METASOUND_LOCTEXT("ConfigurableADSREnvelopeNodeName", "ADSR Envelope"),
				METASOUND_LOCTEXT("ConfigurableADSREnvelopeNodeDescription", "Generates an attack-decay-sustain-release envelope value output when triggered."),
				TEXT("UE"),
				METASOUND_LOCTEXT("ConfigurableADSREnvelopePromptIfMissing", "Enable the MetaSoundExperimental Plugin"),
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
			int32 AttackSampleCount = 0;

			// Number of samples for Decay
			int32 DecaySampleCount = 0;

			// Number of samples for Release
			int32 ReleaseSampleCount = 0;

			// Sustain level
			float SustainLevel = 0.0f;

			// Curve factors for attack/decay/release
			float AttackCurveFactor = 0.0f;
			float DecayCurveFactor = 0.0f;
			float ReleaseCurveFactor = 0.0f;

			Audio::FExponentialEase EnvEase;

			// Where the envelope value was when it was triggered
			float StartingEnvelopeValue = 0.0f;
			float CurrentEnvelopeValue = 0.0f;
			float EnvelopeValueAtReleaseStart = 0.0f;
			bool bHardReset = false;

			// If this is set, we are in release mode
			bool bIsInRelease = false;

			bool IsTriggered() const
			{
				return CurrentSampleIndex != INDEX_NONE;
			}

			void Reset()
			{
				CurrentSampleIndex = INDEX_NONE;

				AttackSampleCount = 0;
				DecaySampleCount = 0;
				ReleaseSampleCount = 0;

				SustainLevel = 0.0f;

				AttackCurveFactor = 0.0f;
				DecayCurveFactor = 0.0f;
				ReleaseCurveFactor = 0.0f;

				StartingEnvelopeValue = 0.0f;
				CurrentEnvelopeValue = 0.0f;
				EnvelopeValueAtReleaseStart = 0.0f;

				bHardReset = false;
				bIsInRelease = false;

				EnvEase.Init(0.f, 0.1f);
			}
		};

		// Envelope-stage transition frames for one call. ADSR never loops and each stage change is one-shot, so all three
		// arrays take at most one entry per Execute, and two inline slots leave headroom without a heap block.
		using FTransitionFrames = TArray<int32, TInlineAllocator<2>>;

		// Block-rate envelope, one eased value per Execute. The arithmetic is the block-rate node's this replaces, so migrated
		// content renders the same values.
		struct FFloatADSREnvelope
		{
			static void GetInitialOutputEnvelope(float& OutputEnvelope)
			{
				OutputEnvelope = 0.f;
			}

			static float GetSampleRate(const FOperatorSettings& InOperatorSettings)
			{
				return InOperatorSettings.GetActualBlockRate();
			}

			static void GetNextEnvelopeOutput(FEnvState& InState, int32 StartFrame, int32 EndFrame, FTransitionFrames& OutOnDecayFrames, FTransitionFrames& OutOnSustainFrames, FTransitionFrames& OutOnDoneFrames, float& OutEnvelopeValue)
			{
				// Don't need to do anything if we're not generating the envelope at the top of the block since this is a block-rate envelope
				if (StartFrame > 0)
				{
					return;
				}

				if (InState.CurrentSampleIndex == INDEX_NONE)
				{
					OutEnvelopeValue = 0.0f;

					return;
				}

				// If we are in the release state, jump forward in our sample count
				if (InState.bIsInRelease)
				{
					const int32 SampleStartOfRelease = InState.AttackSampleCount + InState.DecaySampleCount;
					if (InState.CurrentSampleIndex < SampleStartOfRelease)
					{
						InState.EnvelopeValueAtReleaseStart = InState.CurrentEnvelopeValue;
						InState.CurrentSampleIndex = InState.AttackSampleCount + InState.DecaySampleCount;
					}
				}

				// We are in attack
				if (InState.CurrentSampleIndex < InState.AttackSampleCount)
				{
					const float AttackFraction = (float)++(InState.CurrentSampleIndex) / InState.AttackSampleCount;
					const float EnvValue = FMath::Pow(AttackFraction, InState.AttackCurveFactor);
					const float TargetEnvelopeValue = InState.StartingEnvelopeValue + (1.0f - InState.StartingEnvelopeValue) * EnvValue;
					InState.EnvEase.SetValue(TargetEnvelopeValue, true /* bInit */);
					InState.CurrentEnvelopeValue = InState.EnvEase.GetNextValue();
					OutEnvelopeValue = InState.CurrentEnvelopeValue;

					if (InState.CurrentSampleIndex == InState.AttackSampleCount)
					{
						OutOnDecayFrames.Add(0);

						// Decay stage is skipped
						if (InState.DecaySampleCount == 0)
						{
							OutOnSustainFrames.Add(0);
						}
					}
				}
				// We are in decay
				else
				{
					// Sample count to the end of the decay phase
					const int32 DecayEnvSampleCount = (InState.AttackSampleCount + InState.DecaySampleCount);
					if (InState.CurrentSampleIndex < DecayEnvSampleCount)
					{
						const int32 SampleCountInDecayState = InState.CurrentSampleIndex++ - InState.AttackSampleCount;
						const float DecayFraction = (float)SampleCountInDecayState / InState.DecaySampleCount;
						const float TargetEnvelopeValue = 1.0f - (1.0f - InState.SustainLevel) * FMath::Pow(DecayFraction, InState.DecayCurveFactor);
						InState.EnvEase.SetValue(TargetEnvelopeValue);
						InState.CurrentEnvelopeValue = InState.EnvEase.GetNextValue();
						OutEnvelopeValue = InState.CurrentEnvelopeValue;

						if (InState.CurrentSampleIndex == DecayEnvSampleCount)
						{
							OutOnSustainFrames.Add(0);
						}
					}
					// We are in sustain
					else if (!InState.bIsInRelease)
					{
						InState.EnvEase.SetValue(InState.SustainLevel);
						InState.CurrentEnvelopeValue = InState.EnvEase.GetNextValue();
						OutEnvelopeValue = InState.CurrentEnvelopeValue;
						InState.EnvelopeValueAtReleaseStart = OutEnvelopeValue;
					}
					// We are in release mode or finished
					else
					{
						const int32 ReleaseEnvSampleCount = (InState.AttackSampleCount + InState.DecaySampleCount + InState.ReleaseSampleCount);
						// We are in release
						if (InState.CurrentSampleIndex < ReleaseEnvSampleCount)
						{
							const int32 SampleCountInReleaseState = InState.CurrentSampleIndex++ - InState.DecaySampleCount - InState.AttackSampleCount;
							const float ReleaseFraction = (float)SampleCountInReleaseState / InState.ReleaseSampleCount;
							const float TargetEnvelopeValue = InState.EnvelopeValueAtReleaseStart * (1.0f - FMath::Pow(ReleaseFraction, InState.ReleaseCurveFactor));
							InState.EnvEase.SetValue(TargetEnvelopeValue);
							InState.CurrentEnvelopeValue = InState.EnvEase.GetNextValue();
							OutEnvelopeValue = InState.CurrentEnvelopeValue;
						}
						// We are done
						else
						{
							InState.CurrentSampleIndex = INDEX_NONE;
							OutEnvelopeValue = 0.0f;
							// Known issue, kept for bit parity with the node this replaces: EndFrame equals the block length, so FTrigger defers it
							// and On Done fires at frame 0 of the next block instead of in this one. Fix both nodes together once the old node retires.
							OutOnDoneFrames.Add(EndFrame);
						}
					}
				}
			}
		};

		// Audio-rate envelope, one value per frame with stage boundaries landing mid-block. The arithmetic is the audio-rate
		// node's this replaces, so migrated content renders the same samples.
		struct FAudioADSREnvelope
		{
			static void GetInitialOutputEnvelope(FAudioBuffer& OutputEnvelope)
			{
				OutputEnvelope.Zero();
			}

			static float GetSampleRate(const FOperatorSettings& InOperatorSettings)
			{
				return InOperatorSettings.GetSampleRate();
			}

			static void GetNextEnvelopeOutput(FEnvState& InState, int32 StartFrame, int32 EndFrame, FTransitionFrames& OutOnDecayFrames, FTransitionFrames& OutOnSustainFrames, FTransitionFrames& OutOnDoneFrames, FAudioBuffer& OutEnvelopeValue)
			{
				// If we are not active zero the buffer and early exit
				if (InState.CurrentSampleIndex == INDEX_NONE)
				{
					OutEnvelopeValue.Zero();

					return;
				}

				// If we are in the release state, jump forward in our sample count
				if (InState.bIsInRelease)
				{
					const int32 SampleStartOfRelease = InState.AttackSampleCount + InState.DecaySampleCount;
					if (InState.CurrentSampleIndex <= SampleStartOfRelease)
					{
						InState.EnvelopeValueAtReleaseStart = InState.CurrentEnvelopeValue;
						InState.CurrentSampleIndex = SampleStartOfRelease;
					}
				}

				// Init the end attack and decay frames to the start frame. If we're not in these states, it'll just start loops at the start frame
				// But we want to keep track of which frames we have finished previous envelope states so the next state can start rendering at the
				// correct sample vs assume it's at the start of the block.
				int32 EndAttackFrame = StartFrame;
				int32 EndDecayFrame = StartFrame;

				float* OutEnvPtr = OutEnvelopeValue.GetOrCreateView().GetData();
				const int32 AttackSamplesLeft = InState.AttackSampleCount - InState.CurrentSampleIndex;

				// We are in attack
				if (AttackSamplesLeft > 0)
				{
					// Known issue, kept for bit parity with the node this replaces: the Max(1) renders one attack sample for a zero-width span
					// at frame 0, so a one-sample attack fires a spurious On Decay there (and On Sustain when decay is zero).
					EndAttackFrame = FMath::Max(1, FMath::Min(StartFrame + AttackSamplesLeft, EndFrame));
					for (int32 i = StartFrame; i < EndAttackFrame; ++i)
					{
						const float AttackFraction = (float)++(InState.CurrentSampleIndex) / InState.AttackSampleCount;
						const float EnvValue = FMath::Pow(AttackFraction, InState.AttackCurveFactor);
						OutEnvPtr[i] = InState.StartingEnvelopeValue + (1.0f - InState.StartingEnvelopeValue) * EnvValue;
					}

					InState.CurrentEnvelopeValue = OutEnvPtr[EndAttackFrame - 1];
					InState.EnvEase.SetValue(InState.CurrentEnvelopeValue, true /* bInit */);

					// We have finished our attack phase in this block
					if (InState.CurrentSampleIndex == InState.AttackSampleCount)
					{
						OutOnDecayFrames.Add(EndAttackFrame);

						// Decay Stage is Skipped
						if (InState.DecaySampleCount == 0)
						{
							OutOnSustainFrames.Add(EndAttackFrame);
						}
					}
				}

				// We are now done with our attack and may need to immediately start rendering our decay block
				if (EndAttackFrame < EndFrame)
				{
					const int32 DecaySamplesFromStart = InState.AttackSampleCount + InState.DecaySampleCount;
					const int32 DecaySamplesLeft = DecaySamplesFromStart - InState.CurrentSampleIndex;
					// We are in decay
					if (DecaySamplesLeft > 0)
					{
						// Known issue, kept for bit parity with the node this replaces: EndAttackFrame is already absolute, so StartFrame is counted
						// twice and an attack triggered mid-block overruns its decay by StartFrame samples, driving the target below sustain and
						// skipping On Sustain. The overrun also leaves CurrentSampleIndex past attack plus decay, which the release path below
						// inherits. Fix both nodes together once the old node retires.
						EndDecayFrame = FMath::Min(StartFrame + EndAttackFrame + DecaySamplesLeft, EndFrame);

						for (int32 i = EndAttackFrame; i < EndDecayFrame; ++i)
						{
							const int32 SampleCountInDecayState = InState.CurrentSampleIndex++ - InState.AttackSampleCount;
							const float DecayFraction = (float)SampleCountInDecayState / InState.DecaySampleCount;
							const float TargetEnvelopeValue = 1.0f - (1.0f - InState.SustainLevel) * FMath::Pow(DecayFraction, InState.DecayCurveFactor);
							InState.EnvEase.SetValue(TargetEnvelopeValue);
							InState.CurrentEnvelopeValue = InState.EnvEase.GetNextValue();
							OutEnvPtr[i] = InState.CurrentEnvelopeValue;
						}

						// We have finished the decay phase in this block
						if (InState.CurrentSampleIndex == DecaySamplesFromStart)
						{
							OutOnSustainFrames.Add(EndDecayFrame);
						}
					}

					// if the end decay frame is not the end of this current render frame, we are in a post-decay mode
					// could be in sustain or release, or we're done.
					if (EndDecayFrame < EndFrame)
					{
						// If we're not in release mode, we're in sustain mode
						if (!InState.bIsInRelease)
						{
							for (int32 i = EndDecayFrame; i < EndFrame; ++i)
							{
								InState.EnvEase.SetValue(InState.SustainLevel);
								InState.CurrentEnvelopeValue = InState.EnvEase.GetNextValue();
								InState.EnvelopeValueAtReleaseStart = InState.CurrentEnvelopeValue;
								OutEnvPtr[i] = InState.CurrentEnvelopeValue;
							}
						}
						// We're in release mode
						else
						{
							const int32 ReleaseSamplesLeft = (InState.AttackSampleCount + InState.DecaySampleCount + InState.ReleaseSampleCount) - InState.CurrentSampleIndex;

							// Known issue, kept for bit parity with the node this replaces: after the decay overrun above, ReleaseSamplesLeft can be
							// negative enough to make this frame negative, so the taper loop below starts before the buffer and writes out of bounds.
							// Fix both nodes together once the old node retires.
							const int32 EndReleaseFrame = FMath::Min(StartFrame + ReleaseSamplesLeft, EndFrame);
							for (int32 i = EndDecayFrame; i < EndReleaseFrame; ++i)
							{
								const int32 SampleCountInReleaseState = InState.CurrentSampleIndex++ - InState.DecaySampleCount - InState.AttackSampleCount;
								const float ReleaseFraction = (float)SampleCountInReleaseState / InState.ReleaseSampleCount;
								const double ReleaseRemaining = 1.0 - static_cast<double>(FMath::Pow(ReleaseFraction, InState.ReleaseCurveFactor));
								const float TargetEnvelopeValue = static_cast<float>(static_cast<double>(InState.EnvelopeValueAtReleaseStart) * ReleaseRemaining);
								InState.EnvEase.SetValue(TargetEnvelopeValue);
								InState.CurrentEnvelopeValue = InState.EnvEase.GetNextValue();
								OutEnvPtr[i] = InState.CurrentEnvelopeValue;
							}

							// We're now done, lets taper it off and finish things
							if (EndReleaseFrame < EndFrame)
							{
								InState.EnvEase.SetValue(0.f);
								for (int32 i = EndReleaseFrame; i < EndFrame; ++i)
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
											// Memzero sizes by float, which is the only sample type the audio-rate envelope writes.
											static_assert(std::is_same_v<std::remove_pointer_t<decltype(OutEnvPtr)>, float>, "FAudioADSREnvelope zeroes its tail as float samples.");
											FMemory::Memzero(&OutEnvPtr[i + 1], sizeof(float) * NumSamplesLeft);
										}

										InState.CurrentSampleIndex = INDEX_NONE;
										OutOnDoneFrames.Add(i);
										break;
									}
								}
							}
						}
					}
				}
			}
		};

		enum class ETriggerType : uint8
		{
			Attack,
			Release,
			None
		};

		struct FTriggerInfo
		{
			ETriggerType Type;
			int32 FrameIndex;
		};

		// Walks the attack and release triggers of one block in frame order, so the envelope renders up to each trigger
		// before applying it.
		struct FTriggerIterator
		{
			FTriggerIterator(const FTrigger& InAttackTrigger, const FTrigger& InReleaseTrigger, int32 InNumFramesPerBlock)
				: AttackTrigger(InAttackTrigger)
				, ReleaseTrigger(InReleaseTrigger)
				, NumFramesPerBlock(InNumFramesPerBlock)
			{
				if (AttackTrigger.NumTriggeredInBlock() > 0)
				{
					NextAttackFrame = AttackTrigger[0];
					AttackTriggerIndex++;
				}
				else
				{
					NextAttackFrame = NumFramesPerBlock;
				}

				if (ReleaseTrigger.NumTriggeredInBlock() > 0)
				{
					NextReleaseFrame = ReleaseTrigger[0];
					ReleaseTriggerIndex++;
				}
				else
				{
					NextReleaseFrame = NumFramesPerBlock;
				}
			}

			FTriggerInfo NextTrigger(bool bEnvelopeIsTriggered)
			{
				FTriggerInfo Info;

				// If attack and release triggers arrive on the same frame we will process the
				// release first if the envelope is currently triggered, or process the attack first if
				// the envelope is not already triggered. In fact, in this second case we could do NOTHING and
				// "swallow" them both. Since we know that the attack will be followed immediately by a release.
				// But we don't do that as there may be nodes down the line watching the ADSR's output triggers
				// and they may want to know about the attack and release even if they do cancel out.
				if (NextAttackFrame == NextReleaseFrame && bEnvelopeIsTriggered && NextReleaseFrame < NumFramesPerBlock)
				{
					Info.Type = ETriggerType::Release;
					Info.FrameIndex = NextReleaseFrame;

					if (ReleaseTriggerIndex < ReleaseTrigger.NumTriggeredInBlock())
					{
						NextReleaseFrame = ReleaseTrigger[ReleaseTriggerIndex];
						ReleaseTriggerIndex++;
					}
					else
					{
						NextReleaseFrame = NumFramesPerBlock;
					}
				}
				else if ((NextAttackFrame <= NextReleaseFrame) && (NextAttackFrame < NumFramesPerBlock))
				{
					Info.Type = ETriggerType::Attack;
					Info.FrameIndex = NextAttackFrame;

					if (AttackTriggerIndex < AttackTrigger.NumTriggeredInBlock())
					{
						NextAttackFrame = AttackTrigger[AttackTriggerIndex];
						AttackTriggerIndex++;
					}
					else
					{
						NextAttackFrame = NumFramesPerBlock;
					}
				}
				else if (NextReleaseFrame < NumFramesPerBlock)
				{
					Info.Type = ETriggerType::Release;
					Info.FrameIndex = NextReleaseFrame;

					if (ReleaseTriggerIndex < ReleaseTrigger.NumTriggeredInBlock())
					{
						NextReleaseFrame = ReleaseTrigger[ReleaseTriggerIndex];
						ReleaseTriggerIndex++;
					}
					else
					{
						NextReleaseFrame = NumFramesPerBlock;
					}
				}
				else
				{
					Info.Type = ETriggerType::None;
					Info.FrameIndex = NumFramesPerBlock;
				}

				return Info;
			}

		private:
			const FTrigger& AttackTrigger;
			const FTrigger& ReleaseTrigger;

			int32 NumFramesPerBlock = 0;
			int32 AttackTriggerIndex = 0;
			int32 NextAttackFrame = 0;

			int32 ReleaseTriggerIndex = 0;
			int32 NextReleaseFrame = 0;
		};
	}

	// Collapses the block-rate and audio-rate ADSR Envelope registrations. The variant vertex on Out Envelope resolves the
	// type at operator creation, and each instantiation keeps its original's envelope arithmetic, so both render the same
	// values and fire the same stage triggers as the node they replace.
	template<typename ValueType>
	class TConfigurableADSREnvelopeOperator : public TExecutableOperator<TConfigurableADSREnvelopeOperator<ValueType>>
	{
		using FEnvelopeClass = std::conditional_t<std::is_same_v<ValueType, FAudioBuffer>,
			ConfigurableADSREnvelopeNodePrivate::FAudioADSREnvelope,
			ConfigurableADSREnvelopeNodePrivate::FFloatADSREnvelope>;

	public:
		struct FInputs
		{
			FTriggerReadRef AttackTrigger;
			FTriggerReadRef ReleaseTrigger;
			FTimeReadRef AttackTime;
			FTimeReadRef DecayTime;
			FFloatReadRef SustainLevel;
			FTimeReadRef ReleaseTime;
			FFloatReadRef AttackCurveFactor;
			FFloatReadRef DecayCurveFactor;
			FFloatReadRef ReleaseCurveFactor;
			FBoolReadRef bHardReset;
		};

		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace ConfigurableADSREnvelopeNodePrivate;

			const FOperatorSettings& Settings = InParams.OperatorSettings;
			const FInputVertexInterfaceData& InputData = InParams.InputData;

			FInputs Inputs
			{
				InputData.GetOrCreateDefaultDataReadReference<FTrigger>(METASOUND_GET_PARAM_NAME(InputAttackTrigger), Settings),
				InputData.GetOrCreateDefaultDataReadReference<FTrigger>(METASOUND_GET_PARAM_NAME(InputReleaseTrigger), Settings),
				InputData.GetOrCreateDefaultDataReadReference<FTime>(METASOUND_GET_PARAM_NAME(InputAttackTime), Settings),
				InputData.GetOrCreateDefaultDataReadReference<FTime>(METASOUND_GET_PARAM_NAME(InputDecayTime), Settings),
				InputData.GetOrCreateDefaultDataReadReference<float>(METASOUND_GET_PARAM_NAME(InputSustainLevel), Settings),
				InputData.GetOrCreateDefaultDataReadReference<FTime>(METASOUND_GET_PARAM_NAME(InputReleaseTime), Settings),
				InputData.GetOrCreateDefaultDataReadReference<float>(METASOUND_GET_PARAM_NAME(InputAttackCurve), Settings),
				InputData.GetOrCreateDefaultDataReadReference<float>(METASOUND_GET_PARAM_NAME(InputDecayCurve), Settings),
				InputData.GetOrCreateDefaultDataReadReference<float>(METASOUND_GET_PARAM_NAME(InputReleaseCurve), Settings),
				InputData.GetOrCreateDefaultDataReadReference<bool>(METASOUND_GET_PARAM_NAME(InputHardReset), Settings)
			};

			return MakeUnique<TConfigurableADSREnvelopeOperator>(InParams, MoveTemp(Inputs));
		}

		TConfigurableADSREnvelopeOperator(const FBuildOperatorParams& InParams, FInputs&& InInputs)
			: Inputs(MoveTemp(InInputs))
			, OnDecayTrigger(FTriggerWriteRef::CreateNew(InParams.OperatorSettings))
			, OnSustainTrigger(FTriggerWriteRef::CreateNew(InParams.OperatorSettings))
			, OnDone(FTriggerWriteRef::CreateNew(InParams.OperatorSettings))
			, OutputEnvelope(TDataWriteReferenceFactory<ValueType>::CreateAny(InParams.OperatorSettings))
		{
			Reset(InParams);
		}

		virtual ~TConfigurableADSREnvelopeOperator() = default;

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableADSREnvelopeNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputAttackTrigger), Inputs.AttackTrigger);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputReleaseTrigger), Inputs.ReleaseTrigger);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputAttackTime), Inputs.AttackTime);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputDecayTime), Inputs.DecayTime);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputSustainLevel), Inputs.SustainLevel);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputReleaseTime), Inputs.ReleaseTime);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputAttackCurve), Inputs.AttackCurveFactor);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputDecayCurve), Inputs.DecayCurveFactor);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputReleaseCurve), Inputs.ReleaseCurveFactor);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputHardReset), Inputs.bHardReset);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableADSREnvelopeNodePrivate;

			// The attack and release outputs are the input triggers passed straight through, as on the node this replaces.
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputOnAttackTrigger), Inputs.AttackTrigger);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputOnDecayTrigger), OnDecayTrigger);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputOnSustainTrigger), OnSustainTrigger);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputOnReleaseTrigger), Inputs.ReleaseTrigger);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputOnDone), OnDone);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputEnvelopeValue), OutputEnvelope);
		}

		void Execute()
		{
			using namespace ConfigurableADSREnvelopeNodePrivate;

			check(OnDecayTrigger.Get());
			check(OnSustainTrigger.Get());
			check(OnDone.Get());
			OnDecayTrigger->AdvanceBlock();
			OnSustainTrigger->AdvanceBlock();
			OnDone->AdvanceBlock();

			FTriggerIterator TriggerIter(*Inputs.AttackTrigger, *Inputs.ReleaseTrigger, NumFramesPerBlock);

			FTriggerInfo NextTrigger = TriggerIter.NextTrigger(EnvState.IsTriggered());
			if (NextTrigger.FrameIndex > 0)
			{
				// Process envelope before receiving any triggers on this block
				ProcessEnvelopeOutput(0, NextTrigger.FrameIndex);
			}

			while (NextTrigger.Type != ETriggerType::None)
			{
				const FTriggerInfo CurrentTrigger = NextTrigger;
				NextTrigger = TriggerIter.NextTrigger(EnvState.IsTriggered());

				switch (CurrentTrigger.Type)
				{
					case ETriggerType::Attack:
						// Read the inputs at each attack, so a changed time, level or curve takes effect on the next note.
						UpdateParams();

						// Set the sample index to the top of the envelope
						EnvState.CurrentSampleIndex = 0;
						EnvState.StartingEnvelopeValue = EnvState.bHardReset ? 0 : EnvState.CurrentEnvelopeValue;
						EnvState.EnvEase.SetValue(EnvState.StartingEnvelopeValue, true /* bInit */);
						EnvState.bIsInRelease = false;
						break;

					case ETriggerType::Release:
						EnvState.bIsInRelease = true;
						break;

					default:
						checkNoEntry();
						break;
				}

				ProcessEnvelopeOutput(CurrentTrigger.FrameIndex, NextTrigger.FrameIndex);
			}
		}

		void Reset(const IOperator::FResetParams& InParams)
		{
			NumFramesPerBlock = InParams.OperatorSettings.GetNumFramesPerBlock();

			SampleRate = FEnvelopeClass::GetSampleRate(InParams.OperatorSettings);
			FEnvelopeClass::GetInitialOutputEnvelope(*OutputEnvelope);
			EnvState.Reset();

			check(OnDecayTrigger.Get());
			check(OnSustainTrigger.Get());
			check(OnDone.Get());
			OnDecayTrigger->Reset();
			OnSustainTrigger->Reset();
			OnDone->Reset();
		}

	private:
		void UpdateParams()
		{
			// Clamp each segment sample count to Max/4 so that the sum of all three
			// can never overflow int32.
			static constexpr float MaxSegmentSampleCount = static_cast<float>(TNumericLimits<int32>::Max() / 4);

			const float AttackTimeSeconds = Inputs.AttackTime->GetSeconds();
			const float DecayTimeSeconds = Inputs.DecayTime->GetSeconds();
			const float ReleaseTimeSeconds = Inputs.ReleaseTime->GetSeconds();
			EnvState.AttackSampleCount = FMath::Max(1, static_cast<int32>(FMath::Min(SampleRate * FMath::Max(0.0f, AttackTimeSeconds), MaxSegmentSampleCount)));
			EnvState.DecaySampleCount = FMath::Max(0, static_cast<int32>(FMath::Min(SampleRate * FMath::Max(0.0f, DecayTimeSeconds), MaxSegmentSampleCount)));
			EnvState.SustainLevel = FMath::Clamp(*Inputs.SustainLevel, 0.0f, 1.0f);
			EnvState.ReleaseSampleCount = FMath::Max(0, static_cast<int32>(FMath::Min(SampleRate * FMath::Max(0.0f, ReleaseTimeSeconds), MaxSegmentSampleCount)));
			EnvState.AttackCurveFactor = FMath::Max(KINDA_SMALL_NUMBER, *Inputs.AttackCurveFactor);
			EnvState.DecayCurveFactor = FMath::Max(KINDA_SMALL_NUMBER, *Inputs.DecayCurveFactor);
			EnvState.ReleaseCurveFactor = FMath::Max(KINDA_SMALL_NUMBER, *Inputs.ReleaseCurveFactor);
			EnvState.bHardReset = *Inputs.bHardReset;
		}

		// Renders the envelope between two trigger frames and fires the stage triggers that fell inside that span.
		void ProcessEnvelopeOutput(int32 InStartFrame, int32 InEndFrame)
		{
			ScratchOnDecayFrames.Reset();
			ScratchOnSustainFrames.Reset();
			ScratchOnDoneFrames.Reset();
			FEnvelopeClass::GetNextEnvelopeOutput(EnvState, InStartFrame, InEndFrame, ScratchOnDecayFrames, ScratchOnSustainFrames, ScratchOnDoneFrames, *OutputEnvelope);

			for (const int32 OnDecayFrame : ScratchOnDecayFrames)
			{
				OnDecayTrigger->TriggerFrame(OnDecayFrame);
			}

			for (const int32 OnSustainFrame : ScratchOnSustainFrames)
			{
				OnSustainTrigger->TriggerFrame(OnSustainFrame);
			}

			for (const int32 OnDoneFrame : ScratchOnDoneFrames)
			{
				OnDone->TriggerFrame(OnDoneFrame);
			}
		}

		FInputs Inputs;

		FTriggerWriteRef OnDecayTrigger;
		FTriggerWriteRef OnSustainTrigger;
		FTriggerWriteRef OnDone;
		TDataWriteReference<ValueType> OutputEnvelope;

		// The block rate for the float envelope and the sample rate for the audio one, so stage times convert to the right unit.
		float SampleRate = 0.0f;
		int32 NumFramesPerBlock = 0;

		ConfigurableADSREnvelopeNodePrivate::FEnvState EnvState;

		// Reused each call instead of fresh locals, since ProcessEnvelopeOutput runs sequentially within Execute.
		ConfigurableADSREnvelopeNodePrivate::FTransitionFrames ScratchOnDecayFrames;
		ConfigurableADSREnvelopeNodePrivate::FTransitionFrames ScratchOnSustainFrames;
		ConfigurableADSREnvelopeNodePrivate::FTransitionFrames ScratchOnDoneFrames;
	};

	using FConfigurableADSREnvelopeNode = TVariantNodeFacade<
		TConfigurableADSREnvelopeOperator,
		FVariantTypes<float, FAudioBuffer>,
		&ConfigurableADSREnvelopeNodePrivate::CreateConfigurableADSREnvelopeNodeMetadata>;

	METASOUND_REGISTER_NODE(FConfigurableADSREnvelopeNode);

#if WITH_EDITOR
	namespace ConfigurableADSREnvelopeNodePrivate
	{
		// The old registrations use the data type name as their Variant, so one entry per type names both halves.
		template<typename ValueType>
		DynamicInterface::FVariantNodeUpdateEntry MakeADSREnvelopeNodeUpdateEntry()
		{
			const FName DataTypeName = GetMetasoundDataTypeName<ValueType>();

			return DynamicInterface::FVariantNodeUpdateEntry
			{
				FMetasoundFrontendClassName{ "ADSR Envelope", "ADSR Envelope", DataTypeName },
				1, // Old major version
				{ { VariantName, DataTypeName } }
			};
		}
	}

	// Registered from FMetasoundExperimentalRuntimeModule::StartupModule, see MetasoundExperimentalNodeUpdates.h.
	namespace ConfigurableADSREnvelopeNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs()
		{
			using namespace ConfigurableADSREnvelopeNodePrivate;

			// The replacement keeps every vertex name, so no remap is needed.
			static const TArray<DynamicInterface::FNodeUpdateSpec> Specs = DynamicInterface::MakeVariantNodeUpdateSpecs(
				ClassName, /*NewMajorVersion*/ 1,
				{
					MakeADSREnvelopeNodeUpdateEntry<float>(),
					MakeADSREnvelopeNodeUpdateEntry<FAudioBuffer>()
				});

			return Specs;
		}
	}
#endif // WITH_EDITOR
}

#undef LOCTEXT_NAMESPACE // MetasoundExperimental_ConfigurableADSREnvelopeNode
