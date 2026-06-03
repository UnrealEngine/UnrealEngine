// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Delegates/IDelegateInstance.h"
#include "IO/IoStoreOnDemand.h"

class UCanvas;
class APlayerController;

namespace UE::IoStore
{

class FIoStoreOnDemandHudPanel
{
public:
	FIoStoreOnDemandHudPanel();
	~FIoStoreOnDemandHudPanel();

private:
	/** Draws the HUD into the supplied debug canvas. Shared by every registered debug draw callback. */
	void OnDraw(UCanvas* Canvas);

	/** UDebugDrawService callback. Invoked during the viewport draw, when the debug canvas is valid. */
	void OnDebugDraw(UCanvas* Canvas, APlayerController* PlayerController);

	FDelegateHandle DebugDrawDelegateHandle;

	FOnDemandHttpStats HttpStats;
	uint32 ThroughputSamples[FOnDemandHttpStats::SAMPLE_COUNT] = {};
	uint32 PreviousThroughputSamples[FOnDemandHttpStats::SAMPLE_COUNT] = {};
	int32 RateLimitSamples[FOnDemandHttpStats::SAMPLE_COUNT] = {};
	uint32 PeakThroughputKiBps = 0;
	double LastThroughputPollTime = 0.0;
};

} // namespace UE::IoStore
