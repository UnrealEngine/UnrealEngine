// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IO/IoChunkId.h"
#include "IO/IoDispatcher.h"
#include "Misc/AES.h"

class FAssetCollection;
class FIoContainerMetaReader;
class FIoStoreReaderAdapter;
struct FIoStoreAssetInfo;

/**
 * Cloud-build context the .utoc load task needs to decide between the partial-
 * download zen reader and the standard reader. Passed by const-ref so the
 * task copies only what it actually keeps for retry.
 */
struct FContainerLoadCloudContext
{
	bool bUsePartialDownloads = false;
	FString ZenExePath;
	FString OidcExePath;
	FString CloudNamespace;
	FString CloudBucket;
	FString CloudBuildId;
	FString CloudProxyUrl;
	FString BaseDownloadDirectory;
};

/**
 * Per-container load task for the standard (.utoc) load path. One instance per
 * container; constructed by the orchestrator (FIoStoreLoader::LoadAllContainersWithProgress)
 * and run on the engine task pool.
 *
 * Owns its own IoStoreReaderAdapter, container name, per-container chunk map,
 * and ContainerHeaderChunkId. After a successful run the orchestrator copies
 * the adapter into the loader's IoStoreAdapters array (so it lives for the
 * build's lifetime) and drops the task. On header-read failure the orchestrator
 * keeps the task alive in a retry queue — every field the final-retry pass
 * needs already lives on the task.
 */
class FContainerLoadTask
{
public:
	FContainerLoadTask(
		FString InTocFile,
		FString InDirectoryPath,
		const TMap<FGuid, FAES::FAESKey>& InEncryptionKeys,
		const FContainerLoadCloudContext& InCloudContext);

	/**
	 * Run the per-container pipeline: read TOC, validate version, pick adapter,
	 * enumerate chunks, register assets with the collection, read+process the
	 * container header (with the original 3 in-task retries).
	 *
	 * Returns true if the header read succeeded — caller can drop the task
	 * after copying the adapter into IoStoreAdapters. Returns false on
	 * recoverable failure (header read exhausted retries) — caller should
	 * queue this task for the sequential retry pass and call
	 * RetryHeaderRead later.
	 *
	 * OutErrorMessage / OutWarningMessage carry user-facing reports when the
	 * underlying TOC read or adapter initialize fails outright (returns false
	 * with the error filled in). Empty strings mean no message.
	 */
	bool Run(
		FAssetCollection& Assets,
		const TSharedPtr<FIoContainerMetaReader>& MetaReader,
		FString& OutErrorMessage,
		FString& OutWarningMessage);

	/**
	 * Re-attempt the container header read sequentially (no zen.exe contention
	 * from concurrent tasks). Called from the orchestrator's final-retry pass.
	 * Returns true if the header was processed this time, false if all
	 * retries failed.
	 */
	bool RetryHeaderRead(
		FAssetCollection& Assets,
		const TSharedPtr<FIoContainerMetaReader>& MetaReader,
		int32 MaxRetries);

	const FString& GetContainerName() const { return ContainerName; }
	const TSharedPtr<FIoStoreReaderAdapter>& GetAdapter() const { return Adapter; }

private:
	FString TocFile;
	FString DirectoryPath;
	FString ContainerName;          // bare base filename ("pakchunk0-WindowsClient")
	FString DisplayContainerName;   // with extension ("pakchunk0-WindowsClient.utoc")
	TMap<FGuid, FAES::FAESKey> EncryptionKeys;
	FContainerLoadCloudContext CloudContext;

	TSharedPtr<FIoStoreReaderAdapter> Adapter;
	TMap<FIoChunkId, TSharedPtr<FIoStoreAssetInfo>> LocalChunkMap;
	FIoChunkId ContainerHeaderChunkId;
};
