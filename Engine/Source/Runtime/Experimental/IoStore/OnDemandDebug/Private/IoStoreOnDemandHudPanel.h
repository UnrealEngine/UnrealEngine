// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Delegates/IDelegateInstance.h"
#include "IO/IoStoreOnDemand.h"
#include "Templates/UniquePtr.h"

class UCanvas;
class APlayerController;

#if !UE_BUILD_SHIPPING
namespace UE
{
class FPersistentCVarSettings;
}
#endif // !UE_BUILD_SHIPPING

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

	/** This frame's data rate values produced by UpdateThroughputHistory: live readings for the numeric label plus the derived scale and scroll phase for the graph. */
	struct FThroughputReadout
	{
		/** Newest live throughput sample, KiB/s. Shown in the numeric label. */
		uint32 CurrentThroughputKiBps = 0;

		/** Current rate limit cap, KiB/s. Shown in the numeric label. A non-positive value means uncapped. */
		int32 CurrentCapKiBps = 0;

		/** Retained-history peak rounded up to a "nice" Y-axis maximum. */
		uint32 NicePeak = 0;

		/** Slot capacity the graph is laid out for (iax.HudDataRateSampleCount). */
		int32 MaxSamples = 0;
	};

	/** Samples the HTTP throughput, advances the history by the sample-marker delta (buckets elapsed since the last poll), and returns this frame's readout. */
	FThroughputReadout UpdateThroughputHistory();

	FDelegateHandle DebugDrawDelegateHandle;

#if !UE_BUILD_SHIPPING
	/** Persists the hud's customization cvars across sessions and provides the iax.HudResetToDefault command. */
	TUniquePtr<UE::FPersistentCVarSettings> HudSettings;
#endif // !UE_BUILD_SHIPPING

	/**
	 * Stabilized throughput samples, newest first. One entry is pushed per sample bucket reported by the marker delta,
	 * so the graph scrolls in lockstep with the HTTP loop clock (idle buckets read back as zero). The buffer is capped
	 * at iax.HudDataRateSampleCount; when full, the oldest sample is dropped off the back.
	 */
	TArray<uint32> ThroughputHistory;

	/** HTTP rate limit cap recorded for each entry in ThroughputHistory, kept in lockstep. A non-positive value means uncapped. */
	TArray<int32> RateLimitHistory;

	/** Sample marker read at the previous poll. The delta against the current marker is how many buckets to push. */
	uint32 LastRecvSampleMarker = 0;

	/** False until the first poll seeds LastRecvSampleMarker, so the pre-existing backlog is not treated as a catch-up burst. */
	bool bHasThroughputBaseline = false;

	/** Tracks a stable width for the panel that may be a bit wider than the panel strictly needs so we avoid frequent and distracting resizing. */
	float StableBoxWidth = 0.0f;
};

} // namespace UE::IoStore
