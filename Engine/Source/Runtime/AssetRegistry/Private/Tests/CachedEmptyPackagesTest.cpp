// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "AssetRegistry/IAssetRegistry.h"
#include "AssetRegistry/Tests/AssetRegistryTestHelpers.h"
#include "CachedEmptyPackagesTestAsset.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Templates/UniquePtr.h"
#include "UObject/Object.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace UE::AssetRegistry::Tests
{

// The folder name matches the test name, so a leftover package is easy to trace back here
const FString TestFolderName = TEXT("Test_System_AssetRegistry_CachedEmptyPackages");

const FString GameContentRoot = TEXT("/Game/");

// Stands in for a plugin root. It is not a real plugin, and nothing is ever loaded from it
const FString PluginFolderName = TEXT("CachedEmptyPackagesPlugin");
const FString PluginContentRoot = FAssetRegistryTestHelper::MakeRootPath(FAssetRegistryTestHelper::MakeTokenizedName(PluginFolderName));
const FString PluginContentFolder = PluginContentRoot + TestFolderName;

// CachedEmptyPackages lists the packages the editor emptied but has not saved. The disk pass skips every package
// in it, and therefore hides whole packages rather than single assets
BEGIN_DEFINE_SPEC(FCachedEmptyPackagesSpec, "System.AssetRegistry.CachedEmptyPackages",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	IAssetRegistry* AssetRegistry = nullptr;
	TUniquePtr<FAssetRegistryTestHelper> Helper;

	/** The test folder under /Game/, created by BeforeEach. It stays the empty string when that failed. */
	FString GameTestFolder;

	UPackage* CreatePackageInGameTestFolder(const FString& PackageLeafName);
	UPackage* CreatePackageInPluginContentFolder(const FString& PackageLeafName);
	UObject* AddAssetToPackage(UPackage* Package, FName AssetName);
	/**
	 * Notifies the Asset Registry that the asset is deleted. Neither the asset object nor the file on disk is
	 * destroyed. A later garbage collection destroys the asset, because the call clears RF_Standalone and RF_Public.
	 */
	void NotifyAssetDeleted(UObject* Asset);
	/** Creates the folder read by the plugin content root, and mounts it. Returns false when the mount failed. */
	bool MountPluginContentRoot();
	/** Unmounts the plugin content root. The folder and the files in it are left on disk for the remount. */
	void UnmountPluginContentRoot();
	/** Creates the scratch root directory holding the folder of the plugin content root, and returns that folder. */
	FString GetPluginContentRootDirectory();

END_DEFINE_SPEC(FCachedEmptyPackagesSpec)

void FCachedEmptyPackagesSpec::Define()
{
	BeforeEach([this]
	{
		AssetRegistry = &IAssetRegistry::GetChecked();
		Helper = MakeUnique<FAssetRegistryTestHelper>(*this);

		// UnloadMountPoints queues an asset removal for every asset under the root, and a listener might call DoesPackageExist
		AddExpectedMessage(TEXT("DoesPackageExist called on PackageName that will always return false"),
			ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1, /*IsRegex*/ false);

		// This also clears out whatever a crashed run left behind
		const FString GameScratchPath = Helper->CreateScratchRootDirectoryByPackagePath(GameContentRoot);
		if (GameScratchPath.IsEmpty())
		{
			return;
		}

		GameTestFolder = GameScratchPath / TestFolderName;
		if (!Helper->CreateDirectoryByPackagePath(GameTestFolder))
		{
			return;
		}

		// The watch sits on the content root, because each test creates and removes the folder below it
		Helper->StartWatching(FAssetRegistryTestHelper::TryGetContentRootDirectory(GameContentRoot));
	});

	AfterEach([this]
	{
		GameTestFolder.Reset();

		Helper.Reset();
	});

	Describe("AssetDeleted", [this]
	{
		It("adds the package to CachedEmptyPackages once the last asset in it is deleted", [this]
		{
			UPackage* Package = CreatePackageInGameTestFolder(TEXT("TwoAssets"));
			if (!Package)
			{
				return;
			}

			const FName PackageName = Package->GetFName();
			UObject* FirstAsset = AddAssetToPackage(Package, TEXT("FirstAsset"));
			UObject* SecondAsset = AddAssetToPackage(Package, TEXT("SecondAsset"));

			TestEqual(TEXT("The assets are found in memory"),
				Helper->CountAssetsInMemoryAndOnDisk(PackageName), 2);
			TestFalse(TEXT("A new package is not in CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(PackageName));

			NotifyAssetDeleted(FirstAsset);
			TestEqual(TEXT("The last asset remains in memory"),
				Helper->CountAssetsInMemoryAndOnDisk(PackageName), 1);
			TestFalse(TEXT("The package stays out of CachedEmptyPackages while the second asset remains"),
				Helper->IsCachedEmptyPackage(PackageName));

			NotifyAssetDeleted(SecondAsset);
			TestEqual(TEXT("No asset remains in memory"),
				Helper->CountAssetsInMemoryAndOnDisk(PackageName), 0);
			TestTrue(TEXT("The package enters CachedEmptyPackages when no asset remains"),
				Helper->IsCachedEmptyPackage(PackageName));
		});
	});

	Describe("An Asset Registry query for on-disk assets", [this]
	{
		It("skips a package in CachedEmptyPackages", [this]
		{
			UPackage* Package = CreatePackageInGameTestFolder(TEXT("SavedThenEmptied"));
			if (!Package)
			{
				return;
			}

			const FName PackageName = Package->GetFName();
			UObject* Asset = AddAssetToPackage(Package, TEXT("OnlyAsset"));
			if (!Helper->SaveAssetToDisk(Package, Asset))
			{
				return;
			}

			TestEqual(TEXT("The saved asset is found in memory"),
				Helper->CountAssetsInMemoryAndOnDisk(PackageName), 1);
			TestEqual(TEXT("The saved asset is in the disk cache"),
				Helper->CountAssetsOnDisk(PackageName), 1);

			NotifyAssetDeleted(Asset);

			TestTrue(TEXT("The emptied package is in CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(PackageName));
			TestEqual(TEXT("The disk cache no longer returns the asset"),
				Helper->CountAssetsOnDisk(PackageName), 0);
			TestEqual(TEXT("The default query no longer returns the asset"),
				Helper->CountAssetsInMemoryAndOnDisk(PackageName), 0);

			// The disk pass skips the package and deletes nothing. The file is still there, and the asset would
			// come back on the next editor restart
			TestTrue(TEXT("The package file is still on disk"),
				IFileManager::Get().FileExists(*FAssetRegistryTestHelper::GetPackageFilename(PackageName)));
		});
	});

	Describe("GetAssetByObjectPath", [this]
	{
		It("returns an asset whose package is in CachedEmptyPackages, before and after GC", [this]
		{
			UPackage* Package = CreatePackageInGameTestFolder(TEXT("FoundByObjectPath"));
			if (!Package)
			{
				return;
			}

			const FName PackageName = Package->GetFName();
			UObject* Asset = AddAssetToPackage(Package, TEXT("OnlyAsset"));
			if (!Helper->SaveAssetToDisk(Package, Asset))
			{
				return;
			}

			const FSoftObjectPath ObjectPath(Asset);
			// AssetDeleted does not take assets out of the registry state
			NotifyAssetDeleted(Asset);

			TestTrue(TEXT("The emptied package is in CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(PackageName));
			TestEqual(TEXT("The disk cache no longer returns the asset"),
				Helper->CountAssetsOnDisk(PackageName), 0);

			// CachedEmptyPackages only skips packages in the disk enumeration.
			// GetAssetByObjectPath reads the registry state by key, and is therefore not affected
			const FAssetData DiskAssetData = AssetRegistry->GetAssetByObjectPath(ObjectPath, /*bIncludeOnlyOnDiskAssets*/ true);
			TestTrue(TEXT("GetAssetByObjectPath returns the asset of the emptied package from the disk cache"),
				DiskAssetData.IsValid());

			// No garbage collection has run yet, so the in-memory pass still finds the object itself
			const FAssetData MemoryAssetData = AssetRegistry->GetAssetByObjectPath(ObjectPath, /*bIncludeOnlyOnDiskAssets*/ false);
			TestTrue(TEXT("GetAssetByObjectPath returns the asset of the emptied package from memory"),
				MemoryAssetData.IsValid());
			TestTrue(TEXT("The asset the AssetDeleted call reported is still in memory"),
				MemoryAssetData.IsAssetLoaded());

			Asset = nullptr;
			if (!Helper->UnloadPackage(Package))
			{
				return;
			}

			const FAssetData CollectedAssetData = AssetRegistry->GetAssetByObjectPath(ObjectPath, /*bIncludeOnlyOnDiskAssets*/ false);
			TestTrue(TEXT("GetAssetByObjectPath returns the asset of the emptied package after the GC"),
				CollectedAssetData.IsValid());
			TestFalse(TEXT("The asset the GC destroyed is no longer in memory"),
				CollectedAssetData.IsAssetLoaded());
		});
	});

	Describe("LoadPackage", [this]
	{
		It("reads a package in CachedEmptyPackages back from disk and leaves the package in CachedEmptyPackages", [this]
		{
			UPackage* Package = CreatePackageInGameTestFolder(TEXT("EmptiedThenLoaded"));
			if (!Package)
			{
				return;
			}

			const FName PackageName = Package->GetFName();
			const FName AssetName = TEXT("OnlyAsset");
			UObject* Asset = AddAssetToPackage(Package, AssetName);
			if (!Helper->SaveAssetToDisk(Package, Asset))
			{
				return;
			}

			NotifyAssetDeleted(Asset);
			TestTrue(TEXT("The emptied package is in CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(PackageName));

			// The package has to leave memory first. LoadPackage returns a package already in memory instead of reading the file
			Asset = nullptr;
			if (!Helper->UnloadPackage(Package))
			{
				return;
			}

			UPackage* LoadedPackage = LoadPackage(nullptr, *PackageName.ToString(), LOAD_None);
			if (!TestNotNull(TEXT("LoadPackage reads the emptied package back from disk"), LoadedPackage))
			{
				return;
			}

			TestNotNull(TEXT("The loaded package holds the asset the editor emptied"),
				FindObject<UCachedEmptyPackagesTestAsset>(LoadedPackage, AssetName.ToString()));

			TestEqual(TEXT("The loaded asset is found in memory"),
				Helper->CountAssetsInMemoryAndOnDisk(PackageName), 1);

			// The file is still on disk, so the package still needs deleting
			TestTrue(TEXT("The loaded package stays in CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(PackageName));
			TestEqual(TEXT("The loaded asset is not found in the disk cache"),
				Helper->CountAssetsOnDisk(PackageName), 0);
		});
	});

	Describe("AssetCreated", [this]
	{
		It("removes the package from CachedEmptyPackages, so disk queries stop skipping it", [this]
		{
			UPackage* Package = CreatePackageInGameTestFolder(TEXT("EmptiedThenRefilled"));
			if (!Package)
			{
				return;
			}

			const FName PackageName = Package->GetFName();
			const FName OnDiskAssetName = TEXT("OnDiskAsset");
			UObject* OnDiskAsset = AddAssetToPackage(Package, OnDiskAssetName);
			if (!Helper->SaveAssetToDisk(Package, OnDiskAsset))
			{
				return;
			}

			// Wait for the directory watcher to record the save
			Helper->WaitForDirectoryChangeNotifications();
			TestEqual(TEXT("The saved asset is in the disk cache"),
				Helper->CountAssetsOnDisk(PackageName), 1);

			NotifyAssetDeleted(OnDiskAsset);
			TestTrue(TEXT("The emptied package is in CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(PackageName));
			TestEqual(TEXT("The disk cache no longer returns the saved asset"),
				Helper->CountAssetsOnDisk(PackageName), 0);

			const FName InMemoryAssetName = TEXT("InMemoryAsset");
			UObject* InMemoryAsset = AddAssetToPackage(Package, InMemoryAssetName);
			AssetRegistry->AssetCreated(InMemoryAsset);

			TestFalse(TEXT("The refilled package is not in CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(PackageName));

			// AssetCreated wrote no file, and only took the package out of CachedEmptyPackages. The disk cache
			// therefore returns the saved asset alone
			const TArray<FName> AssetNamesOnDisk = Helper->GetAssetNamesOnDisk(PackageName);
			TestEqual(TEXT("The disk cache returns one asset for the refilled package"),
				AssetNamesOnDisk.Num(), 1);
			TestTrue(TEXT("The disk cache returns the saved on-disk asset again, now that the package is not skipped"),
				AssetNamesOnDisk.Contains(OnDiskAssetName));
			TestFalse(TEXT("The disk cache does not hold the new in-memory asset which is never saved"),
				AssetNamesOnDisk.Contains(InMemoryAssetName));

			// The query for both sources returns the in-memory asset alone, because the disk pass skips any package
			// where the in-memory pass found an asset
			const TArray<FName> AssetNamesInMemoryAndOnDisk = Helper->GetAssetNamesInMemoryAndOnDisk(PackageName);
			TestEqual(TEXT("The default query returns one asset, not both"),
				AssetNamesInMemoryAndOnDisk.Num(), 1);
			TestTrue(TEXT("The default query returns the in-memory asset"),
				AssetNamesInMemoryAndOnDisk.Contains(InMemoryAssetName));
			TestFalse(TEXT("The loaded package hides the saved asset from the default query"),
				AssetNamesInMemoryAndOnDisk.Contains(OnDiskAssetName));
		});
	});

	Describe("AssetRenamed", [this]
	{
		It("adds the emptied source package to CachedEmptyPackages and removes the destination package from CachedEmptyPackages", [this]
		{
			UPackage* SourcePackage = CreatePackageInGameTestFolder(TEXT("RenamedFrom"));
			UPackage* DestinationPackage = CreatePackageInGameTestFolder(TEXT("RenamedTo"));
			if (!SourcePackage || !DestinationPackage)
			{
				return;
			}

			const FName SourcePackageName = SourcePackage->GetFName();
			const FName DestinationPackageName = DestinationPackage->GetFName();

			UObject* MovingAsset = AddAssetToPackage(SourcePackage, TEXT("MovingAsset"));

			// The destination has to start in CachedEmptyPackages, because the rename is what takes it out
			UObject* PlaceholderAsset = AddAssetToPackage(DestinationPackage, TEXT("PlaceholderAsset"));
			NotifyAssetDeleted(PlaceholderAsset);

			TestFalse(TEXT("The source package is not in CachedEmptyPackages before the rename"),
				Helper->IsCachedEmptyPackage(SourcePackageName));
			TestTrue(TEXT("The destination package is in CachedEmptyPackages before the rename"),
				Helper->IsCachedEmptyPackage(DestinationPackageName));

			// The two steps below are what ObjectTools::RenameSingleObject does
			const FString OldObjectPath = FSoftObjectPath(MovingAsset).ToString();
			if (!TestTrue(TEXT("The asset moves to the destination package"),
					MovingAsset->Rename(TEXT("MovedAsset"), DestinationPackage, REN_DontCreateRedirectors)))
			{
				return;
			}
			AssetRegistry->AssetRenamed(MovingAsset, OldObjectPath);

			TestTrue(TEXT("The source package the rename emptied enters CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(SourcePackageName));
			TestFalse(TEXT("The destination package the rename filled leaves CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(DestinationPackageName));
		});
	});

	Describe("A directory watcher notification", [this]
	{
		It("removes the package from CachedEmptyPackages when the file is deleted", [this]
		{
			UPackage* Package = CreatePackageInGameTestFolder(TEXT("EmptiedThenFileDeleted"));
			if (!Package)
			{
				return;
			}

			const FName PackageName = Package->GetFName();
			UObject* Asset = AddAssetToPackage(Package, TEXT("OnlyAsset"));

			NotifyAssetDeleted(Asset);
			TestTrue(TEXT("The emptied package is in CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(PackageName));

			// The file is gone, so there is nothing left to delete and the entry goes too
			Helper->InjectFileChangeNotification(PackageName, FFileChangeData::FCA_Removed);
			Helper->WaitForDirectoryChangeNotifications();

			TestFalse(TEXT("The removed file takes the package out of CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(PackageName));
		});
	});

	Describe("A garbage collection", [this]
	{
		It("keeps the CachedEmptyPackage entry of a package whose file is still waiting to be deleted", [this]
		{
			UPackage* Package = CreatePackageInGameTestFolder(TEXT("EmptiedThenCollected"));
			if (!Package)
			{
				return;
			}

			const FName PackageName = Package->GetFName();
			UObject* Asset = AddAssetToPackage(Package, TEXT("OnlyAsset"));

			NotifyAssetDeleted(Asset);
			TestTrue(TEXT("The emptied package is in CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(PackageName));

			Asset = nullptr;
			if (!Helper->UnloadPackage(Package))
			{
				return;
			}

			TestTrue(TEXT("The entry outlives the package the GC destroyed"),
				Helper->IsCachedEmptyPackage(PackageName));
		});
	});

	Describe("An unmount and a remount of a content root", [this]
	{
		// The control case. A mount cycle reads a saved asset back when CachedEmptyPackages is empty
		It("reads a saved asset back into the disk cache", [this]
		{
			if (!MountPluginContentRoot())
			{
				return;
			}

			UPackage* Package = CreatePackageInPluginContentFolder(TEXT("SavedThenUnmounted"));
			if (!Package)
			{
				return;
			}

			const FName PackageName = Package->GetFName();
			UObject* Asset = AddAssetToPackage(Package, TEXT("OnlyAsset"));
			if (!Helper->SaveAssetToDisk(Package, Asset))
			{
				return;
			}
			Helper->WaitForDirectoryChangeNotifications();

			const FSoftObjectPath ObjectPath(Asset);
			TestEqual(TEXT("The saved asset is in the disk cache"),
				Helper->CountAssetsOnDisk(PackageName), 1);

			UnmountPluginContentRoot();

			TestEqual(TEXT("The unmount takes the asset out of the disk cache"),
				Helper->CountAssetsOnDisk(PackageName), 0);
			TestFalse(TEXT("GetAssetByObjectPath finds no asset while the root is unmounted"),
				AssetRegistry->GetAssetByObjectPath(ObjectPath, /*bIncludeOnlyOnDiskAssets*/ true).IsValid());

			if (!MountPluginContentRoot())
			{
				return;
			}

			TestEqual(TEXT("The remount reads the saved asset back into the disk cache"),
				Helper->CountAssetsOnDisk(PackageName), 1);
			TestTrue(TEXT("GetAssetByObjectPath returns the asset the remount read back"),
				AssetRegistry->GetAssetByObjectPath(ObjectPath, /*bIncludeOnlyOnDiskAssets*/ true).IsValid());
		});

		It("removes the CachedEmptyPackages entry, so the remount reads the file back and shows it", [this]
		{
			if (!MountPluginContentRoot())
			{
				return;
			}

			UPackage* Package = CreatePackageInPluginContentFolder(TEXT("EmptiedThenUnmounted"));
			if (!Package)
			{
				return;
			}

			const FName PackageName = Package->GetFName();
			UObject* Asset = AddAssetToPackage(Package, TEXT("OnlyAsset"));
			if (!Helper->SaveAssetToDisk(Package, Asset))
			{
				return;
			}
			Helper->WaitForDirectoryChangeNotifications();

			// The unmount reads every entry of CachedEmptyPackages. A package under another root shows that only
			// the entries under the unmounted root are removed
			UPackage* PackageOfAnotherRoot = CreatePackageInGameTestFolder(TEXT("EmptiedUnderAnotherRoot"));
			if (!PackageOfAnotherRoot)
			{
				return;
			}

			const FName PackageNameOfAnotherRoot = PackageOfAnotherRoot->GetFName();
			NotifyAssetDeleted(AddAssetToPackage(PackageOfAnotherRoot, TEXT("OnlyAsset")));

			const FSoftObjectPath ObjectPath(Asset);
			NotifyAssetDeleted(Asset);

			TestTrue(TEXT("The emptied package is in CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(PackageName));
			TestTrue(TEXT("The emptied package of the other root is in CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(PackageNameOfAnotherRoot));
			TestEqual(TEXT("The disk cache skips the emptied package"),
				Helper->CountAssetsOnDisk(PackageName), 0);

			UnmountPluginContentRoot();

			TestFalse(TEXT("The unmount takes the package out of CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(PackageName));
			TestTrue(TEXT("The unmount leaves the emptied package of the other root in CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(PackageNameOfAnotherRoot));
			TestEqual(TEXT("The unmount takes the asset out of the disk cache"),
				Helper->CountAssetsOnDisk(PackageName), 0);
			TestFalse(TEXT("GetAssetByObjectPath finds no asset while the root is unmounted"),
				AssetRegistry->GetAssetByObjectPath(ObjectPath, /*bIncludeOnlyOnDiskAssets*/ true).IsValid());

			if (!MountPluginContentRoot())
			{
				return;
			}

			TestFalse(TEXT("The remount leaves the package out of CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(PackageName));
			TestEqual(TEXT("The disk cache returns the asset the remount read back"),
				Helper->CountAssetsOnDisk(PackageName), 1);
			TestTrue(TEXT("GetAssetByObjectPath returns the asset the remount read back"),
				AssetRegistry->GetAssetByObjectPath(ObjectPath, /*bIncludeOnlyOnDiskAssets*/ true).IsValid());
		});
	});
}

UPackage* FCachedEmptyPackagesSpec::CreatePackageInGameTestFolder(const FString& PackageLeafName)
{
	// BeforeEach reports its own failure and leaves GameTestFolder empty. CreateEmptyPackageByName then reports
	// an error for the name below
	return Helper->CreateEmptyPackageByName(FString::Printf(TEXT("%s/%s"), *GameTestFolder, *PackageLeafName));
}

UPackage* FCachedEmptyPackagesSpec::CreatePackageInPluginContentFolder(const FString& PackageLeafName)
{
	return Helper->CreateEmptyPackageByName(FString::Printf(TEXT("%s/%s"), *PluginContentFolder, *PackageLeafName));
}

UObject* FCachedEmptyPackagesSpec::AddAssetToPackage(UPackage* Package, FName AssetName)
{
	return Helper->AddAssetToPackage(Package, UCachedEmptyPackagesTestAsset::StaticClass(), AssetName);
}

void FCachedEmptyPackagesSpec::NotifyAssetDeleted(UObject* Asset)
{
	// The lines below are copied from ObjectTools::DeleteSingleObject, which this module cannot call.
	// This is what the Content Browser does when the user deletes an asset

	// Mark its package as dirty as we're going to delete it.
	Asset->MarkPackageDirty();

	// Notify the asset registry. This done before the removal of the flags otherwise the content browser
	// will ignore the update.
	AssetRegistry->AssetDeleted(Asset);

	// Remove standalone flag so garbage collection can delete the object and public flag so that the
	// object is no longer considered to be an asset.
	Asset->ClearFlags(RF_Standalone | RF_Public);
}

FString FCachedEmptyPackagesSpec::GetPluginContentRootDirectory()
{
	// Intermediate sits outside every content root, so the Asset Registry reads this folder only while it is
	// mounted. This also clears out whatever a crashed run left behind
	const FString ScratchDirectory = Helper->CreateScratchRootDirectory(FPaths::ProjectIntermediateDir());
	return ScratchDirectory.IsEmpty() ? FString() : ScratchDirectory / PluginFolderName;
}

bool FCachedEmptyPackagesSpec::MountPluginContentRoot()
{
	const FString ContentRootDirectory = GetPluginContentRootDirectory();
	if (ContentRootDirectory.IsEmpty() || !Helper->MountAndWatchContentRoot(PluginContentRoot, ContentRootDirectory))
	{
		return false;
	}

	return Helper->CreateDirectoryByPackagePath(PluginContentFolder);
}

void FCachedEmptyPackagesSpec::UnmountPluginContentRoot()
{
	Helper->UnmountAndUnwatchContentRoot(PluginContentRoot, GetPluginContentRootDirectory());
}

} // namespace UE::AssetRegistry::Tests

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
