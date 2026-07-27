// Copyright Epic Games, Inc. All Rights Reserved.

#include "E2E/MTFWaitHeartbeat.h"

#include "ModularTestLog.h"

FMTFWaitHeartbeat::FMTFWaitHeartbeat(FStringView InWaitLabel, double InCapSeconds, double NowSeconds)
	: WaitLabel(InWaitLabel)
	, CapSeconds(InCapSeconds)
	, StartSeconds(NowSeconds)
	, NextEmitSeconds(NowSeconds + FirstEmitSeconds)
	, bEnabled(InCapSeconds <= 0.0 || InCapSeconds >= MinInstrumentedCapSeconds)
{
}

bool FMTFWaitHeartbeat::Tick(double NowSeconds)
{
	if (!bEnabled || NowSeconds < NextEmitSeconds)
	{
		return false;
	}

	const double ElapsedSeconds = NowSeconds - StartSeconds;

	if (CapSeconds > 0.0)
	{
		UE_LOGF(LogModularTest, Display, "[MTFWait] '%ls' waiting %.0fs/%.0fs", *WaitLabel, ElapsedSeconds, CapSeconds);
	}
	else
	{
		UE_LOGF(LogModularTest, Display, "[MTFWait] '%ls' waiting %.0fs (no timeout)", *WaitLabel, ElapsedSeconds);
	}

	NextEmitSeconds = NowSeconds + RepeatSeconds;

	return true;
}
