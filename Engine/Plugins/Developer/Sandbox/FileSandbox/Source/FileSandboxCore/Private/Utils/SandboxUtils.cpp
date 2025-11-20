// Copyright Epic Games, Inc. All Rights Reserved.

#include "SandboxUtils.h"

#include "HAL/FileManager.h"
#include "Modules/ModuleManager.h"
#include "UObject/Linker.h"
#include "UObject/LinkerLoad.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "Utils/PackageSandboxUtils.h"

#if UE_SANDBOX_WITH_DIRECTORY_WATCHER
#include "DirectoryWatcherModule.h"
#include "IDirectoryWatcher.h"
#endif

namespace UE::FileSandboxCore
{
void ReplayChanges(TConstArrayView<FString> DeletedFiles, TConstArrayView<FString> ModifiedFiles, TConstArrayView<FString> AddedFiles)
{
	// Causes any open editors to refresh
	TArray<FName> PackagesPendingHotReload;
	for (const FString& Modified : ModifiedFiles)
	{
		FString PackageName;
		if (FPackageName::TryConvertFilenameToLongPackageName(Modified, PackageName))
		{
			PackagesPendingHotReload.Add(FName(*PackageName));
		}
	}
	HotReloadPackages(PackagesPendingHotReload);

	// This closes any open editors and removes the files from the content browser
	TArray<FName> PackagesPendingPurge;
	IFileManager& FileManager = IFileManager::Get();
	for (const FString& Deleted : DeletedFiles)
	{
		FString PackageName;
		if (FPackageName::TryConvertFilenameToLongPackageName(Deleted, PackageName))
		{
			PackagesPendingPurge.Add(FName(*PackageName));
			FileManager.Delete(*Deleted);
		}
	}
	PurgePackages(PackagesPendingPurge);

	// This is needed to make added files show up in the content browser
#if UE_SANDBOX_WITH_DIRECTORY_WATCHER
	TArray<FFileChangeData> FileChanges;
	Algo::Transform(AddedFiles, FileChanges, [](const FString& File){ return FFileChangeData(File, FFileChangeData::FCA_Added); });
	if (FDirectoryWatcherModule* DirectoryWatcherModule = GetDirectoryWatcherModuleIfLoaded())
	{
		DirectoryWatcherModule->RegisterExternalChanges(FileChanges);
	}
#endif

	SynchronizeAssetRegistry();
}
	
void SynchronizeAssetRegistry()
{
#if UE_SANDBOX_WITH_DIRECTORY_WATCHER
	IDirectoryWatcher* DirectoryWatcher = GetDirectoryWatcherIfLoaded();
	if (!DirectoryWatcher)
	{
		return;
	}

	DirectoryWatcher->Tick(0.0f);
#endif // WITH_EDITOR
}

void FlushPackageLoading(const FString& InPackageName, bool bForceBulkDataLoad)
{
	UPackage* ExistingPackage = FindPackage(nullptr, *InPackageName);
	if (ExistingPackage)
	{
		if (!ExistingPackage->IsFullyLoaded())
		{
			FlushAsyncLoading();
			ExistingPackage->FullyLoad();
		}

		if (bForceBulkDataLoad)
		{
			ResetLoaders(ExistingPackage);
		}
		else if (ExistingPackage->GetLinker())
		{
			ExistingPackage->GetLinker()->Detach();
		}
	}
}

bool FlushPackageFile(const FString& InFilename, FName* OutPackageName, bool bForceLoad)
{
	FString PackageName;
	if (FPackageName::TryConvertFilenameToLongPackageName(InFilename, PackageName))
	{
		FlushPackageLoading(PackageName, bForceLoad);
		if (OutPackageName)
		{
			*OutPackageName = *PackageName;
		}
		return true;
	}
	return false;
}

#if UE_SANDBOX_WITH_DIRECTORY_WATCHER
FDirectoryWatcherModule& GetDirectoryWatcherModule()
{
	static const FName DirectoryWatcherModuleName = TEXT("DirectoryWatcher");
	return FModuleManager::LoadModuleChecked<FDirectoryWatcherModule>(DirectoryWatcherModuleName);
}
#endif

#if UE_SANDBOX_WITH_DIRECTORY_WATCHER
FDirectoryWatcherModule* GetDirectoryWatcherModuleIfLoaded()
{
	static const FName DirectoryWatcherModuleName = TEXT("DirectoryWatcher");
	if (FModuleManager::Get().IsModuleLoaded(DirectoryWatcherModuleName))
	{
		return &FModuleManager::GetModuleChecked<FDirectoryWatcherModule>(DirectoryWatcherModuleName);
	}
	return nullptr;
}
#endif

#if UE_SANDBOX_WITH_DIRECTORY_WATCHER
IDirectoryWatcher* GetDirectoryWatcher()
{
	FDirectoryWatcherModule& DirectoryWatcherModule = GetDirectoryWatcherModule();
	return DirectoryWatcherModule.Get();
}
#endif

#if UE_SANDBOX_WITH_DIRECTORY_WATCHER
IDirectoryWatcher* GetDirectoryWatcherIfLoaded()
{
	if (FDirectoryWatcherModule* DirectoryWatcherModule = GetDirectoryWatcherModuleIfLoaded())
	{
		return DirectoryWatcherModule->Get();
	}
	return nullptr;
}
#endif
}
