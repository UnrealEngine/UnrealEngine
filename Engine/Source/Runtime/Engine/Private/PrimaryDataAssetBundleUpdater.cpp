// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Engine/AssetManager.h"
#include "Engine/DataAsset.h"

#if WITH_EDITORONLY_DATA

/** Lets UPrimaryDataAsset, which lives in CoreUObject, compute its asset bundles with the asset manager. */
static struct FAssetManagerPrimaryDataAssetBundleUpdater final : IPrimaryDataAssetBundleUpdater
{
	FAssetManagerPrimaryDataAssetBundleUpdater()
	{
		UPrimaryDataAsset::SetAssetBundleUpdater(this);
	}

	virtual bool IsReady() override
	{
		return UAssetManager::IsInitialized();
	}

	virtual void InitializeAssetBundlesFromMetadata(const UObject& Asset, FAssetBundleData& OutBundleData) override
	{
		UAssetManager::Get().InitializeAssetBundlesFromMetadata(&Asset, OutBundleData);
	}

	virtual void RefreshAssetData(UObject& Asset) override
	{
		UAssetManager::Get().RefreshAssetData(&Asset);
	}
} GAssetManagerPrimaryDataAssetBundleUpdater;

#endif
