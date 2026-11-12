// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/ObjectThumbnail.h"
#include "Templates/Atomic.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

namespace UE::AnimGenOffline
{
	struct FAnimGenOfflineFavoriteThumbnailSource
	{
		FString PackageFilename;
		FName AssetFullName;
		TArray<FString> ExternalCacheFilenames;
		FObjectThumbnail CachedThumbnail;
	};

	struct FAnimGenOfflineFavoriteThumbnailRequest
	{
		TAtomic<bool> bCanceled{false};
		TAtomic<bool> bComplete{false};
		FObjectThumbnail Thumbnail;
		int32 SourceIndex = INDEX_NONE;
	};

	// Inputs must be snapshots prepared on the game thread. Results are readable only after bComplete.
	TSharedPtr<FAnimGenOfflineFavoriteThumbnailRequest, ESPMode::ThreadSafe> LoadFavoriteThumbnailAsync(
		TArray<FAnimGenOfflineFavoriteThumbnailSource>&& Sources);
	bool CanStartFavoriteThumbnailLoad();
	// Cancels and joins all workers before engine objects or this module can be torn down.
	void ShutdownFavoriteThumbnailLoader();
	// Accepts new loads again after a shutdown that did not end the editor session.
	void RestartFavoriteThumbnailLoader();
}
