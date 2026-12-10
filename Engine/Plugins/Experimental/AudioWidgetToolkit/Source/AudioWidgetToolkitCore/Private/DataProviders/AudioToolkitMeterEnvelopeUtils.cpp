// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataProviders/AudioToolkitMeterEnvelopeUtils.h"

#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Utils/AudioToolkitMeterBallistics.h"

namespace UE::Audio::WidgetToolkit::MeterEnvelopeUtils
{
	float AdvanceDeliveryClock(double& InOutLastDeliveryTimeSeconds, float InFirstStepSeconds)
	{
		const double NowSeconds = FPlatformTime::Seconds();
		const float DeltaSeconds = (InOutLastDeliveryTimeSeconds > 0.0) ? static_cast<float>(NowSeconds - InOutLastDeliveryTimeSeconds) : InFirstStepSeconds;
		InOutLastDeliveryTimeSeconds = NowSeconds;

		return DeltaSeconds;
	}

	void ResetChannels(FAudioToolkitMeterChannelLevels& OutChannelLevels, TArray<FAudioToolkitMeterPeakHold>& OutPeakHolds, int32 InNumChannels)
	{
		OutChannelLevels.Levels.Init(0.0f, InNumChannels);
		OutChannelLevels.Peaks.Init(0.0f, InNumChannels);
		OutPeakHolds.Init(FAudioToolkitMeterPeakHold(), InNumChannels);
	}

	void StepChannel(FAudioToolkitMeterChannelLevels& InOutChannelLevels, TArray<FAudioToolkitMeterPeakHold>& InOutPeakHolds, int32 InChannelIndex, float InInstantLevel, float InDeltaSeconds, const FAudioToolkitMeterEnvelopeSettings& InSettings)
	{
		// Hot signals can exceed unity; the fanned-out level contract is 0..1.
		const float TargetLevel = FMath::Clamp(InInstantLevel, 0.0f, 1.0f);

		float& Level = InOutChannelLevels.Levels[InChannelIndex];
		Level = MeterBallistics::ApplyAttackRelease(Level, TargetLevel, InDeltaSeconds, InSettings.AttackTimeMs, InSettings.ReleaseTimeMs);

		// The peak tracks the level the bar shows, on the same frame delta as the attack/release smoothing.
		InOutChannelLevels.Peaks[InChannelIndex] = InOutPeakHolds[InChannelIndex].Update(Level, InDeltaSeconds, InSettings.PeakHoldTimeMs, InSettings.PeakFallTimeMs);
	}
}
