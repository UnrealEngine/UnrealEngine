// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataProviders/AudioToolkitMeterEnvelopeProvider.h"

#include "DSP/FloatArrayMath.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/IAudioDataReceiver.h"
#include "Math/UnrealMathUtility.h"
#include "Utils/AudioToolkitMeterBallistics.h"

namespace UE::Audio::WidgetToolkit
{
	namespace AudioToolkitMeterEnvelopeProviderPrivate
	{
		// Reduces an interleaved window to a single 0..1 level: per-channel RMS or peak, then the loudest channel.
		float ComputeInstantLevel(const FAudioToolkitFixedSampledSequenceView& InView, const EAudioToolkitMeterEnvelopeMode InMode)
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
				float SumSquares = 0.0f;

				for (int32 Frame = 0; Frame < NumFrames; ++Frame)
				{
					const float Sample = InView.SampleData[Frame * NumChannels + Channel];
					SumSquares += Sample * Sample;
				}

				const float ChannelLevel = FMath::Sqrt(SumSquares / static_cast<float>(NumFrames));
				MaxChannelLevel = FMath::Max(MaxChannelLevel, ChannelLevel);
			}

			return MaxChannelLevel;
		}
	}

	FAudioToolkitMeterEnvelopeProvider::FAudioToolkitMeterEnvelopeProvider() = default;

	FAudioToolkitMeterEnvelopeProvider::~FAudioToolkitMeterEnvelopeProvider() = default;

	void FAudioToolkitMeterEnvelopeProvider::SetEnvelopeSettings(const FAudioToolkitMeterEnvelopeSettings& InSettings)
	{
		// Code sets bypass the property's ClampMin; a window under 1 ms would make an empty or inverted view request.
		FAudioToolkitMeterEnvelopeSettings ClampedSettings = InSettings;
		ClampedSettings.IntegrationTimeMs = FMath::Max(InSettings.IntegrationTimeMs, 1.0f);

		const bool bIntegrationTimeChanged = ClampedSettings.IntegrationTimeMs != EnvelopeSettings.IntegrationTimeMs;

		EnvelopeSettings = ClampedSettings;

		if (bIntegrationTimeChanged)
		{
			ViewRequestChangedDelegate.Broadcast(GetViewRequest());
		}
	}

	FAudioToolkitViewRequest FAudioToolkitMeterEnvelopeProvider::GetViewRequest() const
	{
		// The provider's domain is milliseconds relative to now.
		const FAudioToolkitViewRange IntegrationRange{ .Min = -EnvelopeSettings.IntegrationTimeMs, .Max = 0.0 };

		return FAudioToolkitViewRequest{ .ViewRange = IntegrationRange, .MaxViewRange = IntegrationRange };
	}

	void FAudioToolkitMeterEnvelopeProvider::Reset()
	{
		SmoothedLevel = 0.0f;
		LastDeliveryTimeSeconds = 0.0;
		PeakHold.Reset();
	}

	TSharedRef<IAudioDataValueProvider<float>> FAudioToolkitMeterEnvelopeProvider::GetPeakProvider() const
	{
		return PeakProvider;
	}

	void FAudioToolkitMeterEnvelopeProvider::SetData(const FAudioToolkitFixedSampledSequenceView& InData)
	{
		// Hot signals can exceed unity; the fanned-out level contract is 0..1.
		const float InstantLevel = FMath::Min(AudioToolkitMeterEnvelopeProviderPrivate::ComputeInstantLevel(InData, EnvelopeSettings.Mode), 1.0f);

		// Measured between deliveries, not read from FApp: pure-Slate hosts (UnrealInsights) never update FApp's delta time.
		// The first delivery has nothing to measure from, so its step is the window's own span of audio.
		const double NowSeconds = FPlatformTime::Seconds();
		const float DeltaSeconds = (LastDeliveryTimeSeconds > 0.0) ? static_cast<float>(NowSeconds - LastDeliveryTimeSeconds) : EnvelopeSettings.IntegrationTimeMs * 0.001f;
		LastDeliveryTimeSeconds = NowSeconds;

		SmoothedLevel = MeterBallistics::ApplyAttackRelease(SmoothedLevel, InstantLevel, DeltaSeconds, EnvelopeSettings.AttackTimeMs, EnvelopeSettings.ReleaseTimeMs);

		// Fan the reduced level out to the meter widgets.
		ForEachLiveReceiver([this](IAudioDataReceiver<float>& InReceiver, const TAudioDataReceiverEntry<float>& InEntry)
		{
			DeliverToReceiver(InReceiver, InEntry, SmoothedLevel);
		});

		// The peak tracks the level the bar shows, on the same frame delta as the attack/release smoothing.
		PeakProvider->Publish(PeakHold.Update(SmoothedLevel, DeltaSeconds, EnvelopeSettings.PeakHoldTimeMs, EnvelopeSettings.PeakFallTimeMs));
	}
}
