// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Debug/DebugDrawerHandle.h"
#include "Delegates/IDelegateInstance.h"
#include "IO/IoStoreOnDemand.h"
#include "Tasks/Task.h"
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

struct FCacheBarSection;

class FIoStoreOnDemandHudPanel
{
public:
	FIoStoreOnDemandHudPanel();
	~FIoStoreOnDemandHudPanel();

private:
	/**
	 * Draws the HUD into the supplied debug canvas. Registered with UDebugDrawService, so it is invoked during the
	 * viewport draw, when the debug canvas is valid.
	 * @param Canvas			The debug canvas to render the HUD on.
	 * @param PlayerController	The current owning controller, may be null if the current view does not have one (editor viewport for example)
	 */
	void OnDraw(UCanvas* Canvas, APlayerController* PlayerController);

	

	/** This frame's data rate values produced by UpdateThroughputHistory: live readings for the numeric label plus the derived scale and scroll phase for the graph. */
	struct FThroughputReadout
	{
		/** Newest live throughput sample, KiB/s. Shown in the numeric label. */
		uint32 CurrentThroughputKiBps = 0;

		/** Current rate limit cap, KiB/s. Shown in the numeric label. A non-positive value means uncapped. */
		int32 CurrentCapKiBps = 0;

		/** Throughput over the time the http client had requests in flight, KiB/s. Shown in the numeric label. */
		uint32 AverageThroughputKiBps = 0;

		/** Fastest single active period the hud has seen, KiB/s. Shown in the numeric label. */
		uint32 PeakThroughputKiBps = 0;

		/** Retained-history peak rounded up to a "nice" Y-axis maximum. */
		uint32 NicePeak = 0;

		/** Slot capacity the graph is laid out for (iax.HudDataRateSampleCount). */
		int32 MaxSamples = 0;
	};

	/** Samples the HTTP throughput, advances the history by the sample-marker delta (buckets elapsed since the last poll), and returns this frame's readout. */
	FThroughputReadout UpdateThroughputHistory();

	/**
	 * Returns the last finished sample of the cache usage with its layout. A new sample starts on a background task once
	 * iax.HudCacheLayoutInterval has passed, as it walks every referenced chunk and takes too long for the game thread.
	 */
	const FOnDemandCacheUsage& UpdateCacheLayout();

	/** Adds a section for each cache in the latest UpdateCacheLayout sample that has something in memory or on disk. */
	void GatherCacheBarSections(TArray<FCacheBarSection>& OutSections);

	/** Draws the iax.ShowCacheBars strip of cache bars across the bottom of the screen. */
	void DrawCacheBarStrip(UCanvas* Canvas, APlayerController* PlayerController);

	FDebugDrawerHandle DebugDrawDelegateHandle;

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

	/** Split view: KiB of the IAS / IAD requests that completed in each entry's second, kept in lockstep with ThroughputHistory. */
	TArray<uint32> IasCompletedHistory;
	TArray<uint32> IadCompletedHistory;

	/** IAS / IAD HTTP downloaded byte totals read at the previous push. */
	uint64 LastIasBytes = 0;
	uint64 LastIadBytes = 0;

	/** Streaming "in bad" state of each entry in ThroughputHistory (0 good, 1 bad, 2 more than 2 mips short), kept in lockstep. */
	TArray<uint8> BadHistory;

	/** Streaming time-in-bad totals (all slots summed, and the Within2Mip part) read at the previous push. */
	double LastTimeInBad = 0.0;
	double LastTimeInBad2Mip = 0.0;

	/** Sample marker read at the previous poll. The delta against the current marker is how many buckets to push. */
	uint32 LastRecvSampleMarker = 0;

	/** Active period count read at the previous poll. The http client only keeps the most recent period, so a change means a new one completed. */
	uint32 LastActivePeriodCount = 0;

	/** Fastest active period seen so far, KiB/s. */
	uint32 PeakActiveThroughputKiBps = 0;

	/** False until the first poll seeds LastRecvSampleMarker, so the pre-existing backlog is not treated as a catch-up burst. */
	bool bHasThroughputBaseline = false;

	/** Last cache usage sampled by UpdateCacheLayout. */
	FOnDemandCacheUsage CacheLayoutUsage;

	/** The cache usage sample in flight, if any. Only one runs at a time. */
	UE::Tasks::TTask<FOnDemandCacheUsage> CacheLayoutTask;

	/** Platform seconds when the last UpdateCacheLayout sample started, negative before the first one. */
	double LastCacheLayoutSampleSeconds = -1.0;

	/** The IAS memory cache gauge is highlighted until this time, after a sample shows that more bytes were dropped. */
	double StreamingDropHighlightEndSeconds = 0.0;

	/** Tracks a stable width for the panel that may be a bit wider than the panel strictly needs so we avoid frequent and distracting resizing. */
	float StableBoxWidth = 0.0f;

	/** Holds the state of the HUDs fading over time. */
	struct FFade
	{
		float	VisibilityScale = 0.0f;
		float	HoverScale = 1.0f;
		double	LastDrawTimeSeconds = 0.0;

		bool IsVisible() const;

		void Reset();

		float Update(bool bWantsVisible, float TargetHoverScale);
	} Fade;

	/** Fades the iax.ShowCacheBars strip, apart from the main hud. */
	FFade CacheBarStripFade;
};

} // namespace UE::IoStore
