// Copyright Epic Games, Inc. All Rights Reserved.

#include "PackageTracker.h"

#include "CookOnTheFlyServerInterface.h"
#include "CookPackageData.h"
#include "CookPlatformManager.h"
#include "CookProfiling.h"
#include "Misc/ScopeRWLock.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

namespace UE::Cook
{

void FThreadSafeUnsolicitedPackagesList::AddCookedPackage(const FFilePlatformRequest& PlatformRequest)
{
	FScopeLock S(&SyncObject);
	CookedPackages.Add(PlatformRequest);
}

void FThreadSafeUnsolicitedPackagesList::GetPackagesForPlatformAndRemove(const ITargetPlatform* Platform, TArray<FName>& PackageNames)
{
	FScopeLock _(&SyncObject);

	for (int I = CookedPackages.Num() - 1; I >= 0; --I)
	{
		FFilePlatformRequest& Request = CookedPackages[I];

		if (Request.GetPlatforms().Contains(Platform))
		{
			// remove the platform
			Request.RemovePlatform(Platform);
			PackageNames.Emplace(Request.GetFilename());

			if (Request.GetPlatforms().Num() == 0)
			{
				CookedPackages.RemoveAt(I);
			}
		}
	}
}

void FThreadSafeUnsolicitedPackagesList::Empty()
{
	FScopeLock _(&SyncObject);
	CookedPackages.Empty();
}


FPackageTracker::FPackageTracker(UCookOnTheFlyServer& InCOTFS)
	:COTFS(InCOTFS)
{
}

FPackageTracker::~FPackageTracker()
{
	Unsubscribe();
}

void FPackageTracker::Unsubscribe()
{
	if (bSubscribed)
	{
		bSubscribed = false;
		GUObjectArray.RemoveUObjectDeleteListener(this);
		GUObjectArray.RemoveUObjectCreateListener(this);
	}
}

void FPackageTracker::InitializeTracking(TSet<FName>& OutStartupPackages)
{
	check(!bTrackingInitialized);

	LLM_SCOPE_BYTAG(Cooker);

	FWriteScopeLock ScopeLock(Lock);
	OutStartupPackages.Empty();
	for (TObjectIterator<UPackage> It; It; ++It)
	{
		UPackage* Package = *It;

		if (Package->GetOuter() == nullptr && Package != GetTransientPackage())
		{
			LoadedPackages.Add(Package);
			OutStartupPackages.Add(Package->GetFName());
		}
	}

	NewPackages.Reserve(LoadedPackages.Num());
	for (UPackage* Package : LoadedPackages)
	{
		NewPackages.Add(Package->GetFName(), FInstigator(EInstigator::StartupPackage));
	}

	GUObjectArray.AddUObjectDeleteListener(this);
	GUObjectArray.AddUObjectCreateListener(this);
	bSubscribed = true;

	TArray<TPair<FName, ECookLoadType>> StartupPackageLoadTypes;
	FCookLoadScope::SetCookerStartupComplete(StartupPackageLoadTypes);

	for (TPair<FName, ECookLoadType>& Pair : StartupPackageLoadTypes)
	{
		switch (Pair.Value)
		{
		case ECookLoadType::EditorOnly:
		{
			OutStartupPackages.Remove(Pair.Key);
			FInstigator* Instigator = NewPackages.Find(Pair.Key);
			if (Instigator)
			{
				*Instigator = FInstigator(EInstigator::EditorOnlyLoad);
			}
			break;
		}
		case ECookLoadType::UsedInGame:
		{
			FInstigator* Instigator = NewPackages.Find(Pair.Key);
			if (Instigator)
			{
				*Instigator = FInstigator(EInstigator::StartupPackageCookLoadScope);
			}
			break;
		}
		default:
			break;
		}
	}
	bTrackingInitialized = true;
}

TMap<FName, FInstigator> FPackageTracker::GetNewPackages()
{
	check(bTrackingInitialized);

	FWriteScopeLock ScopeLock(Lock);
	TMap<FName, FInstigator> Result = MoveTemp(NewPackages);
	NewPackages.Reset();
	return Result;
}

void FPackageTracker::NotifyUObjectCreated(const class UObjectBase* Object, int32 Index)
{
	if (Object->GetClass() == UPackage::StaticClass())
	{
		auto Package = const_cast<UPackage*>(static_cast<const UPackage*>(Object));

		if (Package->GetOuter() == nullptr)
		{
			LLM_SCOPE_BYTAG(Cooker);
#if ENABLE_COOK_STATS
			++DetailedCookStats::NumDetectedLoads;
#endif
			FName PackageName = Package->GetFName();
#if UE_WITH_PACKAGE_ACCESS_TRACKING
			PackageAccessTracking_Private::FTrackedData* AccumulatedScopeData =
				PackageAccessTracking_Private::FPackageAccessRefScope::GetCurrentThreadAccumulatedData();
			FName ReferencerName(AccumulatedScopeData ? AccumulatedScopeData->PackageName : NAME_None);
#else
			FName ReferencerName(NAME_None);
#endif
			EInstigator InstigatorType;
			switch (FCookLoadScope::GetCurrentValue())
			{
			case ECookLoadType::EditorOnly:
				InstigatorType = EInstigator::EditorOnlyLoad;
				break;
			case ECookLoadType::UsedInGame:
				InstigatorType = EInstigator::SaveTimeSoftDependency;
				break;
			default:
				InstigatorType = EInstigator::Unsolicited;
				break;
			}
			FInstigator Instigator(InstigatorType, ReferencerName);
			if (InstigatorType == EInstigator::Unsolicited && COTFS.bHiddenDependenciesDebug)
			{
				COTFS.OnDiscoveredPackageDebug(PackageName, Instigator);
			}

			FWriteScopeLock ScopeLock(Lock);
			if (ExpectedNeverLoadPackages.Contains(PackageName))
			{
				UE_LOG(LogCook, Verbose, TEXT("SoftGC PoorPerformance: Reloaded package %s."),
					*WriteToString<256>(PackageName));
			}

			LoadedPackages.Add(Package);
			// We store packages by name rather than by pointer, because they might have their name changed. When
			// external actors are moved out of their external package, we rename the package to <PackageName>_Trash.
			// We want to report a load dependency on the package as it was originally loaded; we don't want to report
			// the renamed packagename if it gets renamed after load.
			NewPackages.Add(PackageName, MoveTemp(Instigator));
		}
	}
}

void FPackageTracker::NotifyUObjectDeleted(const class UObjectBase* Object, int32 Index)
{
	if (Object->GetClass() == UPackage::StaticClass())
	{
		UPackage* Package = const_cast<UPackage*>(static_cast<const UPackage*>(Object));

		FWriteScopeLock ScopeLock(Lock);
		LoadedPackages.Remove(Package);
	}
}

void FPackageTracker::OnUObjectArrayShutdown()
{
	Unsubscribe();
}

void FPackageTracker::RemapTargetPlatforms(const TMap<ITargetPlatform*, ITargetPlatform*>& Remap)
{
	RemapMapKeys(PlatformSpecificNeverCookPackages, Remap);
}

} // namespace UE::Cook
