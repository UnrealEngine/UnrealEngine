// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChaosClothAsset/ClothAssetBase.h"
#include "ChaosDeformableBase/DeformableSKMClothingAssetBase.h"
#include "ClothAssetSKMClothingAsset.generated.h"

#define UE_API CHAOSCLOTHASSETENGINE_API

struct FManagedArrayCollection;
struct FChaosClothSimulationModel;

/**
 * Clothing Data implementation for the Cloth/Outfit Asset.
 */
UCLASS(BlueprintType, MinimalAPI)
class UChaosClothAssetSKMClothingAsset final : public UDeformableSKMClothingAssetBase
{
	GENERATED_BODY()
public:
	UE_API UChaosClothAssetSKMClothingAsset(const FObjectInitializer& ObjectInitializer);

#if WITH_EDITOR
	/**
	 * Assign a Cloth or an Outfit Asset to this clothing data's first asset model.
	 * @note This is only possible WITH_EDITOR since the Skeletal Mesh might need to be rebuild when the asset is changed.
	 * @param InAsset The new asset to set.
	 */
	UE_API void SetAsset(const UChaosClothAssetBase* InAsset);

	/**
	 * Call this function whenever the Cloth or Outfit Asset has changed (e.g. once rebuilt in Dataflow).
	 * @param bReregisterComponents Whether to reregister the dependent components. When set to false, the registration must be carried outside of this function call.
	 */
	UE_API void OnAssetChanged(const bool bReregisterComponents = true);
#endif

	/** Return the underlaying Cloth or Outfit Asset used by the first asset model. */
	const UChaosClothAssetBase* GetAsset() const
	{
		return GetAssetModelAsset(0);
	}

	/**
	 * Return the underlaying Cloth or Outfit Asset used by the given asset model.
	 * @param AssetModelIndex Index into the AssetModels array.
	 */
	virtual const UChaosClothAssetBase* GetAssetModelAsset(int32 AssetModelIndex) const override  // Use covariant override to return this class' type
	{
		return Cast<const UChaosClothAssetBase>(Super::GetAssetModelAsset(AssetModelIndex));
	}

	/** Return the index of the simulation model used by the first asset model's Cloth or Outfit Asset. */
	int32 GetClothSimulationModelIndex() const
	{
		return GetSimulationModelIndex(0);
	}

	/** Cloth recomposes several asset models per section, so it supports more than one. */
	virtual int32 GetMaxAssetModels() const override
	{
		return TNumericLimits<int32>::Max();
	}

	/** Return the first asset model's bone-remapped transient simulation model, if any. */
	TSharedPtr<const FChaosClothSimulationModel> GetTransientSimulationModel() const
	{
		return GetAssetModelTransientSimulationModel(0);
	}

	/**
	 * Return the given asset model's bone-remapped transient simulation model, if any.
	 * @param AssetModelIndex Index into the AssetModels array.
	 */
	TSharedPtr<const FChaosClothSimulationModel> GetAssetModelTransientSimulationModel(int32 AssetModelIndex) const;

private:
	//~ Begin UDeformableSKMClothingAssetBase Interface
#if WITH_EDITOR
	virtual FPointWeightMap GetModelMaxDistances(const UChaosDeformableAssetBase* Asset, int32 ModelIndex, int32 LODIndex, int32 NumModelVertices) const override;
	virtual void GetModelCollectionDeformerMappings(const UChaosDeformableAssetBase* Asset, int32 ModelIndex, int32 LODIndex, TArray<TPair<TConstArrayView<FVector3f>, TArray<FMeshToMeshVertData>>>& OutMappings) const override;
#endif
	virtual TSharedPtr<FChaosDeformableSimulationModelBase> CopyAssetModelSimulationModel(int32 AssetModelIndex) const override;
	//~ End UDeformableSKMClothingAssetBase Interface

	//~ Begin UClothingAssetBase Interface
#if WITH_EDITOR
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	virtual USkinnedAsset* GetSkinnedAssetDependency() const override;  // Legacy singular dependency, returns the first asset model's asset
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
#endif  // #if WITH_EDITOR
	//~ End UClothingAssetBase Interface

	/** Filter the asset picker to Cloth and Outfit Assets. */
	UFUNCTION()
	TArray<UClass*> GetAssetAllowedClasses() const;

	/** Legacy reflected entry point listing the first asset model's simulation model ids. */
	UFUNCTION(CallInEditor, Meta = (DeprecatedFunction, DeprecationMessage = "Use GetAssetModelSimulationModelIds instead."))
	UE_DEPRECATED(6.0, "Use GetAssetModelSimulationModelIds instead.")
	TArray<FString> GetClothSimulationModelIds() const;
};

#undef UE_API
