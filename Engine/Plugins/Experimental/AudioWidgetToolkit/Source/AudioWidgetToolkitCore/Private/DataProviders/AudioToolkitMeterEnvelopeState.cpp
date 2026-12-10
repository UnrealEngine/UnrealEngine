// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataProviders/AudioToolkitMeterEnvelopeState.h"

#include "DataProviders/AudioToolkitMeterEnvelopeUtils.h"

namespace UE::Audio::WidgetToolkit
{
	bool FAudioToolkitMeterEnvelopeState::SetChannelMode(const EAudioToolkitEnvelopeChannelMode InChannelMode)
	{
		if (InChannelMode == ChannelMode)
		{
			return false;
		}

		ChannelMode = InChannelMode;
		ResetChannels(0);

		return true;
	}

	void FAudioToolkitMeterEnvelopeState::Reset()
	{
		ResetChannels(0);
	}

	void FAudioToolkitMeterEnvelopeState::Step(const int32 InNumSourceChannels, const float InFirstStepSeconds, const FAudioToolkitMeterEnvelopeSettings& InSettings, const TFunctionRef<float(int32)> InGetInstantLevel)
	{
		const int32 NumOutputChannels = ChannelMode == EAudioToolkitEnvelopeChannelMode::Combined ? 1 : InNumSourceChannels;

		if (NumOutputChannels > 0 && NumOutputChannels != ChannelLevels.Levels.Num())
		{
			ResetChannels(NumOutputChannels);
		}

		const float DeltaSeconds = MeterEnvelopeUtils::AdvanceDeliveryClock(LastDeliveryTimeSeconds, InFirstStepSeconds);

		for (int32 ChannelIndex = 0; ChannelIndex < ChannelLevels.Levels.Num(); ++ChannelIndex)
		{
			MeterEnvelopeUtils::StepChannel(ChannelLevels, PeakHolds, ChannelIndex, InGetInstantLevel(ChannelIndex), DeltaSeconds, InSettings);
		}
	}

	void FAudioToolkitMeterEnvelopeState::ResetChannels(const int32 InNumChannels)
	{
		MeterEnvelopeUtils::ResetChannels(ChannelLevels, PeakHolds, InNumChannels);
		LastDeliveryTimeSeconds = 0.0;
	}
}
