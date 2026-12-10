// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Experimental/BuildServerInterface.h"
#include "Templates/SharedPointer.h"

namespace UE::Zen::Build { class FBuildServiceInstance; }

/** Free and total space of the volume that holds a destination path. */
struct FDestinationDiskSpace
{
	/** Existing directory the query was actually made against (nearest existing ancestor of the requested path). */
	FString ResolvedPath;
	uint64 TotalBytes = 0;
	uint64 FreeBytes = 0;
};

/**
 * Estimates how many bytes a build download will need and reports free space at a destination.
 *
 * Sizes come from BuildServiceInstance ListBuildContents (the same call the View Contents dialog uses),
 * summing FBuildFile::RawSize over the requested parts. The per-part sizes of each build are cached by
 * build id, so repeated requests for the same build don't hit the service again.
 *
 * All members must be used from the game thread. Completion callbacks are delivered on the game thread.
 */
class FBuildDownloadSpaceEstimator : public TSharedFromThis<FBuildDownloadSpaceEstimator>
{
public:
	/** Called on the game thread. bSuccess is false if the listing failed; SizeBytes is then 0. */
	using FOnEstimateComplete = TFunction<void(bool bSuccess, uint64 SizeBytes)>;

	/**
	 * Asynchronously computes the total RawSize of the named parts of a build.
	 * An empty PartNames array means every part of the build.
	 * Part names that don't exist in the build contribute nothing.
	 * Cached builds complete on the next game thread tick without a service call.
	 */
	void EstimateDownloadSize(
		const TSharedPtr<UE::Zen::Build::FBuildServiceInstance>& ServiceInstance,
		FStringView Namespace,
		FStringView Bucket,
		const FCbObjectId& BuildId,
		const TArray<FString>& PartNames,
		FOnEstimateComplete&& OnComplete);

	/** Returns the size if the build is already cached, without making a service call. */
	TOptional<uint64> GetCachedDownloadSize(const FCbObjectId& BuildId, const TArray<FString>& PartNames) const;

	/** Drops the cached listing for one build (or all builds if none given). */
	void InvalidateCache();
	void InvalidateCache(const FCbObjectId& BuildId);

	/**
	 * Queries the volume holding DestinationPath. Walks up to the nearest existing directory first, since
	 * the destination is usually created by the download. Returns false if no volume could be queried.
	 */
	static bool GetDestinationDiskSpace(const FString& DestinationPath, FDestinationDiskSpace& OutSpace);

	/**
	 * Identifies the volume holding an existing path, so that destinations on the same volume can share one
	 * free space budget: "D:" for "D:/a/b", "//server/share" for UNC paths, and the mount point for rooted
	 * POSIX paths. Also readable enough to show to the user.
	 */
	static FString GetVolumeKey(const FString& Path);

	/** Formats a byte count as "123 B", "1.5 KB", "12.3 MB" or "4.56 GB". */
	static FString FormatSize(uint64 SizeInBytes);

private:
	/** Raw size per part name for one build. */
	using FPartSizes = TMap<FString, uint64>;

	static uint64 SumParts(const FPartSizes& PartSizes, const TArray<FString>& PartNames);

	TMap<FString, TSharedRef<FPartSizes>> Cache;
};
