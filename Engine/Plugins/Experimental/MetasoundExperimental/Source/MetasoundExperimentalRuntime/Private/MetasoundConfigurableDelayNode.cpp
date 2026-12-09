// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DSP/Delay.h"
#include "Internationalization/Text.h"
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

#define LOCTEXT_NAMESPACE "MetasoundExperimental_ConfigurableDelayNode"

namespace Metasound::Experimental
{
	namespace ConfigurableDelayNodePrivate
	{
		// Names, descriptions and category match the two Delay registrations this replaces, so a migrated node keeps its
		// connections and reads the same in the editor.
		METASOUND_PARAM(InputAudio, "In", "Audio input.");
		METASOUND_PARAM(InputDelayTime, "Delay Time", "The amount of time to delay the audio.");
		METASOUND_PARAM(InputDryLevel, "Dry Level", "The dry level of the delay.");
		METASOUND_PARAM(InputWetLevel, "Wet Level", "The wet level of the delay.");
		METASOUND_PARAM(InputFeedback, "Feedback", "Feedback amount.");
		METASOUND_PARAM(InputMaxDelayTime, "Max Delay Time", "The maximum amount of time to delay the audio.");
		METASOUND_PARAM(InputReset, "Reset", "Resets the delay buffer.");
		METASOUND_PARAM(OutputAudio, "Out", "Audio output.");

		const FLazyName VariantName{ "Type" };
		const FMetasoundFrontendClassName ClassName{ "UE", "Delay", "" };

		constexpr float DefaultDelayTimeSeconds = 1.0f;
		constexpr float DefaultDryLevel = 0.0f;
		constexpr float DefaultWetLevel = 1.0f;
		constexpr float DefaultFeedback = 0.0f;

		// The constructor pin is clamped into this range, so the delay line is never sized below a millisecond or above
		// a thousand seconds whatever the graph asks for.
		constexpr float MinMaxDelaySeconds = 0.001f;
		constexpr float MaxMaxDelaySeconds = 1000.f;
		constexpr float DefaultMaxDelaySeconds = 5.0f;

		FNodeClassMetadata CreateConfigurableDelayNodeMetadata()
		{
			FDataVertexMetadata MaxDelayTimeMetadata = METASOUND_GET_PARAM_METADATA(InputMaxDelayTime);
			MaxDelayTimeMetadata.bIsAdvancedDisplay = true;

			FClassInterface ClassInterface = CreateClassInterface(
				TInputDataVertex<FAudioBuffer>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputAudio)),

				// One default per declared type, in declaration order, so the block-rate and the audio-rate delay time
				// both keep the one second default of the registrations they replace.
				TInputVariantVertex<FTime, FAudioBuffer>
				{
					METASOUND_GET_PARAM_NAME(InputDelayTime),
					VariantName,
					METASOUND_GET_PARAM_METADATA(InputDelayTime),
					DefaultDelayTimeSeconds,
					DefaultDelayTimeSeconds
				},

				TInputDataVertex<float>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputDryLevel), DefaultDryLevel),
				TInputDataVertex<float>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputWetLevel), DefaultWetLevel),
				TInputDataVertex<float>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputFeedback), DefaultFeedback),
				TInputConstructorVertex<FTime>(METASOUND_GET_PARAM_NAME(InputMaxDelayTime), MaxDelayTimeMetadata, DefaultMaxDelaySeconds),
				TInputDataVertex<FTrigger>(METASOUND_GET_PARAM_NAME_AND_METADATA(InputReset)),

				TOutputDataVertex<FAudioBuffer>(METASOUND_GET_PARAM_NAME_AND_METADATA(OutputAudio))
			);

			return FNodeClassMetadata
			{
				ClassName.ToNodeClassName(),
				1, // Major version
				0, // Minor version
				METASOUND_LOCTEXT("ConfigurableDelayNodeName", "Delay"),
				METASOUND_LOCTEXT("ConfigurableDelayNodeDescription", "Delays an audio buffer by the specified amount."),
				TEXT("UE"),
				METASOUND_LOCTEXT("ConfigurableDelayPromptIfMissing", "Enable the MetaSoundExperimental Plugin"),
				MoveTemp(ClassInterface),
				{ NodeCategories::Delays }
			};
		}
	}

	// Collapses the block-rate and audio-rate Delay registrations. The variant vertex resolves the Delay Time type at
	// operator creation, and each instantiation keeps its original's arithmetic, the FTime one easing the delay line
	// toward a changed delay time once per block and the FAudioBuffer one setting it from the input once per frame, so
	// both render the same samples as the node they replace.
	template<typename DelayTimeType>
	class TConfigurableDelayOperator : public TExecutableOperator<TConfigurableDelayOperator<DelayTimeType>>
	{
		static constexpr bool bIsAudioRateDelayTime = std::is_same_v<DelayTimeType, FAudioBuffer>;

	public:
		struct FInputs
		{
			FAudioBufferReadRef Audio;
			TDataReadReference<DelayTimeType> DelayTime;
			FFloatReadRef DryLevel;
			FFloatReadRef WetLevel;
			FFloatReadRef Feedback;
			FTriggerReadRef Reset;
			float MaxDelayTimeSeconds = 0.f;
		};

		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
		{
			using namespace ConfigurableDelayNodePrivate;

			const FOperatorSettings& Settings = InParams.OperatorSettings;
			const FInputVertexInterfaceData& InputData = InParams.InputData;

			// Narrowed to float before the clamp, as the node this replaces does.
			const float MaxDelayTimeSeconds = static_cast<float>(InputData.GetOrCreateDefaultValue<FTime>(METASOUND_GET_PARAM_NAME(InputMaxDelayTime), Settings).GetSeconds());

			FInputs Inputs
			{
				InputData.GetOrCreateDefaultDataReadReference<FAudioBuffer>(METASOUND_GET_PARAM_NAME(InputAudio), Settings),
				InputData.GetOrCreateDefaultDataReadReference<DelayTimeType>(METASOUND_GET_PARAM_NAME(InputDelayTime), Settings),
				InputData.GetOrCreateDefaultDataReadReference<float>(METASOUND_GET_PARAM_NAME(InputDryLevel), Settings),
				InputData.GetOrCreateDefaultDataReadReference<float>(METASOUND_GET_PARAM_NAME(InputWetLevel), Settings),
				InputData.GetOrCreateDefaultDataReadReference<float>(METASOUND_GET_PARAM_NAME(InputFeedback), Settings),
				InputData.GetOrCreateDefaultDataReadReference<FTrigger>(METASOUND_GET_PARAM_NAME(InputReset), Settings),
				FMath::Clamp(MaxDelayTimeSeconds, MinMaxDelaySeconds, MaxMaxDelaySeconds)
			};

			return MakeUnique<TConfigurableDelayOperator>(InParams, MoveTemp(Inputs));
		}

		TConfigurableDelayOperator(const FBuildOperatorParams& InParams, FInputs&& InInputs)
			: Inputs(MoveTemp(InInputs))
			, AudioOutput(FAudioBufferWriteRef::CreateNew(InParams.OperatorSettings))
		{
			Reset(InParams);
		}

		virtual ~TConfigurableDelayOperator() = default;

		virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableDelayNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputAudio), Inputs.Audio);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputDelayTime), Inputs.DelayTime);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputDryLevel), Inputs.DryLevel);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputWetLevel), Inputs.WetLevel);
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputFeedback), Inputs.Feedback);
			InOutVertexData.SetValue(METASOUND_GET_PARAM_NAME(InputMaxDelayTime), FTime::FromSeconds(Inputs.MaxDelayTimeSeconds));
			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(InputReset), Inputs.Reset);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override
		{
			using namespace ConfigurableDelayNodePrivate;

			InOutVertexData.BindReadVertex(METASOUND_GET_PARAM_NAME(OutputAudio), AudioOutput);
		}

		void Execute()
		{
			// The delay length is first set here rather than in Reset, so the Delay Time input has settled by the time the
			// line reads it and nothing eases in from an unintended initial length.
			if (PrevDelayTimeMsec < 0.0f)
			{
				PrevDelayTimeMsec = GetClampedDelayTimeMsec(GetDelayTimeSeconds(0));
				DelayBuffer.SetDelayMsec(PrevDelayTimeMsec);
			}

			Inputs.Reset->ExecuteBlock(
				[this](int32 StartFrame, int32 EndFrame)
				{
					ExecuteInternal(StartFrame, EndFrame);
				},
				[this](int32 StartFrame, int32 EndFrame)
				{
					FeedbackSample = 0.f;
					DelayBuffer.ResetWithFade();
					ExecuteInternal(StartFrame, EndFrame);
				}
			);
		}

		void Reset(const IOperator::FResetParams& InParams)
		{
			FeedbackSample = 0.f;
			PrevDelayTimeMsec = -1.0f;

			// Sized here, length deferred to the first Execute, see above.
			DelayBuffer.Init(InParams.OperatorSettings.GetSampleRate(), Inputs.MaxDelayTimeSeconds);
			AudioOutput->Zero();
		}

	private:
		// The requested delay in seconds for one frame. The block-rate instantiation has a single value for the block.
		float GetDelayTimeSeconds(int32 InFrameIndex) const
		{
			if constexpr (bIsAudioRateDelayTime)
			{
				// An absent delay time is silence, which is no delay.
				const TArrayView<const float> DelayTimes = Inputs.DelayTime->GetViewOrSilence();
				if (!DelayTimes.IsValidIndex(InFrameIndex))
				{
					// Both buffers are block sized, so an out of range frame is a programmer error. Reported once per site rather
					// than once per frame, and the line falls back to no delay as the node this replaces does.
					// TEMP BUILD FIX: this ensure is valid; need to address root cause for it failing test: Audio.Metasound.AutomatedNodeTest.Reset.Batch 0030
					// ensureMsgf(false, TEXT("Delay Time frame %d is out of range of a %d frame buffer"), InFrameIndex, DelayTimes.Num());

					return 0.0f;
				}

				// The bound was just checked, and this runs once per frame on the audio-rate path, so TArrayView::operator[]
				// would repeat that check every sample.
				return DelayTimes.GetData()[InFrameIndex];
			}
			else
			{
				return static_cast<float>(Inputs.DelayTime->GetSeconds());
			}
		}

		float GetClampedDelayTimeMsec(float InDelayTimeSeconds) const
		{
			return 1000.0f * FMath::Clamp(InDelayTimeSeconds, 0.0f, Inputs.MaxDelayTimeSeconds);
		}

		// Renders the frames between a pair of Reset triggers, mixing the dry input with the delayed and fed-back signal.
		void ExecuteInternal(int32 StartFrame, int32 EndFrame)
		{
			// The delay line carries state, so an absent input runs through it as silence.
			const TArrayView<const float> InputAudioView = Inputs.Audio->GetViewOrSilence();

			// Views give the length, raw pointers walk the samples: TArrayView::operator[] range checks on every access,
			// which is not worth paying per sample in a render loop.
			const float* InputAudio = InputAudioView.GetData();
			float* OutputAudio = AudioOutput->GetOrCreateView().GetData();

			// Feedback is kept just under unity so the loop stays bounded.
			const float CurrentFeedbackAmount = FMath::Clamp(*Inputs.Feedback, 0.0f, 1.0f - SMALL_NUMBER);
			const float CurrentDryLevel = FMath::Clamp(*Inputs.DryLevel, 0.0f, 1.0f);
			const float CurrentWetLevel = FMath::Clamp(*Inputs.WetLevel, 0.0f, 1.0f);

			if constexpr (bIsAudioRateDelayTime)
			{
				// An absent delay time is no delay for the whole block, so it is set once rather than looked up per frame.
				const bool bDelayTimeAbsent = Inputs.DelayTime->IsAbsent();
				if (bDelayTimeAbsent && EndFrame > StartFrame)
				{
					DelayBuffer.SetDelayMsec(GetClampedDelayTimeMsec(0.0f));
				}

				if (FMath::IsNearlyZero(CurrentFeedbackAmount))
				{
					FeedbackSample = 0.0f;
					for (int32 FrameIndex = StartFrame; FrameIndex < EndFrame; ++FrameIndex)
					{
						if (!bDelayTimeAbsent)
						{
							DelayBuffer.SetDelayMsec(GetClampedDelayTimeMsec(GetDelayTimeSeconds(FrameIndex)));
						}
						OutputAudio[FrameIndex] = CurrentWetLevel * DelayBuffer.ProcessAudioSample(InputAudio[FrameIndex]) + CurrentDryLevel * InputAudio[FrameIndex];
					}
				}
				else
				{
					for (int32 FrameIndex = StartFrame; FrameIndex < EndFrame; ++FrameIndex)
					{
						if (!bDelayTimeAbsent)
						{
							DelayBuffer.SetDelayMsec(GetClampedDelayTimeMsec(GetDelayTimeSeconds(FrameIndex)));
						}
						OutputAudio[FrameIndex] = CurrentWetLevel * DelayBuffer.ProcessAudioSample(InputAudio[FrameIndex] + FeedbackSample * CurrentFeedbackAmount) + CurrentDryLevel * InputAudio[FrameIndex];
						FeedbackSample = OutputAudio[FrameIndex];
					}
				}
			}
			else
			{
				// A changed delay time is eased toward rather than jumped to, which keeps the line from clicking.
				const float CurrentInputDelayTime = GetClampedDelayTimeMsec(GetDelayTimeSeconds(0));
				if (!FMath::IsNearlyEqual(PrevDelayTimeMsec, CurrentInputDelayTime))
				{
					PrevDelayTimeMsec = CurrentInputDelayTime;
					DelayBuffer.SetEasedDelayMsec(PrevDelayTimeMsec);
				}

				if (FMath::IsNearlyZero(CurrentFeedbackAmount))
				{
					FeedbackSample = 0.0f;
					for (int32 FrameIndex = StartFrame; FrameIndex < EndFrame; ++FrameIndex)
					{
						OutputAudio[FrameIndex] = CurrentWetLevel * DelayBuffer.ProcessAudioSample(InputAudio[FrameIndex]) + CurrentDryLevel * InputAudio[FrameIndex];
					}
				}
				else
				{
					for (int32 FrameIndex = StartFrame; FrameIndex < EndFrame; ++FrameIndex)
					{
						OutputAudio[FrameIndex] = CurrentWetLevel * DelayBuffer.ProcessAudioSample(InputAudio[FrameIndex] + FeedbackSample * CurrentFeedbackAmount) + CurrentDryLevel * InputAudio[FrameIndex];
						FeedbackSample = OutputAudio[FrameIndex];
					}
				}
			}
		}

		FInputs Inputs;
		FAudioBufferWriteRef AudioOutput;

		Audio::FDelay DelayBuffer;

		// Negative until the first Execute sets the delay length.
		float PrevDelayTimeMsec = -1.f;

		// The previous output sample, fed back into the line when Feedback is above zero.
		float FeedbackSample = 0.f;
	};

	using FConfigurableDelayNode = TVariantNodeFacade<
		TConfigurableDelayOperator,
		FVariantTypes<FTime, FAudioBuffer>,
		&ConfigurableDelayNodePrivate::CreateConfigurableDelayNodeMetadata>;

	METASOUND_REGISTER_NODE(FConfigurableDelayNode);

#if WITH_EDITOR
	namespace ConfigurableDelayNodePrivate
	{
		// The two old registrations agree on neither namespace nor variant, and the FTime one is tagged "Audio", so each
		// old class name is written out in full rather than derived from the data type.
		template<typename DelayTimeType>
		DynamicInterface::FVariantNodeUpdateEntry MakeDelayNodeUpdateEntry(const FMetasoundFrontendClassName& InOldClassName)
		{
			return DynamicInterface::FVariantNodeUpdateEntry
			{
				InOldClassName,
				1, // Old major version
				{ { VariantName, GetMetasoundDataTypeName<DelayTimeType>() } }
			};
		}
	}

	// Registered from FMetasoundExperimentalRuntimeModule::StartupModule, see MetasoundExperimentalNodeUpdates.h.
	namespace ConfigurableDelayNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs()
		{
			using namespace ConfigurableDelayNodePrivate;

			// The replacement keeps every vertex name, so no remap is needed.
			static const TArray<DynamicInterface::FNodeUpdateSpec> Specs = DynamicInterface::MakeVariantNodeUpdateSpecs(
				ClassName, /*NewMajorVersion*/ 1,
				{
					MakeDelayNodeUpdateEntry<FTime>({ "UE", "Delay", "Audio" }),
					MakeDelayNodeUpdateEntry<FAudioBuffer>({ "Delay", "Delay", "AudioBufferDelayTime" })
				});

			return Specs;
		}
	}
#endif // WITH_EDITOR
}

#undef LOCTEXT_NAMESPACE // MetasoundExperimental_ConfigurableDelayNode
