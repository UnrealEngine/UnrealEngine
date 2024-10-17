// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/RingBuffer.h"
#include "Containers/UnrealString.h"

class UCookOnTheFlyServer;

namespace UE::Cook
{

class FSoftGCHistory
{
public:
	void AddDurationMeasurement(float DurationSeconds);
	bool IsTriggeringWithinBudget(UCookOnTheFlyServer& COTFS, double CurrentTimeSeconds, FString* OutDiagnostics);

private:
	TRingBuffer<float> DurationHistory;
	int MaxHistoryLength = 5;
	float AverageDurationSeconds = 0.f;
};

}

