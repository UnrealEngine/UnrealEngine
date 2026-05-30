// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Set.h"
#include "HAL/CriticalSection.h"

#include <atomic>

class UPackage;

/**
 * Live Asset Read Logger - production telemetry path for asset read sampling.
 *
 * Performs a 1-in-DistributionSize selection roll on Initialize(). Selected clients
 * subscribe to FCoreUObjectDelegates::OnPackageLoadCompleted (the same completion-time
 * hook used by FAssetReadLogger; broadcast in all builds). Each unique completed
 * package load is deduped by FPackageId - read directly from UPackage::GetPackageId()
 * so the hash matches the IoStore .utoc chunk identity without any recomputation -
 * and run through an adaptive selection probability
 * (RemainingToSelect / RemainingPopulation) sized for MaxExpectedReads, up to
 * SampleSize total samples per process.
 *
 * Samples are drained at the local player's EndPlay via DrainLiveSamples(). The drained
 * PackageIds are emitted by the game module as a single analytics event per session
 * (with a JSON-array attribute). Sampling continues until the per-session SampleSize
 * cap is reached.
 *
 * Designed to compile and operate in shipping builds.
 *
 * Command line:
 *   -ForceLiveAssetReadLog   Bypass the Enabled kill switch and the random selection roll;
 *                            force-enable on this client. Intended for testing/QA.
 *
 * CVars (registered unconditionally):
 *   LiveAssetReadLogger.Enabled           -- Main feature switch; 0 (default) disables, 1 enables.
 *                                            Honored at Initialize() AND on every request/drain,
 *                                            so a hotfix-flipped Enabled=0 stops in-flight sampling.
 *   LiveAssetReadLogger.DistributionSize  -- inverse client-selection probability (1-in-N)
 *   LiveAssetReadLogger.SampleSize        -- per-client unique sample cap
 *   LiveAssetReadLogger.MaxExpectedReads  -- denominator for adaptive selection probability
 */
class FLiveAssetReadLogger
{
public:
	COREUOBJECT_API static FLiveAssetReadLogger& Get();

	/** Rolls 1-in-DistributionSize; on success, registers hooks. Returns true if active. */
	COREUOBJECT_API bool Initialize();

	/** True only while the selection roll succeeded and the cap hasn't been reached. */
	COREUOBJECT_API bool IsEnabled() const;

	/** Unregisters hooks and emits a summary log. Safe to call multiple times. */
	COREUOBJECT_API void Shutdown();

	COREUOBJECT_API int64 GetTotalReadAttempts() const;

	/**
	 * Move-empties the buffered FPackageId values into OutPackageIds. Designed to be
	 * called from the local player's EndPlay; sampling continues until SampleSize is reached.
	 *
	 * The critical section that holds PendingLiveSamplesLock is O(1) - MoveTemp swaps
	 * the array's internal storage in a few pointer writes and leaves the source empty,
	 * so OnPackageLoaded can resume adding into a fresh buffer immediately while the
	 * caller processes OutPackageIds outside the lock. Effectively a double-buffer.
	 *
	 * Safe to call from any thread.
	 */
	COREUOBJECT_API void DrainLiveSamples(TArray<uint64>& OutPackageIds);

private:
	FLiveAssetReadLogger();
	~FLiveAssetReadLogger();

	FLiveAssetReadLogger(const FLiveAssetReadLogger&) = delete;
	FLiveAssetReadLogger& operator=(const FLiveAssetReadLogger&) = delete;

	void RegisterAssetLoadingHooks();
	void UnregisterAssetLoadingHooks();

	/** Called from DrainLiveSamples to remove hooks once the sample cap has been hit,
	 *  so OnPackageLoaded stops being invoked for the rest of the process. */
	void UnregisterIfDone();

	/** Fires from AsyncLoading2 after a UPackage finishes loading. Drained on the GameThread. */
	void OnPackageLoaded(UPackage* Package);

	/** Filters out /Temp/, /Memory/, /Script/, transient packages, "None", empty strings. */
	static bool IsTrackableAssetPath(const FString& AssetPath);

private:
	std::atomic<bool> bIsLiveEnabled{false};
	std::atomic<int64> LiveSelectedCount{0};
	std::atomic<int64> TotalReadsAttempted{0};

	// Tracks whether the OnPackageLoadCompleted hook is currently registered. May be
	// cleared either by DrainLiveSamples (once the sample cap is reached, so we stop
	// paying per-load callback cost) or by Shutdown (at process exit). All transitions
	// happen on the GameThread.
	bool bHooksRegistered = false;

	// "This client activated sampling this process" flag. Set true in Initialize()
	// once the selection roll succeeded, cleared in Shutdown() to make Shutdown
	// idempotent. Used by Shutdown() to gate the summary log, since bHooksRegistered
	// may already have been flipped to false by a mid-session unregister-at-drain.
	bool bSamplingActivated = false;

	// Captured from FParse::Param(-ForceLiveAssetReadLog) at Initialize(). Allows
	// OnPackageLoaded()/DrainLiveSamples() to bypass the LiveAssetReadLogger.Enabled
	// kill switch for QA-forced sessions. Written once at Initialize(), read from any thread.
	bool bWasForceEnabled = false;

	double StartTime = 0.0;

	// Deduplicates by FPackageId among items already chosen for the drain. Mirrors the
	// contents of PendingLiveSamples and is capped at SampleSize - PackageIds that
	// lost the probability roll are NOT remembered, so they can re-roll on later loads.
	TSet<uint64> SelectedPackageIds;
	mutable FRWLock SelectedPackageIdsLock;

	// Buffered FPackageId values awaiting the next drain. Capped at SampleSize entries -
	// the adaptive selection in OnPackageLoaded only Adds() after winning the probability roll.
	TArray<uint64> PendingLiveSamples;
	mutable FCriticalSection PendingLiveSamplesLock;

	FDelegateHandle PackageLoadedDelegateHandle;
};
