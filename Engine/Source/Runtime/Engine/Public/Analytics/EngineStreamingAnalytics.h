// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Delegates/IDelegateInstance.h"

namespace UE::Analytics::Streaming
{
	/**
	 * One stat slot per producing subsystem.
	 *
	 * Note: Storage grows with this enum; keep Num as the last.
	 */
	enum class EStreamingQualitySlot : uint8
	{
		RenderTextureAssets = 0, // streaming textures, from FRenderAssetStreamingManager
		RenderStaticMeshAssets,		// LOD-streamed static meshes, from FRenderAssetStreamingManager
		RenderSkeletalMeshAssets,	// LOD-streamed skeletal meshes, from FRenderAssetStreamingManager
		Num
	};

	/**
	 * How many assets are at, or close to, the detail level the producer currently wants for them. Residency is measured at the individual assets
	 * wanting level.
	 *
	 * Counts are cumulative: NumAtWanted <= NumWithin1 <= NumWithin2 <= NumTracked.
	 */
	struct FStreamingResidencyStats
	{
		int32 NumTracked = 0;	// assets the producer is asking for (wanted level > 0) - the denominator
		int32 NumAtWanted = 0;	// resident level >= wanted        (at the wanted detail)
		int32 NumWithin1 = 0;	// resident level >= wanted - 1    (one level short)
		int32 NumWithin2 = 0;	// resident level >= wanted - 2    (two levels short)

		/**
		 * Get the wanting ratio for the stats.
		 * @return The ratio of wanted assets to total tracked. 0 if no assets are tracked.
		 */
		float GetWantingRatio() const
		{
			return NumTracked > 0 ? (static_cast<float>(FMath::Max(0, NumTracked - NumAtWanted)) / static_cast<float>(NumTracked))  : 0.0f;
		}
	};

	/**
	 * Session-accumulated streaming quality metrics, folded from the residency tally at each sampling of the streaming system.
	 */
	struct FStreamingQualityMetrics
	{
		double AvgSatisfaction = 1.0;			// time-weighted mean of (1 - wantingRatio) over the session (0-1); start at satisfied - assume fully streamed 0th case
		double TimeInBadSec = 0.0;				// seconds spent with wantingRatio above the "bad" threshold (Analytics.Streaming.BadThreshold)
		double TimeInBadWithin1MipSec = 0.0;	// seconds where the fraction MORE than 1 mip short exceeded the bad threshold; nested inside TimeInBadSec
		double TimeInBadWithin2MipSec = 0.0;	// seconds where the fraction MORE than 2 mip short exceeded the bad threshold; nested inside TimeInBadWithin1MipSec
		double TotalTimeSec = 0.0;				// total accrued seconds (denominator: bad ratio = TimeInBadSec / TotalTimeSec)
		double TimeToStableSec = -1.0;			// duration of the most recent CONFIRMED stabilization (-1 until the first); re-measured on each re-entry
		bool bConverged = true;					// whether wantingRatio is currently in a confirmed stable stretch (re-entrant); ; start at converged - assume fully streamed 0th case
		double AvgTimeToStabilizationSec = 0.0;	// average duration time to stabilization in seconds.
		int32 StabilizationCount = 0;			// number of stabilizations in session. 

		static constexpr int32 NumHistBuckets = 6;

		/**
		 * Wanting-ratio bands, in percent, for the TimeIn* histograms.
		 *
		 *  W0=[0,1%) W1=[1,5%) W2=[5,10%) W3=[10,20%) W4=[20,60%) W5=[60,100%]
		 */
		static constexpr int32 WantingRatioBandEdgesPercent[NumHistBuckets - 1] = {1, 5, 10, 20, 60};

		/**
		 * Histograms of time, bucketed by the wanting ratio at each level.
		 * Histogram bucket edges are WantingRatioBandEdgesPercent.
		 * Each array sums to TotalTimeSec, independent of the sampling cadence.
		 */
		double TimeInWantingSec[NumHistBuckets] = {}; // fraction below the wanted level
		double TimeInWithin1Sec[NumHistBuckets] = {}; // fraction more than one level below
		double TimeInWithin2Sec[NumHistBuckets] = {}; // fraction more than two levels below

		/**
		 * Recovery-duration band upper edges in SECONDS, for NumStabilizationsByDuration.
		 *
		 * T0=[0,1s) T1=[1,3s) T2=[3,8s) T3=[8,20s) T4=[20,60s) T5=[60s,inf)
		 */
		static constexpr int32 StabilizationDurationBandEdgesSec[NumHistBuckets - 1] = {1, 3, 8, 20, 60};

		/**
		 * Histogram describing the number of occurrences of each stabilization duration, bucketed by the duration to reach stable.
		 * Histogram bucket edges are StabilizationDurationBandEdgesSec.
		 * Array sums to the total number of stabilizations in the given session.
		 */
		int32 NumStabilizationsByDuration[NumHistBuckets] = {};
	};

	/**
	 * The full published payload for one slot.
	 *
	 * The full streaming quality metrics are present, as well as the latest residency sample.
	 */
	struct FStreamingQualityStats
	{
		FStreamingResidencyStats LastResidencySample;
		FStreamingQualityMetrics Metrics;
	};

	/**
	 * Tuning policy for the sampler.
	 */
	struct FStreamingQualitySamplerConfig
	{
		bool bEnabled = false;			// Analytics.Streaming.Enabled != 0 - the single gate for the whole sampler
		float StableThreshold = 0.05f;	// Analytics.Streaming.StableThreshold
		float BadThreshold = 0.05f;		// Analytics.Streaming.BadThreshold
		int32 StableMinTracked = 2000;	// Analytics.Streaming[.StaticMesh|.SkeletalMesh].StableMinTracked, per slot
		float StableHoldSeconds = 2.0f; // Analytics.Streaming.StableHoldSeconds

		/**
		 * Snapshot the current policy. Any thread.
		 */
		static ENGINE_API FStreamingQualitySamplerConfig Get();

		/**
		 * Snapshot the current policy for a slot. Any thread.
		 */
		static ENGINE_API FStreamingQualitySamplerConfig Get(EStreamingQualitySlot Slot);
	};

	/**
	 * Publishes the tally the producer accumulated this pass, folds it into the session metrics, and consumes any pending reset.
	 * Call once per producer update cycle, on game thread.
	 *
	 * Note: No-op while Analytics.Streaming.Enabled is 0, apart from consuming a pending reset.
	 * 
	 * @param Slot - The slot to publish the new residency stats to.
	 * @param Residency - The new residency stats.
	 */
	ENGINE_API void PublishStreamingQualityTally(EStreamingQualitySlot Slot, const FStreamingResidencyStats& Residency);

	/**
	 * Gets the streaming quality stats associated with the requested streaming quality slot.
	 * 
	 * @param Slot - the slot to request.
	 * @return The quality stats associated with the requested slot.
	 */
	ENGINE_API FStreamingQualityStats GetStreamingQualityStats(EStreamingQualitySlot Slot);

	/**
	 * Flags a slot for reset; metrics and histograms zero at its next fold. 
	 *
	 * Residency is left alone.
	 */
	ENGINE_API void ResetStreamingQualityStats(EStreamingQualitySlot Slot);

	/**
	 * Flags every slot for reset; see ResetStreamingQualityStats.
	 */
	ENGINE_API void ResetAllStreamingQualityStats();

	/**
	 * Binds the residency fold to FRenderAssetStreamingDelegates::OnStreamingStatsGathered. Call from the game thread.
	 * Registering does not itself enable sampling; Analytics.Streaming.Enabled still gates the sampler.
	 * Idempotent - the binding is module owned, so repeat calls cannot double bind.
	 */
	ENGINE_API void RegisterStreamingQualityStatsHook();

	/**
	 * Unregisters the RegisterStreamingQualityStatsHook (idempotent). Call from the game thread.
	 * Unregistration will signal the underlying stats to reset upon sampling restart.
	 */
	ENGINE_API void UnregisterStreamingQualityStatsHook();
} // namespace UE::Analytics::Streaming
