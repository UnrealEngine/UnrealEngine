// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AudioMixerEngineSubsystem.h"
#include "LoudnessMonitor.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "LoudnessMonitorSubsystem.generated.h"

class USoundSubmix;

/**
 * ULoudnessMonitorSubsystem
 * Game-thread entry point to an audio device's output loudness monitor. Callers decide when measurement segments
 * begin, checkpoint and end. While au.LoudnessMonitor.Enabled is 0 every call is a no-op returning an empty result: no monitor is
 * created, and one created while it was on measures nothing.
 */
UCLASS(MinimalAPI)
class ULoudnessMonitorSubsystem : public UAudioMixerEngineSubsystem
{
	GENERATED_BODY()

public:

	/** True if the device can measure loudness and the au.LoudnessMonitor.Enabled killswitch allows it. */
	AUDIOMIXER_API bool IsMeasurementAvailable() const;

	/** Open a segment, creating the device's monitor on first use. Returns INDEX_NONE if measurement is unavailable or too many segments are open. */
	AUDIOMIXER_API Audio::FLoudnessSegmentId BeginSegment(const Audio::FLoudnessSegmentSettings& InSettings = {});

	/** Summary of everything measured since the segment began. The segment stays open. */
	AUDIOMIXER_API TOptional<Audio::FLoudnessSummary> CheckpointSegment(Audio::FLoudnessSegmentId InSegmentId);

	/** Final summary of the segment, which is then closed. */
	AUDIOMIXER_API TOptional<Audio::FLoudnessSummary> EndSegment(Audio::FLoudnessSegmentId InSegmentId);

	/** Linear gain the user applied to the whole mix, compensated out of the segment's measurements. Zero excludes time from measurement. */
	AUDIOMIXER_API void SetSegmentUserGain(Audio::FLoudnessSegmentId InSegmentId, float InLinearGain);

	/** Measure this submix's output instead of the final device output, e.g. to leave voice chat out. Null measures the final output. */
	AUDIOMIXER_API void SetMeasuredSubmix(USoundSubmix* InSubmix);

	/** True while a submix set with SetMeasuredSubmix is measured rather than the final output. */
	AUDIOMIXER_API bool IsMeasuringSubmix() const;

	AUDIOMIXER_API FDelegateHandle AddLiveReadingListener(Audio::FOnLoudnessLiveReading::FDelegate&& InDelegate);
	AUDIOMIXER_API void RemoveLiveReadingListener(FDelegateHandle InHandle);
	AUDIOMIXER_API TOptional<Audio::FLoudnessLiveReading> GetLiveReading();

private:
	Audio::FLoudnessMonitor* GetMonitor();
	const Audio::FLoudnessMonitor* GetMonitor() const;
	Audio::FLoudnessMonitor* GetOrCreateMonitor();
	void ApplyMeasuredSubmix();

	UPROPERTY(Transient)
	TObjectPtr<USoundSubmix> MeasuredSubmix;

	// Where the tap is actually registered, which can lag MeasuredSubmix while measurement is disabled. Kept alive so it can still be unregistered.
	UPROPERTY(Transient)
	TObjectPtr<USoundSubmix> RegisteredSubmix;
	uint32 RegisteredSubmixMonitorId = 0;
};
