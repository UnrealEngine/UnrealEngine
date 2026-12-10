// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "DataProviders/AudioDataProviderBase.h"
#include "DataProviders/AudioToolkitMeterEnvelopeState.h"
#include "DataSources/AudioToolkitMeterChannelLevels.h"
#include "Settings/AudioToolkitEnvelopeChannelMode.h"
#include "Settings/AudioToolkitMeterEnvelopeSettings.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

namespace UE::Audio::WidgetToolkit
{
	/**
	 * Drives meters from levels measured elsewhere, such as envelope values published by an analyzer.
	 * Eases toward the levels with attack/release, holds the peak, and fans them out to its receivers: one level and peak in Combined mode, one per channel in PerChannel mode.
	 * In PerChannel mode a change of channel count restarts every channel from silence; in both modes an empty input keeps the channels and reads as silence.
	 * Single producer thread: call every setter and GetLatestData from one thread; inline receivers are called on it, others register through AddCrossThreadReceiver.
	 */
	class FAudioToolkitEnvelopeProvider final : public TAudioDataValueProviderBase<FAudioToolkitMeterChannelLevels>
	{
	public:
		// Only the attack, release, peak-hold and peak-fall times apply, since the levels arrive already measured.
		UE_API void SetEnvelopeSettings(const FAudioToolkitMeterEnvelopeSettings& InSettings);

		// Combined by default. A change drops the channels and delivers the cleared levels, so the next SetLevels starts from silence in the new mode.
		UE_API void SetChannelMode(EAudioToolkitEnvelopeChannelMode InChannelMode);

		// Takes one linear-amplitude level per source channel, eases toward them, and delivers to every live receiver.
		// Steps by the wall-clock time since the previous SetLevels, so call it once per display frame with the latest levels.
		// The first call after a restart steps by 0.
		UE_API void SetLevels(TConstArrayView<float> InLevels);

		// Drops the channels, their levels and held peaks, and the delivery clock, and delivers the cleared levels.
		UE_API void Reset();

		// IAudioDataProviderHandle interface overrides
		// Driven by its owner's SetLevels calls with no polling of its own, so Start/Stop are no-ops.
		virtual void Start() override {}
		virtual void Stop() override {}

		// IAudioDataValueProvider interface overrides
		// Returns the most recently fanned-out levels and peaks. Empty before the first SetLevels.
		virtual const FAudioToolkitMeterChannelLevels& GetLatestData() const override { return EnvelopeState.GetChannelLevels(); }

	private:
		// Sends the current levels and peaks to every live receiver.
		void DeliverLatestData();

		FAudioToolkitMeterEnvelopeSettings EnvelopeSettings;

		FAudioToolkitMeterEnvelopeState EnvelopeState;
	};
}

#undef UE_API
