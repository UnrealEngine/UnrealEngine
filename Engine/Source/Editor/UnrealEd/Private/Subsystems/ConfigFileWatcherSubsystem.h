// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/Ticker.h"
#include "EditorSubsystem.h"
#include "Hash/xxhash.h"
#include "Misc/TransactionallySafeCriticalSection.h"

#include <atomic>

#include "ConfigFileWatcherSubsystem.generated.h"

class FConfigCacheIni;
class FConfigCommandStream;
class FConfigModificationTracker;
class IPlugin;
struct FFileChangeData;

namespace UE::ConfigFileWatcher
{
	/** The content of a watched config file, as last seen on disk or as last written by the editor */
	struct FConfigFileState
	{
		FXxHash64 ContentHash;
		bool bExists = false;

		bool operator==(const FConfigFileState& Other) const
		{
			return bExists == Other.bExists && (!bExists || ContentHash == Other.ContentHash);
		}
	};

	/** Returns the state for the given file contents, as they are (or will be) stored on disk */
	FConfigFileState MakeConfigFileState(const FString& Contents);

	/** Reads the file and returns its current state on disk */
	FConfigFileState ReadConfigFileState(const FString& Filename);

	/** Returns the absolute, normalized path used to identify a config file */
	FString NormalizeConfigFilename(const FString& Filename);

	/**
	 * Returns true if the file is a Default*.ini or Base*.ini file: the source controlled files the editor loads its settings from
	 * (and writes to, for Default*.ini, when saving settings). Engine/Config/Base.ini itself is excluded, since it can't be reloaded.
	 */
	bool IsWatchedConfigFilename(const FString& Filename);

	/** Gathers the normalized names of all watched (Default*.ini and Base*.ini) files that are a static or dynamic layer of a branch of the config system */
	void GatherLoadedWatchedConfigFiles(FConfigCacheIni& ConfigSystem, TSet<FString>& OutFilenames);

	/** Parses a config file from disk into a layer, the same way the config system does. Returns false (and an empty layer) if the file doesn't exist */
	bool ReadConfigLayerFromDisk(const FString& Filename, FConfigCommandStream& OutLayer);

	/**
	 * Re-reads the given config files from disk into every branch of the config system that has them as a static or dynamic layer,
	 * and rebuilds the values of those branches. Saved (user) layers and commandline overrides are kept.
	 * The sections whose contents changed are added to OutModificationTracker, so the objects using them can be reloaded.
	 * @return true if any branch was updated
	 */
	bool ReloadConfigFilesFromDisk(FConfigCacheIni& ConfigSystem, const TSet<FString>& Filenames, FConfigModificationTracker& OutModificationTracker);

	/** Returns true if a reload changed any section of the GameplayTags branch, which means the gameplay tag tree must be rebuilt */
	bool DidReloadModifyGameplayTagsConfig(const FConfigModificationTracker& ModificationTracker);
}

/**
 * Watches the Default*.ini and Base*.ini files loaded by the editor (from the engine, project and plugin Config folders) for changes made
 * outside of the editor, like a source control sync. When they change, asks the user whether to reload them, so that a later
 * save of the settings from the editor doesn't overwrite the changes on disk with the stale values the editor has in memory.
 */
UCLASS()
class UConfigFileWatcherSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin USubsystem Interface
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	//~ End USubsystem Interface

private:
	/** Watches the directories of all loaded Default*.ini and Base*.ini files that are not watched yet */
	void UpdateWatchedFiles();
	void UnregisterAllDirectoryWatchers();

	bool Tick(float DeltaTime);
	bool CanPromptUser() const;
	void ProcessPendingChanges();

	void OnDirectoryChanged(const TArray<FFileChangeData>& FileChanges, FString Directory);
	void OnPreSaveConfigFile(const TCHAR* IniFilename, const FString& ContentsToSave, int32& SavedCount);
	void OnPreDeleteConfigFile(const TCHAR* IniFilename, bool& bOutDeleted);
	void OnPluginMountChanged(IPlugin& Plugin);

	/** Records the state the editor itself is about to write to a config file, so the resulting change is not reported */
	void RecordEditorWrite(const TCHAR* IniFilename, const UE::ConfigFileWatcher::FConfigFileState& NewState);

	/** Watched Default*.ini and Base*.ini files (normalized name) with the last known state of their contents. Guarded by WatchedFilesLock */
	TMap<FString, UE::ConfigFileWatcher::FConfigFileState> WatchedFiles;
	mutable FTransactionallySafeCriticalSection WatchedFilesLock;

	/** Watched directories with the handle of their directory watcher callback */
	TMap<FString, FDelegateHandle> WatchedDirectories;

	/** Watched files that were reported as changed by the directory watcher, and still need to be checked */
	TSet<FString> PendingFiles;
	/** Watched directories that need all their watched files checked (when the directory watcher requests a rescan) */
	TSet<FString> PendingRescanDirectories;
	double LastChangeTime = 0.0;

	FTSTicker::FDelegateHandle TickerHandle;
	FDelegateHandle PreSaveConfigFileHandle;
	FDelegateHandle PreDeleteConfigFileHandle;
	FDelegateHandle PluginMountedHandle;
	FDelegateHandle PluginUnmountedHandle;

	/** Set when the set of loaded config files may have changed (atomic since editor config writes can happen off the game thread) */
	std::atomic<bool> bWatchedFilesNeedUpdate = true;
	bool bIsPromptingUser = false;
};
