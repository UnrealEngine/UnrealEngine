// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "TimeSource.h"
#include "TransportContoller.h"
#include "UObject/WeakObjectPtr.h"
#include "HarmonixMidi/MusicTimeRange.h"

#define UE_API HARMONIXMETASOUND_API

namespace Harmonix
{
	
/**
 * A time source driven by UWorld delta time.
 *
 * Provides a simple wall-clock time stream suitable for non-audio-driven
 * use cases. Supports transport control (Start/Stop/Pause/Continue/Seek)
 * and variable speed playback. Time advances by the world's delta time
 * each frame, scaled by the speed multiplier and time dilation.
 */
class FWorldTimeSourceController : public ITimeSource
{
public:

	UE_API FWorldTimeSourceController(UObject* InContextObj);

	UE_API virtual FString GetDisplayName() const override;

	UE_API virtual TOptional<FVector> TryGetAudioSourceLocation() const override;

	UE_API virtual void Update() override;

	UE_API virtual ESourceState GetCurrentSourceState() const override;

	UE_API virtual ESourceEvent GetLatestSourceEvent() const override;

	UE_API virtual double GetCurrentTime() const override;

	UE_API virtual float GetSpeed() const override;

	/** Set the playback speed multiplier. Clamped to [0.01, 10.0]. */
	UE_API void SetSpeed(float InSpeed);

	/** Start playback from the given time in seconds. */
	UE_API void Start(float StartTime = 0.0f);
	UE_API void Stop();
	UE_API void Pause();
	UE_API void Continue();

	// ITimeSource optional transport
	virtual void RequestStart(float StartTime = 0.f) override { Start(StartTime); }
	virtual void RequestStop() override { Stop(); }
	virtual void RequestPause() override { Pause(); }
	virtual void RequestContinue() override { Continue(); }
	virtual void RequestSeek(float TimeInSeconds) override { Seek(TimeInSeconds); }
	virtual void RequestSetSpeed(float InSpeed) override { SetSpeed(InSpeed); }

	/** Seek to an absolute time position in seconds. */
	UE_API void Seek(float InSeekTime);

	// ITimeSource looping: wrap RunTimeSeconds within the region and emit ESourceEvent::Loop.
	UE_API virtual void RequestSetLoop(float StartSeconds, float LengthSeconds) override;
	UE_API virtual void RequestClearLoop() override;
	UE_API virtual TOptional<FTimeRange> GetLoopRange() const override;

protected:

	/**
	 * Seconds of world time elapsed since the last Update. Virtual so a test can drive the transport
	 * with a known delta instead of whatever the world happened to produce.
	 */
	UE_API virtual double GetDeltaTime() const;

private:

	float Speed = 1.0f;
	double RunTimeSeconds = 0.0;
	double SeekRequestTime = 0.0;

	TOptional<FTimeRange> LoopRangeSeconds;
	ETransportRequest TransportRequest = ETransportRequest::None;
	ESourceEvent LatestSourceEvent = ESourceEvent::None;
	ESourceState CurrentSourceState = ESourceState::Stopped;

	FWeakObjectPtr ContextObj;
};

}

#undef UE_API
