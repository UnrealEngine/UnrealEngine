// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cooker/CookRuntimeDependencyCache.h"

#include "Cooker/CookPackageData.h"
#include "Interfaces/ITargetPlatform.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"

namespace UE::Cook
{

void FRuntimeDependencyCache::AddEntry(FPackageData* PackageData, const ITargetPlatform* TargetPlatform,
	TArray<FPackageData*>&& RuntimeDependencies)
{
	if (!PackageData)
	{
		return;
	}
	check(TargetPlatform);
	TMap<const ITargetPlatform*, FPackagePlatformEntry>& PlatformEntries = Entries.FindOrAdd(PackageData);
	if (PlatformEntries.IsEmpty())
	{
		++NumInserted;
	}
	FPackagePlatformEntry PlatformEntry;
	PlatformEntry.Dependencies = MoveTemp(RuntimeDependencies);
	PlatformEntries.Add(TargetPlatform, MoveTemp(PlatformEntry));

	PeakNum = FMath::Max(PeakNum, Entries.Num());
}

const TArray<FPackageData*>* FRuntimeDependencyCache::FindEntry(FPackageData* PackageData,
	const ITargetPlatform* TargetPlatform) const
{
	const TMap<const ITargetPlatform*, FPackagePlatformEntry>* PlatformEntries = Entries.Find(PackageData);
	if (!PlatformEntries)
	{
		return nullptr;
	}
	const FPackagePlatformEntry* PlatformEntry = PlatformEntries->Find(TargetPlatform);
	if (!PlatformEntry)
	{
		return nullptr;
	}
	return &PlatformEntry->Dependencies;
}

void FRuntimeDependencyCache::OnEntryCommittedToOplog(FPackageData* PackageData, const ITargetPlatform* TargetPlatform)
{
	if (!PackageData)
	{
		return;
	}
	FPackagePlatformData& PlatformData = PackageData->FindOrAddPlatformData(TargetPlatform);
	// Set the flag before evicting so that we never have an instant where the cooked package is seen as not present
	// in both cache and oplog.
	PlatformData.SetIsAsyncCommitComplete(true);

	if (!bKeepEntries)
	{
		if (EvictionPauseCount == 0)
		{
			RemoveEntry(PackageData, TargetPlatform);
		}
		else
		{
			TMap<const ITargetPlatform*, FPackagePlatformEntry>* PlatformEntries = Entries.Find(PackageData);
			if (PlatformEntries)
			{
				FPackagePlatformEntry* PlatformEntry = PlatformEntries->Find(TargetPlatform);
				if (PlatformEntry)
				{
					PlatformEntry->bCommittedToOpLog = true;
					PackagesReadyForEviction.Add(PackageData);
				}
			}
		}
	}
}

void FRuntimeDependencyCache::RemoveEntry(FPackageData* PackageData, const ITargetPlatform* TargetPlatform)
{
	TMap<const ITargetPlatform*, FPackagePlatformEntry>* PlatformEntries = Entries.Find(PackageData);
	if (!PlatformEntries)
	{
		return;
	}
	PlatformEntries->Remove(TargetPlatform);
	if (PlatformEntries->IsEmpty())
	{
		Entries.Remove(PackageData);
		PackagesReadyForEviction.Remove(PackageData);
		++NumEvicted;
	}
}

void FRuntimeDependencyCache::Clear()
{
	Entries.Empty();
	PackagesReadyForEviction.Empty();
	PeakNum = 0;
	NumInserted = 0;
	NumEvicted = 0;
}

void FRuntimeDependencyCache::RemapTargetPlatforms(const TMap<ITargetPlatform*, ITargetPlatform*>& Remap)
{
	for (TPair<FPackageData*, TMap<const ITargetPlatform*, FPackagePlatformEntry>>& PackagePair : Entries)
	{
		TMap<const ITargetPlatform*, FPackagePlatformEntry> NewMap;
		NewMap.Reserve(PackagePair.Value.Num());
		for (TPair<const ITargetPlatform*, FPackagePlatformEntry>& ExistingPair : PackagePair.Value)
		{
			ITargetPlatform* const* NewKeyPtr = Remap.Find(ExistingPair.Key);
			NewMap.Add(NewKeyPtr ? *NewKeyPtr : ExistingPair.Key, MoveTemp(ExistingPair.Value));
		}
		PackagePair.Value = MoveTemp(NewMap);
	}
}

void FRuntimeDependencyCache::OnRemoveSessionPlatform(const ITargetPlatform* TargetPlatform)
{
	for (TMap<FPackageData*, TMap<const ITargetPlatform*, FPackagePlatformEntry>>::TIterator Iter(Entries); Iter; ++Iter)
	{
		TMap<const ITargetPlatform*, FPackagePlatformEntry>* PlatformEntries = &Iter.Value();
		PlatformEntries->Remove(TargetPlatform);
		if (PlatformEntries->IsEmpty())
		{
			FPackageData* PackageData = Iter.Key();
			PackagesReadyForEviction.Remove(PackageData);
			Iter.RemoveCurrent();
			++NumEvicted;
		}
	}
}

void FRuntimeDependencyCache::AddRefEvictionPause()
{
	++EvictionPauseCount;
}

void FRuntimeDependencyCache::ReleaseEvictionPause()
{
	check(EvictionPauseCount >= 1);
	--EvictionPauseCount;
	if (EvictionPauseCount == 0)
	{
		for (FPackageData* PackageData : PackagesReadyForEviction)
		{
			TMap<const ITargetPlatform*, FPackagePlatformEntry>* PlatformEntries = Entries.Find(PackageData);
			if (PlatformEntries)
			{
				for (TMap<const ITargetPlatform*, FPackagePlatformEntry>::TIterator Iter(*PlatformEntries);
					Iter; ++Iter)
				{
					if (Iter->Value.bCommittedToOpLog)
					{
						Iter.RemoveCurrent();
					}
				}
				if (PlatformEntries->IsEmpty())
				{
					Entries.Remove(PackageData);
					++NumEvicted;
				}
			}
		}
		PackagesReadyForEviction.Empty();
	}
}

} // namespace UE::Cook
