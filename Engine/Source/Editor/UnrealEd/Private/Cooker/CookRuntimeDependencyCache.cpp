// Copyright Epic Games, Inc. All Rights Reserved.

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
	TMap<const ITargetPlatform*, TArray<FPackageData*>>& PlatformEntries = Entries.FindOrAdd(PackageData);
	if (PlatformEntries.IsEmpty())
	{
		++NumInserted;
	}
	PlatformEntries.Add(TargetPlatform, MoveTemp(RuntimeDependencies));

	PeakNum = FMath::Max(PeakNum, Entries.Num());
}

const TArray<FPackageData*>* FRuntimeDependencyCache::FindEntry(FPackageData* PackageData,
	const ITargetPlatform* TargetPlatform) const
{
	const TMap<const ITargetPlatform*, TArray<FPackageData*>>* PlatformEntries = Entries.Find(PackageData);
	return PlatformEntries ? PlatformEntries->Find(TargetPlatform) : nullptr;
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
		RemoveEntry(PackageData, TargetPlatform);
	}
}

void FRuntimeDependencyCache::RemoveEntry(FPackageData* PackageData, const ITargetPlatform* TargetPlatform)
{
	TMap<const ITargetPlatform*, TArray<FPackageData*>>* PlatformEntries = Entries.Find(PackageData);
	if (!PlatformEntries)
	{
		return;
	}
	PlatformEntries->Remove(TargetPlatform);
	if (PlatformEntries->IsEmpty())
	{
		Entries.Remove(PackageData);
		++NumEvicted;
	}
}

void FRuntimeDependencyCache::Clear()
{
	Entries.Empty();
	PeakNum = 0;
	NumInserted = 0;
	NumEvicted = 0;
}

void FRuntimeDependencyCache::RemapTargetPlatforms(const TMap<ITargetPlatform*, ITargetPlatform*>& Remap)
{
	for (TPair<FPackageData*, TMap<const ITargetPlatform*, TArray<FPackageData*>>>& PackagePair : Entries)
	{
		TMap<const ITargetPlatform*, TArray<FPackageData*>> NewMap;
		NewMap.Reserve(PackagePair.Value.Num());
		for (TPair<const ITargetPlatform*, TArray<FPackageData*>>& ExistingPair : PackagePair.Value)
		{
			ITargetPlatform* const* NewKeyPtr = Remap.Find(ExistingPair.Key);
			NewMap.Add(NewKeyPtr ? *NewKeyPtr : ExistingPair.Key, MoveTemp(ExistingPair.Value));
		}
		PackagePair.Value = MoveTemp(NewMap);
	}
}

void FRuntimeDependencyCache::OnRemoveSessionPlatform(const ITargetPlatform* TargetPlatform)
{
	for (TMap<FPackageData*, TMap<const ITargetPlatform*, TArray<FPackageData*>>>::TIterator Iter(Entries); Iter; ++Iter)
	{
		TMap<const ITargetPlatform*, TArray<FPackageData*>>* PlatformEntries = &Iter.Value();
		PlatformEntries->Remove(TargetPlatform);
		if (PlatformEntries->IsEmpty())
		{
			Iter.RemoveCurrent();
			++NumEvicted;
		}
	}
}

} // namespace UE::Cook
