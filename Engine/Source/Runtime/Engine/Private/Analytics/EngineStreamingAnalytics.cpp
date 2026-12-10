// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
EngineStreamingAnalytics.cpp: slot storage, cvars and math for the streaming quality stats.
=============================================================================*/

#include "Analytics/EngineStreamingAnalytics.h"

#include <atomic>

#include "CoreGlobals.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CoreMisc.h"
#include "Streaming/RenderAssetStreamingStats.h"
#include "Streaming/RenderAssetStreamingDelegates.h"

namespace UE::Analytics::Streaming
{
	constexpr int32 GNumStreamingQualitySlots = static_cast<int32>(EStreamingQualitySlot::Num);

	// -----------------------------------------------------------------------------------------------------------
	// Tuning cvars
	// -----------------------------------------------------------------------------------------------------------

	/**
	 * Module owned, not refcounted: CVarStreamingAnalyticsEnabled is the authority so hotfixes can gate sampling.
	 */
	static FDelegateHandle GStreamingAnalyticsHookHandle;

	static void OnStreamingAnalyticsEnabledChanged(IConsoleVariable* Var)
	{
		check(IsInGameThread());

		if (Var->GetInt() != 0)
		{
			RegisterStreamingQualityStatsHook();
		}
		else
		{
			UnregisterStreamingQualityStatsHook();
		}
	}

	/**
	 * Note: The callback method here is essential for supporting a hotfix path to control sampling and the delegate registration.
	 */
	static TAutoConsoleVariable<int32> CVarStreamingAnalyticsEnabled(
		TEXT("Analytics.Streaming.Enabled"),
		0,
		TEXT("Streaming quality tracking, readable via GetStreamingQualityStats(EStreamingQualitySlot):\n")
		TEXT("  0 = off (default; enable only while measuring)\n")
		TEXT("  1 = on - the streamer's existing per-asset stats pass folds the residency tally each update\n")
		TEXT("      cycle, and the time brackets accrue against it.\n")
		TEXT("This is the single gate for the sampler: at 0 nothing is published and no time is accrued.\n")
		TEXT("Observational only - this changes nothing about what gets streamed."),
		FConsoleVariableDelegate::CreateStatic(&OnStreamingAnalyticsEnabledChanged),
		ECVF_Default);

	static TAutoConsoleVariable<float> CVarStreamingAnalyticsStableThreshold(
		TEXT("Analytics.Streaming.StableThreshold"),
		0.05f,
		TEXT("Wanting ratio (NumWanting/NumTracked) at or below which streaming is considered \"stable\".\n")
		TEXT("Used to latch time-to-stable / converged in the session-accumulated quality signals."),
		ECVF_Default);

	static TAutoConsoleVariable<float> CVarStreamingAnalyticsBadThreshold(
		TEXT("Analytics.Streaming.BadThreshold"),
		0.05f,
		TEXT("Wanting ratio above which streaming is considered \"bad\" (lagging too far behind demand).\n")
		TEXT("Time spent above this threshold accrues into the session time-in-bad accumulators."),
		ECVF_Default);

	static TAutoConsoleVariable<int32> CVarStreamingAnalyticsStableMinTracked(
		TEXT("Analytics.Streaming.StableMinTracked"),
		2000,
		TEXT("Working-set floor for time-to-stable/converged. While the producer manages fewer than this many\n")
		TEXT("assets, stability is not judged (the recovery clock is held), so an early graze against a nearly\n")
		TEXT("empty scene can't be mistaken for reaching quality."),
		ECVF_Default);

	static TAutoConsoleVariable<int32> CVarStreamingAnalyticsStaticMeshStableMinTracked(
		TEXT("Analytics.Streaming.StaticMesh.StableMinTracked"),
		200,
		TEXT("Working-set floor for the static mesh slot; mesh working sets are far smaller than texture ones."),
		ECVF_Default);

	static TAutoConsoleVariable<int32> CVarStreamingAnalyticsSkeletalMeshStableMinTracked(
		TEXT("Analytics.Streaming.SkeletalMesh.StableMinTracked"),
		200,
		TEXT("Working-set floor for the skeletal mesh slot; mesh working sets are far smaller than texture ones."),
		ECVF_Default);

	static TAutoConsoleVariable<float> CVarStreamingAnalyticsStableHoldSeconds(
		TEXT("Analytics.Streaming.StableHoldSeconds"),
		2.0f,
		TEXT("The wanting ratio must stay at/below the stable threshold continuously for this many seconds before\n")
		TEXT("a stabilization is confirmed (latches converged, records the recovery duration). Rejects grazes."),
		ECVF_Default);

	// -------------------------------------------------------------------------------------------------------
	// Storage
	// -------------------------------------------------------------------------------------------------------
	
	namespace
	{
		/**
		 * Timing state for the slot.
		 */
		struct FStreamingQualityTimings
		{
			double LastSampleSeconds = -1.0;	// previous fold
			double UnstableSinceSeconds = -1.0;	// start of the current bad stretch
			double StableEnteredSeconds = -1.0; // first touch of the stable band this attempt
			double WeightedSatisfaction = 0.0;	// numerator of Metrics.AvgSatisfaction
		};

		/**
		 * All producer state for one slot.
		 */
		struct FSlotWorkingQualityStats
		{
			FStreamingQualityStats Published;

			FStreamingQualityTimings Timings;

			std::atomic<bool> bResetRequested = false;
		};
	}

	/**
	 * Access to the storage (GSlots) is not guaranteed to be thread safe. Access this only through game thread.
	 */
	static FSlotWorkingQualityStats GSlots[GNumStreamingQualitySlots];

	static FORCEINLINE bool IsValidSlot(EStreamingQualitySlot Slot)
	{
		int32 SlotIndex = static_cast<int32>(Slot);

		return SlotIndex < GNumStreamingQualitySlots && SlotIndex >= 0;
	}

	// -------------------------------------------------------------------------------------------------------
	// Bucketing
	// -------------------------------------------------------------------------------------------------------

	/**
	* Bucket index for a value against an edge set (upper bounds); returns [0, NumEdges].
	*/
	template <typename EdgeType, int32 NumEdges>
	static int32 BucketIndexForValue(float Value, const EdgeType (&Edges)[NumEdges])
	{
		for (int32 i = 0; i < NumEdges; ++i)
		{
			if (Value < static_cast<float>(Edges[i]))
			{
				return i;
			}
		}

		return NumEdges;
	}

	/**
	 * Adds DeltaSeconds to the bucket holding this tier's wanting ratio.
	 */
	static void AccumulateTierTime(double (&Buckets)[FStreamingQualityMetrics::NumHistBuckets], float TierWantingRatio, double DeltaSeconds)
	{
		const float RatioPercent = TierWantingRatio * 100.f; // band edges are in percent
		Buckets[BucketIndexForValue(RatioPercent, FStreamingQualityMetrics::WantingRatioBandEdgesPercent)] += DeltaSeconds;
	}

	// -------------------------------------------------------------------------------------------------------
	// Private API
	// -------------------------------------------------------------------------------------------------------

	/**
	 * Accrues satisfaction (1 - WantingRatio) weighted by how long it held, so the mean is per second, not per sample.
	 */
	static void AccumulateAvgSatisfaction(FStreamingQualityTimings& Clock, FStreamingQualityMetrics& Metrics, float WantingRatio, double DeltaSeconds)
	{
		Clock.WeightedSatisfaction += static_cast<double>(1.f - WantingRatio) * DeltaSeconds;
		Metrics.TotalTimeSec += DeltaSeconds;
	}

	/**
	 * Accrues time spent above the "bad" wanting threshold.
	 */
	static void AccumulateTimeInBad(double& TimeInBadSec, float WantingRatio, double DeltaSeconds, float BadThreshold)
	{
		if (WantingRatio > BadThreshold)
		{
			TimeInBadSec += DeltaSeconds;
		}
	}

	/**
	 * Confirms a stabilization and records how long it took to reach.
	 * Two guards stop a nearly empty scene counting as stable: nothing is judged below StableMinTracked assets, and the wanting ratio must hold under 
	 * the threshold for StableHoldSeconds before it counts.
	 * 
	 * Re-entrant - a session can stabilize more than once.
	 */
	static void UpdateTimeToStable(FStreamingQualityTimings& Clock, FStreamingQualityMetrics& Metrics, float WantingRatio, double NowSeconds, int32 NumTracked,
	                               const FStreamingQualitySamplerConfig& Config)
	{
		if (NumTracked < Config.StableMinTracked)
		{
			// Reset stable, as there was too little in flight to judge quality.
			Clock.UnstableSinceSeconds = NowSeconds;
			Clock.StableEnteredSeconds = -1.0;
			Metrics.bConverged = false;
			return;
		}

		if (WantingRatio <= Config.StableThreshold)
		{
			if (Clock.StableEnteredSeconds < 0.0)
			{
				// First sample of the band this attempt
				Clock.StableEnteredSeconds = NowSeconds;
			}
			if (!Metrics.bConverged && (NowSeconds - Clock.StableEnteredSeconds) >= static_cast<double>(Config.StableHoldSeconds))
			{
				// Confirmed: held under the threshold long enough to count as real quality.
				Metrics.bConverged = true;
				const double Duration = Clock.StableEnteredSeconds - Clock.UnstableSinceSeconds;
				Metrics.TimeToStableSec = Duration;
				++Metrics.StabilizationCount;
				Metrics.AvgTimeToStabilizationSec += (Duration - Metrics.AvgTimeToStabilizationSec) / static_cast<double>(Metrics.StabilizationCount);
				++Metrics.NumStabilizationsByDuration[BucketIndexForValue(static_cast<float>(Duration), FStreamingQualityMetrics::StabilizationDurationBandEdgesSec)];
			}
		}
		else
		{
			// Reset stable, as the stable threshold was invalidated.
			Clock.StableEnteredSeconds = -1.0;
			if (Metrics.bConverged)
			{
				Metrics.bConverged = false;
				Clock.UnstableSinceSeconds = NowSeconds; // start timing the next recovery
			}
		}
	}

	/**
	 * Folds the current tally into the session metrics, weighted by the time since the last fold.
	 * No-op until NumTracked > 0.
	 */
	static void AdvanceMetrics(FStreamingQualityStats& Stats, FStreamingQualityTimings& Clock, double NowSeconds,
	                           const FStreamingQualitySamplerConfig& Config)
	{
		const FStreamingResidencyStats& R = Stats.LastResidencySample;
		const double Dt = NowSeconds - Clock.LastSampleSeconds;

		if (R.NumTracked <= 0)
		{
			Clock.LastSampleSeconds = NowSeconds;
			Clock.UnstableSinceSeconds = NowSeconds;
			Clock.StableEnteredSeconds = -1.0;

			return;
		}

		// The same measure at three tiers: how much of the working set is below wanted, one mip short, two mips short.
		const float InvTracked = 1.f / static_cast<float>(R.NumTracked);
		const float WantingRatio = static_cast<float>(FMath::Max(0, R.NumTracked - R.NumAtWanted)) * InvTracked;	// >= ratio of 1 mip short
		const float Within1Ratio = static_cast<float>(FMath::Max(0, R.NumTracked - R.NumWithin1)) * InvTracked;	// >= ratio of 2 mips short
		const float Within2Ratio = static_cast<float>(FMath::Max(0, R.NumTracked - R.NumWithin2)) * InvTracked;	// >= ratio of 3 mips short

		// First sample: establish the epoch (and the first unstable stretch), no delta to fold yet.
		if (Clock.LastSampleSeconds < 0.0)
		{
			Clock.LastSampleSeconds = NowSeconds;
			Clock.UnstableSinceSeconds = NowSeconds;
			return;
		}

		Clock.LastSampleSeconds = NowSeconds;
		if (Dt <= 0.0)
		{
			return;
		}

		FStreamingQualityMetrics& Metrics = Stats.Metrics;

		AccumulateAvgSatisfaction(Clock, Metrics, WantingRatio, Dt);
		AccumulateTimeInBad(Metrics.TimeInBadSec, WantingRatio, Dt, Config.BadThreshold);
		AccumulateTimeInBad(Metrics.TimeInBadWithin1MipSec, Within1Ratio, Dt, Config.BadThreshold);
		AccumulateTimeInBad(Metrics.TimeInBadWithin2MipSec, Within2Ratio, Dt, Config.BadThreshold);
		UpdateTimeToStable(Clock, Metrics, WantingRatio, NowSeconds, R.NumTracked, Config);

		AccumulateTierTime(Metrics.TimeInWantingSec, WantingRatio, Dt);
		AccumulateTierTime(Metrics.TimeInWithin1Sec, Within1Ratio, Dt);
		AccumulateTierTime(Metrics.TimeInWithin2Sec, Within2Ratio, Dt);

		Metrics.AvgSatisfaction = Metrics.TotalTimeSec > 0.0 ? Clock.WeightedSatisfaction / Metrics.TotalTimeSec : 1.0;
	}

	/**
	 * Game thread, once per streaming update cycle (issued from UpdateResourceStreaming as per OnRenderAssetStreamingStatsGathered registration).
	 * Maps the render asset streamer's residency tallies onto each slot, the same way for every slot.
	 */
	static void OnRenderAssetStreamingStatsGathered(const FRenderAssetStreamingStats& Stats)
	{
		const auto ToResidency = [](const FRenderAssetStreamingStats::FResidencyTally& Tally)
		{
			FStreamingResidencyStats Residency;
			Residency.NumTracked = Tally.NumWanted;
			Residency.NumAtWanted = Tally.NumAtWanted;
			Residency.NumWithin1 = Tally.NumWithinOne;
			Residency.NumWithin2 = Tally.NumWithinTwo;
			return Residency;
		};

		PublishStreamingQualityTally(EStreamingQualitySlot::RenderTextureAssets, ToResidency(Stats.TextureResidency));
		PublishStreamingQualityTally(EStreamingQualitySlot::RenderStaticMeshAssets, ToResidency(Stats.StaticMeshResidency));
		PublishStreamingQualityTally(EStreamingQualitySlot::RenderSkeletalMeshAssets, ToResidency(Stats.SkeletalMeshResidency));
	}

	// -----------------------------------------------------------------------------------------------------------
	// Public API
	// -----------------------------------------------------------------------------------------------------------

	FStreamingQualitySamplerConfig FStreamingQualitySamplerConfig::Get()
	{
		return Get(EStreamingQualitySlot::RenderTextureAssets);
	}

	FStreamingQualitySamplerConfig FStreamingQualitySamplerConfig::Get(EStreamingQualitySlot Slot)
	{
		FStreamingQualitySamplerConfig Config;
		Config.bEnabled = CVarStreamingAnalyticsEnabled.GetValueOnAnyThread() != 0;
		Config.StableThreshold = CVarStreamingAnalyticsStableThreshold.GetValueOnAnyThread();
		Config.BadThreshold = CVarStreamingAnalyticsBadThreshold.GetValueOnAnyThread();
		switch (Slot)
		{
		case EStreamingQualitySlot::RenderStaticMeshAssets:
			Config.StableMinTracked = CVarStreamingAnalyticsStaticMeshStableMinTracked.GetValueOnAnyThread();
			break;
		case EStreamingQualitySlot::RenderSkeletalMeshAssets:
			Config.StableMinTracked = CVarStreamingAnalyticsSkeletalMeshStableMinTracked.GetValueOnAnyThread();
			break;
		default:
			Config.StableMinTracked = CVarStreamingAnalyticsStableMinTracked.GetValueOnAnyThread();
			break;
		}
		Config.StableHoldSeconds = CVarStreamingAnalyticsStableHoldSeconds.GetValueOnAnyThread();

		return Config;
	}
	void PublishStreamingQualityTally(EStreamingQualitySlot Slot, const FStreamingResidencyStats& Residency)
	{
		// GSlots has no synchronization - see the storage note above.
		check(IsInGameThread());

		if (!ensure(IsValidSlot(Slot)))
		{
			return;
		}

		FSlotWorkingQualityStats& Working = GSlots[static_cast<int32>(Slot)];
		FStreamingQualityStats& Stats = Working.Published;

		// Claim any pending reset before the enable check, so one requested while disabled still lands.
		if (Working.bResetRequested.exchange(false, std::memory_order_relaxed))
		{
			// The residency sample deliberately survives - it self-refreshes on the next publish.
			Stats.Metrics = FStreamingQualityMetrics();
			Working.Timings = FStreamingQualityTimings();
		}

		// One read of the enable cvar, reused by the config snapshot below.
		const FStreamingQualitySamplerConfig Config = FStreamingQualitySamplerConfig::Get(Slot);
		if (!Config.bEnabled)
		{
			return;
		}

		Stats.LastResidencySample = Residency;

		AdvanceMetrics(Stats, Working.Timings, FPlatformTime::Seconds(), Config);
	}

	FStreamingQualityStats GetStreamingQualityStats(EStreamingQualitySlot Slot)
	{
		// GSlots has no synchronization - see the storage note above.
		check(IsInGameThread());

		return IsValidSlot(Slot) ? GSlots[static_cast<int32>(Slot)].Published : FStreamingQualityStats();
	}

	void ResetStreamingQualityStats(EStreamingQualitySlot Slot)
	{
		if (IsValidSlot(Slot))
		{
			// Relaxed: this flag orders nothing else - the payload snapshot is advisory.
			GSlots[static_cast<int32>(Slot)].bResetRequested.store(true, std::memory_order_relaxed);
		}
	}

	void ResetAllStreamingQualityStats()
	{
		for (int32 SlotIndex = 0; SlotIndex < GNumStreamingQualitySlots; ++SlotIndex)
		{
			ResetStreamingQualityStats(static_cast<EStreamingQualitySlot>(SlotIndex));
		}
	}

	void RegisterStreamingQualityStatsHook()
	{
		check(IsInGameThread());

		// No render asset streaming manager on a dedicated server; avoid a no-op binding (refer to FStreamingManagerCollection::AddOrRemoveTextureStreamingManagerIfNeeded)
		if (IsRunningDedicatedServer())
		{
			return;
		}

		if (!GStreamingAnalyticsHookHandle.IsValid())
		{
			GStreamingAnalyticsHookHandle = FRenderAssetStreamingDelegates::OnStreamingStatsGathered.AddStatic(&OnRenderAssetStreamingStatsGathered);
		}
	}

	void UnregisterStreamingQualityStatsHook()
	{
		check(IsInGameThread());

		if (GStreamingAnalyticsHookHandle.IsValid())
		{
			FRenderAssetStreamingDelegates::OnStreamingStatsGathered.Remove(GStreamingAnalyticsHookHandle);
			GStreamingAnalyticsHookHandle.Reset();

			ResetAllStreamingQualityStats();
		}
	}
} // namespace UE::Analytics::Streaming
