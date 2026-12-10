// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Subsystems/ConfigFileWatcherSubsystem.h"

#include "DirectoryWatcherModule.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "GameplayTagsManager.h"
#include "HAL/IConsoleManager.h"
#include "IDirectoryWatcher.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectBaseUtility.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ConfigFileWatcherSubsystem)

#define LOCTEXT_NAMESPACE "ConfigFileWatcher"

DEFINE_LOG_CATEGORY_STATIC(LogConfigFileWatcher, Log, All);

namespace UE::ConfigFileWatcher::Private
{
	static bool GEnabled = true;
	static FAutoConsoleVariableRef CVarEnabled(
		TEXT("Editor.ConfigFileWatcher.Enabled"),
		GEnabled,
		TEXT("If true, the editor asks whether to reload Default*.ini and Base*.ini files that were changed on disk outside of the editor (e.g. by a source control sync)."));

	static float GSettleTimeSeconds = 1.0f;
	static FAutoConsoleVariableRef CVarSettleTime(
		TEXT("Editor.ConfigFileWatcher.SettleTime"),
		GSettleTimeSeconds,
		TEXT("Seconds without further config file changes to wait for before asking the user to reload them, so a sync touching many files results in a single prompt."));

	/** How often the subsystem checks for pending changes */
	static constexpr float TickIntervalSeconds = 0.25f;

	/** Maximum number of files listed in the prompt */
	static constexpr int32 MaxFilesToList = 20;

	using FConfigLayerMap = TMap<FString, FConfigCommandStreamSection>;

	static bool AreSectionsEqual(const FConfigCommandStreamSection& A, const FConfigCommandStreamSection& B)
	{
		if (A.Num() != B.Num())
		{
			return false;
		}

		// both sections were parsed from file contents, so equal contents will be in the same order
		FConfigCommandStreamSection::TConstIterator ItA(A);
		FConfigCommandStreamSection::TConstIterator ItB(B);
		for (; ItA && ItB; ++ItA, ++ItB)
		{
			if (ItA->Key != ItB->Key || ItA->Value.ValueType != ItB->Value.ValueType || ItA->Value != ItB->Value)
			{
				return false;
			}
		}
		return true;
	}

	/** Adds the names of the sections that differ between the two layers to Out */
	static void GatherModifiedSections(const FConfigCommandStream& OldLayer, const FConfigCommandStream& NewLayer, TSet<FString>& Out)
	{
		for (const TPair<FString, FConfigCommandStreamSection>& OldSection : OldLayer)
		{
			const FConfigCommandStreamSection* NewSection = NewLayer.Find(OldSection.Key);
			if (NewSection == nullptr || !AreSectionsEqual(OldSection.Value, *NewSection))
			{
				Out.Add(OldSection.Key);
			}
		}
		for (const TPair<FString, FConfigCommandStreamSection>& NewSection : NewLayer)
		{
			if (!OldLayer.Contains(NewSection.Key))
			{
				Out.Add(NewSection.Key);
			}
		}
	}

	/** Replaces the sections of a layer of a branch, leaving the layer's identity (filename, tag, priority, etc) alone */
	static void ReplaceLayerContents(FConfigCommandStream& Layer, FConfigCommandStream&& NewContents)
	{
		Layer.PerObjectConfigArrayOfStructKeys = MoveTemp(NewContents.PerObjectConfigArrayOfStructKeys);
		static_cast<FConfigLayerMap&>(Layer) = MoveTemp(static_cast<FConfigLayerMap&>(NewContents));
	}

	/** Calls Func for every branch of the config system that is currently loaded */
	template<typename FuncType>
	static void ForEachLoadedBranch(FConfigCacheIni& ConfigSystem, FuncType&& Func)
	{
		for (const FString& Name : ConfigSystem.GetFilenames())
		{
			// known branches are listed by base name, the others by filename
			const FName BaseIniName = Name.EndsWith(TEXT(".ini")) ? NAME_None : FName(*Name);
			FConfigBranch* Branch = ConfigSystem.FindBranchWithNoReload(BaseIniName, Name);

			// a branch that was safe-unloaded reads its layers from disk again when it is next used
			if (Branch != nullptr && !Branch->bIsSafeUnloaded)
			{
				Func(*Branch);
			}
		}
	}
}

namespace UE::ConfigFileWatcher
{
	FConfigFileState MakeConfigFileState(const FString& Contents)
	{
		FConfigFileState State;
		State.bExists = true;
		State.ContentHash = FXxHash64::HashBuffer(*Contents, Contents.Len() * sizeof(TCHAR));
		return State;
	}

	FConfigFileState ReadConfigFileState(const FString& Filename)
	{
		FString Contents;
		if (!FFileHelper::LoadFileToString(Contents, *Filename))
		{
			return FConfigFileState();
		}
		return MakeConfigFileState(Contents);
	}

	FString NormalizeConfigFilename(const FString& Filename)
	{
		FString Result = FPaths::ConvertRelativePathToFull(Filename);
		FPaths::NormalizeFilename(Result);
		return Result;
	}

	bool IsWatchedConfigFilename(const FString& Filename)
	{
		const FString CleanFilename = FPaths::GetCleanFilename(Filename);
		if (!CleanFilename.EndsWith(TEXT(".ini")))
		{
			return false;
		}

		// Engine/Config/Base.ini is the AbsoluteBase layer: the config system serves it from a cache primed at startup
		// (see PrimeBaseConfigFileCaches), so it can't be reloaded from disk
		if (CleanFilename.Equals(TEXT("Base.ini"), ESearchCase::IgnoreCase))
		{
			return false;
		}

		return CleanFilename.StartsWith(TEXT("Default")) || CleanFilename.StartsWith(TEXT("Base"));
	}

	void GatherLoadedWatchedConfigFiles(FConfigCacheIni& ConfigSystem, TSet<FString>& OutFilenames)
	{
		UE::ConfigFileWatcher::Private::ForEachLoadedBranch(ConfigSystem, [&OutFilenames](FConfigBranch& Branch)
		{
			// only branches that keep their static layers can reload them (that is the case in the editor, see GDefaultReplayMethod)
			if (Branch.ReplayMethod == EBranchReplayMethod::FullReplay)
			{
				for (const TPair<FString, FConfigCommandStream>& Pair : Branch.StaticLayers)
				{
					if (IsWatchedConfigFilename(Pair.Key))
					{
						OutFilenames.Add(NormalizeConfigFilename(Pair.Key));
					}
				}
			}

			for (FConfigBranch::DynamicLayerList::TIterator Node(Branch.DynamicLayers.GetHead()); Node; ++Node)
			{
				// string-based layers (hotfixes, etc) don't come from a file
				if (!Node->bNeverSafeUnload && IsWatchedConfigFilename(Node->Filename))
				{
					OutFilenames.Add(NormalizeConfigFilename(Node->Filename));
				}
			}
		});
	}

	bool ReadConfigLayerFromDisk(const FString& Filename, FConfigCommandStream& OutLayer)
	{
		OutLayer.Empty();
		OutLayer.PerObjectConfigArrayOfStructKeys.Empty();

		// let a scratch branch parse the file as a dynamic layer, which is parsed the same way as the non-base static layers
		FConfigCacheIni ScratchConfig(EConfigCacheType::Temporary);
		FConfigBranch& ScratchBranch = ScratchConfig.AddNewBranch(Filename);
		// any replay method other than NoReplay keeps the parsed layer around in the branch
		ScratchBranch.ReplayMethod = EBranchReplayMethod::FullReplay;
		if (!ScratchBranch.AddDynamicLayerToHierarchy(Filename) || ScratchBranch.DynamicLayers.GetHead() == nullptr)
		{
			return false;
		}

		FConfigCommandStream& ParsedLayer = *ScratchBranch.DynamicLayers.GetHead()->GetValue();
		UE::ConfigFileWatcher::Private::ReplaceLayerContents(OutLayer, MoveTemp(ParsedLayer));
		return true;
	}

	bool ReloadConfigFilesFromDisk(FConfigCacheIni& ConfigSystem, const TSet<FString>& Filenames, FConfigModificationTracker& OutModificationTracker)
	{
		// parse each file once, even if it is a layer of multiple branches
		TMap<FString, FConfigCommandStream> NewLayers;
		auto FindOrReadLayer = [&NewLayers](const FString& Filename) -> const FConfigCommandStream&
		{
			if (const FConfigCommandStream* Existing = NewLayers.Find(Filename))
			{
				return *Existing;
			}
			FConfigCommandStream& NewLayer = NewLayers.Add(Filename);
			// a deleted file results in an empty layer
			ReadConfigLayerFromDisk(Filename, NewLayer);
			return NewLayer;
		};

		bool bReloadedAnyBranch = false;
		UE::ConfigFileWatcher::Private::ForEachLoadedBranch(ConfigSystem, [&](FConfigBranch& Branch)
		{
			bool bReloadedAnyLayer = false;
			auto ReloadLayer = [&](FConfigCommandStream& Layer, const FString& LayerFilename)
			{
				const FString Filename = NormalizeConfigFilename(LayerFilename);
				if (!Filenames.Contains(Filename))
				{
					return;
				}

				FConfigCommandStream NewLayer = FindOrReadLayer(Filename);
				if (OutModificationTracker.bTrackModifiedSections)
				{
					UE::ConfigFileWatcher::Private::GatherModifiedSections(Layer, NewLayer, OutModificationTracker.ModifiedSectionsPerBranch.FindOrAdd(Branch.IniName));
				}
				UE::ConfigFileWatcher::Private::ReplaceLayerContents(Layer, MoveTemp(NewLayer));
				bReloadedAnyLayer = true;

				UE_LOGF(LogConfigFileWatcher, Log, "Reloaded config file %ls into branch %ls", *Filename, *Branch.IniName.ToString());
			};

			if (Branch.ReplayMethod == EBranchReplayMethod::FullReplay)
			{
				for (TPair<FString, FConfigCommandStream>& Pair : Branch.StaticLayers)
				{
					ReloadLayer(Pair.Value, Pair.Key);
				}
			}

			for (FConfigBranch::DynamicLayerList::TIterator Node(Branch.DynamicLayers.GetHead()); Node; ++Node)
			{
				if (!Node->bNeverSafeUnload)
				{
					ReloadLayer(**Node, Node->Filename);
				}
			}

			if (bReloadedAnyLayer)
			{
				// recombine the static and dynamic layers, keeping the saved layer and commandline overrides on top
				Branch.ReapplyLayers();
				bReloadedAnyBranch = true;
			}
		});

		return bReloadedAnyBranch;
	}

	bool DidReloadModifyGameplayTagsConfig(const FConfigModificationTracker& ModificationTracker)
	{
		// GameplayTags is a known branch, so GGameplayTagsIni is its base name (the same as the branch's IniName)
		const TSet<FString>* ModifiedSections = ModificationTracker.ModifiedSectionsPerBranch.Find(FName(*GGameplayTagsIni));
		return ModifiedSections != nullptr && ModifiedSections->Num() > 0;
	}
}

bool UConfigFileWatcherSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return GIsEditor && !IsRunningCommandlet() && !FApp::IsUnattended() && Super::ShouldCreateSubsystem(Outer);
}

void UConfigFileWatcherSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	PreSaveConfigFileHandle = FCoreDelegates::TSPreSaveConfigFileDelegate().AddUObject(this, &UConfigFileWatcherSubsystem::OnPreSaveConfigFile);
	PreDeleteConfigFileHandle = FCoreDelegates::TSPreDeleteConfigFileDelegate().AddUObject(this, &UConfigFileWatcherSubsystem::OnPreDeleteConfigFile);

	IPluginManager& PluginManager = IPluginManager::Get();
	PluginMountedHandle = PluginManager.OnNewPluginMounted().AddUObject(this, &UConfigFileWatcherSubsystem::OnPluginMountChanged);
	PluginUnmountedHandle = PluginManager.OnPluginUnmounted().AddUObject(this, &UConfigFileWatcherSubsystem::OnPluginMountChanged);

	// the watched files are gathered on the first tick, once the editor finished loading its config
	bWatchedFilesNeedUpdate = true;
	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UConfigFileWatcherSubsystem::Tick), UE::ConfigFileWatcher::Private::TickIntervalSeconds);
}

void UConfigFileWatcherSubsystem::Deinitialize()
{
	FTSTicker::RemoveTicker(TickerHandle);
	TickerHandle.Reset();

	FCoreDelegates::TSPreSaveConfigFileDelegate().Remove(PreSaveConfigFileHandle);
	FCoreDelegates::TSPreDeleteConfigFileDelegate().Remove(PreDeleteConfigFileHandle);

	IPluginManager& PluginManager = IPluginManager::Get();
	PluginManager.OnNewPluginMounted().Remove(PluginMountedHandle);
	PluginManager.OnPluginUnmounted().Remove(PluginUnmountedHandle);

	UnregisterAllDirectoryWatchers();

	{
		UE::TScopeLock Lock(WatchedFilesLock);
		WatchedFiles.Empty();
	}
	PendingFiles.Empty();
	PendingRescanDirectories.Empty();

	Super::Deinitialize();
}

void UConfigFileWatcherSubsystem::UpdateWatchedFiles()
{
	using namespace UE::ConfigFileWatcher;

	if (GConfig == nullptr)
	{
		return;
	}

	TSet<FString> LoadedFiles;
	GatherLoadedWatchedConfigFiles(*GConfig, LoadedFiles);

	TArray<FString> NewFiles;
	{
		UE::TScopeLock Lock(WatchedFilesLock);
		for (const FString& Filename : LoadedFiles)
		{
			if (!WatchedFiles.Contains(Filename))
			{
				NewFiles.Add(Filename);
			}
		}
	}

	if (NewFiles.Num() == 0)
	{
		return;
	}

	// remember what the files look like now, so only later changes are reported
	TArray<FConfigFileState> NewStates;
	NewStates.Reserve(NewFiles.Num());
	for (const FString& Filename : NewFiles)
	{
		NewStates.Add(ReadConfigFileState(Filename));
	}

	{
		UE::TScopeLock Lock(WatchedFilesLock);
		for (int32 Index = 0; Index < NewFiles.Num(); ++Index)
		{
			// an editor write that happened in the meantime already recorded a newer state
			if (!WatchedFiles.Contains(NewFiles[Index]))
			{
				WatchedFiles.Add(NewFiles[Index], NewStates[Index]);
			}
		}
	}

	IDirectoryWatcher* DirectoryWatcher = FModuleManager::LoadModuleChecked<FDirectoryWatcherModule>(TEXT("DirectoryWatcher")).Get();
	if (DirectoryWatcher == nullptr)
	{
		return;
	}

	for (const FString& Filename : NewFiles)
	{
		const FString Directory = FPaths::GetPath(Filename);
		if (WatchedDirectories.Contains(Directory))
		{
			continue;
		}

		FDelegateHandle Handle;
		if (DirectoryWatcher->RegisterDirectoryChangedCallback_Handle(Directory,
			IDirectoryWatcher::FDirectoryChanged::CreateUObject(this, &UConfigFileWatcherSubsystem::OnDirectoryChanged, Directory),
			Handle, IDirectoryWatcher::IgnoreChangesInSubtree))
		{
			WatchedDirectories.Add(Directory, Handle);
		}
		else
		{
			UE_LOGF(LogConfigFileWatcher, Verbose, "Unable to watch config directory %ls for changes", *Directory);
		}
	}

	UE_LOGF(LogConfigFileWatcher, Verbose, "Watching %d Default and Base config files in %d directories for changes", LoadedFiles.Num(), WatchedDirectories.Num());
}

void UConfigFileWatcherSubsystem::UnregisterAllDirectoryWatchers()
{
	if (WatchedDirectories.Num() > 0)
	{
		if (FDirectoryWatcherModule* DirectoryWatcherModule = FModuleManager::GetModulePtr<FDirectoryWatcherModule>(TEXT("DirectoryWatcher")))
		{
			if (IDirectoryWatcher* DirectoryWatcher = DirectoryWatcherModule->Get())
			{
				for (const TPair<FString, FDelegateHandle>& Pair : WatchedDirectories)
				{
					DirectoryWatcher->UnregisterDirectoryChangedCallback_Handle(Pair.Key, Pair.Value);
				}
			}
		}
		WatchedDirectories.Empty();
	}
}

bool UConfigFileWatcherSubsystem::Tick(float DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UConfigFileWatcherSubsystem::Tick);

	if (!UE::ConfigFileWatcher::Private::GEnabled || bIsPromptingUser)
	{
		return true;
	}

	if (bWatchedFilesNeedUpdate.exchange(false))
	{
		UpdateWatchedFiles();
	}

	const bool bHasPendingChanges = PendingFiles.Num() > 0 || PendingRescanDirectories.Num() > 0;
	if (bHasPendingChanges
		&& FPlatformTime::Seconds() - LastChangeTime >= UE::ConfigFileWatcher::Private::GSettleTimeSeconds
		&& CanPromptUser())
	{
		ProcessPendingChanges();
	}

	return true;
}

bool UConfigFileWatcherSubsystem::CanPromptUser() const
{
	// wait for automation, slow tasks, other modal windows and play sessions to finish before prompting
	if (GIsAutomationTesting || FApp::IsUnattended() || GIsSlowTask || !FSlateApplication::IsInitialized())
	{
		return false;
	}

	if (FSlateApplication::Get().GetActiveModalWindow().IsValid())
	{
		return false;
	}

	if (GEditor == nullptr || GEditor->IsPlaySessionInProgress())
	{
		return false;
	}

	return true;
}

void UConfigFileWatcherSubsystem::ProcessPendingChanges()
{
	using namespace UE::ConfigFileWatcher;

	TSet<FString> FilesToCheck = MoveTemp(PendingFiles);
	PendingFiles.Reset();

	TSet<FString> RescanDirectories = MoveTemp(PendingRescanDirectories);
	PendingRescanDirectories.Reset();

	TMap<FString, FConfigFileState> KnownStates;
	{
		UE::TScopeLock Lock(WatchedFilesLock);
		for (const TPair<FString, FConfigFileState>& Pair : WatchedFiles)
		{
			if (FilesToCheck.Contains(Pair.Key) || RescanDirectories.Contains(FPaths::GetPath(Pair.Key)))
			{
				KnownStates.Add(Pair.Key, Pair.Value);
			}
		}
	}

	// only report files whose contents differ from what the editor last loaded or wrote itself, which filters out the
	// editor's own saves, source control checkouts (that only change the read-only flag) and syncs that didn't change anything
	TMap<FString, FConfigFileState> ChangedFiles;
	for (const TPair<FString, FConfigFileState>& Pair : KnownStates)
	{
		FConfigFileState DiskState = ReadConfigFileState(Pair.Key);
		if (!(DiskState == Pair.Value))
		{
			ChangedFiles.Add(Pair.Key, DiskState);
		}
	}

	if (ChangedFiles.Num() == 0)
	{
		return;
	}

	TArray<FString> ChangedFilenames;
	ChangedFiles.GenerateKeyArray(ChangedFilenames);
	ChangedFilenames.Sort();

	FString FileList;
	for (int32 Index = 0; Index < ChangedFilenames.Num() && Index < UE::ConfigFileWatcher::Private::MaxFilesToList; ++Index)
	{
		FString DisplayName = ChangedFilenames[Index];
		FPaths::MakePathRelativeTo(DisplayName, *FPaths::RootDir());
		FileList += FString::Printf(TEXT("    %s\n"), *DisplayName);
	}
	if (ChangedFilenames.Num() > UE::ConfigFileWatcher::Private::MaxFilesToList)
	{
		FileList += FText::Format(LOCTEXT("MoreFiles", "    ...and {0} more\n"), FText::AsNumber(ChangedFilenames.Num() - UE::ConfigFileWatcher::Private::MaxFilesToList)).ToString();
	}

	UE_LOGF(LogConfigFileWatcher, Log, "%d config file(s) were changed on disk outside of the editor:\n%ls", ChangedFilenames.Num(), *FileList);

	const FText Title = LOCTEXT("ConfigFilesChangedTitle", "Config Files Changed on Disk");
	const FText Message = FText::Format(LOCTEXT("ConfigFilesChangedMessage",
		"The following config files were changed on disk outside of the editor (for example by a source control sync):\n\n{0}\n"
		"Do you want to reload them from disk?\n\n"
		"Yes: the editor uses the new contents of these files. Changes to their settings that the editor holds in memory are discarded.\n\n"
		"No: the editor keeps its current settings. Saving these settings from the editor later may overwrite the changes made on disk."),
		FText::FromString(FileList));

	EAppReturnType::Type Result;
	{
		TGuardValue<bool> PromptGuard(bIsPromptingUser, true);
		Result = FMessageDialog::Open(EAppMsgType::YesNo, EAppReturnType::No, Message, Title);
	}

	if (Result == EAppReturnType::Yes && GConfig != nullptr)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UConfigFileWatcherSubsystem::ReloadConfigFiles);

		const TSet<FString> FilesToReload(ChangedFilenames);
		FConfigModificationTracker ModificationTracker;
		if (ReloadConfigFilesFromDisk(*GConfig, FilesToReload, ModificationTracker))
		{
			// the configs of other platforms are built from the same files, let them be rebuilt on demand
			FConfigCacheIni::ClearOtherPlatformConfigs();

			// reload the config properties of the objects using the modified sections (this also broadcasts TSOnConfigSectionsChanged)
			UObjectBaseUtility::ReloadObjectsFromModifiedConfigSections(&ModificationTracker);

			// the gameplay tag tree is built from UGameplayTagsSettings (DefaultGameplayTags.ini) and the tag ini files it
			// references, and isn't rebuilt when those objects reload their config. Rebuild it now that the settings hold the
			// new values; the refresh also re-reads the Config/Tags files and restricted tag files from disk.
			if (DidReloadModifyGameplayTagsConfig(ModificationTracker))
			{
				if (UGameplayTagsManager* GameplayTagsManager = UGameplayTagsManager::GetIfAllocated())
				{
					UE_LOGF(LogConfigFileWatcher, Log, "Refreshing the gameplay tag tree after reloading the GameplayTags config");
					GameplayTagsManager->EditorRefreshGameplayTagTree();
				}
			}
		}
	}
	else
	{
		UE_LOGF(LogConfigFileWatcher, Log, "Keeping the in-memory config for the changed config file(s)");
	}

	// either way, these contents are now known, so don't ask again until the files change again
	{
		UE::TScopeLock Lock(WatchedFilesLock);
		for (const TPair<FString, FConfigFileState>& Pair : ChangedFiles)
		{
			WatchedFiles.Add(Pair.Key, Pair.Value);
		}
	}

	// reloading may have added layers (eg, a new Default or Base file that is now part of a branch)
	bWatchedFilesNeedUpdate = true;
}

void UConfigFileWatcherSubsystem::OnDirectoryChanged(const TArray<FFileChangeData>& FileChanges, FString Directory)
{
	using namespace UE::ConfigFileWatcher;

	bool bAnyRelevantChange = false;
	for (const FFileChangeData& Change : FileChanges)
	{
		if (Change.Action == FFileChangeData::FCA_RescanRequired)
		{
			PendingRescanDirectories.Add(Directory);
			bAnyRelevantChange = true;
			continue;
		}

		if (!IsWatchedConfigFilename(Change.Filename))
		{
			continue;
		}

		const FString Filename = NormalizeConfigFilename(Change.Filename);
		bool bIsWatched;
		{
			UE::TScopeLock Lock(WatchedFilesLock);
			bIsWatched = WatchedFiles.Contains(Filename);
		}

		if (bIsWatched)
		{
			PendingFiles.Add(Filename);
			bAnyRelevantChange = true;
		}
	}

	if (bAnyRelevantChange)
	{
		// restart the settle timer, so a burst of changes is reported once
		LastChangeTime = FPlatformTime::Seconds();
	}
}

void UConfigFileWatcherSubsystem::RecordEditorWrite(const TCHAR* IniFilename, const UE::ConfigFileWatcher::FConfigFileState& NewState)
{
	using namespace UE::ConfigFileWatcher;

	if (IniFilename == nullptr || !IsWatchedConfigFilename(IniFilename))
	{
		return;
	}

	const FString Filename = NormalizeConfigFilename(IniFilename);
	UE::TScopeLock Lock(WatchedFilesLock);
	if (FConfigFileState* State = WatchedFiles.Find(Filename))
	{
		*State = NewState;
	}
	else
	{
		// the editor is writing a watched file that wasn't loaded before, it will likely be loaded after this
		bWatchedFilesNeedUpdate = true;
	}
}

void UConfigFileWatcherSubsystem::OnPreSaveConfigFile(const TCHAR* IniFilename, const FString& ContentsToSave, int32& SavedCount)
{
	// the contents are saved as-is (as UTF-8), so they hash the same as when read back from disk
	RecordEditorWrite(IniFilename, UE::ConfigFileWatcher::MakeConfigFileState(ContentsToSave));
}

void UConfigFileWatcherSubsystem::OnPreDeleteConfigFile(const TCHAR* IniFilename, bool& bOutDeleted)
{
	RecordEditorWrite(IniFilename, UE::ConfigFileWatcher::FConfigFileState());
}

void UConfigFileWatcherSubsystem::OnPluginMountChanged(IPlugin& Plugin)
{
	// mounted plugins add their config files to the branches
	bWatchedFilesNeedUpdate = true;
}

#undef LOCTEXT_NAMESPACE
