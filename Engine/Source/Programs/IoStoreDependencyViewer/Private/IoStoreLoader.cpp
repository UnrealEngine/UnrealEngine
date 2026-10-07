// Copyright Epic Games, Inc. All Rights Reserved.

#include "IoStoreLoader.h"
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

TSharedPtr<FIoStoreAssetInfo> FIoStoreLoader::FindAssetByPackageId(const FPackageId& PackageId)
{
	FScopeLock Lock(&Assets.GetDataLock());
	const TSharedPtr<FIoStoreAssetInfo>* Found = Assets.GetPackageIdToAsset().Find(PackageId);
	return Found ? *Found : nullptr;
}

TSharedPtr<FIoStoreAssetInfo> FIoStoreLoader::FindAssetByPackageId(
	const FPackageId& PackageId,
	EContainerVariantPreference Preference)
{
	FScopeLock Lock(&Assets.GetDataLock());
	const TSharedPtr<FIoStoreAssetInfo>* Found = Assets.GetPackageIdToAsset().Find(PackageId);
	return Found ? Assets.ResolvePreferredVariant(*Found, Preference) : nullptr;
}

TSharedPtr<FIoStoreAssetInfo> FIoStoreLoader::FindAssetByChunkId(const FIoChunkId& ChunkId)
{
	FScopeLock Lock(&Assets.GetDataLock());
	const TSharedPtr<FIoStoreAssetInfo>* Found = Assets.GetChunkIdToAsset().Find(ChunkId);
	return Found ? *Found : nullptr;
}

// ============================================================================
// ClearData / WaitForBackgroundTask
// ============================================================================

void FIoStoreLoader::ClearData()
{
	// Wait for any in-flight operation before clearing
	WaitForBackgroundTask();

	Assets.Empty();

	// Close all file handles to release locks
	IoStoreAdapters.Empty();
	MetaReader.Reset();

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
	LoadedBuildSource.Empty();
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
				const bool bHeaderLoaded = Task->Run(Assets, MetaReader, ErrorMsg, WarningMsg);

				if (!ErrorMsg.IsEmpty())
				{
					{
						FScopeLock Lock(&ErrorCountLock);
						ErrorCount++;
					}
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

		UE_LOGF(LogIoStoreDependencyViewer, Display, "All container tasks completed. Total assets loaded: %d", Assets.GetAllAssets().Num());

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

			// Helper: report a container-scoped error in the outer scope
			auto ReportRetryError = [&Callbacks, &ErrorCount, &ErrorCountLock]
				(const FString& ContainerName, const FString& ErrorMsg)
			{
				{
					FScopeLock Lock(&ErrorCountLock);
					ErrorCount++;
				}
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
					ReportRetryError(Name, TEXT("Adapter missing; cannot retry"));
					continue;
				}

				if (Callbacks.OnProgressText)
				{
					Callbacks.OnProgressText(FString::Printf(
						TEXT("Final retry %d/%d: %s"),
						FailedIdx + 1, FailedCount, *Failed->GetContainerName()));
				}
				if (Callbacks.OnTick) { Callbacks.OnTick(); }

				if (Failed->RetryHeaderRead(Assets, MetaReader, MaxFinalRetries))
				{
					++RecoveredCount;
				}
				else
				{
					FString ErrorMsg = FString::Printf(
						TEXT("Failed to load container header for %s after all retries. Dependency data will be missing for this container."),
						*Failed->GetContainerName());
					UE_LOGF(LogIoStoreDependencyViewer, Error, "%ls", *ErrorMsg);
					ReportRetryError(Failed->GetContainerName(), ErrorMsg);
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
	Assets.Canonicalize();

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

		for (const TSharedPtr<FIoStoreAssetInfo>& Asset : Assets.GetAllAssets())
		{
			TotalDeps += Asset->HardDependencies.Num() + Asset->SoftDependencies.Num();
		}

		// Resolves Dep.PackageName from PackageIdToAsset, falling back to MetaReader,
		// then to a hex string of the PackageId. Returns true if a real name was found.
		auto ResolveDepName = [this](FAssetDependency& Dep) -> bool
		{
			if (const TSharedPtr<FIoStoreAssetInfo>* AssetPtr = Assets.GetPackageIdToAsset().Find(Dep.PackageId))
			{
				if (AssetPtr->IsValid())
				{
					Dep.PackageName = (*AssetPtr)->FileName;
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
		for (const TSharedPtr<FIoStoreAssetInfo>& Asset : Assets.GetAllAssets())
		{
			ProcessedAssets++;

			if (ProcessedAssets % ProgressReportInterval == 0)
			{
				float ProgressPercent = TotalDeps > 0 ? (100.0f * ResolvedCount / TotalDeps) : 0.0f;
				if (Callbacks.OnProgressText)
				{
					Callbacks.OnProgressText(FString::Printf(
						TEXT("Resolving names: %d/%d assets (%.1f%% resolved)"),
						ProcessedAssets, Assets.GetAllAssets().Num(), ProgressPercent));
				}
			}

			for (FAssetDependency& HardDep : Asset->HardDependencies)
			{
				if (ResolveDepName(HardDep)) { ResolvedCount++; }
			}
			for (FAssetDependency& SoftDep : Asset->SoftDependencies)
			{
				if (ResolveDepName(SoftDep)) { ResolvedCount++; }
			}
		}

		// Reverse-dependency map. Successful resolution count isn't tracked here — these
		// reference the same packages already counted above.
		for (auto& Pair : Assets.GetMutablePackageIdToReferencersForResolve())
		{
			for (FAssetDependency& Referencer : Pair.Value)
			{
				ResolveDepName(Referencer);
			}
		}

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
	Assets.ComputeInclusiveSizes();

	if (Callbacks.OnProgressText)
	{
		Callbacks.OnProgressText(FString::Printf(
			TEXT("Complete! Loaded %d total assets."), Assets.GetAllAssets().Num()));
	}
	if (Callbacks.OnTick) { Callbacks.OnTick(); }

	UE_LOGF(LogIoStoreDependencyViewer, Display, "All loading complete");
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
void FIoStoreLoader::ProcessOnDemandContainerView(const ContainerViewT& ContainerView, const FString& DirectoryPath, const TMap<FGuid, FAES::FAESKey>& EncryptionKeys)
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

	Task.LoadFromView(ContainerView, Assets, MetaReader);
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
		return;
	}

	FOnDemandTocReader Reader = MaybeReader.ConsumeValueOrDie();
	UE_LOGF(LogIoStoreDependencyViewer, Display, "V1 on-demand TOC loaded: %d containers", Reader.Containers().Num());

	for (const FOnDemandContainerEntry& ContainerEntry : Reader.Containers())
	{
		FOnDemandTocStorage Storage;
		TIoStatusOr<FOnDemandContainerTocView> MaybeContainerView =
			Reader.ReadContainer(ContainerEntry, Storage, EOnDemandTocReaderOptions::None);

		if (!MaybeContainerView.IsOk())
		{
			UE_LOGF(LogIoStoreDependencyViewer, Warning, "Failed to read V1 container: %ls",
				*MaybeContainerView.Status().ToString());
			continue;
		}

		ProcessOnDemandContainerView(MaybeContainerView.ConsumeValueOrDie(), DirectoryPath, EncryptionKeys);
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
		return;
	}

	FOnDemandTocReader Reader = MaybeReader.ConsumeValueOrDie();
	UE_LOGF(LogIoStoreDependencyViewer, Display, "V2 on-demand TOC loaded: %d containers", Reader.Containers().Num());

	for (const FOnDemandContainerEntry& ContainerEntry : Reader.Containers())
	{
		FOnDemandTocStorage Storage;
		TIoStatusOr<FOnDemandContainerTocView> MaybeContainerView =
			Reader.ReadContainer(ContainerEntry, Storage, EOnDemandTocReaderOptions::None);

		if (!MaybeContainerView.IsOk())
		{
			UE_LOGF(LogIoStoreDependencyViewer, Warning, "Failed to read V2 container: %ls",
				*MaybeContainerView.Status().ToString());
			continue;
		}

		ProcessOnDemandContainerView(MaybeContainerView.ConsumeValueOrDie(), DirectoryPath, EncryptionKeys);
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

	UE_LOGF(LogIoStoreDependencyViewer, Display, "Loaded %d total assets/chunks", Assets.GetAllAssets().Num());

	LoadedBuildSource = FString::Printf(TEXT("Local: %s"), *DirectoryPath);

	return Assets.GetAllAssets().Num() > 0;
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
		LoadedBuildSource = FString::Printf(TEXT("Cloud: %s/%s/%s"), *Config.Namespace, *Config.BucketId, *Config.BuildId);
		return true;
	}

	LoadedBuildSource.Empty();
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
static TSharedPtr<FJsonObject> BuildChunkAssetJsonObject(const FAssetCollection& InAssets, const TSharedPtr<FIoStoreAssetInfo>& Asset)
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
	const TMap<FPackageId, TSharedPtr<FIoStoreAssetInfo>>& InPackageIdToAsset)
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
		const TSharedPtr<FIoStoreAssetInfo>* DepAsset = InPackageIdToAsset.Find(Dep.PackageId);
		if (DepAsset && DepAsset->IsValid())
		{
			HardDeps.Add(MakeShared<FJsonValueString>(LexToString((*DepAsset)->ChunkId)));
		}
		else
		{
			HardMissing.Add(MakeShared<FJsonValueString>(Dep.PackageName));
		}
	}

	for (const FAssetDependency& Dep : Asset.SoftDependencies)
	{
		const TSharedPtr<FIoStoreAssetInfo>* DepAsset = InPackageIdToAsset.Find(Dep.PackageId);
		if (DepAsset && DepAsset->IsValid())
		{
			SoftDeps.Add(MakeShared<FJsonValueString>(LexToString((*DepAsset)->ChunkId)));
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

// ============================================================================
// ExportAssetsToJsonSync
// ============================================================================

bool FIoStoreLoader::ExportAssetsToJsonSync(const FString& OutputPath)
{
	FScopeLock Lock(&Assets.GetDataLock());

	if (Assets.GetAllAssets().Num() == 0)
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
	for (const TSharedPtr<FIoStoreAssetInfo>& Asset : Assets.GetAllAssets())
	{
		if (!Asset.IsValid())
			continue;

		AssetArray.Add(MakeShared<FJsonValueObject>(BuildAssetJsonObject(*Asset)));
	}

	TSharedPtr<FJsonObject> RootObj = MakeShared<FJsonObject>();
	RootObj->SetArrayField(TEXT("assets"), AssetArray);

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

	UE_LOGF(LogIoStoreDependencyViewer, Display, "Exported %d assets to: %ls", Assets.GetAllAssets().Num(), *OutputPath);
	return true;
}

// ============================================================================
// ExportDepsToJsonSync
// ============================================================================

bool FIoStoreLoader::ExportDepsToJsonSync(const FString& OutputPath, const FString& RootPackage, int32 Depth)
{
	FScopeLock Lock(&Assets.GetDataLock());

	if (Assets.GetAllAssets().Num() == 0)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Warning, "No assets loaded for export");
		return false;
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
		for (const TSharedPtr<FIoStoreAssetInfo>& Asset : Assets.GetAllAssets())
		{
			if (!Asset.IsValid())
				continue;

			if (Assets.GetChunkIdToAsset().FindRef(Asset->ChunkId) != Asset)
				continue;

			AssetsMap->SetObjectField(LexToString(Asset->ChunkId), BuildChunkAssetJsonObject(Assets, Asset));
			DepsMap->SetObjectField(LexToString(Asset->ChunkId), BuildDependencyJsonObject(*Asset, Assets.GetPackageIdToAsset()));
			++NumExported;
		}
		UE_LOGF(LogIoStoreDependencyViewer, Display,
			"Exporting %d chunk(s) (%d asset entries collapsed to their canonical container variant)",
			NumExported, Assets.GetAllAssets().Num() - NumExported);

		RootObj->SetObjectField(TEXT("assets"), AssetsMap);
		RootObj->SetObjectField(TEXT("dependencies"), DepsMap);
	}
	else
	{
		TSharedPtr<FIoStoreAssetInfo> RootAsset = nullptr;

		for (const TSharedPtr<FIoStoreAssetInfo>& Asset : Assets.GetAllAssets())
		{
			if (Asset.IsValid() && Asset->PackageName == RootPackage)
			{
				RootAsset = Asset;
				break;
			}
		}

		if (!RootAsset.IsValid())
		{
			UE_LOGF(LogIoStoreDependencyViewer, Warning, "Root asset not found: %ls", *RootPackage);
			return false;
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

			const TSharedPtr<FIoStoreAssetInfo>* AssetPtr = Assets.GetChunkIdToAsset().Find(CurrentChunkId);
			if (!AssetPtr || !AssetPtr->IsValid())
				continue;

			const TSharedPtr<FIoStoreAssetInfo>& Asset = *AssetPtr;
			int32 CurrentDepth = ChunkDepths[CurrentChunkId];

			AssetsMap->SetObjectField(LexToString(CurrentChunkId), BuildChunkAssetJsonObject(Assets, Asset));

			if (Depth == -1 || CurrentDepth < Depth)
			{
				for (const FAssetDependency& Dep : Asset->HardDependencies)
				{
					const TSharedPtr<FIoStoreAssetInfo>* DepAssetPtr = Assets.GetPackageIdToAsset().Find(Dep.PackageId);
					if (DepAssetPtr && DepAssetPtr->IsValid())
					{
						FIoChunkId DepChunkId = (*DepAssetPtr)->ChunkId;
						if (!VisitedChunks.Contains(DepChunkId) && !ChunkDepths.Contains(DepChunkId))
						{
							Queue.Enqueue(DepChunkId);
							ChunkDepths.Add(DepChunkId, CurrentDepth + 1);
						}
					}
				}

				for (const FAssetDependency& Dep : Asset->SoftDependencies)
				{
					const TSharedPtr<FIoStoreAssetInfo>* DepAssetPtr = Assets.GetPackageIdToAsset().Find(Dep.PackageId);
					if (DepAssetPtr && DepAssetPtr->IsValid())
					{
						FIoChunkId DepChunkId = (*DepAssetPtr)->ChunkId;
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

			const TSharedPtr<FIoStoreAssetInfo>* AssetPtr = Assets.GetChunkIdToAsset().Find(ChunkId);
			if (AssetPtr && AssetPtr->IsValid())
			{
				const TSharedPtr<FIoStoreAssetInfo>& Asset = *AssetPtr;

				if (Depth == -1 || CurrentDepth < Depth)
				{
					for (const FAssetDependency& Dep : Asset->HardDependencies)
					{
						const TSharedPtr<FIoStoreAssetInfo>* DepAssetPtr = Assets.GetPackageIdToAsset().Find(Dep.PackageId);
						if (DepAssetPtr && DepAssetPtr->IsValid() && VisitedChunks.Contains((*DepAssetPtr)->ChunkId))
						{
							HardDepsArray.Add(MakeShared<FJsonValueObject>(BuildTree((*DepAssetPtr)->ChunkId, CurrentDepth + 1)));
						}
					}

					for (const FAssetDependency& Dep : Asset->SoftDependencies)
					{
						const TSharedPtr<FIoStoreAssetInfo>* DepAssetPtr = Assets.GetPackageIdToAsset().Find(Dep.PackageId);
						if (DepAssetPtr && DepAssetPtr->IsValid() && VisitedChunks.Contains((*DepAssetPtr)->ChunkId))
						{
							SoftDepsArray.Add(MakeShared<FJsonValueObject>(BuildTree((*DepAssetPtr)->ChunkId, CurrentDepth + 1)));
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
		int32 AssetCount = 0;
		{
			FScopeLock Lock(&Self->Assets.GetDataLock());
			Self->LoadedBuildSource = FString::Printf(TEXT("Local: %s"), *DirPath);
			AssetCount = Self->Assets.GetAllAssets().Num();
		}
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
		int32 AssetCount = 0;
		{
			FScopeLock Lock(&Self->Assets.GetDataLock());
			Self->LoadedBuildSource = BuildSrc;
			AssetCount = Self->Assets.GetAllAssets().Num();
		}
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

	// Snapshot assets under lock
	TArray<TSharedPtr<FJsonValue>> AssetArray;
	int32 AssetCount = 0;
	{
		FScopeLock Lock(&Assets.GetDataLock());
		if (Assets.GetAllAssets().Num() == 0)
		{
			UE_LOGF(LogIoStoreDependencyViewer, Warning, "No assets loaded for export");
			return false;
		}
		AssetArray.Reserve(Assets.GetAllAssets().Num());
		for (const TSharedPtr<FIoStoreAssetInfo>& Asset : Assets.GetAllAssets())
		{
			if (Asset.IsValid())
			{
				AssetArray.Add(MakeShared<FJsonValueObject>(BuildAssetJsonObject(*Asset)));
			}
		}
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

	// Build the full JSON tree under lock (the CPU-intensive part), then release and do file I/O on background thread.
	TSharedPtr<FJsonObject> RootObj = MakeShared<FJsonObject>();
	{
		FScopeLock Lock(&Assets.GetDataLock());

		if (Assets.GetAllAssets().Num() == 0)
		{
			UE_LOGF(LogIoStoreDependencyViewer, Warning, "No assets loaded for export (async deps): AllAssets=0, State=%d",
				(int)State);
			return false;
		}

		TSharedPtr<FJsonObject> AssetsMap = MakeShared<FJsonObject>();
		TSharedPtr<FJsonObject> DepsMap = MakeShared<FJsonObject>();

		if (RootPackage.IsEmpty())
		{
			// Iterate AllAssets so deps.json mirrors assets.json coverage. Chunks without
			// package data (failed/empty container header) get empty hard/soft dep arrays.
			// Canonical-variant filter must match ExportDepsToJsonSync: both maps are keyed
			// by ChunkId and a .utoc/.uondemandtoc twin pair shares every ChunkId, so without
			// it whichever variant comes later in AllAssets wins the slot -- which is not
			// necessarily the canonical one, so this GUI export could emit the .uondemandtoc
			// entry (no directory index, hence no file names) while the CLI export emitted
			// the .utoc one for the same build.
			for (const TSharedPtr<FIoStoreAssetInfo>& Asset : Assets.GetAllAssets())
			{
				if (!Asset.IsValid()) continue;
				if (Assets.GetChunkIdToAsset().FindRef(Asset->ChunkId) != Asset) continue;
				AssetsMap->SetObjectField(LexToString(Asset->ChunkId), BuildChunkAssetJsonObject(Assets, Asset));
				DepsMap->SetObjectField(LexToString(Asset->ChunkId), BuildDependencyJsonObject(*Asset, Assets.GetPackageIdToAsset()));
			}
			RootObj->SetObjectField(TEXT("assets"), AssetsMap);
			RootObj->SetObjectField(TEXT("dependencies"), DepsMap);
		}
		else
		{
			TSharedPtr<FIoStoreAssetInfo> RootAsset = nullptr;
			for (const TSharedPtr<FIoStoreAssetInfo>& Asset : Assets.GetAllAssets())
			{
				if (Asset.IsValid() && Asset->PackageName == RootPackage)
				{
					RootAsset = Asset;
					break;
				}
			}

			if (!RootAsset.IsValid())
			{
				UE_LOGF(LogIoStoreDependencyViewer, Warning, "Root asset not found: %ls", *RootPackage);
				return false;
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
				if (VisitedChunks.Contains(CurrentChunkId)) continue;
				VisitedChunks.Add(CurrentChunkId);

				const TSharedPtr<FIoStoreAssetInfo>* AssetPtr = Assets.GetChunkIdToAsset().Find(CurrentChunkId);
				if (!AssetPtr || !AssetPtr->IsValid()) continue;
				const TSharedPtr<FIoStoreAssetInfo>& Asset = *AssetPtr;
				int32 CurrentDepth = ChunkDepths[CurrentChunkId];

				AssetsMap->SetObjectField(LexToString(CurrentChunkId), BuildChunkAssetJsonObject(Assets, Asset));

				if (Depth == -1 || CurrentDepth < Depth)
				{
					for (const FAssetDependency& Dep : Asset->HardDependencies)
					{
						const TSharedPtr<FIoStoreAssetInfo>* DepAssetPtr = Assets.GetPackageIdToAsset().Find(Dep.PackageId);
						if (DepAssetPtr && DepAssetPtr->IsValid())
						{
							FIoChunkId DepChunkId = (*DepAssetPtr)->ChunkId;
							if (!VisitedChunks.Contains(DepChunkId) && !ChunkDepths.Contains(DepChunkId))
							{
								Queue.Enqueue(DepChunkId);
								ChunkDepths.Add(DepChunkId, CurrentDepth + 1);
							}
						}
					}
					for (const FAssetDependency& Dep : Asset->SoftDependencies)
					{
						const TSharedPtr<FIoStoreAssetInfo>* DepAssetPtr = Assets.GetPackageIdToAsset().Find(Dep.PackageId);
						if (DepAssetPtr && DepAssetPtr->IsValid())
						{
							FIoChunkId DepChunkId = (*DepAssetPtr)->ChunkId;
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

				TArray<TSharedPtr<FJsonValue>> HardDepsArray, SoftDepsArray;
				const TSharedPtr<FIoStoreAssetInfo>* AssetPtr = Assets.GetChunkIdToAsset().Find(ChunkId);
				if (AssetPtr && AssetPtr->IsValid())
				{
					const TSharedPtr<FIoStoreAssetInfo>& Asset = *AssetPtr;
					if (Depth == -1 || CurrentDepth < Depth)
					{
						for (const FAssetDependency& Dep : Asset->HardDependencies)
						{
							const TSharedPtr<FIoStoreAssetInfo>* DepAssetPtr = Assets.GetPackageIdToAsset().Find(Dep.PackageId);
							if (DepAssetPtr && DepAssetPtr->IsValid() && VisitedChunks.Contains((*DepAssetPtr)->ChunkId))
								HardDepsArray.Add(MakeShared<FJsonValueObject>(BuildTree((*DepAssetPtr)->ChunkId, CurrentDepth + 1)));
						}
						for (const FAssetDependency& Dep : Asset->SoftDependencies)
						{
							const TSharedPtr<FIoStoreAssetInfo>* DepAssetPtr = Assets.GetPackageIdToAsset().Find(Dep.PackageId);
							if (DepAssetPtr && DepAssetPtr->IsValid() && VisitedChunks.Contains((*DepAssetPtr)->ChunkId))
								SoftDepsArray.Add(MakeShared<FJsonValueObject>(BuildTree((*DepAssetPtr)->ChunkId, CurrentDepth + 1)));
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
	}
	// Lock released — file I/O happens on background thread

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
