// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataProviders/AudioDataProviderBase.h"
#include "DataSources/AudioToolkitFixedSampledSequenceView.h"
#include "Interfaces/IAudioDataRangeReceiver.h"
#include "Settings/AudioToolkitMeterEnvelopeSettings.h"
#include "Templates/SharedPointer.h"
#include "Utils/AudioToolkitMeterPeakHold.h"
#include "WidgetDataProviders/AudioToolkitValueControlProvider.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

namespace UE::Audio::WidgetToolkit
{
	/**
	 * Transform node bridging a sample-data provider to scalar meters. Registers with an FAudioToolkitSamplesDataProvider
	 * as a range receiver of its most recent IntegrationTimeMs of samples, reduces each delivered window to a single 0..1
	 * level (RMS or peak, max across channels) with attack/release smoothing, and fans that level out to any number of registered float receivers (the
	 * meter widgets) as an IAudioDataValueProvider<float>, with the held peak of that level fanned out separately through
	 * GetPeakProvider. Lets the meter be driven by the same provider the vector scope uses, without the provider knowing
	 * anything about metering. Lives in the Core module so pure-Slate applications (no Engine/UMG) can use it.
	 */
	class FAudioToolkitMeterEnvelopeProvider
		: public IAudioDataRangeReceiver<FAudioToolkitFixedSampledSequenceView>
		, public TAudioDataValueProviderBase<float>
	{
	public:
		UE_API FAudioToolkitMeterEnvelopeProvider();

		UE_API virtual ~FAudioToolkitMeterEnvelopeProvider();

		// Updates the envelope detection and smoothing configuration. Takes effect on the next delivery; an integration
		// time change is re-announced to the upstream provider through OnViewRequestChanged.
		UE_API void SetEnvelopeSettings(const FAudioToolkitMeterEnvelopeSettings& InSettings);

		// The upstream view this node needs: the last IntegrationTimeMs of samples. Pass it to AddRangeReceiver.
		UE_API FAudioToolkitViewRequest GetViewRequest() const;

		// Clears the smoothed level, the held peak, and the delivery clock, so the next provider starts from silence.
		UE_API void Reset();

		// Fans out the held peak of the smoothed level after each delivery, alongside the level itself. Register the
		// peak's receivers here; this provider's own receivers get the level.
		UE_API TSharedRef<IAudioDataValueProvider<float>> GetPeakProvider() const;

		// IAudioDataRangeReceiver interface overrides
		UE_API virtual void SetData(const FAudioToolkitFixedSampledSequenceView& InData) override;
		virtual FOnViewRequestChanged& OnViewRequestChanged() override { return ViewRequestChangedDelegate; }

		// IAudioDataProviderHandle interface overrides
		// A transform node driven by its upstream provider; it has no polling of its own, so Start/Stop are no-ops.
		virtual void Start() override {}
		virtual void Stop() override {}

		// IAudioDataValueProvider interface overrides
		// Returns the most recently fanned-out level. 0 before the first delivery.
		virtual const float& GetLatestData() const override { return SmoothedLevel; }

	private:
		FAudioToolkitMeterEnvelopeSettings EnvelopeSettings;

		FOnViewRequestChanged ViewRequestChangedDelegate;

		// Smoothed level carried across deliveries for attack/release ballistics.
		float SmoothedLevel = 0.0f;

		// Platform time of the previous delivery; 0 before the first one.
		double LastDeliveryTimeSeconds = 0.0;

		FAudioToolkitMeterPeakHold PeakHold;

		// A plain game-thread float publisher, reused from the value controls.
		TSharedRef<FAudioToolkitValueControlProvider> PeakProvider = MakeShared<FAudioToolkitValueControlProvider>();
	};
}

#undef UE_API
