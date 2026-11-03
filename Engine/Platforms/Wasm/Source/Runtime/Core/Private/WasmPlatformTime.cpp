// Copyright Epic Games, Inc. All Rights Reserved.

#include "WasmPlatformTime.h"

double FWasmPlatformTime::InitTiming()
{
	// Cycles() and Cycles64() count microseconds
	SecondsPerCycle = 1e-6;
	SecondsPerCycle64 = 1e-6;
	return FWasmPlatformTime::Seconds();
}
