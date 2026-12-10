// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/EntityMetaDataTestContentFolder.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "FileHelpers.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "Misc/Paths.h"
#include "PackageTools.h"
#include "Settings/LevelEditorViewportSettings.h"
#include "Tests/EntityMetaDataTestUtils.h"
#include "UncontrolledChangelistsModule.h"
#include "UncontrolledChangelistState.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectIterator.h"

namespace UE::EntityMetaData::Tests
{

FScopedSourceControlOff::FScopedSourceControlOff()
{
	ISourceControlModule& SourceControl = ISourceControlModule::Get();
	if (SourceControl.IsEnabled())
	{
		ProviderToRestore = SourceControl.GetProvider().GetName();
		bWasAvailable = SourceControl.GetProvider().IsAvailable();
		SourceControl.SetProvider(FName(TEXT("None")));
	}
}

FScopedSourceControlOff::~FScopedSourceControlOff()
{
	if (!ProviderToRestore.IsNone())
	{
		ISourceControlModule& SourceControl = ISourceControlModule::Get();
		SourceControl.SetProvider(ProviderToRestore);
		if (bWasAvailable)
		{
			SourceControl.GetProvider().Login(FString(), EConcurrency::Asynchronous);
		}
	}
}

namespace ContentFolder
{

/** The parent of every test's folder. */
static const TCHAR* const RootPackagePath = TEXT("/Game/EntityMetaDataTests");

/**
 * The lock of this project's test folders, held while a test makes its folders or deletes them with their empty parents: editors running
 * other tests on the project at the same time share the parents. Named by the project's folder, so that two projects never wait on each
 * other.
 */
static FString GetLockName()
{
	return FString::Printf(TEXT("EntityMetaDataTestFolders_%08x"), GetTypeHash(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir())));
}

/** The project's content folder on disk, without a trailing slash. */
static FString GetContentDir()
{
	FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir());
	FPaths::NormalizeDirectoryName(Dir);
	return Dir;
}

/**
 * The folders on disk of InPackagePath, a folder below /Game/: its own, and its twins in the external objects and external actors folders,
 * where the engine saves the external packages of its maps and prefabs (one file per entity or actor).
 */
static TArray<FString> GetFoldersOnDisk(const FString& InPackagePath)
{
	const FString Relative = InPackagePath.RightChop(FString(TEXT("/Game/")).Len());
	const FString ContentDir = GetContentDir();
	return { ContentDir / Relative, ContentDir / FPackagePath::GetExternalObjectsFolderName() / Relative, ContentDir / FPackagePath::GetExternalActorsFolderName() / Relative };
}

/**
 * Unloads every package of InPackagePath in memory (Utils::IsOwnedTestPackage: the external packages included), after a new blank map when
 * the editor's map is one of them, and removes their assets from the asset registry. False when a package did not unload (OutError says
 * why); true when there was none.
 */
static bool UnloadPackagesUnder(const FString& InPackagePath, bool bInNewBlankMap, FText& OutError)
{
	if (bInNewBlankMap)
	{
		UEditorLoadingAndSavingUtils::NewBlankMap(/*bSaveExistingMap*/ false);
	}
	TArray<UPackage*> ToUnload;
	const auto FindPackages = [&InPackagePath, &ToUnload]()
	{
		ToUnload.Reset();
		for (TObjectIterator<UPackage> It; It; ++It)
		{
			if (Utils::IsOwnedTestPackage(**It, { InPackagePath }))
			{
				It->SetDirtyFlag(false);
				ToUnload.Add(*It);
			}
		}
	};
	FindPackages();
	if (ToUnload.IsEmpty())
	{
		return true;
	}
	if (!bInNewBlankMap)
	{
		// A package of the folder in memory at the start: the editor's map may be one of them
		UEditorLoadingAndSavingUtils::NewBlankMap(/*bSaveExistingMap*/ false);
		// The new map collects garbage, which can destroy the previous map's packages: they are listed again
		FindPackages();
		if (ToUnload.IsEmpty())
		{
			return true;
		}
	}
	// The asset registry forgets the folder's assets, which are about to leave the disk
	for (UPackage* Package : ToUnload)
	{
		ForEachObjectWithPackage(Package, [](UObject* Object)
		{
			if (Object->IsAsset())
			{
				FAssetRegistryModule::AssetDeleted(Object);
			}
			return true;
		}, EGetObjectsFlags::None);
	}
	return UPackageTools::UnloadPackages(ToUnload, OutError, /*bUnloadDirtyPackages*/ true);
}

/** Whether InFilename, a full path, is in one of InFolders (full paths, without a trailing slash). */
static bool IsFileUnder(const FString& InFilename, TConstArrayView<FString> InFolders)
{
	FString Filename = FPaths::ConvertRelativePathToFull(InFilename);
	FPaths::NormalizeFilename(Filename);
	return InFolders.ContainsByPredicate([&Filename](const FString& Folder) { return Filename.StartsWith(Folder + TEXT("/"), ESearchCase::IgnoreCase); });
}

/**
 * Removes the files of InFolders (full paths) from the default uncontrolled changelist. The editor adds every file it saves or deletes
 * without source control to that changelist and writes the list to the project's saved folder at each change, so each test would add its
 * files to a list that only grows.
 */
static void RemoveFromDefaultUncontrolledChangelist(TConstArrayView<FString> InFolders)
{
	if (!FUncontrolledChangelistsModule::IsAvailable())
	{
		return;
	}
	FUncontrolledChangelistsModule& Module = FUncontrolledChangelistsModule::Get();
	const FUncontrolledChangelistStatePtr State = Module.GetDefaultChangelistState();
	if (!State.IsValid())
	{
		return;
	}
	bool bRemoved = false;
	for (TSet<FSourceControlStateRef>::TIterator It(State->Files); It; ++It)
	{
		if (IsFileUnder((*It)->GetFilename(), InFolders))
		{
			It.RemoveCurrent();
			bRemoved = true;
		}
	}
	for (TSet<FString>* Filenames : { &State->OfflineFiles, &State->DeletedOfflineFiles })
	{
		for (TSet<FString>::TIterator It(*Filenames); It; ++It)
		{
			if (IsFileUnder(*It, InFolders))
			{
				It.RemoveCurrent();
				bRemoved = true;
			}
		}
	}
	if (bRemoved)
	{
		Module.HandleChangelistStateModified();
	}
}

/**
 * Removes the maps of InPackagePath from the level editor's per-map viewport settings, and saves the settings once when one was removed. The
 * level editor stores the viewport settings of every map it opens, in headless runs too, and never removes them, so each test map would add
 * an entry to a settings file rewritten at every map change.
 */
static void RemoveEditorViews(const FString& InPackagePath)
{
	ULevelEditorViewportSettings* Settings = GetMutableDefault<ULevelEditorViewportSettings>();
	bool bRemoved = false;
	for (auto It = Settings->EditorViews.CreateIterator(); It; ++It)
	{
		if (Utils::IsPackageNameUnder(It->Key.ToSoftObjectPath().GetLongPackageName(), InPackagePath))
		{
			It.RemoveCurrent();
			bRemoved = true;
		}
	}
	if (bRemoved)
	{
		Settings->SaveConfig();
	}
}

/**
 * Deletes InFolder and everything in it. Another process can hold one of its files open for a moment, without sharing the file's deletion:
 * an editor running other tests on the project reads every package file its directory watcher reports as changed (its asset registry
 * rescans them, and the gatherer opens each file for reading only), so a delete made during that read fails with a sharing violation. The
 * delete is tried again until it succeeds or InTimeoutSeconds pass; a delete that needed more tries is logged, with the files that were
 * held and how long it took. False when the folder is still there after the timeout; OutFilesLeft then names the files still in it.
 */
static bool DeleteFolderTree(const FString& InFolder, double InTimeoutSeconds, TArray<FString>& OutFilesLeft)
{
	IFileManager& FileManager = IFileManager::Get();
	if (FileManager.DeleteDirectory(*InFolder, /*RequireExists*/ false, /*Tree*/ true))
	{
		return true;
	}
	TArray<FString> Held;
	FileManager.FindFilesRecursive(Held, *InFolder, TEXT("*"), /*Files*/ true, /*Directories*/ false);
	const double Start = FPlatformTime::Seconds();
	bool bDeleted = false;
	do
	{
		FPlatformProcess::Sleep(0.01f);
		bDeleted = FileManager.DeleteDirectory(*InFolder, /*RequireExists*/ false, /*Tree*/ true);
	}
	while (!bDeleted && FPlatformTime::Seconds() - Start < InTimeoutSeconds);
	if (bDeleted)
	{
		UE_LOGF(LogTemp, Display, "The folder '%ls' was deleted %.3f s after a first try that left %d file(s) held open by another process: %ls", *InFolder, FPlatformTime::Seconds() - Start, Held.Num(), *FString::Join(Held, TEXT(", ")));
		return true;
	}
	OutFilesLeft.Reset();
	FileManager.FindFilesRecursive(OutFilesLeft, *InFolder, TEXT("*"), /*Files*/ true, /*Directories*/ false);
	return false;
}

/** The package files (.uasset, .umap) in InFolders (full paths) and below, full paths. */
static TArray<FString> FindPackageFiles(TConstArrayView<FString> InFolders)
{
	TArray<FString> Files;
	for (const FString& Folder : InFolders)
	{
		TArray<FString> Found;
		IFileManager::Get().FindFilesRecursive(Found, *Folder, TEXT("*"), /*Files*/ true, /*Directories*/ false);
		for (FString& File : Found)
		{
			if (File.EndsWith(FPackageName::GetAssetPackageExtension()) || File.EndsWith(FPackageName::GetMapPackageExtension()))
			{
				Files.Add(MoveTemp(File));
			}
		}
	}
	return Files;
}

/**
 * Tells the asset registry now that InFiles (package files, full paths) were deleted, as SceneGraph.EntityMetaData.BuildGym does for the
 * previous gym. The directory watcher reports a deletion to the registry at the editor's next frame only, and
 * FAssetRegistryModule::AssetDeleted needs the loaded asset: a file no editor loaded (left by an editor that crashed or was ended, or saved
 * and unloaded by the test) would stay listed for the rest of the frame, while the test saves and loads content at the same paths (loading
 * a level lists its entity packages from the registry, FExternalObjectsOverrideHelper::GetExternalObjectOverrides). A file still on disk
 * is read again.
 */
static void ScanDeletedPackageFiles(const TArray<FString>& InFiles)
{
	if (!InFiles.IsEmpty())
	{
		IAssetRegistry::GetChecked().ScanModifiedAssetFiles(InFiles);
	}
}

/** How long a test's folder may stay undeletable, held by another process, before the test fails. */
static constexpr double FolderDeleteTimeoutSeconds = 10.0;

/** Deletes InFolder when it holds nothing; leaves it otherwise. True when it was deleted. */
static bool DeleteIfEmpty(const FString& InFolder)
{
	bool bEmpty = true;
	IFileManager::Get().IterateDirectory(*InFolder, [&bEmpty](const TCHAR*, bool)
	{
		bEmpty = false;
		return false;
	});
	return bEmpty && IFileManager::Get().DeleteDirectory(*InFolder, /*RequireExists*/ false, /*Tree*/ false);
}

/**
 * Deletes InFiles (full paths of the files of packages under /Temp), then each one's folder when nothing else is left in it, and so on up
 * to, and not including, the folder of the untitled world it belongs to (a folder directly in the project's saved folder, where /Temp is
 * mounted). A world's folder is shared by the editors running at once on the project (each names its untitled worlds Untitled_<N>), so
 * it is never deleted; the folders below it are named after this editor's entities (an entity's name has the suffix unique to the editor
 * session that made it), which no other editor saves into.
 */
static void DeleteTempFiles(TConstArrayView<FString> InFiles)
{
	FString SavedDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
	FPaths::NormalizeDirectoryName(SavedDir);
	for (const FString& File : InFiles)
	{
		IFileManager::Get().Delete(*File, /*RequireExists*/ false, /*EvenReadOnly*/ true, /*Quiet*/ true);
		for (FString Folder = FPaths::GetPath(File); IsFileUnder(Folder, { SavedDir }) && FPaths::GetPath(Folder) != SavedDir; Folder = FPaths::GetPath(Folder))
		{
			if (!DeleteIfEmpty(Folder))
			{
				break;
			}
		}
	}
}

} // namespace ContentFolder

FScopedTestContentFolder::FScopedTestContentFolder(FAutomationTestBase& InTest, const TCHAR* InTestName, bool bInCheckPackageTables)
	: Test(InTest)
	, bCheckPackageTables(bInCheckPackageTables)
	, PackagePath(FString(ContentFolder::RootPackagePath) / InTestName)
	, RunId(FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8))
{
	// What an earlier run left: in memory when that run's end did not unload it, on disk when its editor crashed or was ended
	FText UnloadError;
	if (!ContentFolder::UnloadPackagesUnder(PackagePath, /*bInNewBlankMap*/ false, UnloadError))
	{
		Test.AddError(FString::Printf(TEXT("The content an earlier run left under '%s' did not unload: %s"), *PackagePath, *UnloadError.ToString()));
	}
	const FSystemWideCriticalSection Lock(ContentFolder::GetLockName(), FTimespan::FromSeconds(60.0));
	if (!Lock.IsValid())
	{
		Test.AddError(FString::Printf(TEXT("The lock of the test folders (%s) was not taken within a minute"), *ContentFolder::GetLockName()));
	}
	const TArray<FString> Folders = ContentFolder::GetFoldersOnDisk(PackagePath);
	const TArray<FString> LeftoverFiles = ContentFolder::FindPackageFiles(Folders);
	for (const FString& Folder : Folders)
	{
		TArray<FString> FilesLeft;
		if (IFileManager::Get().DirectoryExists(*Folder) && !ContentFolder::DeleteFolderTree(Folder, ContentFolder::FolderDeleteTimeoutSeconds, FilesLeft))
		{
			Test.AddError(FString::Printf(TEXT("The folder '%s' an earlier run left could not be deleted within %.0f s; files left: %s"), *Folder, ContentFolder::FolderDeleteTimeoutSeconds, *FString::Join(FilesLeft, TEXT(", "))));
		}
		// Made under the lock: a folder that exists is never deleted as an empty parent by another editor's test
		IFileManager::Get().MakeDirectory(*Folder, /*Tree*/ true);
	}
	// The leftovers of an editor that crashed or was ended are not loaded: UnloadPackagesUnder could not tell the registry of them
	ContentFolder::ScanDeletedPackageFiles(LeftoverFiles);
	PackageSavedHandle = UPackage::PackageSavedWithContextEvent.AddLambda([this](const FString& InFilename, UPackage* InPackage, FObjectPostSaveContext)
	{
		if (InPackage != nullptr && InPackage->GetName().StartsWith(TEXT("/Temp/")))
		{
			FString Filename = FPaths::ConvertRelativePathToFull(InFilename);
			FPaths::NormalizeFilename(Filename);
			TempFilesSaved.AddUnique(MoveTemp(Filename));
		}
	});
}

FScopedTestContentFolder::~FScopedTestContentFolder()
{
	const TArray<FString> Folders = ContentFolder::GetFoldersOnDisk(PackagePath);
#if WITH_AUTOMATION_WORKER
	// CheckPackageTablesUnder is defined with the gym readers test, which compiles only with the automation worker
	for (const FString& Folder : Folders)
	{
		if (bCheckPackageTables && IFileManager::Get().DirectoryExists(*Folder))
		{
			Utils::CheckPackageTablesUnder(Test, Folder);
		}
	}
#endif
	// Unloading the test's packages marks them deleted in the editor (FAssetRegistryModule::AssetDeleted): when the directory watcher then
	// reports a file the test saved, the asset registry warns that the package was modified on disk; when it reports it is timing, so any number
	Test.AddExpectedMessagePlain(TEXT("package was marked as deleted in editor, but has been modified on disk"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
	FText UnloadError;
	if (!ContentFolder::UnloadPackagesUnder(PackagePath, /*bInNewBlankMap*/ true, UnloadError))
	{
		Test.AddError(FString::Printf(TEXT("The test's content under '%s' did not unload: %s"), *PackagePath, *UnloadError.ToString()));
	}
	// A file the test saved without loading it, or saved and unloaded, is not told to the registry by UnloadPackagesUnder
	const TArray<FString> PackageFiles = ContentFolder::FindPackageFiles(Folders);
	{
		const FSystemWideCriticalSection Lock(ContentFolder::GetLockName(), FTimespan::FromSeconds(60.0));
		if (!Lock.IsValid())
		{
			Test.AddError(FString::Printf(TEXT("The lock of the test folders (%s) was not taken within a minute"), *ContentFolder::GetLockName()));
		}
		for (const FString& Folder : Folders)
		{
			TArray<FString> FilesLeft;
			if (IFileManager::Get().DirectoryExists(*Folder) && !ContentFolder::DeleteFolderTree(Folder, ContentFolder::FolderDeleteTimeoutSeconds, FilesLeft))
			{
				Test.AddError(FString::Printf(TEXT("The test's folder '%s' could not be deleted within %.0f s; files left: %s"), *Folder, ContentFolder::FolderDeleteTimeoutSeconds, *FString::Join(FilesLeft, TEXT(", "))));
			}
		}
		// The parents, when no other test's folder is left in them: EntityMetaDataTests, then the external objects and actors folders
		for (const FString& Parent : ContentFolder::GetFoldersOnDisk(ContentFolder::RootPackagePath))
		{
			ContentFolder::DeleteIfEmpty(Parent);
		}
		const FString ContentDir = ContentFolder::GetContentDir();
		ContentFolder::DeleteIfEmpty(ContentDir / FPackagePath::GetExternalObjectsFolderName());
		ContentFolder::DeleteIfEmpty(ContentDir / FPackagePath::GetExternalActorsFolderName());
	}
	ContentFolder::ScanDeletedPackageFiles(PackageFiles);
	UPackage::PackageSavedWithContextEvent.Remove(PackageSavedHandle);
	ContentFolder::DeleteTempFiles(TempFilesSaved);
	ContentFolder::RemoveFromDefaultUncontrolledChangelist(Folders);
	ContentFolder::RemoveEditorViews(PackagePath);
	Utils::NotifyPendingPackageChanges();
}

} // namespace UE::EntityMetaData::Tests

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
