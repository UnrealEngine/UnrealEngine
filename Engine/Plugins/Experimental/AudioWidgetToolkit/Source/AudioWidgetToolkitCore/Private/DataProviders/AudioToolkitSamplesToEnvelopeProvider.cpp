// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataProviders/AudioToolkitSamplesToEnvelopeProvider.h"

#include "DSP/FloatArrayMath.h"
#include "Interfaces/IAudioDataReceiver.h"
#include "Math/UnrealMathUtility.h"

namespace UE::Audio::WidgetToolkit
{
	namespace AudioToolkitSamplesToEnvelopeProviderPrivate
	{
		// Code sets bypass the property's ClampMin; a window under 1 ms would make an empty or inverted view request.
		FAudioToolkitMeterEnvelopeSettings ClampEnvelopeSettings(const FAudioToolkitMeterEnvelopeSettings& InSettings)
		{
			FAudioToolkitMeterEnvelopeSettings ClampedSettings = InSettings;
			ClampedSettings.IntegrationTimeMs = FMath::Max(InSettings.IntegrationTimeMs, 1.0f);

			return ClampedSettings;
		}

		// One channel's level over an interleaved window, as linear amplitude: its RMS or its largest absolute sample.
		// 0 when the window holds no whole frame or has no such channel.
		float ComputeChannelLevel(const FAudioToolkitFixedSampledSequenceView& InView, EAudioToolkitMeterEnvelopeMode InMode, int32 InChannelIndex)
		{
			const int32 NumChannels = static_cast<int32>(InView.NumDimensions);

			if (NumChannels <= 0 || InChannelIndex < 0 || InChannelIndex >= NumChannels)
			{
				return 0.0f;
			}

			const int32 NumFrames = InView.SampleData.Num() / NumChannels;

			if (NumFrames <= 0)
			{
				return 0.0f;
			}

			float Level = 0.0f;

			if (InMode == EAudioToolkitMeterEnvelopeMode::Peak)
			{
				for (int32 Frame = 0; Frame < NumFrames; ++Frame)
				{
					Level = FMath::Max(Level, FMath::Abs(InView.SampleData[Frame * NumChannels + InChannelIndex]));
				}
			}
			else
			{
				float SumSquares = 0.0f;

				for (int32 Frame = 0; Frame < NumFrames; ++Frame)
				{
					const float Sample = InView.SampleData[Frame * NumChannels + InChannelIndex];
					SumSquares += Sample * Sample;
				}

				Level = FMath::Sqrt(SumSquares / static_cast<float>(NumFrames));
			}

			return Level;
		}

		// Reduces an interleaved window to a single level: per-channel RMS or peak, then the loudest channel.
		float ComputeCombinedLevel(const FAudioToolkitFixedSampledSequenceView& InView, EAudioToolkitMeterEnvelopeMode InMode)
		{
			const int32 NumChannels = static_cast<int32>(InView.NumDimensions);
			const int32 NumSamples  = InView.SampleData.Num();

			if (NumChannels <= 0 || NumSamples <= 0)
			{
				return 0.0f;
			}

			const int32 NumFrames = NumSamples / NumChannels;

			if (NumFrames <= 0)
			{
				return 0.0f;
			}

			// The loudest channel's peak is the loudest sample overall, so peak mode needs no per-channel pass.
			if (InMode == EAudioToolkitMeterEnvelopeMode::Peak)
			{
				return ::Audio::ArrayMaxAbsValue(InView.SampleData.Left(NumFrames * NumChannels));
			}

			float MaxChannelLevel = 0.0f;

			for (int32 Channel = 0; Channel < NumChannels; ++Channel)
			{
				MaxChannelLevel = FMath::Max(MaxChannelLevel, ComputeChannelLevel(InView, InMode, Channel));
			}

			return MaxChannelLevel;
		}
	}

	FAudioToolkitSamplesToEnvelopeProvider::FAudioToolkitSamplesToEnvelopeProvider() = default;

	FAudioToolkitSamplesToEnvelopeProvider::~FAudioToolkitSamplesToEnvelopeProvider() = default;

	void FAudioToolkitSamplesToEnvelopeProvider::SetEnvelopeSettings(const FAudioToolkitMeterEnvelopeSettings& InSettings)
	{
		using namespace AudioToolkitSamplesToEnvelopeProviderPrivate;

		const FAudioToolkitMeterEnvelopeSettings ClampedSettings = ClampEnvelopeSettings(InSettings);

		const bool bIntegrationTimeChanged = ClampedSettings.IntegrationTimeMs != EnvelopeSettings.IntegrationTimeMs;

		EnvelopeSettings = ClampedSettings;

		if (bIntegrationTimeChanged)
		{
			ViewRequestChangedDelegate.Broadcast(GetViewRequest());
		}
	}

	void FAudioToolkitSamplesToEnvelopeProvider::SetChannelMode(EAudioToolkitEnvelopeChannelMode InChannelMode)
	{
		EnvelopeState.SetChannelMode(InChannelMode);
	}

	FAudioToolkitViewRequest FAudioToolkitSamplesToEnvelopeProvider::GetViewRequest() const
	{
		// The provider's domain is milliseconds relative to now.
		const FAudioToolkitViewRange IntegrationRange{ .Min = -EnvelopeSettings.IntegrationTimeMs, .Max = 0.0 };

		return FAudioToolkitViewRequest{ .ViewRange = IntegrationRange, .MaxViewRange = IntegrationRange };
	}

	void FAudioToolkitSamplesToEnvelopeProvider::Reset()
	{
		EnvelopeState.Reset();
	}

	void FAudioToolkitSamplesToEnvelopeProvider::SetData(const FAudioToolkitFixedSampledSequenceView& InData)
	{
		using namespace AudioToolkitSamplesToEnvelopeProviderPrivate;

		const bool bIsCombined = EnvelopeState.GetChannelMode() == EAudioToolkitEnvelopeChannelMode::Combined;

		// The first delivery has nothing to measure from, so its step is the window's own span of audio.
		EnvelopeState.Step(static_cast<int32>(InData.NumDimensions), EnvelopeSettings.IntegrationTimeMs * 0.001f, EnvelopeSettings, [this, &InData, bIsCombined](const int32 InChannelIndex)
		{
			return bIsCombined ? ComputeCombinedLevel(InData, EnvelopeSettings.Mode) : ComputeChannelLevel(InData, EnvelopeSettings.Mode, InChannelIndex);
		});

		ForEachLiveReceiver([this](IAudioDataReceiver<FAudioToolkitMeterChannelLevels>& InReceiver, const TAudioDataReceiverEntry<FAudioToolkitMeterChannelLevels>& InEntry)
		{
			DeliverToReceiver(InReceiver, InEntry, EnvelopeState.GetChannelLevels());
		});
	}
}
