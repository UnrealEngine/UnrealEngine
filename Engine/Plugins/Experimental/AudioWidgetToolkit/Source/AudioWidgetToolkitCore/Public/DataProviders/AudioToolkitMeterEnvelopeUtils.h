// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "DataSources/AudioToolkitMeterChannelLevels.h"
#include "Settings/AudioToolkitMeterEnvelopeSettings.h"
#include "Utils/AudioToolkitMeterPeakHold.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

// Delivery clock, per-channel level smoothing and peak hold shared by the envelope providers.
namespace UE::Audio::WidgetToolkit::MeterEnvelopeUtils
{
	// Seconds since the previous delivery, which it records in InOutLastDeliveryTimeSeconds (0 before the first one).
	// Measured between deliveries, not read from FApp: pure-Slate hosts (UnrealInsights) never update FApp's delta time.
	// The first delivery has nothing to measure from, so its step is InFirstStepSeconds.
	UE_API float AdvanceDeliveryClock(double& InOutLastDeliveryTimeSeconds, float InFirstStepSeconds);

	// Starts InNumChannels channels from silence, with no held peaks.
	UE_API void ResetChannels(FAudioToolkitMeterChannelLevels& OutChannelLevels, TArray<FAudioToolkitMeterPeakHold>& OutPeakHolds, int32 InNumChannels);

	// Eases one channel's level toward InInstantLevel with attack/release and updates its held peak from the eased level.
	UE_API void StepChannel(FAudioToolkitMeterChannelLevels& InOutChannelLevels, TArray<FAudioToolkitMeterPeakHold>& InOutPeakHolds, int32 InChannelIndex, float InInstantLevel, float InDeltaSeconds, const FAudioToolkitMeterEnvelopeSettings& InSettings);
}

#undef UE_API
