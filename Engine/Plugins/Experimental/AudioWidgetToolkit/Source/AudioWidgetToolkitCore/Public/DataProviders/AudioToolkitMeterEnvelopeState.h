// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "DataSources/AudioToolkitMeterChannelLevels.h"
#include "Settings/AudioToolkitEnvelopeChannelMode.h"
#include "Settings/AudioToolkitMeterEnvelopeSettings.h"
#include "Templates/Function.h"
#include "Utils/AudioToolkitMeterPeakHold.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

namespace UE::Audio::WidgetToolkit
{
	// The channel mode, smoothed levels, held peaks and delivery clock an envelope provider carries across deliveries.
	// Combined mode has one output channel and PerChannel mode one per source channel.
	class FAudioToolkitMeterEnvelopeState
	{
	public:
		// Returns true when the mode changed, which drops the channels so the next Step starts from silence.
		UE_API bool SetChannelMode(EAudioToolkitEnvelopeChannelMode InChannelMode);

		EAudioToolkitEnvelopeChannelMode GetChannelMode() const
		{
			return ChannelMode;
		}

		// Drops the channels, their levels and held peaks, and the delivery clock, so the next Step starts from silence.
		UE_API void Reset();

		// Eases each output channel toward InGetInstantLevel(OutputChannelIndex), a linear level, and updates its held peak.
		// A change of output channel count restarts the channels from silence, and 0 source channels keeps them.
		// Steps by the wall-clock time since the previous Step, and by InFirstStepSeconds after a restart.
		UE_API void Step(int32 InNumSourceChannels, float InFirstStepSeconds, const FAudioToolkitMeterEnvelopeSettings& InSettings, TFunctionRef<float(int32)> InGetInstantLevel);

		// The smoothed levels and held peaks, one per output channel. Empty before the first Step.
		const FAudioToolkitMeterChannelLevels& GetChannelLevels() const
		{
			return ChannelLevels;
		}

	private:
		// Starts InNumChannels channels from silence, with the next Step stepping like the first one.
		void ResetChannels(int32 InNumChannels);

		EAudioToolkitEnvelopeChannelMode ChannelMode = EAudioToolkitEnvelopeChannelMode::Combined;

		FAudioToolkitMeterChannelLevels ChannelLevels;

		// Same length as ChannelLevels.Levels.
		TArray<FAudioToolkitMeterPeakHold> PeakHolds;

		// Platform time of the previous Step; 0 before the first one.
		double LastDeliveryTimeSeconds = 0.0;
	};
}

#undef UE_API
