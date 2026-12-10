// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Algo/Transform.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "DirectoryWatcherModule.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IDirectoryWatcher.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/MountPoint.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Templates/RefCounting.h"
#include "UObject/Linker.h"
#include "UObject/Object.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace UE::AssetRegistry::Tests
{

/**
 * Mounts content roots, creates packages, saves them, and waits until the Asset Registry has read them back.
 * Destruction reverses all of that: the packages, the watches, the mount points, and the scratch root directories.
 */
class FAssetRegistryTestHelper
{
public:
	/** Prefix for every name created here, so nothing collides with real content. */
	static constexpr const TCHAR* NameToken = TEXT("FAssetRegistryTestHelper_CBEE270A");

	static FString GetPackageFilename(FName PackageName)
	{
		return FPackageName::LongPackageNameToFilename(PackageName.ToString(), FPackageName::GetAssetPackageExtension());
	}

	/**
	 * Returns the name prefixed with NameToken.
	 *
	 * @param Name Any name, with no leading and no trailing slash. Example: MyPlugin
	 * @return The tokenized name, with no leading and no trailing slash. Example: <NameToken>_MyPlugin
	 */
	static FString MakeTokenizedName(const FString& Name)
	{
		return FString::Printf(TEXT("%s_%s"), NameToken, *Name);
	}

	/**
	 * Returns the LongPackageName root of a content root name. The name is not tokenized here, because a name
	 * from MakeTokenizedName already has the prefix.
	 *
	 * @param RootName Name of the content root, with no leading and no trailing slash. Example: MyPlugin
	 * @return The LongPackageName root, with a leading and a trailing slash. Example: /MyPlugin/
	 */
	static FString MakeRootPath(const FString& RootName)
	{
		return FString::Printf(TEXT("/%s/"), *RootName);
	}

	static FString GetScratchDirectoryName()
	{
		return MakeTokenizedName(TEXT("Scratch"));
	}

private:
	/**
	 * Returns the full path of a folder, normalized for a comparison. The trailing slash is removed, so
	 * d:/Project/Intermediate and d:/Project/Intermediate/ compare as the same folder.
	 */
	static FString MakeComparableDirectory(const FString& Directory)
	{
		FString Result = FPaths::ConvertRelativePathToFull(Directory);
		FPaths::NormalizeDirectoryName(Result);
		return Result;
	}

	struct FWatchedDirectory
	{
		FString ComparableDirectory;
		FDelegateHandle Handle;
	};

	static void MarkPackageAsGarbage(UPackage* Package)
	{
		// The loader keeps the file open, and an open file cannot be deleted
		ResetLoaders(Package);

		// The editor prompts to save a dirty package on exit
		Package->SetDirtyFlag(false);
		ForEachObjectWithPackage(Package, [](UObject* Object)
			{
				Object->ClearFlags(RF_Public | RF_Standalone);
				Object->MarkAsGarbage();
				return true;
			});
		Package->ClearFlags(RF_Public | RF_Standalone);
		Package->MarkAsGarbage();
	}

	/**
	 * Removes every Asset Registry record of these files, without waiting on the directory watcher. Call this
	 * only AFTER the files are deleted from disk, because it works by rescanning them: a file that still exists
	 * gets its records refreshed instead of removed, with no error. Files under an unmounted root are skipped,
	 * because they have no records.
	 */
	static void ForgetFiles(TConstArrayView<FString> Filenames)
	{
		IAssetRegistry* Registry = IAssetRegistry::Get();
		if (!Registry)
		{
			return;
		}

		TArray<FString> MountedFilenames;
		FString UnusedPackageName;
		for (const FString& Filename : Filenames)
		{
			if (FPackageName::TryConvertFilenameToLongPackageName(Filename, UnusedPackageName))
			{
				MountedFilenames.Add(Filename);
			}
		}

		if (!MountedFilenames.IsEmpty())
		{
			Registry->ScanModifiedAssetFiles(MountedFilenames);
		}
	}

	/** Returns the first file under the folder, or the folder itself when it holds no file. */
	static FString FindFirstFileUnder(const FString& FullDirectory)
	{
		TArray<FString> Filenames;
		IFileManager::Get().FindFilesRecursive(Filenames, *FullDirectory, TEXT("*"), /*Files*/ true, /*Directories*/ false);
		return Filenames.IsEmpty() ? FullDirectory : Filenames[0];
	}

	/** Deletes the folder with everything under it, and tells the Asset Registry about every file it removed. */
	static bool DeleteTree(const FString& FullDirectory)
	{
		if (!IFileManager::Get().DirectoryExists(*FullDirectory))
		{
			return true;
		}

		// Files of an earlier run are still in the disk cache when this folder sits under a mounted content root
		TArray<FString> Filenames;
		IFileManager::Get().FindFilesRecursive(Filenames, *FullDirectory, TEXT("*"),
			/*Files*/ true, /*Directories*/ false);

		if (!IFileManager::Get().DeleteDirectory(*FullDirectory, /*RequireExists*/ false, /*Tree*/ true))
		{
			return false;
		}

		// ForgetFiles must run after the delete, never before
		ForgetFiles(Filenames);
		return true;
	}

	/**
	 * Creates one folder, and deletes it with everything under it on destruction. Only the one folder named here
	 * is created, so no level above it is ever left behind.
	 */
	class FScopedDirectory
	{
	public:
		/**
		 * Creates FullDirectory and takes ownership of it. Its parent folder must already be on disk.
		 * FullDirectory itself should NOT be, because MakeDirectory reports success on a folder that already
		 * exists, and the destructor then deletes that folder with everything in it.
		 *
		 * @param FullDirectory Full local path of the folder.
		 * @return The scope, or an unset value when the folder was not created.
		 */
		static TOptional<FScopedDirectory> Create(const FString& FullDirectory)
		{
			if (FullDirectory.IsEmpty() || !IFileManager::Get().MakeDirectory(*FullDirectory, /*Tree*/ false))
			{
				return {};
			}
			return FScopedDirectory(FullDirectory);
		}

		~FScopedDirectory()
		{
			// Directory is empty after a move, and there is nothing to delete
			if (Directory.IsEmpty())
			{
				return;
			}

			if (!DeleteTree(Directory))
			{
				UE_LOGF(LogAutomationTestFramework, Error, "The folder %ls was not deleted", *Directory);
			}
		}

		FScopedDirectory(const FScopedDirectory&) = delete;
		FScopedDirectory& operator=(const FScopedDirectory&) = delete;
		FScopedDirectory(FScopedDirectory&&) = default;
		FScopedDirectory& operator=(FScopedDirectory&&) = delete;

		/** Returns the full path of the folder, already normalized for a comparison. */
		const FString& GetDirectory() const { return Directory; }

	private:
		explicit FScopedDirectory(FString InDirectory)
		: Directory(MoveTemp(InDirectory))
		{
		}

		FString Directory;
	};

	/**
	 * Owns one package and the file written by Save, and on destruction marks the package as garbage, deletes the
	 * file, and drops the package from CachedEmptyPackages. No garbage is collected here.
	 */
	class FScopedTestPackage
	{
	public:
		explicit FScopedTestPackage(UPackage& InPackage)
		: PackageName(InPackage.GetFName())
		, Package(&InPackage)
		{
		}

		~FScopedTestPackage()
		{
			// PackageName is None after a move, and there is nothing to drop
			if (PackageName.IsNone())
			{
				return;
			}

			// MarkPackageAsGarbage resets the loader, and the file cannot be deleted while the loader is open
			UPackage* CreatedPackage = Package.Get();
			if (CreatedPackage)
			{
				MarkPackageAsGarbage(CreatedPackage);
			}

			// PackageName can name a second package once CreatedPackage was collected or renamed aside, and that
			// second package holds its own loader on the same file
			UPackage* ReloadedPackage = FindPackage(nullptr, *PackageName.ToString());
			if (ReloadedPackage && ReloadedPackage != CreatedPackage)
			{
				MarkPackageAsGarbage(ReloadedPackage);
			}

			DeleteFile();

			// The package can still be in CachedEmptyPackages here, and the next test must start from a clean set
			if (IAssetRegistry* Registry = IAssetRegistry::Get())
			{
				Registry->RemoveEmptyPackage(PackageName);
			}
		}

		FScopedTestPackage(const FScopedTestPackage&) = delete;
		FScopedTestPackage& operator=(const FScopedTestPackage&) = delete;
		FScopedTestPackage& operator=(FScopedTestPackage&&) = delete;

		FScopedTestPackage(FScopedTestPackage&& Other)
		: PackageName(Other.PackageName)
		, Package(Other.Package)
		, Filename(MoveTemp(Other.Filename))
		{
			// PackageName guards the destructor, and a move copies it. Clear it here, so only this object deletes
			// the package and its file
			Other.PackageName = NAME_None;
		}

		/**
		 * Writes the package of this scope to disk, and takes ownership of the file written by SavePackage.
		 * Returns false once garbage collection has destroyed that package.
		 */
		bool Save(UObject* Asset)
		{
			UPackage* PackageToSave = Package.Get();
			if (!PackageToSave)
			{
				return false;
			}

			FString SavedFilename = GetPackageFilename(PackageName);

			FSavePackageArgs SaveArgs;
			SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
			SaveArgs.bSlowTask = false;
			if (!UPackage::SavePackage(PackageToSave, Asset, *SavedFilename, SaveArgs))
			{
				return false;
			}

			Filename = MoveTemp(SavedFilename);
			return true;
		}

		FName GetPackageName() const { return PackageName; }
		const FString& GetFilename() const { return Filename; }

	private:
		/** Deletes the file written by Save, and removes its assets from the Asset Registry. */
		void DeleteFile() const
		{
			// Filename is empty when the package was never saved, and there is no file to delete
			if (Filename.IsEmpty())
			{
				return;
			}

			if (IFileManager::Get().FileExists(*Filename) && !IFileManager::Get().Delete(*Filename))
			{
				UE_LOGF(LogAutomationTestFramework, Error, "The test file %ls was not deleted", *Filename);
				return;
			}

			ForgetFiles({Filename});
		}

		FName PackageName;
		TWeakObjectPtr<UPackage> Package;
		FString Filename;
	};

	/**
	 * Registers a content root, and unregisters it on destruction. No folder is created or deleted here.
	 */
	class FScopedTestMountPoint
	{
	public:
		/** Fails on a root something else already mounted, because such a root can point at the project content. */
		static TOptional<FScopedTestMountPoint> Create(const FString& RootPath, const FString& ContentPath)
		{
			if (FPackageName::MountPointExists(RootPath))
			{
				return {};
			}

			TRefCountPtr<UE::PackageName::IMountPoint> MountPoint = FPackageName::FindOrAddMountPoint(RootPath, ContentPath);
			if (!MountPoint)
			{
				return {};
			}

			FPackageName::RegisterMountPoint(MountPoint);
			return FScopedTestMountPoint(RootPath, MoveTemp(MountPoint));
		}

		~FScopedTestMountPoint()
		{
			// MountPoint is null after a move, and there is nothing to unregister
			if (!MountPoint)
			{
				return;
			}

			// The mount started a gather of this root, and that gather must finish before the root is unregistered
			if (IAssetRegistry* Registry = IAssetRegistry::Get())
			{
				Registry->WaitForCompletion();
			}

			FPackageName::UnRegisterMountPoint(MountPoint);
		}

		FScopedTestMountPoint(const FScopedTestMountPoint&) = delete;
		FScopedTestMountPoint& operator=(const FScopedTestMountPoint&) = delete;
		FScopedTestMountPoint(FScopedTestMountPoint&&) = default;
		FScopedTestMountPoint& operator=(FScopedTestMountPoint&&) = delete;

		const FString& GetRootPath() const { return RootPath; }

	private:
		FScopedTestMountPoint(const FString& InRootPath, TRefCountPtr<UE::PackageName::IMountPoint>&& InMountPoint)
		: RootPath(InRootPath)
		, MountPoint(MoveTemp(InMountPoint))
		{
		}

		FString RootPath;
		TRefCountPtr<UE::PackageName::IMountPoint> MountPoint;
	};

public:
	explicit FAssetRegistryTestHelper(FAutomationTestBase& InTest)
		: Test(InTest)
		, AssetRegistry(IAssetRegistry::GetChecked())
	{
	}

	~FAssetRegistryTestHelper()
	{
		// The gatherer warns when it opens a file that is already gone, so every queued scan finishes before the deletes below
		WaitForDirectoryChangeNotifications();
		AssetRegistry.WaitForCompletion();

		TArray<FString> PackageFilenames;
		for (const FScopedTestPackage& CreatedPackage : CreatedPackages)
		{
			if (!CreatedPackage.GetFilename().IsEmpty())
			{
				PackageFilenames.Add(CreatedPackage.GetFilename());
			}
		}

		CreatedPackages.Empty();
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

		// The destructor of FScopedTestPackage deleted these files, and the watcher reports each delete on the OS
		// schedule. The wait below keeps that report out of the next test
		for (const FString& PackageFilename : PackageFilenames)
		{
			if (!IFileManager::Get().FileExists(*PackageFilename))
			{
				ExpectFileChangeNotification(PackageFilename, FFileChangeData::FCA_Removed);
			}
		}
		WaitForDirectoryChangeNotifications();
		AssetRegistry.WaitForCompletion();

		const TArray<FWatchedDirectory> RemainingWatches = WatchedDirectories;
		for (const FWatchedDirectory& WatchedDirectory : RemainingWatches)
		{
			// This call will mutate WatchedDirectories
			StopWatching(WatchedDirectory.ComparableDirectory);
		}

		// A mounted content root must be unregistered before its folder is deleted
		CreatedMountPoints.Empty();

		// The folders are destroyed in the order they were created
		CreatedDirectories.Empty();
	}

	FAssetRegistryTestHelper(const FAssetRegistryTestHelper&) = delete;
	FAssetRegistryTestHelper& operator=(const FAssetRegistryTestHelper&) = delete;

	//~ Scratch root directories

	/**
	 * Creates the scratch root directory under the given folder, and deletes it on teardown. The name comes from
	 * GetScratchDirectoryName and is appended here, so no caller can point this at a folder of real content. The
	 * folder is deleted here too, so it always starts out empty even after a crashed run. A second call for the
	 * same parent returns the same folder and does nothing else.
	 *
	 * @param ParentDirectory Local path of the parent of the scratch root directory, full or relative.
	 *        Example: FPaths::ProjectIntermediateDir()
	 * @return The full local path of the scratch root directory, or the empty string when it was not created.
	 */
	FString CreateScratchRootDirectory(const FString& ParentDirectory)
	{
		if (ParentDirectory.IsEmpty())
		{
			Test.AddError(TEXT("CreateScratchRootDirectory was called with no parent folder"));
			return FString();
		}

		// A scratch root directory cannot go through CreateDirectory, because EnsureUnderCreatedDirectory would
		// refuse it
		const FString FullDirectory = MakeComparableDirectory(ParentDirectory) / GetScratchDirectoryName();
		if (FindCreatedDirectory(FullDirectory))
		{
			return FullDirectory;
		}

		if (!DeleteTree(FullDirectory))
		{
			Test.AddError(FString::Printf(
				TEXT("The scratch root directory %s was left behind by an earlier run and was not deleted. It still holds %s"),
				*FullDirectory,
				*FindFirstFileUnder(FullDirectory)));
			return FString();
		}

		return AddCreatedDirectory(FullDirectory) ? FullDirectory : FString();
	}

	/**
	 * Creates the scratch root directory in the folder of a content root, and returns its LongPackageName path.
	 * This is CreateScratchRootDirectory addressed by LongPackageName instead of by local path.
	 *
	 * @param ContentRootPath LongPackageName root of a content root. It must be mounted already, with a leading
	 *        and a trailing slash. Example: /Game/
	 * @return The LongPackageName path of the scratch root directory, with no trailing slash, or the empty string
	 *         when it was not created. Example: /Game/<GetScratchDirectoryName>
	 */
	FString CreateScratchRootDirectoryByPackagePath(const FString& ContentRootPath)
	{
		const FString ContentRootDirectory = TryGetContentRootDirectory(ContentRootPath);
		if (ContentRootDirectory.IsEmpty())
		{
			Test.AddError(FString::Printf(TEXT("CreateScratchRootDirectoryByPackagePath was called with %s, "
				"which is not mounted"), *ContentRootPath));
			return FString();
		}

		if (CreateScratchRootDirectory(ContentRootDirectory).IsEmpty())
		{
			return FString();
		}

		return ContentRootPath / GetScratchDirectoryName();
	}

	//~ Content roots

	/**
	 * Returns the local folder read by a content root.
	 *
	 * @param RootPath LongPackageName root of a content root, with a leading and a trailing slash.
	 *        Example: /Game/
	 * @return The full local folder, or the empty string when no mounted root matches RootPath.
	 */
	static FString TryGetContentRootDirectory(const FString& RootPath)
	{
		// LongPackageNameToFilename is fatal on an unmounted root, and RootPath may not be mounted yet
		FString Directory;
		if (!FPackageName::TryConvertLongPackageNameToFilename(RootPath, Directory))
		{
			return FString();
		}

		return FPaths::ConvertRelativePathToFull(Directory);
	}

	/**
	 * Creates the folder of a content root, registers a mount point, and starts watching the folder. Nothing is
	 * created, mounted or watched when something else already mounted the root.
	 *
	 * @param RootPath LongPackageName root of the MountPoint, with a leading and a trailing slash. Its name must
	 *        come from MakeTokenizedName. Example: /<NameToken>_PluginName/
	 * @param ContentPath Local folder read by the MountPoint, which sits under a scratch root directory.
	 *        Examples: ../../../Engine/Content, d:\FullPathToUnreal\Engine\Plugins\PluginName
	 * @return True when this helper owns the root. On false nothing was mounted, and a file written under that
	 *         root would never be deleted.
	 */
	bool MountAndWatchContentRoot(const FString& RootPath, const FString& ContentPath)
	{
		// A real plugin of that name would find its own root taken when it mounts later in this session
		if (!RootPath.Contains(NameToken))
		{
			Test.AddError(FString::Printf(TEXT("MountAndWatchContentRoot was called with %s, which does not carry "
				"the name token. Pass MakeRootPath(MakeTokenizedName(Name))."), *RootPath));
			return false;
		}

		if (FPackageName::MountPointExists(RootPath))
		{
			Test.AddError(FString::Printf(TEXT("MountAndWatchContentRoot was called with %s, which something "
				"else already mounted"), *RootPath));
			return false;
		}

		// The Asset Registry watches the folder of every root it mounts, and a watch needs the folder on disk
		if (!CreateDirectory(ContentPath))
		{
			return false;
		}

		TOptional<FScopedTestMountPoint> MountPoint = FScopedTestMountPoint::Create(RootPath, ContentPath);
		if (!Test.TestTrue(FString::Printf(TEXT("%s is mounted"), *RootPath),
			MountPoint.IsSet()))
		{
			return false;
		}
		CreatedMountPoints.Add(MoveTemp(MountPoint.GetValue()));

		// The mount starts a gather of the new root
		AssetRegistry.WaitForCompletion();

		// The directory watcher notifies the Asset Registry of a new file in this folder. A watch on the same
		// folder is how this helper detects that same notification
		StartWatching(ContentPath);

		return true;
	}

	/**
	 * Unregisters a mount point and stops watching its content. Only a mount point that MountAndWatchContentRoot
	 * mounted itself is unregistered. No folder and no file is deleted here, so a remount of the same root reads
	 * the same content back.
	 *
	 * @param RootPath LongPackageName root of the MountPoint, with a leading and a trailing slash.
	 *        Examples: /Engine/, /PluginName/
	 * @param ContentPath Local folder read by the MountPoint.
	 *        Examples: ../../../Engine/Content, d:\FullPathToUnreal\Engine\Plugins\PluginName
	 */
	void UnmountAndUnwatchContentRoot(const FString& RootPath, const FString& ContentPath)
	{
		StopWatching(ContentPath);

		const int32 Index = CreatedMountPoints.IndexOfByPredicate([&RootPath](const FScopedTestMountPoint& MountPoint)
		{
			return MountPoint.GetRootPath() == RootPath;
		});

		if (Index != INDEX_NONE)
		{
			CreatedMountPoints.RemoveAt(Index);
		}
	}

	//~ Packages

	/**
	 * Creates an empty package and records it, so the destructor drops it again.
	 */
	UPackage* CreateEmptyPackageByName(const FString& PackageName)
	{
		if (!EnsureUnderCreatedDirectory(TryGetFullPackageFilename(PackageName)))
		{
			return nullptr;
		}

		if (FindPackage(nullptr, *PackageName))
		{
			Test.AddError(FString::Printf(TEXT("CreateEmptyPackageByName was called with %s, which is already "
				"in memory"), *PackageName));
			return nullptr;
		}

		UPackage* Package = ::CreatePackage(*PackageName);
		Package->MarkAsFullyLoaded();

		CreatedPackages.Emplace(*Package);

		return Package;
	}

	UObject* AddAssetToPackage(UPackage* Package, const UClass* AssetClass, FName AssetName)
	{
		return NewObject<UObject>(Package, AssetClass, AssetName, RF_Public | RF_Standalone);
	}

	/**
	 * Writes the package to disk and synchronizes the Asset Registry. The package must come from
	 * CreateEmptyPackageByName, because the record made there owns the file this call writes.
	 */
	bool SaveAssetToDisk(UPackage* Package, UObject* Asset)
	{
		FScopedTestPackage* TestPackage = FindCreatedPackage(Package ? Package->GetFName() : NAME_None);
		if (!TestPackage)
		{
			Test.AddError(FString::Printf(TEXT("SaveAssetToDisk was called with %s, which CreateEmptyPackageByName "
				"did not create"), *GetNameSafe(Package)));
			return false;
		}

		if (!Test.TestTrue(FString::Printf(TEXT("Package %s was saved"), *GetNameSafe(Package)),
			TestPackage->Save(Asset)))
		{
			return false;
		}
		const FString Filename = TestPackage->GetFilename();

		// The directory watcher reports this new file on the OS schedule. That report takes the package out of
		// CachedEmptyPackages and logs the warning below
		ExpectFileChangeNotification(Filename, FFileChangeData::FCA_Added);
		Test.AddExpectedMessage(TEXT("was marked as deleted in editor, but has been modified on disk"),
			ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1, /*IsRegex*/ false);

		// SavePackage does not notify the Asset Registry, so the new file is rescanned here
		AssetRegistry.ScanFilesSynchronous({Filename}, /*bForceRescan*/ true);

		return true;
	}

	/** Marks the package as garbage, collects garbage, and returns true when the package has left memory. Clears Package. */
	bool UnloadPackage(UPackage*& Package)
	{
		if (!Package)
		{
			Test.AddError(TEXT("UnloadPackage was called with no package"));
			return false;
		}

		TWeakObjectPtr<UPackage> WeakPackage = Package;
		MarkPackageAsGarbage(Package);
		Package = nullptr;
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

		return Test.TestNull(TEXT("The package has been destroyed after GC"), WeakPackage.GetEvenIfUnreachable());
	}

	//~ Folders and files

	/**
	 * Creates the folder of a package path on disk. See CreateDirectory
	 *
	 * @param PackagePath LongPackageName path of the folder, with a leading and no trailing slash. It must sit
	 *        inside a scratch root directory. Example: /Game/<GetScratchDirectoryName>/MyFolder
	 * @return True when the folder is on disk. False when it sits outside every scratch root directory, or was
	 *         not created.
	 */
	bool CreateDirectoryByPackagePath(const FString& PackagePath)
	{
		if (PackagePath.IsEmpty())
		{
			Test.AddError(TEXT("CreateDirectoryByPackagePath was called with no package path"));
			return false;
		}

		return CreateDirectory(PackagePathToFullDirectory(PackagePath));
	}

	/**
	 * Creates a local folder, one level at a time, up to and including the folder named here. Every level created
	 * here is deleted again with everything under it on teardown. A level that is already on disk is left as it
	 * is, and is not deleted.
	 *
	 * @param Directory Local path of the folder, full or relative. It must sit inside a scratch root directory,
	 *        which CreateScratchRootDirectory creates.
	 * @return True when the folder is on disk. False when it sits outside every scratch root directory, or was
	 *         not created.
	 */
	bool CreateDirectory(const FString& Directory)
	{
		if (Directory.IsEmpty())
		{
			Test.AddError(TEXT("CreateDirectory was called with no path"));
			return false;
		}

		const FString FullDirectory = MakeComparableDirectory(Directory);
		if (!EnsureUnderCreatedDirectory(FullDirectory))
		{
			return false;
		}

		// The missing levels are collected from the deepest one upwards. The walk ends at the scratch root
		// directory at the latest, because EnsureUnderCreatedDirectory passed and that folder is on disk
		TArray<FString> MissingDirectories;
		for (FString Level = FullDirectory;
			!Level.IsEmpty() && !IFileManager::Get().DirectoryExists(*Level);
			Level = FPaths::GetPath(Level))
		{
			MissingDirectories.Add(Level);
		}

		// Each level is created on its own and recorded on its own, so the teardown deletes exactly the folders
		// created here
		for (int32 Index = MissingDirectories.Num() - 1; Index >= 0; --Index)
		{
			if (!AddCreatedDirectory(MissingDirectories[Index]))
			{
				return false;
			}
		}

		return true;
	}

	/**
	 * Writes a file, overwriting one of that name left by a crashed run. The folder is not created here, so run
	 * CreateDirectory first.
	 *
	 * @param Filename Local path of the file, full or relative. It must sit inside a scratch root directory.
	 * @param Contents Text written to the file.
	 * @return True when the file is on disk. False when it sits outside every scratch root directory, or was not
	 *         written.
	 */
	bool CreateFile(const FString& Filename, const FString& Contents)
	{
		if (Filename.IsEmpty())
		{
			Test.AddError(TEXT("CreateFile was called with no path"));
			return false;
		}

		const FString FullFilename = FPaths::ConvertRelativePathToFull(Filename);
		if (!EnsureUnderCreatedDirectory(FullFilename))
		{
			return false;
		}

		return Test.TestTrue(FString::Printf(TEXT("File %s was created"), *FullFilename),
			FFileHelper::SaveStringToFile(Contents, *FullFilename));
	}

	//~ Directory watcher

	/**
	 * Starts watching the directory for file changes. The Asset Registry registered its own callback first,
	 * and therefore reads a change before this one does.
	 */
	void StartWatching(const FString& Directory)
	{
		if (Directory.IsEmpty())
		{
			Test.AddError(TEXT("StartWatching was called with no path"));
			return;
		}

		IDirectoryWatcher* Watcher = GetDirectoryWatcherModule().Get();
		if (!Watcher)
		{
			return;
		}

		// StopWatching unregisters one callback per folder. A second callback on the same folder would outlive
		// this helper, and the watcher would keep calling it
		const FString ComparableDirectory = MakeComparableFilename(Directory);
		if (FindWatchedDirectoryIndex(ComparableDirectory) != INDEX_NONE)
		{
			Test.AddError(FString::Printf(TEXT("StartWatching was called twice for %s"), *Directory));
			return;
		}

		// RegisterDirectoryChangedCallback_Handle fails on a folder that does not exist. A change recorded under
		// an unwatched folder then waits for a notification that never arrives
		FDelegateHandle Handle;
		if (!Test.TestTrue(*FString::Printf(TEXT("%s is watched"), *Directory),
			Watcher->RegisterDirectoryChangedCallback_Handle(ComparableDirectory,
				IDirectoryWatcher::FDirectoryChanged::CreateRaw(this, &FAssetRegistryTestHelper::OnDirectoryChanged),
				Handle, IDirectoryWatcher::WatchOptions::IncludeDirectoryChanges)))
		{
			return;
		}

		WatchedDirectories.Add({ComparableDirectory, Handle});
	}

	void StopWatching(const FString& Directory)
	{
		if (Directory.IsEmpty())
		{
			Test.AddError(TEXT("StopWatching was called with no path"));
			return;
		}

		const int32 Index = FindWatchedDirectoryIndex(MakeComparableFilename(Directory));
		if (Index == INDEX_NONE)
		{
			return;
		}

		const FWatchedDirectory WatchedDirectory = WatchedDirectories[Index];
		WatchedDirectories.RemoveAt(Index);

		// The changes pending under this folder are dropped first. The wait below then only covers the folders
		// that stay watched
		DropPendingNotificationsUnder(WatchedDirectory.ComparableDirectory);
		WaitForDirectoryChangeNotifications();

		if (IDirectoryWatcher* Watcher = GetDirectoryWatcherModule().Get())
		{
			Watcher->UnregisterDirectoryChangedCallback_Handle(WatchedDirectory.ComparableDirectory,
				WatchedDirectory.Handle);
		}
	}

	/**
	 * Fakes a file change, so the Asset Registry handles one without anything happening on disk. The folder of
	 * the package must already be watched by StartWatching, or WaitForDirectoryChangeNotifications will not
	 * wait for this change.
	 */
	void InjectFileChangeNotification(FName PackageName, FFileChangeData::EFileChangeAction Action)
	{
		const FString Filename = GetPackageFilename(PackageName);

		ExpectFileChangeNotification(Filename, Action);
		GetDirectoryWatcherModule().RegisterExternalChanges({FFileChangeData(Filename, Action)});
	}

	/** Ticks the directory watcher until the Asset Registry has consumed every change in FileChangesPendingNotification. */
	void WaitForDirectoryChangeNotifications()
	{
		IDirectoryWatcher* Watcher = GetDirectoryWatcherModule().Get();
		if (!Watcher || FileChangesPendingNotification.IsEmpty())
		{
			return;
		}

		constexpr double TimeoutSeconds = 10.0;
		const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
		while (!FileChangesPendingNotification.IsEmpty())
		{
			Watcher->Tick(-1.0f);

			if (FPlatformTime::Seconds() > Deadline)
			{
				Test.AddError(FString::Printf(
					TEXT("The directory watcher never notified the test of %d file change(s) in %.0f seconds. A later test may see them."),
					FileChangesPendingNotification.Num(), TimeoutSeconds));
				FileChangesPendingNotification.Reset();
				return;
			}

			FPlatformProcess::Sleep(0.01f);
		}

		Watcher->Tick(-1.0f);
	}

	//~ Queries

	/** Counts the assets of this package in the disk cache. No asset is returned for a package in CachedEmptyPackages. */
	int32 CountAssetsOnDisk(FName PackageName) const
	{
		return GetAssetNamesOnDisk(PackageName).Num();
	}

	/** Counts the assets recorded for this package, in memory or on disk. */
	int32 CountAssetsInMemoryAndOnDisk(FName PackageName) const
	{
		return GetAssetNamesInMemoryAndOnDisk(PackageName).Num();
	}

	/** Returns the names of the assets of this package in the disk cache. No asset is returned for a package in CachedEmptyPackages. */
	TArray<FName> GetAssetNamesOnDisk(FName PackageName) const
	{
		return GetAssetNames(PackageName, /*bIncludeOnlyOnDiskAssets*/ true);
	}

	/** Returns the assets recorded for this package, in memory or on disk. */
	TArray<FAssetData> GetAssetsInMemoryAndOnDisk(FName PackageName) const
	{
		return GetAssets(PackageName, /*bIncludeOnlyOnDiskAssets*/ false);
	}

	/**
	 * Returns the names of the assets recorded for this package, in memory or on disk. An asset in memory is only
	 * found while it has RF_Public. The disk pass skips a package as soon as the in-memory pass found an asset in
	 * it. No other asset of that package is therefore found on disk.
	 */
	TArray<FName> GetAssetNamesInMemoryAndOnDisk(FName PackageName) const
	{
		return GetAssetNames(PackageName, /*bIncludeOnlyOnDiskAssets*/ false);
	}

	bool IsCachedEmptyPackage(FName PackageName) const
	{
		return AssetRegistry.GetCachedEmptyPackagesCopy().Contains(PackageName);
	}

	IAssetRegistry& GetAssetRegistry() const
	{
		return AssetRegistry;
	}

private:
	/** Returns the folder, or null when this helper did not create it. */
	const FScopedDirectory* FindCreatedDirectory(const FString& FullDirectory) const
	{
		return CreatedDirectories.FindByPredicate([&FullDirectory](const FScopedDirectory& CreatedDirectory)
		{
			return CreatedDirectory.GetDirectory() == FullDirectory;
		});
	}

	/**
	 * Creates one folder and records it, so the teardown deletes it with everything under it. The parent folder
	 * must already be on disk, because only the one folder named here is created.
	 */
	bool AddCreatedDirectory(const FString& FullDirectory)
	{
		TOptional<FScopedDirectory> CreatedDirectory = FScopedDirectory::Create(FullDirectory);
		if (!CreatedDirectory)
		{
			// The file system failed, and no assertion of this test is answered by that failure
			Test.AddError(FString::Printf(TEXT("The folder %s was not created"), *FullDirectory));
			return false;
		}

		CreatedDirectories.Add(MoveTemp(CreatedDirectory.GetValue()));
		return true;
	}

	/** Returns the index of the watch on this folder, or INDEX_NONE when this helper does not watch it. */
	int32 FindWatchedDirectoryIndex(const FString& ComparableDirectory) const
	{
		return WatchedDirectories.IndexOfByPredicate(
			[&ComparableDirectory](const FWatchedDirectory& WatchedDirectory)
			{
				return WatchedDirectory.ComparableDirectory == ComparableDirectory;
			});
	}

	/**
	 * Reports an error unless the path sits under a folder this helper created. Every such folder is a scratch
	 * directory or sits inside one, and a path outside them all can point at the project content.
	 */
	bool EnsureUnderCreatedDirectory(const FString& FullPath)
	{
		if (FullPath.IsEmpty())
		{
			Test.AddError(TEXT("A path resolved to nothing, so no folder of this helper holds it"));
			return false;
		}

		const FString ComparablePath = MakeComparableFilename(FullPath);
		if (!CreatedDirectories.ContainsByPredicate( [&ComparablePath](const FScopedDirectory& CreatedDirectory)
			{
				return IsUnderDirectory(ComparablePath, CreatedDirectory.GetDirectory());
			}))
		{
			Test.AddError(FString::Printf(TEXT("%s sits under no folder created by this helper"), *FullPath));
			return false;
		}

		return true;
	}

	/** Returns the full local path of the file of the package, or the empty string when its root is not mounted. */
	static FString TryGetFullPackageFilename(const FString& PackageName)
	{
		FString Filename;
		if (!FPackageName::TryConvertLongPackageNameToFilename(PackageName, Filename, FPackageName::GetAssetPackageExtension()))
		{
			return FString();
		}

		return FPaths::ConvertRelativePathToFull(Filename);
	}

	/** Records a change made to the file, which WaitForDirectoryChangeNotifications then waits for. */
	void ExpectFileChangeNotification(const FString& Filename, FFileChangeData::EFileChangeAction Action)
	{
		const FString ComparableFilename = MakeComparableFilename(Filename);
		for (const FWatchedDirectory& WatchedDirectory : WatchedDirectories)
		{
			if (IsUnderDirectory(ComparableFilename, WatchedDirectory.ComparableDirectory))
			{
				FileChangesPendingNotification.Add(ComparableFilename, Action);
				return;
			}
		}
	}

	/**
	 * Converts a LongPackageName path into the full local path of its folder. Returns the empty string when the
	 * path has no local folder, because an empty path would otherwise convert to the working directory.
	 */
	static FString PackagePathToFullDirectory(const FString& PackagePath)
	{
		FString Directory;
		if (PackagePath.IsEmpty() || !FPackageName::TryConvertLongPackageNameToFilename(PackagePath, Directory)
			|| Directory.IsEmpty())
		{
			return FString();
		}

		return FPaths::ConvertRelativePathToFull(Directory);
	}

	/** Returns the record of the created package, or null when this helper did not create that package. */
	FScopedTestPackage* FindCreatedPackage(FName PackageName)
	{
		if (PackageName.IsNone())
		{
			return nullptr;
		}

		return CreatedPackages.FindByPredicate([PackageName](const FScopedTestPackage& TestPackage)
		{
			return TestPackage.GetPackageName() == PackageName;
		});
	}

	static FString MakeComparableFilename(const FString& Filename)
	{
		FString Result = FPaths::ConvertRelativePathToFull(Filename);
		FPaths::NormalizeFilename(Result);
		return Result;
	}

	/** Returns true when the filename is the folder itself, or a file under the folder. */
	static bool IsUnderDirectory(const FString& ComparableFilename, const FString& ComparableDirectory)
	{
		if (!ComparableFilename.StartsWith(ComparableDirectory))
		{
			return false;
		}

		// A folder path can arrive without a trailing separator. StartsWith alone would then also match a
		// sibling folder whose name starts with this one, such as ContentBackup beside Content
		return ComparableFilename.Len() == ComparableDirectory.Len()
			|| ComparableDirectory.EndsWith(TEXT("/"))
			|| ComparableFilename[ComparableDirectory.Len()] == TEXT('/');
	}

	static bool DoesNotificationMatch(FFileChangeData::EFileChangeAction PendingAction,
		FFileChangeData::EFileChangeAction NotifiedAction)
	{
		if (PendingAction == FFileChangeData::FCA_Added)
		{
			// The OS reports the write of a file that already exists as FCA_Modified
			return NotifiedAction == FFileChangeData::FCA_Added || NotifiedAction == FFileChangeData::FCA_Modified;
		}

		return NotifiedAction == PendingAction;
	}

	static FDirectoryWatcherModule& GetDirectoryWatcherModule()
	{
		return FModuleManager::LoadModuleChecked<FDirectoryWatcherModule>(TEXT("DirectoryWatcher"));
	}

	void DropPendingNotificationsUnder(const FString& ComparableDirectory)
	{
		for (auto It = FileChangesPendingNotification.CreateIterator(); It; ++It)
		{
			if (IsUnderDirectory(It.Key(), ComparableDirectory))
			{
				It.RemoveCurrent();
			}
		}
	}

	void OnDirectoryChanged(const TArray<FFileChangeData>& FileChanges)
	{
		for (const FFileChangeData& FileChange : FileChanges)
		{
			if (FileChange.Action == FFileChangeData::FCA_RescanRequired)
			{
				// The watcher dropped changes and requested a rescan of one folder instead. Filename is that
				// folder, and no notification arrives for the files pending under it
				DropPendingNotificationsUnder(MakeComparableFilename(FileChange.Filename));
				continue;
			}

			const FString ChangedFilename = MakeComparableFilename(FileChange.Filename);
			const FFileChangeData::EFileChangeAction* PendingAction = FileChangesPendingNotification.Find(ChangedFilename);
			if (PendingAction && DoesNotificationMatch(*PendingAction, FileChange.Action))
			{
				FileChangesPendingNotification.Remove(ChangedFilename);
			}
		}
	}

	TArray<FAssetData> GetAssets(FName PackageName, bool bIncludeOnlyOnDiskAssets) const
	{
		TArray<FAssetData> Assets;
		AssetRegistry.GetAssetsByPackageName(PackageName, Assets, bIncludeOnlyOnDiskAssets);
		return Assets;
	}

	TArray<FName> GetAssetNames(FName PackageName, bool bIncludeOnlyOnDiskAssets) const
	{
		TArray<FName> AssetNames;
		Algo::Transform(GetAssets(PackageName, bIncludeOnlyOnDiskAssets), AssetNames, &FAssetData::AssetName);
		return AssetNames;
	}

	FAutomationTestBase& Test;
	IAssetRegistry& AssetRegistry;

	/** The packages created by CreateEmptyPackageByName, each owning the file written by SaveAssetToDisk */
	TArray<FScopedTestPackage> CreatedPackages;
	/**
	 * Every folder created by CreateScratchRootDirectory and CreateDirectory, in the order they were created, so
	 * a scratch root directory always comes before the folders inside it. Each one is deleted with everything under it.
	 */
	TArray<FScopedDirectory> CreatedDirectories;
	/** The content roots registered by MountAndWatchContentRoot */
	TArray<FScopedTestMountPoint> CreatedMountPoints;
	/**
	 * File changes made on disk that the directory watcher has not delivered yet, keyed by full path. The value
	 * is the last change made to that file, so a write followed by a delete waits for the delete. A file outside
	 * every watched folder is not recorded, because no notification would ever arrive for it.
	 */
	TMap<FString, FFileChangeData::EFileChangeAction> FileChangesPendingNotification;
	/** The folders watched by StartWatching */
	TArray<FWatchedDirectory> WatchedDirectories;
};

} // namespace UE::AssetRegistry::Tests

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
