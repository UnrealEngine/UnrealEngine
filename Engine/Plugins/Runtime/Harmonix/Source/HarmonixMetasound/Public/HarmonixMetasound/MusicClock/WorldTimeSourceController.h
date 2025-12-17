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

	virtual ECalibratedMusicTimebase GetTimebase() const override;

	virtual void Update() override;

	virtual ESourceState GetCurrentSourceState() const override;

	virtual ESourceEvent GetLatestSourceEvent() const override;

	virtual double GetCurrentTime() const override;

	virtual float GetSpeed() const override;

	void Start();

	void Stop();

	void Pause();

	void Continue();

	void Seek(double InSeekTime);

private:

	double GetDeltaTime() const;

	double RunTimeSeconds = 0.0;
	double SeekRequestTime = 0.0;
	ETransportRequest TransportRequest = ETransportRequest::None;
	ESourceEvent LatestSourceEvent = ESourceEvent::None;
	ESourceState CurrentSourceState = ESourceState::Stopped;

	FWeakObjectPtr ContextObj;
};

}
