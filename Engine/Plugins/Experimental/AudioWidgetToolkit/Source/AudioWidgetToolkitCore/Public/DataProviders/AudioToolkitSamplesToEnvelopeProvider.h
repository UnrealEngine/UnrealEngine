// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataProviders/AudioDataProviderBase.h"
#include "DataProviders/AudioToolkitMeterEnvelopeState.h"
#include "DataSources/AudioToolkitFixedSampledSequenceView.h"
#include "DataSources/AudioToolkitMeterChannelLevels.h"
#include "Interfaces/IAudioDataRangeReceiver.h"
#include "Settings/AudioToolkitEnvelopeChannelMode.h"
#include "Settings/AudioToolkitMeterEnvelopeSettings.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

namespace UE::Audio::WidgetToolkit
{
	/**
	 * Transform node bridging a sample-data provider to meters. Registers with an FAudioToolkitSamplesDataProvider as a
	 * range receiver of its most recent IntegrationTimeMs of samples, reduces each delivered window to 0..1 levels (RMS or
	 * peak) with attack/release smoothing and a held peak, and fans them out to its receivers: one level and peak in
	 * Combined mode, one per channel in PerChannel mode. In PerChannel mode a change of channel count restarts every
	 * channel from silence; in both modes an empty window (a cleared or restarted provider) keeps the channels and reads
	 * as silence. Delivers on the thread the upstream provider delivers on: the game thread for an
	 * FAudioToolkitSamplesDataProvider. Lives in the Core module so pure-Slate applications (no Engine/UMG) can use it.
	 */
	class FAudioToolkitSamplesToEnvelopeProvider
		: public IAudioDataRangeReceiver<FAudioToolkitFixedSampledSequenceView>
		, public TAudioDataValueProviderBase<FAudioToolkitMeterChannelLevels>
	{
	public:
		UE_API FAudioToolkitSamplesToEnvelopeProvider();

		UE_API virtual ~FAudioToolkitSamplesToEnvelopeProvider();

		// Updates the envelope detection and smoothing configuration. Takes effect on the next delivery; an integration
		// time change is re-announced to the upstream provider through OnViewRequestChanged.
		UE_API void SetEnvelopeSettings(const FAudioToolkitMeterEnvelopeSettings& InSettings);

		// Combined by default. A change drops the channels, so the next delivery starts from silence in the new mode.
		UE_API void SetChannelMode(EAudioToolkitEnvelopeChannelMode InChannelMode);

		// The upstream view this node needs: the last IntegrationTimeMs of samples. Pass it to AddRangeReceiver.
		UE_API FAudioToolkitViewRequest GetViewRequest() const;

		// Drops the channels, their levels and held peaks, and the delivery clock, so the next provider starts from silence.
		UE_API void Reset();

		// IAudioDataRangeReceiver interface overrides
		UE_API virtual void SetData(const FAudioToolkitFixedSampledSequenceView& InData) override;
		virtual FOnViewRequestChanged& OnViewRequestChanged() override { return ViewRequestChangedDelegate; }

		// IAudioDataProviderHandle interface overrides
		// A transform node driven by its upstream provider; it has no polling of its own, so Start/Stop are no-ops.
		virtual void Start() override {}
		virtual void Stop() override {}

		// IAudioDataValueProvider interface overrides
		// Returns the most recently fanned-out levels and peaks. Empty before the first delivery.
		virtual const FAudioToolkitMeterChannelLevels& GetLatestData() const override { return EnvelopeState.GetChannelLevels(); }

	private:
		FAudioToolkitMeterEnvelopeSettings EnvelopeSettings;

		FOnViewRequestChanged ViewRequestChangedDelegate;

		FAudioToolkitMeterEnvelopeState EnvelopeState;
	};
}

#undef UE_API
