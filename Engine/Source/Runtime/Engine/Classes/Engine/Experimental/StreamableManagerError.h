// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Experimental/UnifiedError/UnifiedError.h"
#include "IO/IoChunkId.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/SoftObjectPath.h"

#define UE_API ENGINE_API

UE_DECLARE_ERROR_MODULE(UE_API, StreamableManager);

UE_DECLARE_ERROR(UE_API, StreamableManager, 1, PackageLoadFailed, "Failed to load package {PackageName}", (FString, PackageName, TEXT("Unknown")));
UE_DECLARE_ERROR(UE_API, StreamableManager, 2, PackageLoadCanceled, "Async load canceled {PackageName}", (FString, PackageName, TEXT("Unknown")));
UE_DECLARE_ERROR(UE_API, StreamableManager, 3, DownloadError, "Failed to download");
UE_DECLARE_ERROR(UE_API, StreamableManager, 4, PackageNameInvalid, "Found invalid package name {InvalidPackageName}", (FString, InvalidPackageName, TEXT("Unknown")));

UE_DECLARE_ERROR(UE_API, StreamableManager, 6, IoStoreNotFound, "IoStore did not load correctly.");
UE_DECLARE_ERROR(UE_API, StreamableManager, 7, SyncLoadIncomplete, "Sync load did not complete correctly for {DebugName}.", (FString, DebugName, TEXT("Unknown")));

UE_DECLARE_ERROR(UE_API, StreamableManager, 8, AsyncLoadFailed, "Async load failed");
UE_DECLARE_ERROR(UE_API, StreamableManager, 9, AsyncLoadCancelled, "Async load cancelled");
UE_DECLARE_ERROR(UE_API, StreamableManager, 10, AsyncLoadUnknownError, "Unknown async loading error {AsyncLoadingErrorId}.", (int32, AsyncLoadingErrorId, -1));
UE_DECLARE_ERROR(UE_API, StreamableManager, 11, UnknownError, "Unknown error occurred while streaming asset");
UE_DECLARE_ERROR(UE_API, StreamableManager, 12, AsyncLoadNotInstalled, "Async load failed because the package is not installed.");
UE_DECLARE_ERROR(UE_API, StreamableManager, 13, AsyncLoadNotLoadable, "Async load failed because the given package ID that is not eligible for loading because it has only auxiliary data (e.g. soft references, non-export IO chunks).");

UE_DECLARE_ERROR_CONTEXT(UE_API, StreamableManager, AdditionalContext, "(RequestedPackage: {RequestedPackageName}, MissingObject: {MissingObject})", (FString, RequestedPackageName), (FString, MissingObject));

/**
 * The requested package's own chunk, not that of a NotInstalled import that blocked it; AsyncLoading2 logs the import's
 * container separately (ImportContainer=). SerializeForLog(FIoChunkId) in IoChunkId.h names the container from
 * container meta, so the container is only present in non-shipping builds.
 */
UE_DECLARE_ERROR_CONTEXT(UE_API, StreamableManager, RequestedPackageChunkContext, "(RequestedPackageChunk: {RequestedPackageChunkId})", (FIoChunkId, RequestedPackageChunkId));

namespace StreamableManager
{
	/**
	 * The asset paths a streamable request was made for. Holds nothing the request did not
	 * already own; each path's FPackageId is derived when the error is serialized rather than
	 * when it is created, because an error is created for every failed handle but the ids are
	 * only needed if it is actually formatted.
	 */
	struct FRequestedAssetPaths
	{
		TArray<FSoftObjectPath> Paths;
	};

	/**
	 * Writes each requested path alongside its package name and FPackageId. The FPackageId is
	 * what lets a reader tie this error to an IoStore ChunkMissingError, whose chunk id embeds
	 * the same value in its first 8 bytes but prints it byte-reversed.
	 */
	UE_API void SerializeForError(FCbWriter& Writer, const FRequestedAssetPaths& RequestedAssets);
}

UE_DECLARE_ERROR_CONTEXT(UE_API, StreamableManager, RequestContext, "(RequestDebugName: {DebugName}, AttemptedDownload:{AttemptedDownload}, RequestedAssets: {RequestedAssets})", (FString, DebugName), (StreamableManager::FRequestedAssetPaths, RequestedAssets), (bool, AttemptedDownload, false));

namespace StreamableManager
{
	UE::UnifiedError::FError GetStreamableError(EAsyncLoadingResult::Type Result);
	
}

#undef UE_API