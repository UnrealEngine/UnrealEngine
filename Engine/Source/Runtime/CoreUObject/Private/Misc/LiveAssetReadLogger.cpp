// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/LiveAssetReadLogger.h"

#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "IO/PackageId.h"
#include "Logging/StructuredLog.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeRWLock.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogLiveAssetReadLogger, Log, All);

// Main feature switch. Defaults to disabled so the feature is opt-in via hotfix. When 0, the
// service is fully inert: Initialize() skips the selection roll, OnPackageLoaded() and
// DrainLiveSamples() early-out, and any pending samples are discarded without analytics emit.
// -ForceLiveAssetReadLog bypasses this gate for QA/testing.
static int32 GLiveAssetReadLoggerEnabled = 0;
static FAutoConsoleVariableRef CVarLiveAssetReadLoggerEnabled(
	TEXT("LiveAssetReadLogger.Enabled"),
	GLiveAssetReadLoggerEnabled,
	TEXT("Main feature switch for live asset-read sampling. 0 (default) fully disables the service: "
	     "the selection roll is skipped at Initialize(), in-flight sampling is gated off at request "
	     "time, and any pending samples are discarded at drain time without emitting events. 1 "
	     "enables the service. The -ForceLiveAssetReadLog command-line flag bypasses this gate for "
	     "QA/testing. Intended for live kill-switch control via hotfix."),
	ECVF_Default);

// CVar representing the inverse probability of a client being selected for data collection (ex. 1:50000 chance).
static int32 GLiveAssetReadLoggerDistributionSize = 50000;
static FAutoConsoleVariableRef CVarLiveAssetReadLoggerDistributionSize(
	TEXT("LiveAssetReadLogger.DistributionSize"),
	GLiveAssetReadLoggerDistributionSize,
	TEXT("Inverse probability that a client is selected for live asset-read sampling (1 in N). Default 50000."),
	ECVF_Default);

// CVar used for setting the max number of samples allowed per client.  Default is set low to avoid too many samples when aggregated across all clients
static int32 GLiveAssetReadLoggerSampleSize = 250;
static FAutoConsoleVariableRef CVarLiveAssetReadLoggerSampleSize(
	TEXT("LiveAssetReadLogger.SampleSize"),
	GLiveAssetReadLoggerSampleSize,
	TEXT("Exact number of unique asset reads to capture on a live-sampled client."),
	ECVF_Default);

// CVar representing the estimated number of unique asset reads a client encounters during a game session (Default determined based on playtesting)
static int32 GLiveAssetReadLoggerMaxExpectedReads = 125000;
static FAutoConsoleVariableRef CVarLiveAssetReadLoggerMaxExpectedReads(
	TEXT("LiveAssetReadLogger.MaxExpectedReads"),
	GLiveAssetReadLoggerMaxExpectedReads,
	TEXT("Estimated unique reads per session; used as the population denominator for selection sampling."),
	ECVF_Default);

FLiveAssetReadLogger& FLiveAssetReadLogger::Get()
{
	static FLiveAssetReadLogger Instance;
	return Instance;
}

FLiveAssetReadLogger::FLiveAssetReadLogger()
{
}

FLiveAssetReadLogger::~FLiveAssetReadLogger()
{
	// Last-resort cleanup. Shutdown self-gates on bSamplingActivated and is idempotent,
	// so a double-call (e.g., Obj.cpp::StaticExit() then static dtor at process exit) is fine.
	Shutdown();
}

bool FLiveAssetReadLogger::Initialize()
{
	if (bHooksRegistered)
	{
		return true;
	}

	const bool bForceEnabled = FParse::Param(FCommandLine::Get(), TEXT("ForceLiveAssetReadLog"));
	const bool bIsLiveAssetReadLoggingEnabled = GLiveAssetReadLoggerEnabled != 0;

	if (!bForceEnabled && !bIsLiveAssetReadLoggingEnabled)
	{
		UE_LOGFMT(LogLiveAssetReadLogger, Log,
			"Live asset-read sampling disabled by CVar (LiveAssetReadLogger.Enabled=0). Skipping selection roll.");
		return false;
	}

	// Service is not immediately disabled (either -ForceLiveAssetReadLog is set or
	// LiveAssetReadLogger.Enabled is non-zero). Log the live CVar values so the
	// session config is easy to confirm at runtime, especially after a hotfix-driven
	// retune. Logged before the random selection roll so the DistributionSize value
	// used by the roll is visible.
	UE_LOGFMT(LogLiveAssetReadLogger, Log,
		"Live asset-read sampling CVars: Enabled={Enabled}, DistributionSize={DistributionSize}, SampleSize={SampleSize}, MaxExpectedReads={MaxExpectedReads}",
		GLiveAssetReadLoggerEnabled, GLiveAssetReadLoggerDistributionSize,
		GLiveAssetReadLoggerSampleSize, GLiveAssetReadLoggerMaxExpectedReads);

	// Cache the force state for runtime gating in OnPackageLoaded/DrainLiveSamples,
	// so QA-forced sessions stay live even if a hotfix later flips Enabled back to 0.
	bWasForceEnabled = bForceEnabled;

	const int32 N = FMath::Max(1, GLiveAssetReadLoggerDistributionSize);
	if (!bForceEnabled && FMath::RandRange(1, N) != 1)
	{
		return false;
	}

	StartTime = FPlatformTime::Seconds();
	bIsLiveEnabled.store(true);
	RegisterAssetLoadingHooks();
	bSamplingActivated = true;

	if (bForceEnabled)
	{
		UE_LOGFMT(LogLiveAssetReadLogger, Log,
			"Live asset-read sampling active (forced via -ForceLiveAssetReadLog). SampleSize={SampleSize}, MaxExpectedReads={MaxExpectedReads}",
			GLiveAssetReadLoggerSampleSize, GLiveAssetReadLoggerMaxExpectedReads);
	}
	else
	{
		UE_LOGFMT(LogLiveAssetReadLogger, Log,
			"Live asset-read sampling active (1/{Distribution} roll succeeded). SampleSize={SampleSize}, MaxExpectedReads={MaxExpectedReads}",
			N, GLiveAssetReadLoggerSampleSize, GLiveAssetReadLoggerMaxExpectedReads);
	}
	return true;
}

bool FLiveAssetReadLogger::IsEnabled() const
{
	return bIsLiveEnabled.load();
}

void FLiveAssetReadLogger::OnPackageLoaded(UPackage* Package)
{
	if (Package == nullptr)
	{
		return;
	}

	// Count every completed load on this sampled client, before any gating. The delegate is
	// only registered if Initialize() rolled this client into the pool, so this counter only
	// runs on selected clients - no need to gate it behind the runtime kill switch.
	TotalReadsAttempted.fetch_add(1, std::memory_order_relaxed);

	if (!bIsLiveEnabled.load(std::memory_order_relaxed))
	{
		return;
	}

	// Runtime kill switch. Honored on every completed load so a hotfix-driven Enabled=0
	// stops sampling immediately, not just at next process start. -ForceLiveAssetReadLog bypasses.
	if (!bWasForceEnabled && GLiveAssetReadLoggerEnabled == 0)
	{
		return;
	}

	if (!IsTrackableAssetPath(Package->GetPathName()))
	{
		return;
	}

	const int32 SampleSize = FMath::Max(0, GLiveAssetReadLoggerSampleSize);
	const int64 SelectedSoFar = LiveSelectedCount.load(std::memory_order_relaxed);
	if (SelectedSoFar >= SampleSize)
	{
		return;
	}

	// Read the FPackageId directly from the loader's UPackage state. This is the same
	// identity baked into the IoStore .utoc, so it joins straight against the cooked
	// PackageId metadata table without any recomputation - and the source of truth is
	// the loader, not a parallel re-derivation in this file.
	const FPackageId PackageId = Package->GetPackageId();
	if (!PackageId.IsValid())
	{
		return;
	}
	const uint64 PackageIdValue = PackageId.Value();

	// Dedup against the already-selected set (capped at SampleSize). PackageIds that
	// previously lost the probability roll are NOT in this set, so they get another
	// chance the next time they load. Only items in the collection are remembered.
	{
		FRWScopeLock ReadLock(SelectedPackageIdsLock, SLT_ReadOnly);
		if (SelectedPackageIds.Contains(PackageIdValue))
		{
			return;
		}
	}

	// Adaptive selection probability: uses TotalReadsAttempted as the "session progress"
	// denominator. Probability stays roughly stable across the session and saturates to 1.0
	// near the end if we're behind on selections. Recalibrate MaxExpectedReads against the
	// total-reads-attempted value (the Shutdown summary reports this), NOT the unique count.
	const int32 MaxExpected = FMath::Max(1, GLiveAssetReadLoggerMaxExpectedReads);
	const int64 ReadsAttempted = TotalReadsAttempted.load(std::memory_order_relaxed);
	const int64 RemainingToSelect = static_cast<int64>(SampleSize) - SelectedSoFar;
	const int64 RemainingPopulation = FMath::Max<int64>(
		static_cast<int64>(MaxExpected) - ReadsAttempted + 1,
		RemainingToSelect);
	const float Probability = static_cast<float>(RemainingToSelect) /
		static_cast<float>(RemainingPopulation);

	if (FMath::FRand() >= Probability)
	{
		return;
	}

	const int64 NewSelected = LiveSelectedCount.fetch_add(1, std::memory_order_relaxed) + 1;
	if (NewSelected > SampleSize)
	{
		// Lost the race against another thread crossing the cap; back out.
		LiveSelectedCount.fetch_sub(1, std::memory_order_relaxed);
		return;
	}

	// Commit the PackageId to the dedup set. The earlier read-locked Contains check ruled
	// out duplicates from this thread's view, but another thread could have inserted the
	// same PackageId in the window between - the Add returns the was-already flag so we
	// can detect that race and back out the count we just claimed.
	{
		FRWScopeLock WriteLock(SelectedPackageIdsLock, SLT_Write);
		bool bAlreadyAdded = false;
		SelectedPackageIds.Add(PackageIdValue, &bAlreadyAdded);
		if (bAlreadyAdded)
		{
			LiveSelectedCount.fetch_sub(1, std::memory_order_relaxed);
			return;
		}
	}

	{
		FScopeLock Lock(&PendingLiveSamplesLock);
		PendingLiveSamples.Add(PackageIdValue);
	}

	if (NewSelected >= SampleSize)
	{
		bIsLiveEnabled.store(false, std::memory_order_relaxed);
		UE_LOGFMT(LogLiveAssetReadLogger, Log,
			"Live sampling cap reached ({SampleSize}). Disabling further sampling.",
			SampleSize);
	}
}

void FLiveAssetReadLogger::DrainLiveSamples(TArray<uint64>& OutPackageIds)
{
	OutPackageIds.Reset();

	// Kill switch: drop any pending samples on the floor rather than emitting analytics events.
	// -ForceLiveAssetReadLog bypasses so QA-forced sessions can still observe drain output.
	if (!bWasForceEnabled && GLiveAssetReadLoggerEnabled == 0)
	{
		{
			FScopeLock Lock(&PendingLiveSamplesLock);
			PendingLiveSamples.Empty();
		}
		UnregisterIfDone();
		return;
	}

	// O(1) swap into OutPackageIds. MoveTemp transfers the internal storage and leaves
	// PendingLiveSamples empty, so OnPackageLoaded can resume appending into a fresh
	// buffer immediately - no contention with downstream JSON serialization or
	// analytics emit, which run outside the lock.
	bool bMovedSamples = false;
	{
		FScopeLock Lock(&PendingLiveSamplesLock);
		if (!PendingLiveSamples.IsEmpty())
		{
			OutPackageIds = MoveTemp(PendingLiveSamples);
			bMovedSamples = true;
		}
	}

	if (bMovedSamples)
	{
		UE_LOGFMT(LogLiveAssetReadLogger, Verbose,
			"Drained {Count} live asset-read PackageIds.",
			OutPackageIds.Num());
	}

	UnregisterIfDone();
}

void FLiveAssetReadLogger::UnregisterIfDone()
{
	// Called from DrainLiveSamples (GameThread). Once the sample cap is reached,
	// bIsLiveEnabled flips to false and OnPackageLoaded would just early-out on every
	// subsequent broadcast for the rest of the process. Remove ourselves from the
	// OnPackageLoadCompleted multicast so we stop paying the per-load callback cost.
	// Safe to call here: OnPackageLoadCompleted broadcasts on the GameThread and we're
	// not inside a broadcast, so the Remove won't mutate an in-flight invocation list.
	if (bHooksRegistered && !bIsLiveEnabled.load(std::memory_order_relaxed))
	{
		UnregisterAssetLoadingHooks();
		UE_LOGFMT(LogLiveAssetReadLogger, Log,
			"Live asset-read sampling complete; unregistered OnPackageLoadCompleted hook.");
	}
}

void FLiveAssetReadLogger::Shutdown()
{
	// Gate the summary on bSamplingActivated (not bHooksRegistered) so we still log
	// when DrainLiveSamples already unregistered the hooks earlier this process.
	if (!bSamplingActivated)
	{
		return;
	}

	int32 UndrainedCount = 0;
	{
		FScopeLock Lock(&PendingLiveSamplesLock);
		UndrainedCount = PendingLiveSamples.Num();
	}
	// SelectedPackageIds.Num() now mirrors LiveSelectedCount (only "selected" items
	// are tracked), so we no longer log a separate "unique reads seen" number - the
	// "samples selected" field already conveys it. TotalReadsAttempted remains useful
	// as the calibration target for LiveAssetReadLogger.MaxExpectedReads.
	UE_LOGFMT(LogLiveAssetReadLogger, Log,
		"Live sampling shutdown: {Selected} of {Cap} samples selected ({Undrained} undrained, total reads attempted: {TotalReads}).",
		LiveSelectedCount.load(), GLiveAssetReadLoggerSampleSize, UndrainedCount,
		TotalReadsAttempted.load());

	if (bHooksRegistered)
	{
		UnregisterAssetLoadingHooks();
	}
	bIsLiveEnabled.store(false);
	bSamplingActivated = false;  // makes Shutdown idempotent
}

int64 FLiveAssetReadLogger::GetTotalReadAttempts() const
{
	return TotalReadsAttempted.load();
}

void FLiveAssetReadLogger::RegisterAssetLoadingHooks()
{
	// Same completion-time hook used by FAssetReadLogger. Fires from AsyncLoading2 after
	// each UPackage finishes loading. Drained on the GameThread (broadcasts happen during
	// the per-tick CompletedUPackagesForBroadcast loop). All builds.
	PackageLoadedDelegateHandle = FCoreUObjectDelegates::OnPackageLoadCompleted.AddRaw(
		this, &FLiveAssetReadLogger::OnPackageLoaded);

	bHooksRegistered = true;
}

void FLiveAssetReadLogger::UnregisterAssetLoadingHooks()
{
	if (PackageLoadedDelegateHandle.IsValid())
	{
		FCoreUObjectDelegates::OnPackageLoadCompleted.Remove(PackageLoadedDelegateHandle);
		PackageLoadedDelegateHandle.Reset();
	}

	bHooksRegistered = false;
}

bool FLiveAssetReadLogger::IsTrackableAssetPath(const FString& AssetPath)
{
	if (AssetPath.IsEmpty() ||
		AssetPath == TEXT("None") ||
		AssetPath.StartsWith(TEXT("/Temp/")) ||
		AssetPath.StartsWith(TEXT("/Memory/")) ||
		AssetPath.StartsWith(TEXT("/Script/")) ||
		AssetPath.StartsWith(TEXT("/Engine/Transient")))
	{
		return false;
	}

	return true;
}
