// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/Mutex.h"
#include "Async/SharedMutex.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/SharedString.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheKeyFilter.h"
#include "DerivedDataCacheUsageStats.h"
#include "Templates/FunctionFwd.h"

#include <atomic>

namespace UE::DerivedData
{

/** Outcome of verifying of a put against the existing content in the cache. */
enum class ECacheVerifyStatus : uint8
{
	/** Cache contains content matching the put. Resolved as the matching content without storing it. */
	Match,
	/** Cache contains no content for the put. Stored as any other put would be. */
	Missing,
	/** Cache content differs from the put. Stored as an overwrite of that content. */
	Overwrite,
	/** Cache content differs from the put. Resolved as the conflicting content without storing it. */
	Conflict,
};

using FOnCacheVerifyComplete = TUniqueFunction<void (ECacheVerifyStatus Status, const FCbObject& ConflictMeta, TConstArrayView<FValueWithId> ConflictValues)>;

class FCacheVerifier
{
public:
	void Configure(const FCacheKeyFilter& Filter, ECacheVerifyPolicy Policy, FStringView DumpDirectory);
	void GatherStats(FDerivedDataCacheVerificationStats& OutStats) const;

private:
	FCacheKeyFilter KeyFilter;
	FSharedString DumpDirectory;

	TMap<FCacheBucket, FDerivedDataCacheVerificationStat> Stats;
	TSet<FCacheKey> TestedKeys;

	mutable FSharedMutex ConfigMutex;
	mutable FMutex StatsMutex;
	FMutex TestedMutex;

	std::atomic<ECacheVerifyPolicy> Policy = ECacheVerifyPolicy::None; // Write under ConfigMutex

	std::atomic<bool> bHasKeyFilter = false; // Write under ConfigMutex
};

} // UE::DerivedData
