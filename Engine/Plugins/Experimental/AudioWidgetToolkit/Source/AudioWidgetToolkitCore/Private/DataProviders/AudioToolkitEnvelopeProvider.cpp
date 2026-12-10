// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataProviders/AudioToolkitEnvelopeProvider.h"

#include "Algo/MaxElement.h"
#include "Interfaces/IAudioDataReceiver.h"

namespace UE::Audio::WidgetToolkit
{
	void FAudioToolkitEnvelopeProvider::SetEnvelopeSettings(const FAudioToolkitMeterEnvelopeSettings& InSettings)
	{
		EnvelopeSettings = InSettings;
	}

	void FAudioToolkitEnvelopeProvider::SetChannelMode(const EAudioToolkitEnvelopeChannelMode InChannelMode)
	{
		if (EnvelopeState.SetChannelMode(InChannelMode))
		{
			DeliverLatestData();
		}
	}

	void FAudioToolkitEnvelopeProvider::SetLevels(const TConstArrayView<float> InLevels)
	{
		const bool bIsCombined = EnvelopeState.GetChannelMode() == EAudioToolkitEnvelopeChannelMode::Combined;
		const float* const LoudestLevel = bIsCombined ? Algo::MaxElement(InLevels) : nullptr;

		// The first delivery has no earlier one to measure from, so it steps by 0 and only a zero attack reaches its level at once.
		EnvelopeState.Step(InLevels.Num(), 0.0f, EnvelopeSettings, [InLevels, bIsCombined, LoudestLevel](const int32 InChannelIndex)
		{
			// An empty input reads as silence.
			float InstantLevel = 0.0f;
			if (bIsCombined)
			{
				InstantLevel = LoudestLevel ? *LoudestLevel : 0.0f;
			}
			else if (InLevels.IsValidIndex(InChannelIndex))
			{
				InstantLevel = InLevels[InChannelIndex];
			}

			return InstantLevel;
		});

		DeliverLatestData();
	}

	void FAudioToolkitEnvelopeProvider::Reset()
	{
		EnvelopeState.Reset();
		DeliverLatestData();
	}

	void FAudioToolkitEnvelopeProvider::DeliverLatestData()
	{
		ForEachLiveReceiver([this](IAudioDataReceiver<FAudioToolkitMeterChannelLevels>& InReceiver, const TAudioDataReceiverEntry<FAudioToolkitMeterChannelLevels>& InEntry)
		{
			DeliverToReceiver(InReceiver, InEntry, EnvelopeState.GetChannelLevels());
		});
	}
}
