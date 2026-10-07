// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AssetCollection.h"
#include "ContainerLoadTask.h"
#include "IoStoreConfigHelpers.h"
#include "Tasks/Task.h"
#include "IO/IoContainerId.h"
#include "IO/IoChunkId.h"
#include "IO/IoDispatcher.h"
#include "IO/IoContainerHeader.h"
#include <atomic>

class FIoContainerMetaReader;
class FIoStoreReaderAdapter;

/** Represents a dependency relationship between two assets */
struct FAssetDependency
{
	FPackageId PackageId;
	FString PackageName;
	bool bIsSoftReference = false; // false = hard, true = soft

	FAssetDependency() = default;
	FAssetDependency(FPackageId InId, bool bSoft) : PackageId(InId), bIsSoftReference(bSoft) {}
};

/** Represents a chunk/asset in the container */
struct FIoStoreAssetInfo
{
	FIoChunkId ChunkId;
	FPackageId PackageId;
	FString FileName;
	FString PackageName;
	FString ContainerName;
	uint64 Size = 0;
	uint64 CompressedSize = 0;
	bool bIsCompressed = false;
	TArray<FAssetDependency> HardDependencies;
	TArray<FAssetDependency> SoftDependencies;
	TArray<FString> Tags;
	int32 PartitionIndex = 0;

	// Transitive size summary, computed by FIoStoreLoader::ComputeInclusiveSizes
	// after loading completes. "Inclusive" = this asset's own size plus the sizes
	// of every asset reachable through hard dependencies (visited-set guards
	// cycles and shared deps so each contributor is counted once). The exclusive
	// size is just the Size / CompressedSize fields above.
	uint64 InclusiveSize = 0;
	uint64 InclusiveCompressedSize = 0;

	FIoStoreAssetInfo() = default;

	/** True when this entry came from a .uondemandtoc rather than a .utoc. */
	bool IsOnDemandContainer() const { return ContainerName.EndsWith(TEXT(".uondemandtoc")); }
};

/**
 * Which container variant to follow when a dependency exists in BOTH a .utoc and
 * its same-named .uondemandtoc twin. Purely a tie-breaker: a dependency present in
 * only one of the two always resolves to that one.
 *
 * The two files carry different metadata for the same chunks -- the .utoc has the
 * directory index (file names, container flags) and the .uondemandtoc has the tag
 * sets -- so which one you follow changes what the dependency view can show.
 */
enum class EContainerVariantPreference : uint8
{
	Utoc,
	OnDemandToc,
};

/**
 * Callbacks for container loading progress - allows GUI and CLI to handle progress differently.
 * GUI provides Slate-based implementations; CLI provides console logging implementations.
 */
struct FLoadingProgressCallbacks
{
	TFunction<void(const FString&)> OnProgressText;              // Progress text update
	TFunction<void(const FString&, const FString&)> OnError;     // Container name + error message
	TFunction<void(const FString&, const FString&)> OnWarning;   // Container name + warning message
	TFunction<void(const FString&)> OnStatusMessage;             // Status log message
	TFunction<void()> OnTick;                                    // Pump messages / sleep
	TFunction<void()> OnLoadComplete;                            // Called when loading finishes (GUI waits for OK, CLI returns)

	/** Create callbacks that log to console (for CLI / headless mode) */
	static FLoadingProgressCallbacks CreateConsoleCallbacks();
};

/** Current state of the loader's async operation */
enum class ELoaderState : uint8
{
	Idle,       // No operation in progress
	Loading,    // Container loading in progress (background thread)
	Exporting,  // JSON export in progress (background thread)
};

/** Thread-safe progress communication between background task and main thread */
struct FAsyncOperationProgress
{
	FCriticalSection Lock;
	FString ProgressText;
	TArray<TPair<FString, FString>> Errors;    // Container name + error message
	TArray<TPair<FString, FString>> Warnings;  // Container name + warning message
	TArray<FString> StatusMessages;
	std::atomic<bool> bComplete{false};
	std::atomic<bool> bCancelled{false};
	std::atomic<bool> bSuccess{false};
};

/**
 * Core data + operations for loading IoStore containers and exporting JSON.
 * Pure data class — no Slate dependencies.
 *
 * Used by:
 *   - SIoStoreDependencyViewer (Slate widget): via async API (Begin* + PollProgress)
 *   - CLI modes: via sync API (*Sync methods)
 */
class FIoStoreLoader : public TSharedFromThis<FIoStoreLoader>
{
public:
	FIoStoreLoader();
	~FIoStoreLoader();

	// ========================================================================
	// Synchronous API (blocks until complete) — used by CLI
	// ========================================================================

	/** Load IoStore containers from a local directory (blocking) */
	bool LoadFromDirectorySync(const FString& DirectoryPath, const FLoadingProgressCallbacks& Callbacks);

	/** Load a cloud build (resolve crypto, clean PartCache, load containers) — blocking */
	bool LoadCloudBuildSync(const IoStoreConfig::FCloudBuildConfig& Config, const FLoadingProgressCallbacks& Callbacks);

	/** Export loaded assets to JSON (blocking) */
	bool ExportAssetsToJsonSync(const FString& OutputPath);

	/** Export dependency graph to JSON (blocking). Empty RootPackage = full flat export. */
	bool ExportDepsToJsonSync(const FString& OutputPath, const FString& RootPackage = FString(), int32 Depth = -1);

	// ========================================================================
	// Asynchronous API (returns immediately; poll via PollProgress) — used by Slate widget
	// ========================================================================

	/** Start loading from directory on a background task. Returns false if another operation is in progress. */
	bool BeginLoadFromDirectory(const FString& DirectoryPath);

	/** Start loading cloud build on a background task. */
	bool BeginLoadCloudBuild(const IoStoreConfig::FCloudBuildConfig& Config);

	/** Start exporting assets on a background task. */
	bool BeginExportAssetsToJson(const FString& OutputPath);

	/** Start exporting deps on a background task. */
	bool BeginExportDepsToJson(const FString& OutputPath, const FString& RootPackage = FString(), int32 Depth = -1);

	// ========================================================================
	// Progress / state
	// ========================================================================

	/** Progress snapshot returned by PollProgress — move-accumulated new errors/warnings/status since last poll. */
	struct FProgressSnapshot
	{
		FString ProgressText;
		TArray<TPair<FString, FString>> NewErrors;
		TArray<TPair<FString, FString>> NewWarnings;
		TArray<FString> NewStatusMessages;
		bool bComplete = false;
		bool bSuccess = false;
		ELoaderState State = ELoaderState::Idle;
	};

	/** Drain pending progress updates and return a snapshot. Call periodically from the main thread. */
	FProgressSnapshot PollProgress();

	/** True if a background operation is in progress. */
	bool IsOperationInProgress() const { return State != ELoaderState::Idle; }

	/** Get current state. */
	ELoaderState GetState() const { return State; }

	/** Request cancellation of the current operation. The background task checks this periodically. */
	void RequestCancel();

	/** Block until the current background task completes. Safe to call from destructors. */
	void WaitForBackgroundTask();

	// ========================================================================
	// Data access (thread-safe — callers hold GetDataLock())
	// ========================================================================

	FCriticalSection& GetDataLock() const { return Assets.GetDataLock(); }
	const TArray<TSharedPtr<FIoStoreAssetInfo>>& GetAllAssets() const { return Assets.GetAllAssets(); }
	const TMap<FIoChunkId, TSharedPtr<FIoStoreAssetInfo>>& GetChunkIdToAsset() const { return Assets.GetChunkIdToAsset(); }
	const TMap<FPackageId, TSharedPtr<FIoStoreAssetInfo>>& GetPackageIdToAsset() const { return Assets.GetPackageIdToAsset(); }
	const TMap<FPackageId, TArray<FAssetDependency>>& GetPackageIdToReferencers() const { return Assets.GetPackageIdToReferencers(); }
	TSharedPtr<FIoContainerMetaReader> GetMetaReader() const { return MetaReader; }

	/**
	 * Find an asset by its PackageId, preferring the given container variant when the
	 * chunk exists in both a .utoc and its .uondemandtoc twin. Thread-safe.
	 */
	TSharedPtr<FIoStoreAssetInfo> FindAssetByPackageId(
		const FPackageId& PackageId,
		EContainerVariantPreference Preference);

	/** Find an asset by its PackageId. Thread-safe (locks internally). */
	TSharedPtr<FIoStoreAssetInfo> FindAssetByPackageId(const FPackageId& PackageId);

	/** Find an asset by its ChunkId. Thread-safe (locks internally). */
	TSharedPtr<FIoStoreAssetInfo> FindAssetByChunkId(const FIoChunkId& ChunkId);

	/**
	 * Container-variant tie-breaker; see FAssetCollection::ResolvePreferredVariant.
	 * Thread-safe (locks internally), matching FindAssetByPackageId — it reads
	 * ContainerChunkMaps, which Empty() clears when a second build is loaded.
	 */
	TSharedPtr<FIoStoreAssetInfo> ResolvePreferredVariant(
		const TSharedPtr<FIoStoreAssetInfo>& InAsset,
		EContainerVariantPreference Preference) const
	{
		FScopeLock Lock(&Assets.GetDataLock());
		return Assets.ResolvePreferredVariant(InAsset, Preference);
	}

	/** Source of currently-loaded data (path or "cloud: <namespace>/<bucket>/<buildid>"). Thread-safe. */
	FString GetLoadedBuildSource() const
	{
		FScopeLock Lock(&Assets.GetDataLock());
		return LoadedBuildSource;
	}

	// ========================================================================
	// Reset
	// ========================================================================

	/** Clear all loaded data. Blocks if an operation is in progress. */
	void ClearData();

private:
	// ========================================================================
	// Internal loading implementation (runs on background thread in async mode)
	// ========================================================================

	bool LoadAllContainersWithProgress(const FString& DirectoryPath, const FLoadingProgressCallbacks& Callbacks);
	bool LoadOnDemandContainers(const FString& DirectoryPath, const TMap<FGuid, FAES::FAESKey>& EncryptionKeys);
	bool LoadMetaData(const FString& DirectoryPath);

	// Container-header parsing and the inclusive-size walk live on FAssetCollection;
	// the loader's task bodies call Assets.ProcessContainerHeader(...) / Assets.Canonicalize() /
	// Assets.ComputeInclusiveSizes() directly. The loader still owns MetaReader so it
	// passes that in.

	// On-demand TOC format detection + per-version loaders.
	// V1 and V2 are separate side-by-side namespaces in the engine
	// (UE::IoStore::Serialization::V1 / V2) with different ContainerView types,
	// so we dispatch on the file's Header.Version.Minor and run the right reader.
	enum class EOnDemandTocFormat : uint8
	{
		Unknown,
		V1_MemoryMapped,  // Header.Version.Minor == EOnDemandTocMinorVersion::MemoryMapped (1)
		V2_Partitions,    // Header.Version.Minor == EOnDemandTocMinorVersion::Partitions   (2, current Latest)
	};

	/** Peek a .uondemandtoc file's header and return its format. */
	static EOnDemandTocFormat DetectOnDemandTocFormat(const FString& TocFilename);

	/** Load + process all containers from a single V1 (MemoryMapped) on-demand TOC. */
	void LoadOnDemandTocV1(const FString& TocFile, const FString& DirectoryPath, const TMap<FGuid, FAES::FAESKey>& EncryptionKeys);

	/** Load + process all containers from a single V2 (Partitions) on-demand TOC. */
	void LoadOnDemandTocV2(const FString& TocFile, const FString& DirectoryPath, const TMap<FGuid, FAES::FAESKey>& EncryptionKeys);

	/**
	 * Per-container processing shared between V1 and V2.
	 * V2's ContainerView differs from V1's (extra PartitionEntries field), but
	 * the fields the viewer reads (Header.ContainerName/ContainerId, ChunkIds,
	 * ChunkEntries[i].RawSize/EncodedSize, ContainerHeaderChunk) are present
	 * in both. Defined in the .cpp because all callers live there.
	 */
	template<typename ContainerViewT>
	void ProcessOnDemandContainerView(const ContainerViewT& ContainerView, const FString& DirectoryPath, const TMap<FGuid, FAES::FAESKey>& EncryptionKeys);

	FString FindDirectoryWithTocFiles(const FString& RootDirectory);

	/** Helper: build FLoadingProgressCallbacks that write to ActiveProgress (for async path). */
	FLoadingProgressCallbacks MakeAsyncProgressCallbacks();

	// ========================================================================
	// Data
	// ========================================================================

	// The cross-container result store. Owns AllAssets / ChunkIdToAsset /
	// PackageIdToAsset / PackageIdToReferencers / ContainerChunkMaps and the
	// data lock that guards them.
	FAssetCollection Assets;

	// IoStore readers — live for the lifetime of the loaded build
	TArray<TSharedPtr<FIoStoreReaderAdapter>> IoStoreAdapters;
	TSharedPtr<FIoContainerMetaReader> MetaReader;

	// Tasks whose header read failed during parallel load so the orchestrator can
	// retry them sequentially (without concurrent zen.exe contention) in a final
	// pass. Each task already carries every field the retry needs (adapter,
	// container name, chunk-id, per-container LocalChunkMap).
	TArray<TSharedPtr<FContainerLoadTask>> FailedHeaderLoads;
	FCriticalSection FailedHeaderLoadsLock;

	// Cloud build parameters
	bool bUsePartialDownloads = false;
	FString ZenExePath;
	FString OidcExePath;
	FString CloudNamespace;
	FString CloudBucket;
	FString CloudBuildId;
	FString CloudProxyUrl;
	FString BaseDownloadDirectory;

	// Currently-loaded build source (for status display)
	FString LoadedBuildSource;

	// ========================================================================
	// Async operation state
	// ========================================================================

	ELoaderState State = ELoaderState::Idle;
	TSharedPtr<FAsyncOperationProgress> ActiveProgress;
	UE::Tasks::FTask ActiveBackgroundTask;
};
