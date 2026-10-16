// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Delegates/IDelegateInstance.h"
#include "IPlacementModeModule.h"
#include "UObject/SoftObjectPath.h"

struct FAssetData;

/** Lists the Media Bundle assets in the Media category of the Place Actors panel, following the asset registry. */
class FMediaFrameworkUtilitiesPlacement
{
public:
	FMediaFrameworkUtilitiesPlacement();
	~FMediaFrameworkUtilitiesPlacement();

private:
	void AddBundle(const FAssetData& InAssetData);
	void RemoveBundle(const FSoftObjectPath& InObjectPath);
	void OnAssetRenamed(const FAssetData& InAssetData, const FString& InOldObjectPath);

	TMap<FSoftObjectPath, FPlacementModeID> BundleItems;

	FDelegateHandle AssetAddedHandle;
	FDelegateHandle AssetRemovedHandle;
	FDelegateHandle AssetRenamedHandle;
};
