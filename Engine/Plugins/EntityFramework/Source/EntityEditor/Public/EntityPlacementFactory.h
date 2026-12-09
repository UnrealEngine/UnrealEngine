// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Factories/AssetFactoryInterface.h"

#include "EntityPlacementFactory.generated.h"

/**
 * Abstract base class for the entity factories.
 */
UCLASS(MinimalAPI, config = Editor, abstract, collapsecategories, hidecategories = Object)
class UEntityPlacementFactory : public UObject, public IAssetFactoryInterface
{
	GENERATED_BODY()

public:

	// IAssetFactoryInterface
	virtual bool PrePlaceAsset(FAssetPlacementInfo& InPlacementInfo, const FPlacementOptions& InPlacementOptions) override { return true; }
	virtual void PostPlaceAsset(TArrayView<const FTypedElementHandle> InHandle, const FAssetPlacementInfo& InPlacementInfo, const FPlacementOptions& InPlacementOptions) override {}
	virtual FAssetData GetAssetDataFromElementHandle(const FTypedElementHandle& InHandle) override;
	virtual void BeginPlacement(const FPlacementOptions& InPlacementOptions) override {}
	virtual void EndPlacement(TArrayView<const FTypedElementHandle> InPlacedElements, const FPlacementOptions& InPlacementOptions) override {}
	virtual UInstancedPlacemenClientSettings* FactorySettingsObjectForPlacement(const FAssetData& InAssetData, const FPlacementOptions& InPlacementOptions) override { return nullptr; };

	// For subclasses to implement:
	virtual bool CanPlaceElementsFromAssetData(const FAssetData& InAssetData) override
		PURE_VIRTUAL(UEntityPlacementFactory::CanPlaceElementsFromAssetData, return false;);
	virtual TArray<FTypedElementHandle> PlaceAsset(const FAssetPlacementInfo& InPlacementInfo,
		const FPlacementOptions& InPlacementOptions) override
		PURE_VIRTUAL(UEntityPlacementFactory::UnbindFromSkeletalMesh, return TArray<FTypedElementHandle>(););
};

/** 
 * Used in the Place Actors panel and in the content browser to drop blueprint prefabs into the level.
 */ 
UCLASS(MinimalAPI, config = Editor, collapsecategories, hidecategories = Object)
class UBlueprintPrefabEntityPlacementFactory : public UEntityPlacementFactory
{
	GENERATED_BODY()

public:
	virtual bool CanPlaceElementsFromAssetData(const FAssetData& AssetData) override;
	virtual TArray<FTypedElementHandle> PlaceAsset(const FAssetPlacementInfo& InPlacementInfo, const FPlacementOptions& InPlacementOptions) override;
};


/**
 * Used in the Place Actors panel to drop verse-defined prefabs into the level (including
 * the empty entity).
 */
UCLASS(MinimalAPI, config = Editor, collapsecategories, hidecategories = Object)
class UVersePrefabEntityPlacementFactory : public UEntityPlacementFactory
{
	GENERATED_BODY()

public:
	virtual bool CanPlaceElementsFromAssetData(const FAssetData& AssetData) override;
	virtual TArray<FTypedElementHandle> PlaceAsset(const FAssetPlacementInfo& InPlacementInfo, const FPlacementOptions& InPlacementOptions) override;
};


/**
 * Used in the Place Actors panel to drop entities of basic shapes into the level.
 */
UCLASS(MinimalAPI, config = Editor, collapsecategories, hidecategories = Object)
class UBasicShapeEntityPlacementFactory : public UEntityPlacementFactory
{
	GENERATED_BODY()

public:
	virtual bool CanPlaceElementsFromAssetData(const FAssetData& AssetData) override;
	virtual bool PrePlaceAsset(FAssetPlacementInfo& InPlacementInfo, const FPlacementOptions& InPlacementOptions) override;
	virtual TArray<FTypedElementHandle> PlaceAsset(const FAssetPlacementInfo& InPlacementInfo, const FPlacementOptions& InPlacementOptions) override;

	static const FSoftObjectPath BasicCube;
	static const FSoftObjectPath BasicSphere;
	static const FSoftObjectPath BasicCylinder;
	static const FSoftObjectPath BasicCone;
	static const FSoftObjectPath BasicPlane;
};
