// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosDeformableBase/DeformableSKMClothingAssetBase.h"
#include "DeformableSKMClothingAsset.generated.h"

#define UE_API CHAOSDEFORMABLEENGINE_API

struct FManagedArrayCollection;
struct FChaosDeformableSimulationModelBase;

/**
 * Clothing Data implementation for the Deformable Asset.
 * Binds deformable simulation models (pieces) to Skeletal Mesh render sections.
 */
UCLASS(BlueprintType, MinimalAPI)
class UDeformableSKMClothingAsset final : public UDeformableSKMClothingAssetBase
{
	GENERATED_BODY()
public:
	UE_API UDeformableSKMClothingAsset(const FObjectInitializer& ObjectInitializer);

	/** Return the underlying Deformable Asset used by the first asset model. */
	const UDeformableAsset* GetAsset() const
	{
		return GetAssetModelAsset(0);
	}

	/** Return the underlying Deformable Asset used by the given asset model. */
	virtual const UDeformableAsset* GetAssetModelAsset(int32 AssetModelIndex) const override  // Use covariant override to return this class' type
	{
		return Cast<const UDeformableAsset>(Super::GetAssetModelAsset(AssetModelIndex));
	}

	/** The deformable runtime recomposes several asset models per section, so it supports more than one. */
	virtual int32 GetMaxAssetModels() const override
	{
		return TNumericLimits<int32>::Max();
	}

private:
	//~ Begin UDeformableSKMClothingAssetBase Interface
	virtual bool ModelHasBindableData(const UChaosDeformableAssetBase* Asset, int32 ModelIndex, int32 LODIndex) const override;
	virtual int32 GetModelNumSimulationVertices(const UChaosDeformableAssetBase* Asset, int32 ModelIndex, int32 LODIndex) const override;
#if WITH_EDITOR
	virtual FPointWeightMap GetModelMaxDistances(const UChaosDeformableAssetBase* Asset, int32 ModelIndex, int32 LODIndex, int32 NumModelVertices) const override;
	virtual void GetModelCollectionDeformerMappings(const UChaosDeformableAssetBase* Asset, int32 ModelIndex, int32 LODIndex, TArray<TPair<TConstArrayView<FVector3f>, TArray<FMeshToMeshVertData>>>& OutMappings) const override;
	virtual bool GetModelSourceMesh(const UChaosDeformableAssetBase* Asset, int32 ModelIndex, int32 LODIndex, TConstArrayView<FVector3f>& OutPositions, TArray<uint32>& OutIndices) const override;
#endif
	virtual TSharedPtr<FChaosDeformableSimulationModelBase> CopyAssetModelSimulationModel(int32 AssetModelIndex) const override;
	//~ End UDeformableSKMClothingAssetBase Interface

	/** Filter the asset picker to Deformable Assets. */
	UFUNCTION()
	TArray<UClass*> GetAssetAllowedClasses() const;
};

#undef UE_API
