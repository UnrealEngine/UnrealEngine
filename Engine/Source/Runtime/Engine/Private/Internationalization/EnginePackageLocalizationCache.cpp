// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Internationalization/EnginePackageLocalizationCache.h"
#include "HAL/FileManager.h"
#include "Modules/ModuleManager.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeLock.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "UObject/NameTypes.h"

static FAutoConsoleVariable CVarEngineRebuildL10NCacheOnAssetRegistryEvents(
	TEXT("s.EngineRebuildL10NCacheOnAssetRegistryEvents"),
	true,
	TEXT("When true, AssetRegistry asset events will invalidate Localization cache. When disabled, ")
	TEXT("make sure you call FPackageLocalizationManager::Get().InvalidateRootSourcePath after every AppendState or ActiveMountsLoading call."),
	ECVF_Default
);

FEnginePackageLocalizationCache::FEnginePackageLocalizationCache()
	: bIsScanningPath(false)
{
	if (CVarEngineRebuildL10NCacheOnAssetRegistryEvents->GetBool())
	{
		FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
		IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();

		AssetRegistry.OnAssetAdded().AddRaw(this, &FEnginePackageLocalizationCache::HandleAssetAdded);
		AssetRegistry.OnAssetRemoved().AddRaw(this, &FEnginePackageLocalizationCache::HandleAssetRemoved);
		AssetRegistry.OnAssetRenamed().AddRaw(this, &FEnginePackageLocalizationCache::HandleAssetRenamed);
	}
}

FEnginePackageLocalizationCache::~FEnginePackageLocalizationCache()
{
	if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
	{
		AssetRegistry->OnAssetAdded().RemoveAll(this);
		AssetRegistry->OnAssetRemoved().RemoveAll(this);
		AssetRegistry->OnAssetRenamed().RemoveAll(this);
	}
}

void FEnginePackageLocalizationCache::FindLocalizedPackages(const TMap<FString, TArray<FString>>& NewSourceToLocalizedPaths, TMap<FName, TArray<FName>>& InOutSourcePackagesToLocalizedPackages)
{
	if (NewSourceToLocalizedPaths.Num() == 0)
	{
		return;
	}

	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();

	int32 NumElementsPerKeyGuess = NewSourceToLocalizedPaths.CreateConstIterator()->Value.Num();
	int32 SizeGuess = NewSourceToLocalizedPaths.Num() * NumElementsPerKeyGuess;
#if WITH_EDITOR
	TArray<FString> LocalizedPackagePaths;
	LocalizedPackagePaths.Reserve(SizeGuess);
#endif
	TArray<FName> LocalizedPackagePathFNames;
	LocalizedPackagePathFNames.Reserve(SizeGuess);
	for (const TPair<FString, TArray<FString>>& Pair : NewSourceToLocalizedPaths)
	{
		for (const FString& LocalizedRoot : Pair.Value)
		{
#if WITH_EDITOR
			FString LocalizedFilesystemPath;
			if (!FPackageName::TryConvertLongPackageNameToFilename(LocalizedRoot, LocalizedFilesystemPath) || IFileManager::Get().DirectoryExists(*LocalizedFilesystemPath))
			{
				LocalizedPackagePaths.Add(LocalizedRoot);
			}
#endif
			LocalizedPackagePathFNames.Add(*LocalizedRoot);
		}
	}

#if WITH_EDITOR
	// Make sure the asset registry has the data we need
	if (LocalizedPackagePaths.Num() > 0)
	{
		// Set bIsScanningPath to avoid us processing newly added assets from this scan
		TGuardValue<bool> SetIsScanningPath(bIsScanningPath, true);
		AssetRegistry.ScanPathsSynchronous(LocalizedPackagePaths);
	}
#endif // WITH_EDITOR

	TArray<FAssetData> LocalizedAssetDataArray;
	bool bIncludeOnlyOnDiskAssets = !GIsEditor;
	bool bRecursive = true;
	AssetRegistry.GetAssetsByPaths(MoveTemp(LocalizedPackagePathFNames), LocalizedAssetDataArray, bRecursive, bIncludeOnlyOnDiskAssets);

	for (const FAssetData& LocalizedAssetData : LocalizedAssetDataArray)
	{
		const FName SourcePackageName = *FPackageName::GetSourcePackagePath(LocalizedAssetData.PackageName.ToString());

		TArray<FName>& PrioritizedLocalizedPackageNames = InOutSourcePackagesToLocalizedPackages.FindOrAdd(SourcePackageName);
		PrioritizedLocalizedPackageNames.AddUnique(LocalizedAssetData.PackageName);

		UE_LOGF(LogPackageLocalizationCache, Verbose, "Discovered localized package '%ls' for source package '%ls'", *LocalizedAssetData.PackageName.ToString(), *SourcePackageName.ToString());
	}
}

void FEnginePackageLocalizationCache::FindAssetGroupPackages(const FName InAssetGroupName, const FTopLevelAssetPath& InAssetClassName)
{
	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();

	// We use the localized paths to find the source assets for the group since it's much faster to scan those paths than perform a full scan
	TArray<FString> LocalizedRootPaths;
	{
		TArray<FString> RootPaths;
		FPackageName::QueryRootContentPaths(RootPaths);
		for (const FString& RootPath : RootPaths)
		{
			LocalizedRootPaths.Add(RootPath / TEXT("L10N"));
		}
	}

#if WITH_EDITOR
	// Make sure the asset registry has the data we need
	AssetRegistry.ScanPathsSynchronous(LocalizedRootPaths);
#endif // WITH_EDITOR

	// Build the filter to get all localized assets of the given class
	FARFilter Filter;
	Filter.bRecursivePaths = true;
	for (const FString& LocalizedRootPath : LocalizedRootPaths)
	{
		Filter.PackagePaths.Add(*LocalizedRootPath);
	}
	Filter.bIncludeOnlyOnDiskAssets = !GIsEditor;
	Filter.ClassPaths.Add(InAssetClassName);
	Filter.bRecursiveClasses = false;

	TArray<FAssetData> LocalizedAssetsOfClass;
	AssetRegistry.GetAssets(Filter, LocalizedAssetsOfClass);

	for (const FAssetData& LocalizedAssetOfClass : LocalizedAssetsOfClass)
	{
		const FName SourcePackageName = *FPackageName::GetSourcePackagePath(LocalizedAssetOfClass.PackageName.ToString());
		PackageNameToAssetGroup.Add(SourcePackageName, InAssetGroupName);
	}
}

void FEnginePackageLocalizationCache::HandleAssetAdded(const FAssetData& InAssetData)
{
	if (bIsScanningPath)
	{
		// Ignore this, it came from the path we're currently scanning
		return;
	}
	// Only localized packages can be added to a culture cache (see FPackageLocalizationCultureCache::AddPackage), and a
	// package is localized only if its path is. The path is shared by the assets of a folder, so checking it is much cheaper
	// than converting every added package name to a string.
	if (!InAssetData.PackagePath.IsNone() && !FPackageName::IsLocalizedPackage(FNameBuilder(InAssetData.PackagePath).ToView()))
	{
		return;
	}
	FNameBuilder PackageName(InAssetData.PackageName);

	UE::TScopeLock Lock(LocalizedCachesCS);

	for (auto& CultureCachePair : AllCultureCaches)
	{
		if (CultureCachePair.Value->AddPackage(PackageName))
		{
			UE_LOGF(LogPackageLocalizationCache, VeryVerbose, "Added package '%ls' to culture cache '%ls'", PackageName.ToString(), *CultureCachePair.Key);
			bPackageNameToAssetGroupDirty = true;
		}
	}
}

void FEnginePackageLocalizationCache::HandleAssetRemoved(const FAssetData& InAssetData)
{
	FNameBuilder PackageName(InAssetData.PackageName);

	UE::TScopeLock Lock(LocalizedCachesCS);

	for (auto& CultureCachePair : AllCultureCaches)
	{
		if (CultureCachePair.Value->RemovePackage(PackageName))
		{
			UE_LOGF(LogPackageLocalizationCache, VeryVerbose, "Removed package '%ls' from culture cache '%ls'", PackageName.ToString(), *CultureCachePair.Key);
			bPackageNameToAssetGroupDirty = true;
		}
	}
}

void FEnginePackageLocalizationCache::HandleAssetRenamed(const FAssetData& InAssetData, const FString& InOldObjectPath)
{
	// Old package name has to be infered from the object name string.
	const FStringView OldPackageName = FPackageName::ObjectPathToPackageName(FStringView(InOldObjectPath));
	FNameBuilder NewPackageName(InAssetData.PackageName);

	UE::TScopeLock Lock(LocalizedCachesCS);

	for (auto& CultureCachePair : AllCultureCaches)
	{
		if (CultureCachePair.Value->RemovePackage(OldPackageName))
		{
			UE_LOGF(LogPackageLocalizationCache, VeryVerbose, "Removed package '%.*ls' from culture cache '%ls'", OldPackageName.Len(), OldPackageName.GetData(), *CultureCachePair.Key);
			bPackageNameToAssetGroupDirty = true;
		}
		if (CultureCachePair.Value->AddPackage(NewPackageName))
		{
			UE_LOGF(LogPackageLocalizationCache, VeryVerbose, "Added package '%.*ls' to culture cache '%ls'", NewPackageName.Len(), NewPackageName.GetData(), *CultureCachePair.Key);
			bPackageNameToAssetGroupDirty = true;
		}
	}
}
