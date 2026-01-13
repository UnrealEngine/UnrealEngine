// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "TimeSource.h"
#include "TransportContoller.h"
#include "UObject/WeakObjectPtr.h"

namespace Harmonix
{
class FWorldTimeSourceController : public ITimeSource
{
public:

	FWorldTimeSourceController(UObject* InContextObj);

	virtual FString GetDisplayName() const override;

	virtual TOptional<FVector> TryGetAudioSourceLocation() const override;

	virtual ECalibratedMusicTimebase GetTimebase() const override;

	virtual void Update() override;

	virtual ESourceState GetCurrentSourceState() const override;

	virtual ESourceEvent GetLatestSourceEvent() const override;

	virtual double GetCurrentTime() const override;

	virtual float GetSpeed() const override;

	void SetSpeed(float InSpeed);

	void Start(float StartTime = 0.0f);

	void Stop();

	void Pause();

	void Continue();

	void Seek(float InSeekTime);

private:

	double GetDeltaTime() const;

	float Speed = 1.0f;
	double RunTimeSeconds = 0.0;
	double SeekRequestTime = 0.0;
	ETransportRequest TransportRequest = ETransportRequest::None;
	ESourceEvent LatestSourceEvent = ESourceEvent::None;
	ESourceState CurrentSourceState = ESourceState::Stopped;

	FWeakObjectPtr ContextObj;
};

}
