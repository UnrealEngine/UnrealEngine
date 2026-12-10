// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "HAL/Platform.h"

#define UE_API COOKER_API

class ITargetPlatform;
namespace UE::Cook { struct FPackageData; }

namespace UE::Cook
{

/**
 * The runtime dependencies of packages committed during a cook session; each package's list of dependencies contains
 * only the dependencies that were reported from the CookSavePackage call. These dependencies are also present in the
 * Oplog; this is an in-process cache of those values in the oplog. We have it primarily so that we can access those
 * values before the write to the oplog completes, and secondarily for better performance.
 *
 * Values can be evicted from the cache after the oplog commit reports completion; whether that occurs and how soon it
 * occurs is parameterized by cook configuration settings.
 *
 * Only populated when FCookDirector::RequiredReachability is ERequiredReachability::TargetPlatform and only
 * on the CookCoordinator. Not threadsafe: used only from the scheduler thread.
 */
class FRuntimeDependencyCache
{
public:
	/** Record a package's runtime dependencies for the given platform, replacing any entry already present. */
	void AddEntry(FPackageData* PackageData, const ITargetPlatform* TargetPlatform, TArray<FPackageData*>&& RuntimeDependencies);
	/**
	 * The recorded runtime dependencies of a package on a platform. Null if the entry has not yet been recorded or was
	 * evicted; non-null and empty if the entry has been recorded but had zero dependencies.
	 */
	const TArray<FPackageData*>* FindEntry(FPackageData* PackageData, const ITargetPlatform* TargetPlatform) const;
	/** A PackageData's commit to the oplog has completed. Set flags and possibly drop the cache entry. */
	void OnEntryCommittedToOplog(FPackageData* PackageData, const ITargetPlatform* TargetPlatform);
	/** Cook results are being cleared for the PackageData. Drop the cache entry. */
	UE_API void RemoveEntry(FPackageData* PackageData, const ITargetPlatform* TargetPlatform);
	/** Reset the Cache to empty state; keep configuration parameters. */
	void Clear();
	void RemapTargetPlatforms(const TMap<ITargetPlatform*, ITargetPlatform*>& Remap);
	void OnRemoveSessionPlatform(const ITargetPlatform* TargetPlatform);

	/**
	 * Increment the counter for eviction pauses. Evictions are not allowed until the counter returns to zero
	 * via balanced calls to ReleaseEvictionPause.
	 */
	void AddRefEvictionPause();
	/** Decrement the counter to match a previous call to AddRefEvictionPause. */
	void ReleaseEvictionPause();
	/** -Cook.KeepRuntimeDependencyCache: when set, entries are never evicted. */
	void SetKeepEntries(bool bValue);
	bool IsKeepingEntries() const;

	/** Current number of packages with an entry for any platform. */
	int32 Num() const;
	/** Peak number of packages with an entry for any platform. */
	int32 GetPeakNum() const;
	/** Number of packages that have ever had an entry added (but possibly since evicted). */
	int32 GetNumInserted() const;
	/** Number of packages that have had an entry evicted. */
	int32 GetNumEvicted() const;

private:
	struct FPackagePlatformEntry
	{
		TArray<FPackageData*> Dependencies;
		bool bCommittedToOpLog = false;
	};

	TMap<FPackageData*, TMap<const ITargetPlatform*, FPackagePlatformEntry>> Entries;
	TSet<FPackageData*> PackagesReadyForEviction;
	int32 PeakNum = 0;
	int32 NumInserted = 0;
	int32 NumEvicted = 0;
	int32 EvictionPauseCount = 0;
	bool bKeepEntries = false;
};


///////////////////////////////////////////////////////
// Inline implementations
///////////////////////////////////////////////////////


inline void FRuntimeDependencyCache::SetKeepEntries(bool bValue)
{
	bKeepEntries = bValue;
}

inline bool FRuntimeDependencyCache::IsKeepingEntries() const
{
	return bKeepEntries;
}

inline int32 FRuntimeDependencyCache::Num() const
{
	return Entries.Num();
}

inline int32 FRuntimeDependencyCache::GetPeakNum() const
{
	return PeakNum;
}

inline int32 FRuntimeDependencyCache::GetNumInserted() const
{
	return NumInserted;
}

inline int32 FRuntimeDependencyCache::GetNumEvicted() const
{
	return NumEvicted;
}

} // namespace UE::Cook

#undef UE_API
