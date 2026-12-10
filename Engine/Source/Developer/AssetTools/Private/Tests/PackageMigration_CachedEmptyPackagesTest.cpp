// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "AssetRegistry/IAssetRegistry.h"
#include "AssetRegistry/Tests/AssetRegistryTestHelpers.h"
#include "AssetToolsModule.h"
#include "Containers/Set.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "IAssetTools.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PackageMigrationContext.h"
#include "PackageMigration_CachedEmptyPackagesTestAsset.h"
#include "Templates/UniquePtr.h"
#include "UObject/Object.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace UE::AssetTools::Tests
{

using UE::AssetRegistry::Tests::FAssetRegistryTestHelper;

// The folder name matches the test name, so a leftover package is easy to trace back here
const FString TestFolderName = TEXT("Test_System_AssetTools_PackageMigration_CachedEmptyPackages");

const FString GameContentRoot = TEXT("/Game/");

// Name of every asset created here
const FName SourceAssetName = TEXT("SourceAsset");

// Stands in for a plugin root. It is not a real plugin, and nothing is ever loaded from it
const FString TestPluginName = FAssetRegistryTestHelper::MakeTokenizedName(TEXT("PackageMigrationTestPlugin"));

// The destination plugin of the migrations. It is not mounted before a migration runs
const FString DestinationPluginName = FAssetRegistryTestHelper::MakeTokenizedName(TEXT("PackageMigration"));

// A migration copies a package into another project or plugin. The migration loads the source package a second time
// as an instanced package under the destination root, saves it, and then reports it deleted. That delete report is
// what can add a package to CachedEmptyPackages, and the disk pass then skips that package
//
// The migrated package takes the root of the destination, and keeps the rest of the source package's path
BEGIN_DEFINE_SPEC(FPackageMigration_CachedEmptyPackagesSpec, "System.AssetTools.PackageMigration.CachedEmptyPackages",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	IAssetTools* AssetToolsPtr = nullptr;
	TUniquePtr<FAssetRegistryTestHelper> Helper;

	/** The scratch path under /Game/, created by BeforeEach. It stays the empty string when that failed. */
	FString GameScratchPath;

	/**
	 * The scratch path under the root mounted by MountTestPlugin. The path carries GetScratchDirectoryName(), the
	 * same as GameScratchPath, because the migration swaps the root of a package name and keeps the rest. A source
	 * package without that name migrates to a /Game/ package outside the scratch root directory of this project.
	 */
	FString TestPluginScratchPath;

	/** The packages written by the migrations, dropped from CachedEmptyPackages on teardown */
	TArray<FName> MigratedPackageNames;

	/**
	 * The migrated packages that were in CachedEmptyPackages before the migration ran. The teardown drops the
	 * entry of each one, and asserts nothing, because that entry is not one the migration added.
	 */
	TSet<FName> MigratedPackageNamesEmptyBeforeMigration;

	/** What the migration reported about the migrated package */
	struct FMigratedPackage
	{
		/** The name of the instanced package saved into the destination, under the destination root */
		FName PackageName;
		/** The file written by the migration */
		FString Filename;
	};

	//~ Packages and assets

	UPackage* CreatePackageInTestFolder(const FString& ScratchPath, const FString& PackageLeafName);
	/** Creates an empty package in the test folder of /Game/, which is the content root of this project. */
	UPackage* CreatePackageInGameTestFolder(const FString& PackageLeafName);
	/** Adds an asset named SourceAssetName to the package. */
	UObject* AddAssetToPackage(UPackage* Package);
	/** Writes the package to disk and waits until the Asset Registry has read the new file. */
	bool SaveAssetToDisk(UPackage* Package, UObject* Asset);

	FName CreateSaveAndUnloadPackageInTestFolder(const FString& ScratchPath, const FString& PackageLeafName);
	/**
	 * Creates a package with one asset in the test folder of /Game/, saves it, and unloads it, so only the file of
	 * the package is left. Returns NAME_None when a step failed.
	 */
	FName CreateSaveAndUnloadPackageInGameTestFolder(const FString& PackageLeafName);
	/** Does the same under TestPluginScratchPath. */
	FName CreateSaveAndUnloadPackageInTestPluginFolder(const FString& PackageLeafName);

	//~ Destinations

	/**
	 * Writes an empty .uproject next to an empty Content folder, and returns the Content folder. A real project
	 * is not needed, because GetMountPointRootPath only checks that the .uproject file exists.
	 */
	FString CreateTempDestinationProject();
	/**
	 * Writes an empty .uplugin next to an empty Content folder, and returns the Content folder. The plugin is
	 * never mounted.
	 */
	FString CreateTempDestinationPlugin(const FString& PluginName);
	/** Creates the scratch root directory under the temporary folder, and returns the folder of the destinations. */
	FString GetDestinationScratchDirectory();

	//~ Migration

	/** Runs the migration and fills OutMigrated from the migration's own report. */
	bool MigrateToDestination(FName SourcePackageName, const FString& DestinationContentFolder, FMigratedPackage& OutMigrated);

	//~ Content roots

	/**
	 * Mounts the test plugin root, so the test owns that root name before a migration runs.
	 * Returns false when the mount failed.
	 */
	bool MountTestPlugin(const FString& RootName);
	/**
	 * Mounts the destination folder of the migration. This stands in for a load of the destination plugin.
	 * Returns false when the mount failed.
	 */
	bool MountMigrationDestination(const FString& RootPath, const FString& DestinationContentFolder);

END_DEFINE_SPEC(FPackageMigration_CachedEmptyPackagesSpec)

void FPackageMigration_CachedEmptyPackagesSpec::Define()
{
	BeforeEach([this]
	{
		AssetToolsPtr = &FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
		Helper = MakeUnique<FAssetRegistryTestHelper>(*this);

		// UnloadMountPoints queues an asset removal for every asset under the root, and a listener might call DoesPackageExist
		AddExpectedMessage(TEXT("DoesPackageExist called on PackageName that will always return false"),
			ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1, /*IsRegex*/ false);

		// This also clears out whatever a crashed run left behind
		GameScratchPath = Helper->CreateScratchRootDirectoryByPackagePath(GameContentRoot);
		if (GameScratchPath.IsEmpty())
		{
			return;
		}

		// The watch sits on the content root, because each test creates and removes the folder below it
		Helper->StartWatching(FAssetRegistryTestHelper::TryGetContentRootDirectory(GameContentRoot));
	});

	AfterEach([this]
	{
		// This runs before the teardown. A project destination gives the migrated package the name of the source
		// package, so we ensure it is removed from the Empty Packages
		for (FName MigratedPackageName : MigratedPackageNames)
		{
			const bool bWasCachedEmptyPackage = Helper->GetAssetRegistry().RemoveEmptyPackage(MigratedPackageName);
			if (!MigratedPackageNamesEmptyBeforeMigration.Contains(MigratedPackageName))
			{
				TestFalse(*FString::Printf(TEXT("The migration leaves %s out of CachedEmptyPackages"),
					*MigratedPackageName.ToString()), bWasCachedEmptyPackage);
			}
		}
		MigratedPackageNames.Reset();
		MigratedPackageNamesEmptyBeforeMigration.Reset();

		GameScratchPath.Reset();
		TestPluginScratchPath.Reset();

		Helper.Reset();
	});

	// The source package and the destination are both under /Game/, so the migrated package takes the source
	// package's name
	Describe("A migration from this project into another project", [this]
	{
		It("leaves an unloaded source package out of CachedEmptyPackages", [this]
		{
			const FName SourcePackageName = CreateSaveAndUnloadPackageInGameTestFolder(TEXT("MigratedToProject"));
			if (SourcePackageName.IsNone())
			{
				return;
			}

			const FString DestinationContentFolder = CreateTempDestinationProject();

			FMigratedPackage Migrated;
			if (!MigrateToDestination(SourcePackageName, DestinationContentFolder, Migrated))
			{
				return;
			}

			TestEqual(TEXT("The migrated package has the same name as the source package"),
				Migrated.PackageName, SourcePackageName);

			TestFalse(TEXT("The migration leaves the source package out of CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(SourcePackageName));

			TestEqual(TEXT("The disk cache returns one asset for the source package"),
				Helper->CountAssetsOnDisk(SourcePackageName), 1);
			TestEqual(TEXT("The default query returns one asset for the source package"),
				Helper->CountAssetsInMemoryAndOnDisk(SourcePackageName), 1);
		});

		// A package already in memory under the destination name is renamed aside for the migration. The loaded
		// source therefore never shares its name with the migrated package
		It("leaves a loaded source package out of CachedEmptyPackages", [this]
		{
			UPackage* SourcePackage = CreatePackageInGameTestFolder(TEXT("MigratedToProjectWhileLoaded"));
			if (!SourcePackage)
			{
				return;
			}
			UObject* SourceAsset = AddAssetToPackage(SourcePackage);
			if (!SaveAssetToDisk(SourcePackage, SourceAsset))
			{
				return;
			}

			const FName SourcePackageName = SourcePackage->GetFName();
			const FString DestinationContentFolder = CreateTempDestinationProject();

			FMigratedPackage Migrated;
			if (!MigrateToDestination(SourcePackageName, DestinationContentFolder, Migrated))
			{
				return;
			}

			TestEqual(TEXT("The migrated package has the same name as the source package"),
				Migrated.PackageName, SourcePackageName);
			TestTrue(TEXT("The migration leaves the source package in memory under its own name"),
				FindPackage(nullptr, *SourcePackageName.ToString()) == SourcePackage);

			TestFalse(TEXT("The migration leaves the source package out of CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(SourcePackageName));

			TestEqual(TEXT("The disk cache returns one asset for the source package"),
				Helper->CountAssetsOnDisk(SourcePackageName), 1);

			// The migration loads the migrated package under the same package name, and only the object pointer
			// distinguishes them
			const TArray<FAssetData> AssetsInMemoryAndOnDisk = Helper->GetAssetsInMemoryAndOnDisk(SourcePackageName);
			TestEqual(TEXT("The default query returns one asset for the source package"),
				AssetsInMemoryAndOnDisk.Num(), 1);
			TestTrue(TEXT("The default query still returns the source asset that is in memory"),
				AssetsInMemoryAndOnDisk.ContainsByPredicate([SourceAsset](const FAssetData& AssetData)
					{
						return AssetData.FastGetAsset() == SourceAsset;
					}));
		});
	});

	// Every source package here is under /Game/ and the destination root is DestinationPluginName, so the migrated
	// package never takes the source package's name
	Describe("A migration from this project into a plugin that is not mounted", [this]
	{
		It("leaves the source package out of CachedEmptyPackages", [this]
		{
			const FName SourcePackageName = CreateSaveAndUnloadPackageInGameTestFolder(TEXT("MigratedToPlugin"));
			if (SourcePackageName.IsNone())
			{
				return;
			}

			const FString DestinationContentFolder = CreateTempDestinationPlugin(DestinationPluginName);

			FMigratedPackage Migrated;
			if (!MigrateToDestination(SourcePackageName, DestinationContentFolder, Migrated))
			{
				return;
			}

			TestFalse(TEXT("The migration leaves the source package out of CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(SourcePackageName));
			TestEqual(TEXT("The disk cache returns one asset for the source package"),
				Helper->CountAssetsOnDisk(SourcePackageName), 1);
		});

		It("leaves the migrated package out of CachedEmptyPackages once the plugin is mounted", [this]
		{
			const FName SourcePackageName = CreateSaveAndUnloadPackageInGameTestFolder(TEXT("MigratedToUnmountedPlugin"));
			if (SourcePackageName.IsNone())
			{
				return;
			}

			const FString DestinationContentFolder = CreateTempDestinationPlugin(DestinationPluginName);
			const FString PluginRootPath = FAssetRegistryTestHelper::MakeRootPath(DestinationPluginName);

			FMigratedPackage Migrated;
			if (!MigrateToDestination(SourcePackageName, DestinationContentFolder, Migrated))
			{
				return;
			}

			// This is what loading the plugin back does. The Asset Registry gathers the root and reads the new files
			if (!MountMigrationDestination(PluginRootPath, DestinationContentFolder))
			{
				return;
			}

			TestFalse(TEXT("The migrated package is out of CachedEmptyPackages once its file is mounted"),
				Helper->IsCachedEmptyPackage(Migrated.PackageName));
			const TArray<FName> MigratedAssetNamesOnDisk = Helper->GetAssetNamesOnDisk(Migrated.PackageName);
			TestEqual(TEXT("The mounted plugin returns one asset for the migrated package"),
				MigratedAssetNamesOnDisk.Num(), 1);
			TestTrue(TEXT("The mounted plugin returns the migrated asset"),
				MigratedAssetNamesOnDisk.Contains(SourceAssetName));
		});
	});

	// The mounted test plugin and the destination plugin have the same root name, but sit in different folders
	Describe("A migration from this project into a plugin whose root name is already mounted", [this]
	{
		It("leaves the migrated package out of CachedEmptyPackages", [this]
		{
			if (!MountTestPlugin(TestPluginName))
			{
				return;
			}

			const FName SourcePackageName = CreateSaveAndUnloadPackageInGameTestFolder(TEXT("MigratedOntoAnotherRoot"));
			if (SourcePackageName.IsNone())
			{
				return;
			}

			const FString DestinationContentFolder = CreateTempDestinationPlugin(TestPluginName);

			FMigratedPackage Migrated;
			if (!MigrateToDestination(SourcePackageName, DestinationContentFolder, Migrated))
			{
				return;
			}

			TestTrue(TEXT("The migrated package takes a name under the scratch path of the test plugin"),
				Migrated.PackageName.ToString().StartsWith(TestPluginScratchPath));
			TestFalse(TEXT("The migration leaves the migrated package out of CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(Migrated.PackageName));
		});
	});

	// The destination plugin has the same root name as the source package, so the migrated package takes the source
	// package's name
	Describe("A migration from a plugin into a plugin of the same name", [this]
	{
		It("leaves the source package out of CachedEmptyPackages", [this]
		{
			if (!MountTestPlugin(TestPluginName))
			{
				return;
			}

			const FName SourcePackageName = CreateSaveAndUnloadPackageInTestPluginFolder(TEXT("MigratedWithinOneRoot"));
			if (SourcePackageName.IsNone())
			{
				return;
			}

			// The destination plugin has the source root's name, and sits in a folder of its own
			const FString DestinationContentFolder = CreateTempDestinationPlugin(TestPluginName);

			FMigratedPackage Migrated;
			if (!MigrateToDestination(SourcePackageName, DestinationContentFolder, Migrated))
			{
				return;
			}

			TestEqual(TEXT("The migrated package has the same name as the source package"),
				Migrated.PackageName, SourcePackageName);
			TestFalse(TEXT("The migration leaves the source package out of CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(SourcePackageName));

			TestEqual(TEXT("The disk cache returns one asset for the source package"),
				Helper->CountAssetsOnDisk(SourcePackageName), 1);
		});
	});

	// Each test below creates two packages with the same leaf name, one in the test plugin and one in /Game/. The
	// migration copies the test plugin one, and the migrated package then takes the name of the /Game/ one
	Describe("A migration from a plugin into another project", [this]
	{
		It("leaves a saved package out of CachedEmptyPackages when the migrated package takes its name", [this]
		{
			if (!MountTestPlugin(TestPluginName))
			{
				return;
			}

			// Both roots have the test folder of this file, and the migration swaps the root alone. The migrated
			// package therefore takes the name of the second package created below
			const FString PackageLeafName = TEXT("MigratedToProjectOntoSavedPackage");

			const FName SourcePackageName = CreateSaveAndUnloadPackageInTestPluginFolder(PackageLeafName);
			if (SourcePackageName.IsNone())
			{
				return;
			}

			// The saved package leaves memory, so the migration finds no package of this name to rename aside.
			// The file on disk is then the only thing that can gate the AssetDeleted call
			const FName SavedPackageName = CreateSaveAndUnloadPackageInGameTestFolder(PackageLeafName);
			if (SavedPackageName.IsNone())
			{
				return;
			}

			const FString DestinationContentFolder = CreateTempDestinationProject();

			FMigratedPackage Migrated;
			if (!MigrateToDestination(SourcePackageName, DestinationContentFolder, Migrated))
			{
				return;
			}

			TestEqual(TEXT("The migrated package has the same name as the saved package"),
				Migrated.PackageName, SavedPackageName);

			TestFalse(TEXT("The migration leaves the saved package out of CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(SavedPackageName));

			TestEqual(TEXT("The disk cache returns one asset for the saved package"),
				Helper->CountAssetsOnDisk(SavedPackageName), 1);

			TestFalse(TEXT("The migration leaves the source package out of CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(SourcePackageName));
			TestEqual(TEXT("The disk cache returns one asset for the source package"),
				Helper->CountAssetsOnDisk(SourcePackageName), 1);
		});

		It("leaves a loaded package out of CachedEmptyPackages when the migrated package takes its name", [this]
		{
			if (!MountTestPlugin(TestPluginName))
			{
				return;
			}

			const FString PackageLeafName = TEXT("MigratedToProjectOntoLoadedPackage");

			const FName SourcePackageName = CreateSaveAndUnloadPackageInTestPluginFolder(PackageLeafName);
			if (SourcePackageName.IsNone())
			{
				return;
			}

			UPackage* LoadedPackage = CreatePackageInGameTestFolder(PackageLeafName);
			if (!LoadedPackage)
			{
				return;
			}
			UObject* LoadedAsset = AddAssetToPackage(LoadedPackage);
			if (!SaveAssetToDisk(LoadedPackage, LoadedAsset))
			{
				return;
			}
			const FName LoadedPackageName = LoadedPackage->GetFName();

			const FString DestinationContentFolder = CreateTempDestinationProject();

			FMigratedPackage Migrated;
			if (!MigrateToDestination(SourcePackageName, DestinationContentFolder, Migrated))
			{
				return;
			}

			TestEqual(TEXT("The migrated package has the same name as the loaded package"),
				Migrated.PackageName, LoadedPackageName);
			TestTrue(TEXT("The migration puts the loaded package back under its own name"),
				FindPackage(nullptr, *LoadedPackageName.ToString()) == LoadedPackage);

			TestFalse(TEXT("The migration leaves the loaded package out of CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(LoadedPackageName));

			TestEqual(TEXT("The disk cache returns one asset for the loaded package"),
				Helper->CountAssetsOnDisk(LoadedPackageName), 1);

			const TArray<FAssetData> LoadedAssets = Helper->GetAssetsInMemoryAndOnDisk(LoadedPackageName);
			TestEqual(TEXT("The default query returns one asset for the loaded package"),
				LoadedAssets.Num(), 1);
			TestTrue(TEXT("The default query returns the asset that was in memory before the migration"),
				LoadedAssets.ContainsByPredicate([LoadedAsset](const FAssetData& AssetData)
					{
						return AssetData.FastGetAsset() == LoadedAsset;
					}));
		});

		// A package emptied by the editor stays in CachedEmptyPackages while its file waits for the delete. That
		// entry belongs to the package of this project, and not to the migrated package
		It("keeps an emptied package in CachedEmptyPackages when the migrated package takes its name", [this]
		{
			if (!MountTestPlugin(TestPluginName))
			{
				return;
			}

			const FString PackageLeafName = TEXT("MigratedToProjectOntoEmptiedPackage");

			const FName SourcePackageName = CreateSaveAndUnloadPackageInTestPluginFolder(PackageLeafName);
			if (SourcePackageName.IsNone())
			{
				return;
			}

			UPackage* EmptiedPackage = CreatePackageInGameTestFolder(PackageLeafName);
			if (!EmptiedPackage)
			{
				return;
			}
			UObject* EmptiedAsset = AddAssetToPackage(EmptiedPackage);
			if (!SaveAssetToDisk(EmptiedPackage, EmptiedAsset))
			{
				return;
			}
			const FName EmptiedPackageName = EmptiedPackage->GetFName();

			// This is what the Content Browser does when the user deletes the last asset of a package. The file
			// stays on disk until the delete lands
			Helper->GetAssetRegistry().AssetDeleted(EmptiedAsset);
			EmptiedAsset = nullptr;
			if (!Helper->UnloadPackage(EmptiedPackage))
			{
				return;
			}

			if (!TestTrue(TEXT("The emptied package is in CachedEmptyPackages before the migration"),
					Helper->IsCachedEmptyPackage(EmptiedPackageName)))
			{
				return;
			}

			const FString DestinationContentFolder = CreateTempDestinationProject();

			FMigratedPackage Migrated;
			if (!MigrateToDestination(SourcePackageName, DestinationContentFolder, Migrated))
			{
				return;
			}

			TestEqual(TEXT("The migrated package has the same name as the emptied package"),
				Migrated.PackageName, EmptiedPackageName);

			// The entry found by the teardown is the one made above, and not one the migration added
			MigratedPackageNamesEmptyBeforeMigration.Add(EmptiedPackageName);

			TestTrue(TEXT("The migration leaves the emptied package in CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(EmptiedPackageName));
			TestEqual(TEXT("The disk cache still skips the emptied package"),
				Helper->CountAssetsOnDisk(EmptiedPackageName), 0);
		});

		// An unsaved asset has a package name but no file on disk. The migrated package then takes the name of a
		// package that exists only in memory
		It("leaves an unsaved package out of CachedEmptyPackages when the migrated package takes its name", [this]
		{
			if (!MountTestPlugin(TestPluginName))
			{
				return;
			}

			const FString PackageLeafName = TEXT("MigratedToProjectOntoUnsavedPackage");

			const FName SourcePackageName = CreateSaveAndUnloadPackageInTestPluginFolder(PackageLeafName);
			if (SourcePackageName.IsNone())
			{
				return;
			}

			UPackage* UnsavedPackage = CreatePackageInGameTestFolder(PackageLeafName);
			if (!UnsavedPackage)
			{
				return;
			}
			const FName UnsavedPackageName = UnsavedPackage->GetFName();
			UObject* UnsavedAsset = AddAssetToPackage(UnsavedPackage);
			const FSoftObjectPath UnsavedObjectPath(UnsavedAsset);

			TArray<FSoftObjectPath> RemovedObjectPaths;
			FDelegateHandle RemovedHandle = Helper->GetAssetRegistry().OnAssetRemoved().AddLambda(
				[&RemovedObjectPaths](const FAssetData& AssetData)
				{
					RemovedObjectPaths.Add(AssetData.GetSoftObjectPath());
				});

			const FString DestinationContentFolder = CreateTempDestinationProject();

			FMigratedPackage Migrated;
			const bool bMigrated = MigrateToDestination(SourcePackageName, DestinationContentFolder, Migrated);

			Helper->GetAssetRegistry().OnAssetRemoved().Remove(RemovedHandle);
			if (!bMigrated)
			{
				return;
			}

			TestEqual(TEXT("The migrated package takes the name of the unsaved package"),
				Migrated.PackageName, UnsavedPackageName);

			TestFalse(TEXT("The migration leaves the unsaved asset out of the assets reported deleted"),
				RemovedObjectPaths.Contains(UnsavedObjectPath));

			TestFalse(TEXT("The migration leaves the unsaved package out of CachedEmptyPackages"),
				Helper->IsCachedEmptyPackage(UnsavedPackageName));
			const TArray<FAssetData> UnsavedAssets = Helper->GetAssetsInMemoryAndOnDisk(UnsavedPackageName);
			TestEqual(TEXT("The default query returns one asset for the unsaved package"),
				UnsavedAssets.Num(), 1);
			TestTrue(TEXT("The default query returns the unsaved asset that is in memory"),
				UnsavedAssets.ContainsByPredicate([UnsavedAsset](const FAssetData& AssetData)
					{
						return AssetData.FastGetAsset() == UnsavedAsset;
					}));
		});
	});
}

UPackage* FPackageMigration_CachedEmptyPackagesSpec::CreatePackageInGameTestFolder(const FString& PackageLeafName)
{
	return CreatePackageInTestFolder(GameScratchPath, PackageLeafName);
}

UPackage* FPackageMigration_CachedEmptyPackagesSpec::CreatePackageInTestFolder(const FString& ScratchPath, const FString& PackageLeafName)
{
	const FString TestFolder = ScratchPath / TestFolderName;
	if (!Helper->CreateDirectoryByPackagePath(TestFolder))
	{
		return nullptr;
	}

	return Helper->CreateEmptyPackageByName(FString::Printf(TEXT("%s/%s"), *TestFolder, *PackageLeafName));
}

UObject* FPackageMigration_CachedEmptyPackagesSpec::AddAssetToPackage(UPackage* Package)
{
	return Helper->AddAssetToPackage(Package, UPackageMigration_CachedEmptyPackagesTestAsset::StaticClass(), SourceAssetName);
}

bool FPackageMigration_CachedEmptyPackagesSpec::SaveAssetToDisk(UPackage* Package, UObject* Asset)
{
	if (!Helper->SaveAssetToDisk(Package, Asset))
	{
		return false;
	}

	// The save is drained here and not during the migration. During the migration the notification would take
	// the package reported deleted back out of CachedEmptyPackages
	Helper->WaitForDirectoryChangeNotifications();

	return TestEqual(*FString::Printf(TEXT("The asset of %s is in the disk cache before the migration"), *Package->GetName()),
		Helper->CountAssetsOnDisk(Package->GetFName()), 1);
}

FName FPackageMigration_CachedEmptyPackagesSpec::CreateSaveAndUnloadPackageInGameTestFolder(const FString& PackageLeafName)
{
	return CreateSaveAndUnloadPackageInTestFolder(GameScratchPath, PackageLeafName);
}

FName FPackageMigration_CachedEmptyPackagesSpec::CreateSaveAndUnloadPackageInTestPluginFolder(const FString& PackageLeafName)
{
	return CreateSaveAndUnloadPackageInTestFolder(TestPluginScratchPath, PackageLeafName);
}

FName FPackageMigration_CachedEmptyPackagesSpec::CreateSaveAndUnloadPackageInTestFolder(const FString& ScratchPath, const FString& PackageLeafName)
{
	UPackage* Package = CreatePackageInTestFolder(ScratchPath, PackageLeafName);
	if (!Package)
	{
		return NAME_None;
	}

	UObject* Asset = AddAssetToPackage(Package);
	if (!SaveAssetToDisk(Package, Asset))
	{
		return NAME_None;
	}

	const FName PackageName = Package->GetFName();
	Asset = nullptr;
	if (!Helper->UnloadPackage(Package))
	{
		return NAME_None;
	}

	return PackageName;
}

FString FPackageMigration_CachedEmptyPackagesSpec::CreateTempDestinationProject()
{
	const FString DestinationScratchDirectory = GetDestinationScratchDirectory();
	if (DestinationScratchDirectory.IsEmpty())
	{
		return FString();
	}

	const FString ProjectDirectory = FPaths::Combine(DestinationScratchDirectory, TEXT("DestinationProject"));
	const FString ContentFolder = FPaths::Combine(ProjectDirectory, TEXT("Content"));

	// The migration writes folders of its own under the Content folder, and the teardown deletes the whole
	// scratch root directory
	if (!Helper->CreateDirectory(ContentFolder))
	{
		return FString();
	}

	// Without this file the migration copies nothing, and looks like a failure
	const FString ProjectFilename = FPaths::Combine(ProjectDirectory, TEXT("DestinationProject.uproject"));
	if (!Helper->CreateFile(ProjectFilename, TEXT("{}")))
	{
		return FString();
	}

	return ContentFolder;
}

FString FPackageMigration_CachedEmptyPackagesSpec::CreateTempDestinationPlugin(const FString& PluginName)
{
	const FString DestinationScratchDirectory = GetDestinationScratchDirectory();
	if (DestinationScratchDirectory.IsEmpty())
	{
		return FString();
	}

	const FString PluginDirectory = FPaths::Combine(DestinationScratchDirectory, PluginName);
	const FString ContentFolder = FPaths::Combine(PluginDirectory, TEXT("Content"));

	if (!Helper->CreateDirectory(ContentFolder))
	{
		return FString();
	}

	const FString PluginFilename = FPaths::Combine(PluginDirectory, PluginName + TEXT(".uplugin"));
	if (!Helper->CreateFile(PluginFilename, TEXT("{}")))
	{
		return FString();
	}

	return ContentFolder;
}

FString FPackageMigration_CachedEmptyPackagesSpec::GetDestinationScratchDirectory()
{
	// The destination sits outside the project folder. This also clears out whatever a crashed run left behind
	const FString ScratchDirectory = Helper->CreateScratchRootDirectory(FPlatformProcess::UserTempDir());
	return ScratchDirectory.IsEmpty() ? FString() : ScratchDirectory / TestFolderName;
}

bool FPackageMigration_CachedEmptyPackagesSpec::MigrateToDestination(FName SourcePackageName, const FString& DestinationContentFolder, FMigratedPackage& OutMigrated)
{
	// CreateTempDestinationProject and CreateTempDestinationPlugin return the empty string when their folder was
	// not created. They report that failure themselves, so the test only has to stop here
	if (DestinationContentFolder.IsEmpty())
	{
		return false;
	}

	// The migration names its own packages and picks its own destination files. Both are read back from the
	// context instead of predicted here
	FDelegateHandle MigrationHandle = AssetToolsPtr->GetOnPackageMigration().AddLambda(
		[&OutMigrated](FPackageMigrationContext& Context)
		{
			if (Context.GetCurrentStep() != FPackageMigrationContext::EPackageMigrationStep::InstancedPackagesSaved)
			{
				return;
			}

			const TArray<FPackageMigrationContext::FMigrationPackageData>& PackagesData =
				Context.GetMigrationPackagesData();
			if (PackagesData.Num() == 1)
			{
				OutMigrated.PackageName = FName(*PackagesData[0].GetInstancedPackageName());
				OutMigrated.Filename = PackagesData[0].GetDestinationFilename();
			}
		});

	FMigrationOptions Options;
	// A prompt would open the report dialog and the overwrite dialog
	Options.bPrompt = false;
	Options.bIgnoreDependencies = true;
	Options.AssetConflict = EAssetMigrationConflict::Overwrite;

	// MigratePackages runs inline once the registry has finished its scan, and opens a dialog to wait
	// when the scan is still running
	Helper->GetAssetRegistry().WaitForCompletion();

	AssetToolsPtr->MigratePackages({SourcePackageName}, DestinationContentFolder, Options);

	AssetToolsPtr->GetOnPackageMigration().Remove(MigrationHandle);

	// Asserted here, because a migration that wrote nothing would pass every assertion made after it
	if (!TestFalse(TEXT("The migration carried the source package into the destination"),
			OutMigrated.PackageName.IsNone()))
	{
		return false;
	}
	MigratedPackageNames.Add(OutMigrated.PackageName);

	return TestTrue(TEXT("The migration wrote the file it reported"),
		IFileManager::Get().FileExists(*OutMigrated.Filename));
}

bool FPackageMigration_CachedEmptyPackagesSpec::MountTestPlugin(const FString& RootName)
{
	// Intermediate sits outside the temporary destination folder. The tree delete of that destination folder
	// therefore never reaches this folder while the Asset Registry still watches it
	const FString ScratchDirectory = Helper->CreateScratchRootDirectory(FPaths::ProjectIntermediateDir());
	if (ScratchDirectory.IsEmpty())
	{
		return false;
	}

	const FString TestPluginDirectory = ScratchDirectory / TEXT("MountedTestPlugin");
	if (!Helper->MountAndWatchContentRoot(FAssetRegistryTestHelper::MakeRootPath(RootName), TestPluginDirectory))
	{
		return false;
	}

	TestPluginScratchPath = FAssetRegistryTestHelper::MakeRootPath(RootName)
		/ FAssetRegistryTestHelper::GetScratchDirectoryName();
	return true;
}

bool FPackageMigration_CachedEmptyPackagesSpec::MountMigrationDestination(const FString& RootPath, const FString& DestinationContentFolder)
{
	return Helper->MountAndWatchContentRoot(RootPath, DestinationContentFolder);
}

} // namespace UE::AssetTools::Tests

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
