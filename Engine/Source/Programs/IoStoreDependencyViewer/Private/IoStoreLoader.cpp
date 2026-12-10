// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IoStoreLoader.h"
#include "ContainerGraph.h"
#include "IoStoreDependencyViewer.h"
#include "IoStoreReaderAdapter.h"
#include "IoStoreReaderZenBuild.h"
#include "OnDemandContainerLoadTask.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "HAL/PlatformFileManager.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/LargeMemoryReader.h"
#include "IO/IoStore.h"
#include "IO/IoDispatcher.h"
#include "Async/ParallelFor.h"
#include "IO/IoContainerMeta.h"
#include "IO/Serialization/OnDemandContainerToc.h"
#include "Tasks/Task.h"
#include "Containers/Queue.h"

FIoStoreLoader::FIoStoreLoader() = default;

FIoStoreLoader::~FIoStoreLoader()
{
	WaitForBackgroundTask();
}

// ============================================================================
// FLoadingProgressCallbacks::CreateConsoleCallbacks
// ============================================================================

FLoadingProgressCallbacks FLoadingProgressCallbacks::CreateConsoleCallbacks()
{
	FLoadingProgressCallbacks Callbacks;
	Callbacks.OnProgressText = [](const FString& Text) {
		UE_LOGF(LogIoStoreDependencyViewer, Display, "[Progress] %ls", *Text);
	};
	Callbacks.OnError = [](const FString& Container, const FString& Msg) {
		UE_LOGF(LogIoStoreDependencyViewer, Error, "[%ls] %ls", *Container, *Msg);
	};
	Callbacks.OnWarning = [](const FString& Container, const FString& Msg) {
		UE_LOGF(LogIoStoreDependencyViewer, Warning, "[%ls] %ls", *Container, *Msg);
	};
	Callbacks.OnStatusMessage = [](const FString& Msg) {
		UE_LOGF(LogIoStoreDependencyViewer, Display, "[Status] %ls", *Msg);
	};
	Callbacks.OnTick = []() {
		FPlatformProcess::Sleep(0.016f);
	};
	Callbacks.OnLoadComplete = nullptr;  // No wait in headless mode
	return Callbacks;
}

// ============================================================================
// Data access
// ============================================================================

// ============================================================================
// ClearData / WaitForBackgroundTask
// ============================================================================

void FIoStoreLoader::ClearData()
{
	// Wait for any in-flight operation before clearing
	WaitForBackgroundTask();

	// Both phases, or this clears nothing a reader can see: after a load the data lives in the
	// view and the collection is already empty. IoStoreAdapters/MetaReader are released below,
	// so a surviving view would also be backed by closed readers.
	{
		FScopeLock Lock(&CurrentBuildLock);
		LoadedView.Reset();
	}
	Assets->Empty();

	// Close all file handles to release locks
	IoStoreAdapters.Empty();
	MetaReader.Reset();

	// The data these describe is gone, so leaving them would have GetContainerLoadStats() report
	// the cleared build's outcome as if it were the current one.
	{
		FScopeLock Lock(&ContainerLoadStatsLock);
		ContainerLoadStats.Reset();
	}

	// Clean up PartCache directory before resetting parameters
	// Zen really struggles with processing stale PartCache files, so delete them on clear
	if (!BaseDownloadDirectory.IsEmpty())
	{
		IoStoreConfig::CleanupPartCache(BaseDownloadDirectory);
	}

	// Reset cloud/partial download parameters to prevent stale state
	bUsePartialDownloads = false;
	ZenExePath.Empty();
	OidcExePath.Empty();
	CloudNamespace.Empty();
	CloudBucket.Empty();
	CloudBuildId.Empty();
	CloudProxyUrl.Empty();
	BaseDownloadDirectory.Empty();
	SetLoadedBuildSource(FString());
}

void FIoStoreLoader::WaitForBackgroundTask()
{
	if (ActiveBackgroundTask.IsValid() && !ActiveBackgroundTask.IsCompleted())
	{
		UE_LOGF(LogIoStoreDependencyViewer, Display, "Waiting for background task to complete...");
		ActiveBackgroundTask.Wait();
	}
	ActiveBackgroundTask = UE::Tasks::FTask();
	ActiveProgress.Reset();
	State = ELoaderState::Idle;
}

void FIoStoreLoader::RequestCancel()
{
	if (ActiveProgress.IsValid())
	{
		ActiveProgress->bCancelled.store(true);
	}
}

// ============================================================================
// Progress polling
// ============================================================================

FIoStoreLoader::FProgressSnapshot FIoStoreLoader::PollProgress()
{
	FProgressSnapshot Snapshot;
	Snapshot.State = State;

	if (!ActiveProgress.IsValid())
	{
		Snapshot.bComplete = true;
		return Snapshot;
	}

	// Drain progress updates
	{
		FScopeLock Lock(&ActiveProgress->Lock);
		Snapshot.ProgressText = ActiveProgress->ProgressText;
		Snapshot.NewErrors = MoveTemp(ActiveProgress->Errors);
		Snapshot.NewWarnings = MoveTemp(ActiveProgress->Warnings);
		Snapshot.NewStatusMessages = MoveTemp(ActiveProgress->StatusMessages);
	}

	Snapshot.bComplete = ActiveProgress->bComplete.load();
	Snapshot.bSuccess = ActiveProgress->bSuccess.load();

	// If complete, transition to Idle but keep ActiveProgress/Task valid for final Wait
	if (Snapshot.bComplete)
	{
		if (ActiveBackgroundTask.IsValid())
		{
			ActiveBackgroundTask.Wait();
		}
		ActiveBackgroundTask = UE::Tasks::FTask();
		ActiveProgress.Reset();
		State = ELoaderState::Idle;
	}

	return Snapshot;
}

// ============================================================================
// Private helpers
// ============================================================================

FLoadingProgressCallbacks FIoStoreLoader::MakeAsyncProgressCallbacks()
{
	TSharedPtr<FAsyncOperationProgress> Progress = ActiveProgress;

	FLoadingProgressCallbacks Callbacks;
	Callbacks.OnProgressText = [Progress](const FString& Text)
	{
		if (!Progress.IsValid()) return;
		FScopeLock Lock(&Progress->Lock);
		Progress->ProgressText = Text;
	};
	Callbacks.OnError = [Progress](const FString& Container, const FString& Msg)
	{
		if (!Progress.IsValid()) return;
		FScopeLock Lock(&Progress->Lock);
		Progress->Errors.Add(TPair<FString, FString>(Container, Msg));
	};
	Callbacks.OnWarning = [Progress](const FString& Container, const FString& Msg)
	{
		if (!Progress.IsValid()) return;
		FScopeLock Lock(&Progress->Lock);
		Progress->Warnings.Add(TPair<FString, FString>(Container, Msg));
	};
	Callbacks.OnStatusMessage = [Progress](const FString& Msg)
	{
		if (!Progress.IsValid()) return;
		FScopeLock Lock(&Progress->Lock);
		Progress->StatusMessages.Add(Msg);
	};
	Callbacks.OnTick = [Progress]()
	{
		// NO Slate pumping from background thread - main loop handles that
		if (Progress.IsValid() && Progress->bCancelled.load()) return;
		FPlatformProcess::Sleep(0.016f);
	};
	Callbacks.OnLoadComplete = nullptr;  // Main thread handles finalization via PollProgress

	return Callbacks;
}

FString FIoStoreLoader::FindDirectoryWithTocFiles(const FString& RootDirectory)
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

	// First check if the root directory itself contains .utoc files
	TArray<FString> TocFiles;
	PlatformFile.FindFilesRecursively(TocFiles, *RootDirectory, TEXT(".utoc"));

	if (TocFiles.Num() > 0)
	{
		return FPaths::GetPath(TocFiles[0]);
	}

	// If no .utoc files found, check for .uondemandtoc files
	TArray<FString> OnDemandTocFiles;
	PlatformFile.FindFilesRecursively(OnDemandTocFiles, *RootDirectory, TEXT(".uondemandtoc"));

	if (OnDemandTocFiles.Num() > 0)
	{
		return FPaths::GetPath(OnDemandTocFiles[0]);
	}

	return FString();
}

// ============================================================================
// Metadata loading
// ============================================================================

bool FIoStoreLoader::LoadMetaData(const FString& DirectoryPath)
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

	TArray<FString> MetaFiles;
	PlatformFile.FindFilesRecursively(MetaFiles, *DirectoryPath, TEXT(".umeta"));

	if (MetaFiles.Num() == 0)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Warning, "No .umeta files found in %ls", *DirectoryPath);
		return false;
	}

	for (const FString& MetaFile : MetaFiles)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Display, "Loading metadata from: %ls", *MetaFile);

		TIoStatusOr<FIoContainerMetaReader> MetaResult = FIoContainerMetaReader::Load(MetaFile);
		if (MetaResult.IsOk())
		{
			MetaReader = MakeShared<FIoContainerMetaReader>(MetaResult.ConsumeValueOrDie());
			UE_LOGF(LogIoStoreDependencyViewer, Display, "Successfully loaded metadata");
			return true;
		}
		else
		{
			UE_LOGF(LogIoStoreDependencyViewer, Warning, "Failed to load metadata from %ls: %ls",
				*MetaFile, *MetaResult.Status().ToString());
		}
	}

	return false;
}


// ============================================================================
// LoadAllContainersWithProgress (the main container load orchestrator)
// ============================================================================

bool FIoStoreLoader::LoadAllContainersWithProgress(const FString& DirectoryPath, const FLoadingProgressCallbacks& Callbacks)
{
	// Drop the previous build the moment this one starts. Every load goes through here, so this
	// is what makes the phase rule a single rule: ActiveGraph() is the collection while a load
	// is running and the view once it has published, and no caller has to work out which.
	// Consumers still holding the old view keep it -- they own a reference to it.
	{
		FScopeLock Lock(&CurrentBuildLock);
		LoadedView.Reset();
	}

	// Before the first early return, not next to the counting below: this function can bail on a
	// partial cloud download without attempting a container, and GetContainerLoadStats() promises
	// the outcome of the LAST pass -- stale numbers from a previous build would be read as this
	// build's, which is the misreporting the stats exist to prevent.
	{
		FScopeLock Lock(&ContainerLoadStatsLock);
		ContainerLoadStats.Reset();
	}

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

	// Find all .utoc files
	TArray<FString> TocFiles;
	PlatformFile.FindFilesRecursively(TocFiles, *DirectoryPath, TEXT(".utoc"));

	if (TocFiles.Num() == 0)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Display, "No .utoc files found in %ls, will try .uondemandtoc files", *DirectoryPath);
	}
	else
	{
		UE_LOGF(LogIoStoreDependencyViewer, Display, "Found %d .utoc files", TocFiles.Num());
	}

	// Only perform .utoc validation if we found .utoc files
	if (TocFiles.Num() > 0)
	{
		// Detect if this is a partial download directory (has .utoc but no .ucas files)
		if (!bUsePartialDownloads || ZenExePath.IsEmpty())
		{
			TArray<FString> UcasFiles;
			PlatformFile.FindFilesRecursively(UcasFiles, *DirectoryPath, TEXT(".ucas"));

			int32 RealUcasFiles = 0;
			for (const FString& UcasFile : UcasFiles)
			{
				if (!UcasFile.Contains(TEXT("PartCache")))
				{
					RealUcasFiles++;
				}
			}

			if (RealUcasFiles == 0)
			{
				UE_LOGF(LogIoStoreDependencyViewer, Error, "This directory appears to contain a partial cloud download (no .ucas files found).");
				UE_LOGF(LogIoStoreDependencyViewer, Error, "Partial downloads cannot be loaded via 'Load Directory'.");
				UE_LOGF(LogIoStoreDependencyViewer, Error, "Please use 'Cloud Download' to reload this build, or download the full build (uncheck 'Use partial downloads').");

				if (Callbacks.OnError)
				{
					Callbacks.OnError(TEXT("Load"), TEXT("Cannot load partial download via Load Directory. Use Cloud Download instead."));
				}

				return false;
			}
		}
	}

	// Read MaxConcurrentContainerLoads from config (default 20)
	int32 MaxConcurrentContainerLoads = 20;
	if (GConfig)
	{
		GConfig->GetInt(TEXT("IoStoreDependencyViewer"), TEXT("MaxConcurrentContainerLoads"), MaxConcurrentContainerLoads, GEngineIni);
		MaxConcurrentContainerLoads = FMath::Clamp(MaxConcurrentContainerLoads, 1, 100);
	}

	UE_LOGF(LogIoStoreDependencyViewer, Display, "Using MaxConcurrentContainerLoads = %d", MaxConcurrentContainerLoads);

	// Load every .utoc, including ones that also have a .uondemandtoc twin. The client
	// mounts only one of the pair, but the two files describe the same chunks with
	// DIFFERENT metadata -- the .utoc carries the directory index (file names, container
	// flags, partition count), the .uondemandtoc carries the tag sets -- so a tool that
	// reports build contents has to read both or it silently drops whichever side it
	// skipped. Duplicate chunkIds across containers are already an expected shape here;
	// see FAssetCollection::Canonicalize.
	int32 ShadowedTocCount = 0;
	for (const FString& TocFile : TocFiles)
	{
		if (PlatformFile.FileExists(*FPaths::ChangeExtension(TocFile, TEXT(".uondemandtoc"))))
		{
			++ShadowedTocCount;
		}
	}
	if (ShadowedTocCount > 0)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Display,
			"%d of %d .utoc file(s) also have a .uondemandtoc twin; loading both variants of each",
			ShadowedTocCount, TocFiles.Num());
	}

	const int32 TotalTocs = TocFiles.Num();
	if (TotalTocs == 0)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Display, "No standard containers to load");
	}

	// Load encryption keys from crypto.json files (if present)
	TMap<FGuid, FAES::FAESKey> EncryptionKeys;
	UE_LOGF(LogIoStoreDependencyViewer, Display, "Searching for crypto.json files in: %ls", *DirectoryPath);
	bool bKeysLoaded = IoStoreConfig::LoadEncryptionKeysFromDirectory(DirectoryPath, EncryptionKeys);
	IoStoreConfig::MergeEncryptionKeys(IoStoreConfig::GetCommandLineEncryptionKeys(), EncryptionKeys);
	UE_LOGF(LogIoStoreDependencyViewer, Display, "Loaded %d encryption key(s) from crypto.json and the command line", EncryptionKeys.Num());

	int32 ErrorCount = 0;
	int32 WarningCount = 0;
	FCriticalSection ErrorCountLock;

	// ErrorCount used to live and die inside this function, feeding only a progress-status
	// suffix, so a load that rejected every container still reported success. Mirror it into
	// ContainerLoadStats, which outlives the pass and reaches the summary, exports and exit code.
	// On-demand TOCs add themselves to Attempted in LoadOnDemandContainers.
	{
		FScopeLock Lock(&ContainerLoadStatsLock);
		ContainerLoadStats.Attempted = TotalTocs;
	}

	if (TotalTocs > 0)
	{
		TArray<UE::Tasks::FTask> AllContainerTasks;
		TArray<UE::Tasks::FTask> ActiveTasks;
		FCriticalSection AdaptersLock;
		int32 NextTocIndex = 0;

		// Snapshot of the cloud config for the per-container tasks. The loader
		// member fields are stable for the duration of the load so a const copy
		// per task body is fine — each task carries its own.
		FContainerLoadCloudContext CloudContext;
		CloudContext.bUsePartialDownloads = bUsePartialDownloads;
		CloudContext.ZenExePath = ZenExePath;
		CloudContext.OidcExePath = OidcExePath;
		CloudContext.CloudNamespace = CloudNamespace;
		CloudContext.CloudBucket = CloudBucket;
		CloudContext.CloudBuildId = CloudBuildId;
		CloudContext.CloudProxyUrl = CloudProxyUrl;
		CloudContext.BaseDownloadDirectory = BaseDownloadDirectory;

		auto CreateLoadTask = [this, &DirectoryPath, &AdaptersLock, &Callbacks, &EncryptionKeys, &ErrorCount, &WarningCount, &ErrorCountLock, CloudContext](const FString& TocFile) -> UE::Tasks::FTask
		{
			return UE::Tasks::Launch(TEXT("LoadContainer"), [this, TocFile, DirectoryPath, &AdaptersLock, &Callbacks, EncryptionKeys, &ErrorCount, &WarningCount, &ErrorCountLock, CloudContext]()
			{
				TSharedPtr<FContainerLoadTask> Task = MakeShared<FContainerLoadTask>(
					TocFile, DirectoryPath, EncryptionKeys, CloudContext);

				FString ErrorMsg;
				FString WarningMsg;
				const bool bHeaderLoaded = Task->Run(*Assets, MetaReader, ErrorMsg, WarningMsg);

				if (!ErrorMsg.IsEmpty())
				{
					{
						FScopeLock Lock(&ErrorCountLock);
						ErrorCount++;
					}
					// Keyed on the message, so the version-mismatch strings -- which name no
					// container -- collapse to one line however many containers hit them. The
					// strings that embed an FIoStatus carry a file path and so stay per-container;
					// that is the honest outcome for a failure that really is per-container.
					RecordContainerFailure(ErrorMsg);
					if (Callbacks.OnError)
					{
						Callbacks.OnError(Task->GetContainerName(), ErrorMsg);
					}
				}
				if (!WarningMsg.IsEmpty())
				{
					{
						FScopeLock Lock(&ErrorCountLock);
						WarningCount++;
					}
					if (Callbacks.OnWarning)
					{
						Callbacks.OnWarning(Task->GetContainerName(), WarningMsg);
					}
				}

				// If Task->Run failed before constructing the adapter, there is
				// nothing to track and nothing to retry. Bail.
				if (!Task->GetAdapter().IsValid())
				{
					return;
				}

				// Adapter must be added to IoStoreAdapters before we track a failed
				// header load (the final retry pass reuses the same Adapter via
				// the FContainerLoadTask).
				{
					FScopeLock Lock(&AdaptersLock);
					IoStoreAdapters.Add(Task->GetAdapter());
				}

				if (!bHeaderLoaded)
				{
					UE_LOGF(LogIoStoreDependencyViewer, Warning,
						"    Header load exhausted in-task attempts for %ls - queued for final sequential retry",
						*Task->GetContainerName());

					FScopeLock Lock(&FailedHeaderLoadsLock);
					FailedHeaderLoads.Add(MoveTemp(Task));
				}
			});
		};

		UE_LOGF(LogIoStoreDependencyViewer, Display, "Loading %d containers with max %d concurrent loads...",
			TotalTocs, MaxConcurrentContainerLoads);

		while (NextTocIndex < TotalTocs || ActiveTasks.Num() > 0)
		{
			while (NextTocIndex < TotalTocs && ActiveTasks.Num() < MaxConcurrentContainerLoads)
			{
				const FString& TocFile = TocFiles[NextTocIndex++];
				UE::Tasks::FTask Task = CreateLoadTask(TocFile);
				AllContainerTasks.Add(Task);
				ActiveTasks.Add(Task);
			}

			for (int32 i = ActiveTasks.Num() - 1; i >= 0; --i)
			{
				if (ActiveTasks[i].IsCompleted())
				{
					ActiveTasks.RemoveAtSwap(i);
				}
			}

			int32 CompletedCount = AllContainerTasks.Num() - ActiveTasks.Num();
			{
				FString StatusSuffix;
				{
					FScopeLock Lock(&ErrorCountLock);
					if (ErrorCount > 0 && WarningCount > 0)
					{
						StatusSuffix = FString::Printf(TEXT(", %d errors, %d warnings"), ErrorCount, WarningCount);
					}
					else if (ErrorCount > 0)
					{
						StatusSuffix = FString::Printf(TEXT(", %d errors"), ErrorCount);
					}
					else if (WarningCount > 0)
					{
						StatusSuffix = FString::Printf(TEXT(", %d warnings"), WarningCount);
					}
				}
				if (Callbacks.OnProgressText)
				{
					Callbacks.OnProgressText(FString::Printf(
						TEXT("Loading %d/%d containers (%d active%s)..."),
						CompletedCount, TotalTocs, ActiveTasks.Num(), *StatusSuffix));
				}
			}
			if (Callbacks.OnTick) { Callbacks.OnTick(); }

			FPlatformProcess::Sleep(0.016f);
		}

		UE_LOGF(LogIoStoreDependencyViewer, Display, "Waiting for all %d container tasks to complete...", AllContainerTasks.Num());

		if (Callbacks.OnProgressText)
		{
			Callbacks.OnProgressText(FString::Printf(TEXT("Finalizing %d containers..."), TotalTocs));
		}
		if (Callbacks.OnTick) { Callbacks.OnTick(); }

		auto AreAllTasksComplete = [](const TArray<UE::Tasks::FTask>& Tasks) -> bool
		{
			for (const UE::Tasks::FTask& Task : Tasks)
			{
				if (!Task.IsCompleted())
				{
					return false;
				}
			}
			return true;
		};

		while (!AreAllTasksComplete(AllContainerTasks))
		{
			if (Callbacks.OnTick) { Callbacks.OnTick(); }
			FPlatformProcess::Sleep(0.016f);
		}

		UE_LOGF(LogIoStoreDependencyViewer, Display, "All container tasks completed. Total assets loaded: %d", ActiveGraph()->GetAssetCount());

		// Final sequential retry pass for containers that failed header load during parallel phase.
		// Runs one-at-a-time (no concurrent zen.exe contention) with exponential backoff to let
		// transient failures (auth refresh, network hiccups) resolve.
		if (FailedHeaderLoads.Num() > 0)
		{
			const int32 FailedCount = FailedHeaderLoads.Num();
			UE_LOGF(LogIoStoreDependencyViewer, Display,
				"Retrying %d failed containers sequentially...", FailedCount);
			if (Callbacks.OnProgressText)
			{
				Callbacks.OnProgressText(FString::Printf(
					TEXT("Retrying %d failed containers sequentially..."), FailedCount));
			}
			if (Callbacks.OnTick) { Callbacks.OnTick(); }

			// Helper: report a container-scoped error in the outer scope.
			//
			// A container only reaches this pass when FContainerLoadTask::Run returned false with
			// an empty ErrorMsg, so the parallel pass above has NOT counted it. Count it here or
			// a header that never loads leaves Failed at 0, IsComplete() true, and the export and
			// exit code claiming a whole build.
			//
			// No container can be counted twice, and that depends on ContainerLoadTask.cpp: every
			// path there that fills OutErrorMessage returns before Adapter is assigned, and this
			// pass is only reachable with a valid Adapter. If a future error path sets the message
			// after constructing the adapter, that container would be counted here and above.
			auto ReportRetryError = [this, &Callbacks, &ErrorCount, &ErrorCountLock]
				(const FString& ContainerName, const FString& ErrorMsg, const FString& GroupedReason)
			{
				{
					FScopeLock Lock(&ErrorCountLock);
					ErrorCount++;
				}
				RecordContainerFailure(GroupedReason);
				if (Callbacks.OnError)
				{
					Callbacks.OnError(ContainerName, ErrorMsg);
				}
			};

			constexpr int32 MaxFinalRetries = 5;
			int32 RecoveredCount = 0;

			for (int32 FailedIdx = 0; FailedIdx < FailedHeaderLoads.Num(); ++FailedIdx)
			{
				const TSharedPtr<FContainerLoadTask>& Failed = FailedHeaderLoads[FailedIdx];
				if (!Failed.IsValid() || !Failed->GetAdapter().IsValid())
				{
					const FString Name = Failed.IsValid() ? Failed->GetContainerName() : TEXT("<unknown>");
					ReportRetryError(Name, TEXT("Adapter missing; cannot retry"),
						TEXT("Container reader was missing at the retry pass, so the header could never be read."));
					continue;
				}

				if (Callbacks.OnProgressText)
				{
					Callbacks.OnProgressText(FString::Printf(
						TEXT("Final retry %d/%d: %s"),
						FailedIdx + 1, FailedCount, *Failed->GetContainerName()));
				}
				if (Callbacks.OnTick) { Callbacks.OnTick(); }

				if (Failed->RetryHeaderRead(*Assets, MetaReader, MaxFinalRetries))
				{
					++RecoveredCount;
				}
				else
				{
					FString ErrorMsg = FString::Printf(
						TEXT("Failed to load container header for %s after all retries. Dependency data will be missing for this container."),
						*Failed->GetContainerName());
					UE_LOGF(LogIoStoreDependencyViewer, Error, "%ls", *ErrorMsg);
					ReportRetryError(Failed->GetContainerName(), ErrorMsg,
						TEXT("Container header could not be read after all retries. Dependency data is missing for these containers."));
				}
			}

			UE_LOGF(LogIoStoreDependencyViewer, Display,
				"Final retry pass complete: recovered %d/%d containers",
				RecoveredCount, FailedCount);
			if (Callbacks.OnStatusMessage)
			{
				Callbacks.OnStatusMessage(FString::Printf(
					TEXT("Final retry pass: recovered %d/%d failed containers"),
					RecoveredCount, FailedCount));
			}
			FailedHeaderLoads.Empty();
		}

		if (ErrorCount == 0)
		{
			if (Callbacks.OnStatusMessage)
			{
				Callbacks.OnStatusMessage(TEXT("All containers loaded successfully!"));
			}
		}
		else
		{
			if (Callbacks.OnStatusMessage)
			{
				Callbacks.OnStatusMessage(FString::Printf(TEXT("Loaded %d containers with %d errors."),
					TotalTocs, ErrorCount));
			}
		}

	}

	// Load on-demand containers
	if (Callbacks.OnProgressText)
	{
		Callbacks.OnProgressText(TEXT("Loading on-demand containers..."));
	}
	if (Callbacks.OnTick) { Callbacks.OnTick(); }

	UE_LOGF(LogIoStoreDependencyViewer, Display, "Loading on-demand containers...");
	LoadOnDemandContainers(DirectoryPath, EncryptionKeys);

	if (Callbacks.OnProgressText)
	{
		Callbacks.OnProgressText(TEXT("Computing dependency sizes..."));
	}
	if (Callbacks.OnTick) { Callbacks.OnTick(); }
	Assets->Canonicalize();

	// Dependency-name resolution runs AFTER both utoc and on-demand containers
	// load AND after Canonicalize — that way it sees the full asset set (so
	// deps in on-demand containers get a name, not an empty string) and reads
	// canonical PackageIdToAsset entries (so a dep resolves to the same name
	// regardless of which container loaded first). hard_missing/soft_missing
	// in the JSON export rely on Dep.PackageName being populated here.
	if (Callbacks.OnProgressText)
	{
		Callbacks.OnProgressText(TEXT("Resolving dependency names..."));
	}
	if (Callbacks.OnTick) { Callbacks.OnTick(); }

	{
		int32 TotalDeps = 0;
		int32 ResolvedCount = 0;

		Assets->ForEachAsset([&TotalDeps](const TSharedPtr<FIoStoreAssetInfo>& Asset)
		{
			TotalDeps += Asset->HardDependencies.Num() + Asset->SoftDependencies.Num();
		});

		// Resolves Dep.PackageName from PackageIdToAsset, falling back to MetaReader,
		// then to a hex string of the PackageId. Returns true if a real name was found.
		auto ResolveDepName = [this](FAssetDependency& Dep) -> bool
		{
			if (const TSharedPtr<FIoStoreAssetInfo> AssetPtr = Assets->FindAssetByPackageId(Dep.PackageId))
			{
				if (AssetPtr.IsValid())
				{
					Dep.PackageName = AssetPtr->FileName;
					return true;
				}
			}
			if (MetaReader.IsValid())
			{
				TUtf8StringBuilder<256> FilenameBuilder;
				FUtf8StringView ResolvedContainerName;
				const FIoChunkId PackageChunkId = CreatePackageDataChunkId(Dep.PackageId);
				FUtf8StringView Filename = MetaReader->GetFilename(PackageChunkId, FilenameBuilder, ResolvedContainerName);
				if (!Filename.IsEmpty())
				{
					Dep.PackageName = FString(Filename);
					return true;
				}
			}
			Dep.PackageName = LexToString(Dep.PackageId);
			return false;
		};

		// Resolution is a CPU-bound loop with no I/O. Don't call OnTick here — that callback
		// sleeps 16ms in async mode (or pumps Slate in GUI sync mode); calling it every 100
		// assets adds ~6 minutes of wasted sleep across 2M+ assets. The main thread is already
		// pumping Slate independently via the active timer, so progress text updates suffice.
		// Throttle progress reporting to once per ~25k assets — UI doesn't need 100 updates/sec.
		constexpr int32 ProgressReportInterval = 25000;
		int32 ProcessedAssets = 0;
		Assets->ForEachAssetForResolve([&](FIoStoreAssetInfo& Asset)
		{
			ProcessedAssets++;

			if (ProcessedAssets % ProgressReportInterval == 0)
			{
				float ProgressPercent = TotalDeps > 0 ? (100.0f * ResolvedCount / TotalDeps) : 0.0f;
				if (Callbacks.OnProgressText)
				{
					Callbacks.OnProgressText(FString::Printf(
						TEXT("Resolving names: %d/%d assets (%.1f%% resolved)"),
						ProcessedAssets, Assets->GetAssetCount(), ProgressPercent));
				}
			}

			for (FAssetDependency& HardDep : Asset.HardDependencies)
			{
				if (ResolveDepName(HardDep)) { ResolvedCount++; }
			}
			for (FAssetDependency& SoftDep : Asset.SoftDependencies)
			{
				if (ResolveDepName(SoftDep)) { ResolvedCount++; }
			}
		});

		// Reverse-dependency map. Successful resolution count isn't tracked here — these
		// reference the same packages already counted above.
		Assets->ForEachReferencerForResolve([&ResolveDepName](FAssetDependency& Referencer)
		{
			ResolveDepName(Referencer);
		});

		float ResolvePercent = TotalDeps > 0 ? (100.0f * ResolvedCount / TotalDeps) : 0.0f;
		UE_LOGF(LogIoStoreDependencyViewer, Display, "Resolved %d out of %d dependency names (%.1f%%)",
			ResolvedCount, TotalDeps, ResolvePercent);

		if (Callbacks.OnStatusMessage)
		{
			Callbacks.OnStatusMessage(FString::Printf(TEXT("Resolved %d out of %d dependency names (%.1f%%)"),
				ResolvedCount, TotalDeps, ResolvePercent));
		}
	}

	UE_LOGF(LogIoStoreDependencyViewer, Display, "Computing inclusive dep sizes...");
	Assets->ComputeInclusiveSizes();

	// Publish the loaded phase. Everything that writes Assets is done: the container tasks have
	// joined, Canonicalize() has run, and dependency-name resolution (which mutates referencers)
	// finished above. Moving the containers out leaves Assets empty, which is correct -- the next
	// load starts from nothing, and any consumer still reading the previous view keeps it alive
	// through its own shared pointer.
	{
		FScopeLock Lock(&CurrentBuildLock);
		LoadedView = MakeShared<const FLoadedAssetView>(MoveTemp(*Assets));

		// A fresh collection rather than the moved-from one. Reusing an emptied collection would
		// work, but it leaves an object around whose contents just silently went away; the next
		// load starting from a new one means a stale read of this pointer cannot answer 0.
		Assets = MakeShared<FAssetCollection>();
	}
	const int32 PublishedAssetCount = ActiveGraph()->GetAssetCount();

	// Derived here, after both the resident and on-demand passes have finished counting. bFinished
	// goes up with it, so IsComplete() only starts answering once there is an answer to give.
	{
		FScopeLock Lock(&ContainerLoadStatsLock);
		// Every failure site records once per TOC file (see LoadOnDemandTocV1), so Failed cannot
		// outrun Attempted. Said out loud because the Max() below would otherwise clamp a new
		// per-inner-container failure site to Loaded = 0 and print "12 of 5 containers failed".
		ensureMsgf(ContainerLoadStats.Failed <= ContainerLoadStats.Attempted,
			TEXT("Container load recorded %d failures over %d attempted containers"),
			ContainerLoadStats.Failed, ContainerLoadStats.Attempted);
		ContainerLoadStats.Loaded = FMath::Max(0, ContainerLoadStats.Attempted - ContainerLoadStats.Failed);
		ContainerLoadStats.bFinished = true;
	}

	// One snapshot for the whole summary, so the progress text, the log line and the grouped
	// reasons below cannot disagree with each other.
	const FContainerLoadStats FinalStats = GetContainerLoadStats();

	// Three-way, not two: "nothing to load" is neither complete nor partial, and reporting it as
	// a partial load would print "0 of 0 containers failed" and an Error for a directory that
	// simply held no containers.
	const bool bNothingAttempted = FinalStats.Attempted == 0;

	if (Callbacks.OnProgressText)
	{
		if (bNothingAttempted)
		{
			Callbacks.OnProgressText(TEXT("No containers found to load."));
		}
		else
		{
			// Failed of Attempted, matching the CLI error: "Loaded of Attempted" would read as a
			// coverage figure, and Loaded is not one (a .uondemandtoc counts as a single failure
			// however many of its containers still contributed assets).
			Callbacks.OnProgressText(FinalStats.IsComplete()
				? FString::Printf(TEXT("Complete! Loaded %d total assets."), PublishedAssetCount)
				: FString::Printf(TEXT("PARTIAL! Loaded %d assets; %d of %d containers failed."),
					PublishedAssetCount, FinalStats.Failed, FinalStats.Attempted));
		}
	}
	if (Callbacks.OnTick) { Callbacks.OnTick(); }

	if (bNothingAttempted)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Warning,
			"No containers found to load in this directory (no .utoc and no .uondemandtoc files).");
	}
	else if (FinalStats.IsComplete())
	{
		UE_LOGF(LogIoStoreDependencyViewer, Display, "All loading complete");
	}
	else
	{
		// Error, not Warning: the asset count above looks like a whole build and is not one.
		UE_LOGF(LogIoStoreDependencyViewer, Error,
			"PARTIAL LOAD: %d of %d containers failed. The %d assets loaded cover only part of this build.",
			FinalStats.Failed, FinalStats.Attempted, PublishedAssetCount);
		for (const TPair<FString, int32>& Reason : FinalStats.FailureReasons)
		{
			UE_LOGF(LogIoStoreDependencyViewer, Error, "  %d container(s): %ls", Reason.Value, *Reason.Key);
		}
	}
	if (Callbacks.OnLoadComplete)
	{
		Callbacks.OnLoadComplete();
	}
	UE_LOGF(LogIoStoreDependencyViewer, Display, "Container loading complete");

	// Clear download caches now that loading is complete to free memory
	for (const TSharedPtr<FIoStoreReaderAdapter>& Adapter : IoStoreAdapters)
	{
		if (Adapter.IsValid() && Adapter->GetZenReader())
		{
			Adapter->GetZenReader()->ClearCache();
		}
	}

	return true;
}

// ============================================================================
// LoadOnDemandContainers
// ============================================================================

FIoStoreLoader::EOnDemandTocFormat FIoStoreLoader::DetectOnDemandTocFormat(const FString& TocFilename)
{
	using namespace UE::IoStore::Serialization;

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	TUniquePtr<IFileHandle> FileHandle(PlatformFile.OpenRead(*TocFilename));
	if (!FileHandle.IsValid())
	{
		return EOnDemandTocFormat::Unknown;
	}

	// FOnDemandTocHeader is shared between V1 and V2 namespaces (V2 uses `using` alias),
	// so reading via the V1 type is safe regardless of which version the file is.
	V1::FOnDemandTocHeader Header;
	if (!FileHandle->Read(reinterpret_cast<uint8*>(&Header), sizeof(Header)))
	{
		return EOnDemandTocFormat::Unknown;
	}

	if (!Header.Signature.IsValid() || !Header.Version.IsValid())
	{
		return EOnDemandTocFormat::Unknown;
	}

	if (Header.Version.Minor == uint16(EOnDemandTocMinorVersion::MemoryMapped))
	{
		return EOnDemandTocFormat::V1_MemoryMapped;
	}
	if (Header.Version.Minor == uint16(EOnDemandTocMinorVersion::Partitions))
	{
		return EOnDemandTocFormat::V2_Partitions;
	}
	return EOnDemandTocFormat::Unknown;
}

template<typename ContainerViewT>
bool FIoStoreLoader::ProcessOnDemandContainerView(const ContainerViewT& ContainerView, const FString& DirectoryPath, const TMap<FGuid, FAES::FAESKey>& EncryptionKeys)
{
	// Snapshot of the cloud config for the on-demand task's sibling-zen fetch
	// fallback. Same shape as the .utoc CreateLoadTask path.
	FContainerLoadCloudContext CloudContext;
	CloudContext.bUsePartialDownloads = bUsePartialDownloads;
	CloudContext.ZenExePath = ZenExePath;
	CloudContext.OidcExePath = OidcExePath;
	CloudContext.CloudNamespace = CloudNamespace;
	CloudContext.CloudBucket = CloudBucket;
	CloudContext.CloudBuildId = CloudBuildId;
	CloudContext.CloudProxyUrl = CloudProxyUrl;
	CloudContext.BaseDownloadDirectory = BaseDownloadDirectory;

	FOnDemandContainerLoadTask Task(
		FString(ContainerView.Header.ContainerName()),
		DirectoryPath,
		EncryptionKeys,
		CloudContext);

	// The caller records the failure, once per TOC file -- see the @return note on the declaration.
	return Task.LoadFromView(ContainerView, *Assets, MetaReader);
}

void FIoStoreLoader::LoadOnDemandTocV1(const FString& TocFile, const FString& DirectoryPath, const TMap<FGuid, FAES::FAESKey>& EncryptionKeys)
{
	using namespace UE::IoStore::Serialization;
	using namespace UE::IoStore::Serialization::V1;

	UE_LOGF(LogIoStoreDependencyViewer, Display, "Loading on-demand TOC (V1/MemoryMapped): %ls", *TocFile);

	TIoStatusOr<FOnDemandTocReader> MaybeReader = FOnDemandTocReader::Read(TocFile);
	if (!MaybeReader.IsOk())
	{
		UE_LOGF(LogIoStoreDependencyViewer, Warning, "Failed to load V1 on-demand TOC %ls: %ls",
			*TocFile, *MaybeReader.Status().ToString());
		RecordContainerFailure(FString(OnDemandFailureReasonPrefix) + TEXT(": TOC (V1/MemoryMapped) could not be read."));
		return;
	}

	FOnDemandTocReader Reader = MaybeReader.ConsumeValueOrDie();
	UE_LOGF(LogIoStoreDependencyViewer, Display, "V1 on-demand TOC loaded: %d containers", Reader.Containers().Num());

	bool bAnyContainerFailed = false;
	bool bAnyViewFailed = false;
	for (const FOnDemandContainerEntry& ContainerEntry : Reader.Containers())
	{
		FOnDemandTocStorage Storage;
		TIoStatusOr<FOnDemandContainerTocView> MaybeContainerView =
			Reader.ReadContainer(ContainerEntry, Storage, EOnDemandTocReaderOptions::None);

		if (!MaybeContainerView.IsOk())
		{
			UE_LOGF(LogIoStoreDependencyViewer, Warning, "Failed to read V1 container: %ls",
				*MaybeContainerView.Status().ToString());
			bAnyContainerFailed = true;
			continue;
		}

		if (!ProcessOnDemandContainerView(MaybeContainerView.ConsumeValueOrDie(), DirectoryPath, EncryptionKeys))
		{
			bAnyViewFailed = true;
		}
	}

	// One failure per TOC file, not per inner container: Attempted counts TOC files, so counting
	// inner containers here would let Failed exceed Attempted and make Loaded meaningless. When
	// both causes hit the same TOC the read failure names it -- it is the earlier of the two and
	// only one reason can be recorded.
	if (bAnyContainerFailed || bAnyViewFailed)
	{
		const TCHAR* Reason = bAnyContainerFailed
			? TEXT(": one or more containers inside a V1/MemoryMapped TOC could not be read.")
			: TEXT(": one or more container views inside a V1/MemoryMapped TOC could not be loaded (chunk id / entry count mismatch).");
		RecordContainerFailure(FString(OnDemandFailureReasonPrefix) + Reason);
	}
}

void FIoStoreLoader::LoadOnDemandTocV2(const FString& TocFile, const FString& DirectoryPath, const TMap<FGuid, FAES::FAESKey>& EncryptionKeys)
{
	using namespace UE::IoStore::Serialization;
	using namespace UE::IoStore::Serialization::V2;

	UE_LOGF(LogIoStoreDependencyViewer, Display, "Loading on-demand TOC (V2/Partitions): %ls", *TocFile);

	TIoStatusOr<FOnDemandTocReader> MaybeReader = FOnDemandTocReader::Read(TocFile);
	if (!MaybeReader.IsOk())
	{
		UE_LOGF(LogIoStoreDependencyViewer, Warning, "Failed to load V2 on-demand TOC %ls: %ls",
			*TocFile, *MaybeReader.Status().ToString());
		RecordContainerFailure(FString(OnDemandFailureReasonPrefix) + TEXT(": TOC (V2/Partitions) could not be read."));
		return;
	}

	FOnDemandTocReader Reader = MaybeReader.ConsumeValueOrDie();
	UE_LOGF(LogIoStoreDependencyViewer, Display, "V2 on-demand TOC loaded: %d containers", Reader.Containers().Num());

	bool bAnyContainerFailed = false;
	bool bAnyViewFailed = false;
	for (const FOnDemandContainerEntry& ContainerEntry : Reader.Containers())
	{
		FOnDemandTocStorage Storage;
		TIoStatusOr<FOnDemandContainerTocView> MaybeContainerView =
			Reader.ReadContainer(ContainerEntry, Storage, EOnDemandTocReaderOptions::None);

		if (!MaybeContainerView.IsOk())
		{
			UE_LOGF(LogIoStoreDependencyViewer, Warning, "Failed to read V2 container: %ls",
				*MaybeContainerView.Status().ToString());
			bAnyContainerFailed = true;
			continue;
		}

		if (!ProcessOnDemandContainerView(MaybeContainerView.ConsumeValueOrDie(), DirectoryPath, EncryptionKeys))
		{
			bAnyViewFailed = true;
		}
	}

	// One failure per TOC file, not per inner container: see LoadOnDemandTocV1.
	if (bAnyContainerFailed || bAnyViewFailed)
	{
		const TCHAR* Reason = bAnyContainerFailed
			? TEXT(": one or more containers inside a V2/Partitions TOC could not be read.")
			: TEXT(": one or more container views inside a V2/Partitions TOC could not be loaded (chunk id / entry count mismatch).");
		RecordContainerFailure(FString(OnDemandFailureReasonPrefix) + Reason);
	}
}

bool FIoStoreLoader::LoadOnDemandContainers(const FString& DirectoryPath, const TMap<FGuid, FAES::FAESKey>& EncryptionKeys)
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

	TArray<FString> OnDemandTocFiles;
	PlatformFile.FindFilesRecursively(OnDemandTocFiles, *DirectoryPath, TEXT(".uondemandtoc"));

	if (OnDemandTocFiles.Num() == 0)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Display, "No .uondemandtoc files found");
		return false;
	}

	UE_LOGF(LogIoStoreDependencyViewer, Display, "Found %d .uondemandtoc files", OnDemandTocFiles.Num());

	// On-demand TOCs are containers too, and on a cosmetics-heavy build they hold most of the
	// assets. Leaving them out of Attempted would let a build whose every .uondemandtoc was
	// unreadable still report complete -- the mirror image of the .utoc case these stats exist for.
	{
		FScopeLock Lock(&ContainerLoadStatsLock);
		ContainerLoadStats.Attempted += OnDemandTocFiles.Num();
	}

	TArray<UE::Tasks::FTask> OnDemandTasks;

	for (const FString& TocFile : OnDemandTocFiles)
	{
		UE::Tasks::FTask Task = UE::Tasks::Launch(TEXT("LoadOnDemandTOC"), [this, TocFile, DirectoryPath, &EncryptionKeys]()
		{
			const EOnDemandTocFormat Format = DetectOnDemandTocFormat(TocFile);
			switch (Format)
			{
			case EOnDemandTocFormat::V1_MemoryMapped:
				LoadOnDemandTocV1(TocFile, DirectoryPath, EncryptionKeys);
				break;
			case EOnDemandTocFormat::V2_Partitions:
				LoadOnDemandTocV2(TocFile, DirectoryPath, EncryptionKeys);
				break;
			default:
				UE_LOGF(LogIoStoreDependencyViewer, Warning,
					"Skipping on-demand TOC %ls: unsupported or unrecognized format (header signature/version invalid).",
					*TocFile);
				RecordContainerFailure(FString(OnDemandFailureReasonPrefix) +
					TEXT(": TOC format is unsupported or unrecognized (header signature/version invalid)."));
				break;
			}
		});

		OnDemandTasks.Add(Task);
	}

	if (OnDemandTasks.Num() > 0)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Display, "Waiting for %d on-demand TOCs to load in parallel...", OnDemandTasks.Num());
		UE::Tasks::Wait(OnDemandTasks);
		UE_LOGF(LogIoStoreDependencyViewer, Display, "All on-demand TOCs loaded");
	}

	return true;
}

// ============================================================================
// Synchronous API
// ============================================================================

bool FIoStoreLoader::LoadFromDirectorySync(const FString& DirectoryPath, const FLoadingProgressCallbacks& Callbacks)
{
	if (!FPaths::DirectoryExists(DirectoryPath))
	{
		UE_LOGF(LogIoStoreDependencyViewer, Error, "Directory does not exist: %ls", *DirectoryPath);
		return false;
	}

	UE_LOGF(LogIoStoreDependencyViewer, Display, "Loading IoStore containers from: %ls", *DirectoryPath);

	// Load .umeta files first for filename resolution
	LoadMetaData(DirectoryPath);

	LoadAllContainersWithProgress(DirectoryPath, Callbacks);

	const int32 LoadedAssetCount = ActiveGraph()->GetAssetCount();
	UE_LOGF(LogIoStoreDependencyViewer, Display, "Loaded %d total assets/chunks", LoadedAssetCount);

	SetLoadedBuildSource(FString::Printf(TEXT("Local: %s"), *DirectoryPath));

	return LoadedAssetCount > 0;
}

bool FIoStoreLoader::LoadCloudBuildSync(const IoStoreConfig::FCloudBuildConfig& Config, const FLoadingProgressCallbacks& Callbacks)
{
	UE_LOGF(LogIoStoreDependencyViewer, Display, "Loading cloud build: %ls/%ls/%ls from %ls",
		*Config.Namespace, *Config.BucketId, *Config.BuildId, *Config.DownloadDirectory);

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	TArray<FString> UtocFiles;
	PlatformFile.FindFilesRecursively(UtocFiles, *Config.DownloadDirectory, TEXT(".utoc"));

	if (UtocFiles.Num() == 0)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Error, "No .utoc files found in directory: %ls", *Config.DownloadDirectory);
		if (Callbacks.OnError)
		{
			Callbacks.OnError(TEXT("Load"), TEXT("No .utoc files found in cloud build directory"));
		}
		return false;
	}

	// Load encryption keys for encrypted builds
	IoStoreConfig::LoadCryptoKeysForBuild(Config);

	if (Config.bPartialDownload)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Display, "Loading partial download: %ls/%ls/%ls",
			*Config.Namespace, *Config.BucketId, *Config.BuildId);

		IoStoreConfig::CleanupPartCache(Config.DownloadDirectory);

		FString LocalZenExePath;
		FString LocalOidcExePath;
		IoStoreConfig::FindZenExePath(LocalZenExePath);
		if (!IoStoreConfig::ValidateZenExe(LocalZenExePath, true))
		{
			return false;
		}
		IoStoreConfig::FindOidcTokenExePath(LocalOidcExePath, LocalZenExePath);
		IoStoreConfig::ValidateOidcTokenExe(LocalOidcExePath, true);

		ZenExePath = LocalZenExePath;
		OidcExePath = LocalOidcExePath;
		CloudNamespace = Config.Namespace;
		CloudBucket = Config.BucketId;
		CloudBuildId = Config.BuildId;
		CloudProxyUrl = Config.Host;
		BaseDownloadDirectory = Config.DownloadDirectory;
		bUsePartialDownloads = true;
	}
	else
	{
		UE_LOGF(LogIoStoreDependencyViewer, Display, "Loading full download: %ls/%ls/%ls",
			*Config.Namespace, *Config.BucketId, *Config.BuildId);
	}

	if (LoadFromDirectorySync(Config.DownloadDirectory, Callbacks))
	{
		SetLoadedBuildSource(FString::Printf(TEXT("Cloud: %s/%s/%s"), *Config.Namespace, *Config.BucketId, *Config.BuildId));
		return true;
	}

	SetLoadedBuildSource(FString());
	return false;
}

// ============================================================================
// JSON export helpers (file-scope statics)
// ============================================================================

static TSharedPtr<FJsonObject> BuildAssetJsonObject(const FIoStoreAssetInfo& Asset)
{
	TSharedPtr<FJsonObject> AssetObj = MakeShared<FJsonObject>();
	AssetObj->SetStringField(TEXT("chunkId"), LexToString(Asset.ChunkId));
	AssetObj->SetStringField(TEXT("packageId"), LexToString(Asset.PackageId));
	AssetObj->SetStringField(TEXT("fileName"), Asset.FileName);
	AssetObj->SetStringField(TEXT("packageName"), Asset.PackageName);
	AssetObj->SetStringField(TEXT("containerName"), Asset.ContainerName);
	AssetObj->SetNumberField(TEXT("size"), static_cast<double>(Asset.Size));
	AssetObj->SetNumberField(TEXT("compressedSize"), static_cast<double>(Asset.CompressedSize));
	// Inclusive = this asset + every asset reachable via hard deps (unique).
	// Exclusive size is the existing "size"/"compressedSize" fields above.
	AssetObj->SetNumberField(TEXT("inclusiveSize"), static_cast<double>(Asset.InclusiveSize));
	AssetObj->SetNumberField(TEXT("inclusiveCompressedSize"), static_cast<double>(Asset.InclusiveCompressedSize));
	AssetObj->SetBoolField(TEXT("isCompressed"), Asset.bIsCompressed);
	AssetObj->SetNumberField(TEXT("hardDepCount"), Asset.HardDependencies.Num());
	AssetObj->SetNumberField(TEXT("softDepCount"), Asset.SoftDependencies.Num());

	TArray<TSharedPtr<FJsonValue>> TagArray;
	for (const FString& AssetTag : Asset.Tags)
	{
		TagArray.Add(MakeShared<FJsonValueString>(AssetTag));
	}
	AssetObj->SetArrayField(TEXT("tags"), TagArray);

	return AssetObj;
}

// deps.json keys assets by ChunkId, so a chunk listed by both a .utoc and its .uondemandtoc twin
// keeps one entry. Tag sets exist only on the .uondemandtoc side, so fold the twin's tags in.
static TSharedPtr<FJsonObject> BuildChunkAssetJsonObject(const IAssetGraph& InAssets, const TSharedPtr<FIoStoreAssetInfo>& Asset)
{
	TSharedPtr<FJsonObject> AssetObj = BuildAssetJsonObject(*Asset);
	const TSharedPtr<FIoStoreAssetInfo> Twin = InAssets.ResolvePreferredVariant(Asset,
		Asset->IsOnDemandContainer() ? EContainerVariantPreference::Utoc : EContainerVariantPreference::OnDemandToc);
	if (Twin != Asset && !Twin->Tags.IsEmpty())
	{
		TArray<FString> Tags = Asset->Tags;
		for (const FString& TwinTag : Twin->Tags)
		{
			Tags.AddUnique(TwinTag);
		}
		TArray<TSharedPtr<FJsonValue>> TagArray;
		for (const FString& AssetTag : Tags)
		{
			TagArray.Add(MakeShared<FJsonValueString>(AssetTag));
		}
		AssetObj->SetArrayField(TEXT("tags"), TagArray);
	}
	return AssetObj;
}

static TSharedPtr<FJsonObject> BuildDependencyJsonObject(
	const FIoStoreAssetInfo& Asset,
	const IAssetGraph& InGraph)
{
	TSharedPtr<FJsonObject> DepObj = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> HardDeps;
	TArray<TSharedPtr<FJsonValue>> SoftDeps;
	TArray<TSharedPtr<FJsonValue>> HardMissing;
	TArray<TSharedPtr<FJsonValue>> SoftMissing;

	// Present deps are emitted as ChunkId; deps that point outside the loaded
	// build land in *_missing keyed by Dep.PackageName (real path if MetaReader
	// resolved it during load, else the hex PackageId fallback).
	for (const FAssetDependency& Dep : Asset.HardDependencies)
	{
		const TSharedPtr<FIoStoreAssetInfo> DepAsset = InGraph.FindAssetByPackageId(Dep.PackageId);
		if (DepAsset.IsValid())
		{
			HardDeps.Add(MakeShared<FJsonValueString>(LexToString(DepAsset->ChunkId)));
		}
		else
		{
			HardMissing.Add(MakeShared<FJsonValueString>(Dep.PackageName));
		}
	}

	for (const FAssetDependency& Dep : Asset.SoftDependencies)
	{
		const TSharedPtr<FIoStoreAssetInfo> DepAsset = InGraph.FindAssetByPackageId(Dep.PackageId);
		if (DepAsset.IsValid())
		{
			SoftDeps.Add(MakeShared<FJsonValueString>(LexToString(DepAsset->ChunkId)));
		}
		else
		{
			SoftMissing.Add(MakeShared<FJsonValueString>(Dep.PackageName));
		}
	}

	DepObj->SetArrayField(TEXT("hard"), HardDeps);
	DepObj->SetArrayField(TEXT("soft"), SoftDeps);
	DepObj->SetArrayField(TEXT("hard_missing"), HardMissing);
	DepObj->SetArrayField(TEXT("soft_missing"), SoftMissing);
	return DepObj;
}

void FIoStoreLoader::RecordContainerFailure(const FString& GroupedReason)
{
	FScopeLock Lock(&ContainerLoadStatsLock);
	ContainerLoadStats.Failed++;
	ContainerLoadStats.FailureReasons.FindOrAdd(GroupedReason)++;
}

FContainerLoadStats FIoStoreLoader::GetContainerLoadStats() const
{
	FScopeLock Lock(&ContainerLoadStatsLock);
	return ContainerLoadStats;
}

void FIoStoreLoader::AddContainerLoadStatsToJson(const TSharedPtr<FJsonObject>& RootObj) const
{
	if (!RootObj.IsValid())
	{
		return;
	}

	// Snapshot rather than reading the member: BeginExportAssetsToJson calls this from its
	// background task, so iterating FailureReasons in place could race a load writing it.
	const FContainerLoadStats Stats = GetContainerLoadStats();

	TSharedPtr<FJsonObject> StatsObj = MakeShared<FJsonObject>();
	StatsObj->SetNumberField(TEXT("containersAttempted"), Stats.Attempted);
	StatsObj->SetNumberField(TEXT("containersLoaded"), Stats.Loaded);
	StatsObj->SetNumberField(TEXT("containersFailed"), Stats.Failed);
	StatsObj->SetBoolField(TEXT("complete"), Stats.IsComplete());

	TArray<TSharedPtr<FJsonValue>> ReasonArray;
	for (const TPair<FString, int32>& Reason : Stats.FailureReasons)
	{
		TSharedPtr<FJsonObject> ReasonObj = MakeShared<FJsonObject>();
		ReasonObj->SetStringField(TEXT("reason"), Reason.Key);
		ReasonObj->SetNumberField(TEXT("containerCount"), Reason.Value);
		ReasonArray.Add(MakeShared<FJsonValueObject>(ReasonObj));
	}
	StatsObj->SetArrayField(TEXT("failureReasons"), ReasonArray);

	RootObj->SetObjectField(TEXT("containerLoad"), StatsObj);
}

// ============================================================================
// ExportAssetsToJsonSync
// ============================================================================

bool FIoStoreLoader::ExportAssetsToJsonSync(const FString& OutputPath)
{
	if (ActiveGraph()->GetAssetCount() == 0)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Warning, "No assets loaded for export");
		return false;
	}

	// Deliberately emits BOTH variants of a twinned container, unlike the deps export. This is
	// a JSON array, so duplicate ChunkIds can coexist, and each entry carries its own
	// containerName, sizes and tags -- which is the point: comparing a chunk's .utoc and
	// .uondemandtoc metadata side by side is what this export is for. The deps export collapses
	// to one entry per ChunkId only because its JSON is keyed by ChunkId and an object cannot
	// hold duplicate keys. So the two exports legitimately report different entry counts, and
	// anything summing sizes from this file must group by containerName first.
	TArray<TSharedPtr<FJsonValue>> AssetArray;
	ActiveGraph()->ForEachAsset([&AssetArray](const TSharedPtr<FIoStoreAssetInfo>& Asset)
	{
		if (!Asset.IsValid())
			return;

		AssetArray.Add(MakeShared<FJsonValueObject>(BuildAssetJsonObject(*Asset)));
	});

	TSharedPtr<FJsonObject> RootObj = MakeShared<FJsonObject>();
	RootObj->SetArrayField(TEXT("assets"), AssetArray);
	AddContainerLoadStatsToJson(RootObj);

	TUniquePtr<FArchive> FileArchive(IFileManager::Get().CreateFileWriter(*OutputPath));
	if (!FileArchive)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Error, "Failed to create file for writing: %ls", *OutputPath);
		return false;
	}

	TSharedRef<TJsonWriter<UTF8CHAR>> Writer = TJsonWriterFactory<UTF8CHAR>::Create(FileArchive.Get());
	FJsonSerializer::Serialize(RootObj.ToSharedRef(), Writer);
	Writer->Close();
	FileArchive->Close();

	if (FileArchive->IsError())
	{
		UE_LOGF(LogIoStoreDependencyViewer, Error, "Failed to write assets JSON (I/O error): %ls", *OutputPath);
		return false;
	}

	UE_LOGF(LogIoStoreDependencyViewer, Display, "Exported %d assets to: %ls", ActiveGraph()->GetAssetCount(), *OutputPath);
	return true;
}

// ============================================================================
// ExportDepsToJsonSync
// ============================================================================

/**
 * Build the dependency-export JSON tree: the whole of what both deps exports write.
 *
 * Extracted because the two entry points had ~195 near-identical lines and had already drifted:
 * CL 59402264 landed the same fix into both AND the same defect into both (each read the
 * moved-from collection in its single-root branch). They now differ only in how they write the
 * result -- ExportDepsToJsonSync writes it inline, BeginExportDepsToJson hands it to a task.
 *
 * @param Graph       the pinned graph to read; pinned once by the caller so a load finishing
 *                    midway cannot hand the second half of the file a different graph.
 * @param RootPackage empty for the flat whole-build table, otherwise the subgraph root.
 * @param Depth       -1 for unlimited, else the dependency depth limit.
 * @return the populated root object, or null when there is nothing to export (reason logged).
 */
TSharedPtr<FJsonObject> FIoStoreLoader::BuildDepsJsonRoot(
	const IAssetGraph& Graph,
	const FString& RootPackage,
	int32 Depth) const
{
	// Here rather than in the two callers: an empty graph has to fail the export, not write an
	// empty file and report success. Both paths checked this before they were merged, and putting
	// it in the shared body is what stops the next caller inheriting the hole instead of the check.
	if (Graph.GetAssetCount() == 0)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Warning, "No assets loaded for export");
		return nullptr;
	}

	TSharedPtr<FJsonObject> RootObj = MakeShared<FJsonObject>();
	TSharedPtr<FJsonObject> AssetsMap = MakeShared<FJsonObject>();
	TSharedPtr<FJsonObject> DepsMap = MakeShared<FJsonObject>();

	if (RootPackage.IsEmpty())
	{
		// Iterate AllAssets so deps.json mirrors assets.json coverage. Chunks without
		// package data (failed/empty container header) get empty hard/soft dep arrays.
		// Both maps are keyed by ChunkId, and a .utoc/.uondemandtoc twin pair shares every
		// ChunkId, so emit only the canonical variant of each pair -- otherwise the second
		// write silently overwrites the first and the exported count claims ~64% more
		// entries than the file holds. BuildChunkAssetJsonObject already folds the other
		// variant's tags in, so nothing is lost by skipping it.
		int32 NumExported = 0;
		Graph.ForEachAsset([&](const TSharedPtr<FIoStoreAssetInfo>& Asset)
		{
			if (!Asset.IsValid())
				return;

			if (Graph.FindAssetByChunkId(Asset->ChunkId) != Asset)
				return;

			AssetsMap->SetObjectField(LexToString(Asset->ChunkId), BuildChunkAssetJsonObject(Graph, Asset));
			DepsMap->SetObjectField(LexToString(Asset->ChunkId), BuildDependencyJsonObject(*Asset, Graph));
			++NumExported;
		});
		UE_LOGF(LogIoStoreDependencyViewer, Display,
			"Exporting %d chunk(s) (%d asset entries collapsed to their canonical container variant)",
			NumExported, Graph.GetAssetCount() - NumExported);

		RootObj->SetObjectField(TEXT("assets"), AssetsMap);
		RootObj->SetObjectField(TEXT("dependencies"), DepsMap);
	}
	else
	{
		TSharedPtr<FIoStoreAssetInfo> RootAsset = nullptr;

		RootAsset = Graph.FindAssetByPackageName(RootPackage);

		if (!RootAsset.IsValid())
		{
			UE_LOGF(LogIoStoreDependencyViewer, Warning, "Root asset not found: %ls", *RootPackage);
			return nullptr;
		}

		TSet<FIoChunkId> VisitedChunks;
		TMap<FIoChunkId, int32> ChunkDepths;
		TQueue<FIoChunkId> Queue;

		Queue.Enqueue(RootAsset->ChunkId);
		ChunkDepths.Add(RootAsset->ChunkId, 0);

		while (!Queue.IsEmpty())
		{
			FIoChunkId CurrentChunkId;
			Queue.Dequeue(CurrentChunkId);

			if (VisitedChunks.Contains(CurrentChunkId))
				continue;

			VisitedChunks.Add(CurrentChunkId);

			const TSharedPtr<FIoStoreAssetInfo> AssetPtr = Graph.FindAssetByChunkId(CurrentChunkId);
			if (!AssetPtr.IsValid())
				continue;

			const TSharedPtr<FIoStoreAssetInfo>& Asset = AssetPtr;
			int32 CurrentDepth = ChunkDepths[CurrentChunkId];

			AssetsMap->SetObjectField(LexToString(CurrentChunkId), BuildChunkAssetJsonObject(Graph, Asset));

			if (Depth == -1 || CurrentDepth < Depth)
			{
				for (const FAssetDependency& Dep : Asset->HardDependencies)
				{
					const TSharedPtr<FIoStoreAssetInfo> DepAssetPtr = Graph.FindAssetByPackageId(Dep.PackageId);
					if (DepAssetPtr && DepAssetPtr.IsValid())
					{
						FIoChunkId DepChunkId = DepAssetPtr->ChunkId;
						if (!VisitedChunks.Contains(DepChunkId) && !ChunkDepths.Contains(DepChunkId))
						{
							Queue.Enqueue(DepChunkId);
							ChunkDepths.Add(DepChunkId, CurrentDepth + 1);
						}
					}
				}

				for (const FAssetDependency& Dep : Asset->SoftDependencies)
				{
					const TSharedPtr<FIoStoreAssetInfo> DepAssetPtr = Graph.FindAssetByPackageId(Dep.PackageId);
					if (DepAssetPtr && DepAssetPtr.IsValid())
					{
						FIoChunkId DepChunkId = DepAssetPtr->ChunkId;
						if (!VisitedChunks.Contains(DepChunkId) && !ChunkDepths.Contains(DepChunkId))
						{
							Queue.Enqueue(DepChunkId);
							ChunkDepths.Add(DepChunkId, CurrentDepth + 1);
						}
					}
				}
			}
		}

		TSet<FIoChunkId> TreeVisited;
		TFunction<TSharedPtr<FJsonObject>(FIoChunkId, int32)> BuildTree = [&](FIoChunkId ChunkId, int32 CurrentDepth) -> TSharedPtr<FJsonObject>
		{
			TSharedPtr<FJsonObject> TreeNode = MakeShared<FJsonObject>();
			TreeNode->SetStringField(TEXT("chunkId"), LexToString(ChunkId));

			if (TreeVisited.Contains(ChunkId))
			{
				TreeNode->SetArrayField(TEXT("hardDeps"), TArray<TSharedPtr<FJsonValue>>());
				TreeNode->SetArrayField(TEXT("softDeps"), TArray<TSharedPtr<FJsonValue>>());
				return TreeNode;
			}
			TreeVisited.Add(ChunkId);

			TArray<TSharedPtr<FJsonValue>> HardDepsArray;
			TArray<TSharedPtr<FJsonValue>> SoftDepsArray;

			const TSharedPtr<FIoStoreAssetInfo> AssetPtr = Graph.FindAssetByChunkId(ChunkId);
			if (AssetPtr.IsValid())
			{
				const TSharedPtr<FIoStoreAssetInfo>& Asset = AssetPtr;

				if (Depth == -1 || CurrentDepth < Depth)
				{
					for (const FAssetDependency& Dep : Asset->HardDependencies)
					{
						const TSharedPtr<FIoStoreAssetInfo> DepAssetPtr = Graph.FindAssetByPackageId(Dep.PackageId);
						if (DepAssetPtr && DepAssetPtr.IsValid() && VisitedChunks.Contains(DepAssetPtr->ChunkId))
						{
							HardDepsArray.Add(MakeShared<FJsonValueObject>(BuildTree(DepAssetPtr->ChunkId, CurrentDepth + 1)));
						}
					}

					for (const FAssetDependency& Dep : Asset->SoftDependencies)
					{
						const TSharedPtr<FIoStoreAssetInfo> DepAssetPtr = Graph.FindAssetByPackageId(Dep.PackageId);
						if (DepAssetPtr && DepAssetPtr.IsValid() && VisitedChunks.Contains(DepAssetPtr->ChunkId))
						{
							SoftDepsArray.Add(MakeShared<FJsonValueObject>(BuildTree(DepAssetPtr->ChunkId, CurrentDepth + 1)));
						}
					}
				}
			}

			TreeNode->SetArrayField(TEXT("hardDeps"), HardDepsArray);
			TreeNode->SetArrayField(TEXT("softDeps"), SoftDepsArray);
			return TreeNode;
		};

		RootObj->SetStringField(TEXT("root"), LexToString(RootAsset->ChunkId));
		RootObj->SetObjectField(TEXT("dependencyTree"), BuildTree(RootAsset->ChunkId, 0));
		RootObj->SetObjectField(TEXT("assets"), AssetsMap);
	}

	// Outside the branch above: a -root subgraph taken from a partial load needs the marker more
	// than a flat table does, because an absent dependency there is indistinguishable from one
	// that was never in the build.
	AddContainerLoadStatsToJson(RootObj);

	return RootObj;
}

bool FIoStoreLoader::ExportEdgeAssetsToJsonSync(const FString& OutputPath,
	const FString& FromContainer, const FString& ToContainer) const
{
	const TSharedRef<const IAssetGraph> Graph = ActiveGraph();
	if (Graph->GetAssetCount() == 0)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Warning, "No assets loaded for export");
		return false;
	}

	const TArray<TPair<FString, FString>> Pairs =
		CollectEdgeJustifications(*Graph, FromContainer, ToContainer);

	// An empty result is reported rather than written: asking why A depends on B and being handed
	// an empty file reads like "no reason", when the real answer is that the edge does not exist.
	if (Pairs.Num() == 0)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Error,
			"No references from %ls to %ls -- check the container names (use the names from "
			"-ExportContainerGraph, which drop the .utoc/.uondemandtoc extension).",
			*FromContainer, *ToContainer);
		return false;
	}

	TSharedPtr<FJsonObject> RootObj = MakeShared<FJsonObject>();
	RootObj->SetStringField(TEXT("from"), ContainerIdentity(FromContainer));
	RootObj->SetStringField(TEXT("to"), ContainerIdentity(ToContainer));
	RootObj->SetNumberField(TEXT("referenceCount"), Pairs.Num());

	TArray<TSharedPtr<FJsonValue>> Rows;
	Rows.Reserve(Pairs.Num());
	for (const TPair<FString, FString>& Pair : Pairs)
	{
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("referencer"), Pair.Key);
		Row->SetStringField(TEXT("referenced"), Pair.Value);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	RootObj->SetArrayField(TEXT("references"), Rows);

	AddContainerLoadStatsToJson(RootObj);

	TUniquePtr<FArchive> FileArchive(IFileManager::Get().CreateFileWriter(*OutputPath));
	if (!FileArchive)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Error, "Failed to create file for writing: %ls", *OutputPath);
		return false;
	}

	TSharedRef<TJsonWriter<UTF8CHAR>> Writer = TJsonWriterFactory<UTF8CHAR>::Create(FileArchive.Get());
	FJsonSerializer::Serialize(RootObj.ToSharedRef(), Writer);
	Writer->Close();
	FileArchive->Close();

	if (FileArchive->IsError())
	{
		UE_LOGF(LogIoStoreDependencyViewer, Error, "Failed to write edge assets JSON (I/O error): %ls", *OutputPath);
		return false;
	}

	UE_LOGF(LogIoStoreDependencyViewer, Display, "Edge %ls -> %ls: %d reference(s) -> %ls",
		*ContainerIdentity(FromContainer), *ContainerIdentity(ToContainer), Pairs.Num(), *OutputPath);
	return true;
}

bool FIoStoreLoader::ExportContainerAssetsToJsonSync(const FString& OutputPath,
	const FString& Container, EContainerJustificationDirection Direction) const
{
	const TSharedRef<const IAssetGraph> Graph = ActiveGraph();
	if (Graph->GetAssetCount() == 0)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Warning, "No assets loaded for export");
		return false;
	}

	const TArray<FContainerJustification> Rows =
		CollectContainerJustifications(*Graph, Container, Direction);

	const TCHAR* DirectionName =
		Direction == EContainerJustificationDirection::Outgoing ? TEXT("outgoing") :
		Direction == EContainerJustificationDirection::Incoming ? TEXT("incoming") : TEXT("both");

	// Reported rather than written, for the same reason as the single-edge export: an empty file
	// reads like "this container depends on nothing", when the real answer is usually a mistyped
	// name -- or a direction that genuinely has no rows, which is worth saying separately.
	if (Rows.Num() == 0)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Error,
			"No %ls cross-container references touching %ls -- check the container name (use the "
			"names from -ExportContainerGraph, which drop the .utoc/.uondemandtoc extension), or "
			"try the other direction.",
			DirectionName, *Container);
		return false;
	}

	int32 NumOutgoing = 0;
	for (const FContainerJustification& Row : Rows)
	{
		NumOutgoing += Row.bOutgoing ? 1 : 0;
	}

	TSharedPtr<FJsonObject> RootObj = MakeShared<FJsonObject>();
	RootObj->SetStringField(TEXT("container"), ContainerIdentity(Container));
	// Recorded so a one-direction file is never mistaken for a complete one.
	RootObj->SetStringField(TEXT("directions"), DirectionName);
	RootObj->SetNumberField(TEXT("referenceCount"), Rows.Num());
	RootObj->SetNumberField(TEXT("outgoingCount"), NumOutgoing);
	RootObj->SetNumberField(TEXT("incomingCount"), Rows.Num() - NumOutgoing);

	TArray<TSharedPtr<FJsonValue>> JsonRows;
	JsonRows.Reserve(Rows.Num());
	for (const FContainerJustification& Row : Rows)
	{
		TSharedPtr<FJsonObject> JsonRow = MakeShared<FJsonObject>();
		JsonRow->SetStringField(TEXT("referencer"), Row.ReferencingAsset);
		JsonRow->SetStringField(TEXT("referenced"), Row.ReferencedAsset);
		JsonRow->SetStringField(TEXT("otherContainer"), Row.OtherContainer);
		// Spelled out rather than a bool: the row is unreadable without knowing which end the
		// subject container is on.
		JsonRow->SetStringField(TEXT("direction"), Row.bOutgoing ? TEXT("outgoing") : TEXT("incoming"));
		JsonRows.Add(MakeShared<FJsonValueObject>(JsonRow));
	}
	RootObj->SetArrayField(TEXT("references"), JsonRows);

	AddContainerLoadStatsToJson(RootObj);

	TUniquePtr<FArchive> FileArchive(IFileManager::Get().CreateFileWriter(*OutputPath));
	if (!FileArchive)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Error, "Failed to create file for writing: %ls", *OutputPath);
		return false;
	}

	TSharedRef<TJsonWriter<UTF8CHAR>> Writer = TJsonWriterFactory<UTF8CHAR>::Create(FileArchive.Get());
	FJsonSerializer::Serialize(RootObj.ToSharedRef(), Writer);
	Writer->Close();
	FileArchive->Close();

	if (FileArchive->IsError())
	{
		UE_LOGF(LogIoStoreDependencyViewer, Error,
			"Failed to write container assets JSON (I/O error): %ls", *OutputPath);
		return false;
	}

	UE_LOGF(LogIoStoreDependencyViewer, Display,
		"Container %ls (%ls): %d reference(s) (%d out, %d in) -> %ls",
		*ContainerIdentity(Container), DirectionName, Rows.Num(), NumOutgoing,
		Rows.Num() - NumOutgoing, *OutputPath);
	return true;
}

bool FIoStoreLoader::ExportContainerGraphToJsonSync(const FString& OutputPath) const
{
	const TSharedRef<const IAssetGraph> Graph = ActiveGraph();
	if (Graph->GetAssetCount() == 0)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Warning, "No assets loaded for export");
		return false;
	}

	const FContainerGraph ContainerGraph = BuildContainerGraph(*Graph);

	TSharedPtr<FJsonObject> RootObj = MakeShared<FJsonObject>();

	TArray<TSharedPtr<FJsonValue>> NodeArray;
	for (const FContainerNode& Node : ContainerGraph.Nodes)
	{
		TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetStringField(TEXT("name"), Node.Name);
		Obj->SetNumberField(TEXT("assetCount"), Node.AssetCount);
		Obj->SetNumberField(TEXT("size"), static_cast<double>(Node.Size));
		Obj->SetNumberField(TEXT("compressedSize"), static_cast<double>(Node.CompressedSize));
		NodeArray.Add(MakeShared<FJsonValueObject>(Obj));
	}
	RootObj->SetArrayField(TEXT("containers"), NodeArray);

	TArray<TSharedPtr<FJsonValue>> EdgeArray;
	for (const FContainerEdge& Edge : ContainerGraph.Edges)
	{
		TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetStringField(TEXT("from"), ContainerGraph.Nodes[Edge.FromIndex].Name);
		Obj->SetStringField(TEXT("to"), ContainerGraph.Nodes[Edge.ToIndex].Name);
		Obj->SetNumberField(TEXT("hard"), Edge.HardCount);
		Obj->SetNumberField(TEXT("soft"), Edge.SoftCount);
		Obj->SetBoolField(TEXT("backEdge"), Edge.IsBackEdge);

		TArray<TSharedPtr<FJsonValue>> Sample;
		for (const TPair<FString, FString>& Pair : Edge.SampleJustifications)
		{
			TSharedPtr<FJsonObject> PairObj = MakeShared<FJsonObject>();
			PairObj->SetStringField(TEXT("referencer"), Pair.Key);
			PairObj->SetStringField(TEXT("referenced"), Pair.Value);
			Sample.Add(MakeShared<FJsonValueObject>(PairObj));
		}
		Obj->SetArrayField(TEXT("sample"), Sample);
		EdgeArray.Add(MakeShared<FJsonValueObject>(Obj));
	}
	RootObj->SetArrayField(TEXT("edges"), EdgeArray);

	TArray<TSharedPtr<FJsonValue>> CycleArray;
	for (const TArray<int32>& Cycle : ContainerGraph.Cycles)
	{
		TArray<TSharedPtr<FJsonValue>> Members;
		for (int32 NodeIndex : Cycle)
		{
			Members.Add(MakeShared<FJsonValueString>(ContainerGraph.Nodes[NodeIndex].Name));
		}
		TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetArrayField(TEXT("containers"), Members);
		CycleArray.Add(MakeShared<FJsonValueObject>(Obj));
	}
	RootObj->SetArrayField(TEXT("cycles"), CycleArray);

	TSharedPtr<FJsonObject> Totals = MakeShared<FJsonObject>();
	Totals->SetNumberField(TEXT("containers"), ContainerGraph.Nodes.Num());
	Totals->SetNumberField(TEXT("edges"), ContainerGraph.Edges.Num());
	Totals->SetNumberField(TEXT("crossings"), ContainerGraph.TotalCrossings());
	Totals->SetNumberField(TEXT("cycles"), ContainerGraph.Cycles.Num());
	RootObj->SetObjectField(TEXT("totals"), Totals);

	AddContainerLoadStatsToJson(RootObj);

	TUniquePtr<FArchive> FileArchive(IFileManager::Get().CreateFileWriter(*OutputPath));
	if (!FileArchive)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Error, "Failed to create file for writing: %ls", *OutputPath);
		return false;
	}

	TSharedRef<TJsonWriter<UTF8CHAR>> Writer = TJsonWriterFactory<UTF8CHAR>::Create(FileArchive.Get());
	FJsonSerializer::Serialize(RootObj.ToSharedRef(), Writer);
	Writer->Close();
	FileArchive->Close();

	if (FileArchive->IsError())
	{
		UE_LOGF(LogIoStoreDependencyViewer, Error, "Failed to write container graph JSON (I/O error): %ls", *OutputPath);
		return false;
	}

	UE_LOGF(LogIoStoreDependencyViewer, Display,
		"Container graph: %d containers, %d edges, %d crossings, %d cycle(s) -> %ls",
		ContainerGraph.Nodes.Num(), ContainerGraph.Edges.Num(),
		ContainerGraph.TotalCrossings(), ContainerGraph.Cycles.Num(), *OutputPath);
	return true;
}

bool FIoStoreLoader::ExportDepsToJsonSync(const FString& OutputPath, const FString& RootPackage, int32 Depth)
{
	// One pin for the whole export. Re-pinning per asset would take the swap lock millions of
	// times, and worse, a load finishing midway could hand the second half of the file a
	// different graph than the first.
	const TSharedRef<const IAssetGraph> Graph = ActiveGraph();

	const TSharedPtr<FJsonObject> RootObj = BuildDepsJsonRoot(*Graph, RootPackage, Depth);
	if (!RootObj.IsValid())
	{
		return false;
	}

	TUniquePtr<FArchive> FileArchive(IFileManager::Get().CreateFileWriter(*OutputPath));
	if (!FileArchive)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Error, "Failed to create file for writing: %ls", *OutputPath);
		return false;
	}

	TSharedRef<TJsonWriter<UTF8CHAR>> Writer = TJsonWriterFactory<UTF8CHAR>::Create(FileArchive.Get());
	FJsonSerializer::Serialize(RootObj.ToSharedRef(), Writer);
	Writer->Close();
	FileArchive->Close();

	if (FileArchive->IsError())
	{
		UE_LOGF(LogIoStoreDependencyViewer, Error, "Failed to write dependencies JSON (I/O error): %ls", *OutputPath);
		return false;
	}

	UE_LOGF(LogIoStoreDependencyViewer, Display, "Exported dependencies to: %ls", *OutputPath);
	return true;
}

// ============================================================================
// Asynchronous API
// ============================================================================

bool FIoStoreLoader::BeginLoadFromDirectory(const FString& DirectoryPath)
{
	if (IsOperationInProgress())
	{
		UE_LOGF(LogIoStoreDependencyViewer, Warning, "Cannot start new load while another operation is in progress");
		return false;
	}

	if (!FPaths::DirectoryExists(DirectoryPath))
	{
		UE_LOGF(LogIoStoreDependencyViewer, Error, "Directory does not exist: %ls", *DirectoryPath);
		return false;
	}

	State = ELoaderState::Loading;
	ActiveProgress = MakeShared<FAsyncOperationProgress>();

	FLoadingProgressCallbacks Callbacks = MakeAsyncProgressCallbacks();

	// Load .umeta on main thread before kicking off background work, so metadata is ready
	LoadMetaData(DirectoryPath);

	TSharedPtr<FAsyncOperationProgress> Progress = ActiveProgress;
	TSharedRef<FIoStoreLoader> Self = AsShared();
	FString DirPath = DirectoryPath;

	ActiveBackgroundTask = UE::Tasks::Launch(TEXT("AsyncContainerLoad"), [Self, DirPath, Progress, Callbacks]()
	{
		Self->LoadAllContainersWithProgress(DirPath, Callbacks);
		Self->SetLoadedBuildSource(FString::Printf(TEXT("Local: %s"), *DirPath));
		const int32 AssetCount = Self->ActiveGraph()->GetAssetCount();
		Progress->bSuccess.store(AssetCount > 0);
		Progress->bComplete.store(true);
	});

	return true;
}

bool FIoStoreLoader::BeginLoadCloudBuild(const IoStoreConfig::FCloudBuildConfig& Config)
{
	if (IsOperationInProgress())
	{
		UE_LOGF(LogIoStoreDependencyViewer, Warning, "Cannot start new load while another operation is in progress");
		return false;
	}

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	TArray<FString> UtocFiles;
	PlatformFile.FindFilesRecursively(UtocFiles, *Config.DownloadDirectory, TEXT(".utoc"));

	if (UtocFiles.Num() == 0)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Error, "No .utoc files found in directory: %ls", *Config.DownloadDirectory);
		return false;
	}

	// Load encryption keys for encrypted builds
	IoStoreConfig::LoadCryptoKeysForBuild(Config);

	if (Config.bPartialDownload)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Display, "Loading partial download: %ls/%ls/%ls",
			*Config.Namespace, *Config.BucketId, *Config.BuildId);

		IoStoreConfig::CleanupPartCache(Config.DownloadDirectory);

		FString LocalZenExePath;
		FString LocalOidcExePath;
		IoStoreConfig::FindZenExePath(LocalZenExePath);
		if (!IoStoreConfig::ValidateZenExe(LocalZenExePath, true))
		{
			return false;
		}
		IoStoreConfig::FindOidcTokenExePath(LocalOidcExePath, LocalZenExePath);
		IoStoreConfig::ValidateOidcTokenExe(LocalOidcExePath, true);

		ZenExePath = LocalZenExePath;
		OidcExePath = LocalOidcExePath;
		CloudNamespace = Config.Namespace;
		CloudBucket = Config.BucketId;
		CloudBuildId = Config.BuildId;
		CloudProxyUrl = Config.Host;
		BaseDownloadDirectory = Config.DownloadDirectory;
		bUsePartialDownloads = true;
	}
	else
	{
		UE_LOGF(LogIoStoreDependencyViewer, Display, "Loading full download: %ls/%ls/%ls",
			*Config.Namespace, *Config.BucketId, *Config.BuildId);
	}

	State = ELoaderState::Loading;
	ActiveProgress = MakeShared<FAsyncOperationProgress>();

	FLoadingProgressCallbacks Callbacks = MakeAsyncProgressCallbacks();

	// Load .umeta on main thread before kicking off background work
	LoadMetaData(Config.DownloadDirectory);

	TSharedPtr<FAsyncOperationProgress> Progress = ActiveProgress;
	TSharedRef<FIoStoreLoader> Self = AsShared();
	FString DirPath = Config.DownloadDirectory;
	FString BuildSrc = FString::Printf(TEXT("Cloud: %s/%s/%s"), *Config.Namespace, *Config.BucketId, *Config.BuildId);

	ActiveBackgroundTask = UE::Tasks::Launch(TEXT("AsyncCloudLoad"), [Self, DirPath, Progress, Callbacks, BuildSrc]()
	{
		Self->LoadAllContainersWithProgress(DirPath, Callbacks);
		Self->SetLoadedBuildSource(BuildSrc);
		const int32 AssetCount = Self->ActiveGraph()->GetAssetCount();
		Progress->bSuccess.store(AssetCount > 0);
		Progress->bComplete.store(true);
	});

	return true;
}

bool FIoStoreLoader::BeginExportAssetsToJson(const FString& OutputPath)
{
	if (IsOperationInProgress())
	{
		UE_LOGF(LogIoStoreDependencyViewer, Warning, "Cannot export while another operation is in progress");
		return false;
	}

	// Snapshot the assets to export
	TArray<TSharedPtr<FJsonValue>> AssetArray;
	int32 AssetCount = 0;
	{
		if (ActiveGraph()->GetAssetCount() == 0)
		{
			UE_LOGF(LogIoStoreDependencyViewer, Warning, "No assets loaded for export");
			return false;
		}
		AssetArray.Reserve(ActiveGraph()->GetAssetCount());
		ActiveGraph()->ForEachAsset([&AssetArray](const TSharedPtr<FIoStoreAssetInfo>& Asset)
		{
			if (Asset.IsValid())
			{
				AssetArray.Add(MakeShared<FJsonValueObject>(BuildAssetJsonObject(*Asset)));
			}
		});
		AssetCount = AssetArray.Num();
	}

	State = ELoaderState::Exporting;
	ActiveProgress = MakeShared<FAsyncOperationProgress>();

	TSharedPtr<FAsyncOperationProgress> Progress = ActiveProgress;
	TSharedRef<FIoStoreLoader> Self = AsShared();

	ActiveBackgroundTask = UE::Tasks::Launch(TEXT("AsyncExportAssets"),
		[Self, AssetArray = MoveTemp(AssetArray), OutputPath, Progress, AssetCount]()
	{
		TSharedPtr<FJsonObject> RootObj = MakeShared<FJsonObject>();
		RootObj->SetArrayField(TEXT("assets"), AssetArray);
		Self->AddContainerLoadStatsToJson(RootObj);

		TUniquePtr<FArchive> FileArchive(IFileManager::Get().CreateFileWriter(*OutputPath));
		if (FileArchive)
		{
			TSharedRef<TJsonWriter<UTF8CHAR>> Writer = TJsonWriterFactory<UTF8CHAR>::Create(FileArchive.Get());
			FJsonSerializer::Serialize(RootObj.ToSharedRef(), Writer);
			Writer->Close();
			FileArchive->Close();
			Progress->bSuccess.store(!FileArchive->IsError());
		}
		else
		{
			Progress->bSuccess.store(false);
		}

		UE_LOGF(LogIoStoreDependencyViewer, Display, "Async export complete: %d assets to %ls", AssetCount, *OutputPath);
		Progress->bComplete.store(true);
	});

	return true;
}

bool FIoStoreLoader::BeginExportDepsToJson(const FString& OutputPath, const FString& RootPackage, int32 Depth)
{
	if (IsOperationInProgress())
	{
		UE_LOGF(LogIoStoreDependencyViewer, Warning, "Cannot export while another operation is in progress");
		return false;
	}

	// One pin for the whole export. Re-pinning per asset would take the swap lock millions of
	// times, and worse, a load finishing midway could hand the second half of the file a
	// different graph than the first.
	const TSharedRef<const IAssetGraph> Graph = ActiveGraph();

	// The tree is built here, on the calling thread, because that is the CPU-intensive part and
	// it reads the graph; only the file write goes to the task below.
	const TSharedPtr<FJsonObject> RootObj = BuildDepsJsonRoot(*Graph, RootPackage, Depth);
	if (!RootObj.IsValid())
	{
		return false;
	}

	State = ELoaderState::Exporting;
	ActiveProgress = MakeShared<FAsyncOperationProgress>();

	TSharedPtr<FAsyncOperationProgress> Progress = ActiveProgress;
	TSharedRef<FIoStoreLoader> Self = AsShared();

	ActiveBackgroundTask = UE::Tasks::Launch(TEXT("AsyncExportDeps"),
		[Self, RootObj, OutputPath, Progress]()
	{
		TUniquePtr<FArchive> FileArchive(IFileManager::Get().CreateFileWriter(*OutputPath));
		if (FileArchive)
		{
			TSharedRef<TJsonWriter<UTF8CHAR>> Writer = TJsonWriterFactory<UTF8CHAR>::Create(FileArchive.Get());
			FJsonSerializer::Serialize(RootObj.ToSharedRef(), Writer);
			Writer->Close();
			FileArchive->Close();
			Progress->bSuccess.store(!FileArchive->IsError());
		}
		else
		{
			Progress->bSuccess.store(false);
		}

		UE_LOGF(LogIoStoreDependencyViewer, Display, "Async dependency export complete: %ls", *OutputPath);
		Progress->bComplete.store(true);
	});

	return true;
}
