// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ChaosDeformableBase/DeformableSKMClothingAssetBase.h"
#include "ClothAssetSKMClothingAsset.generated.h"

#define UE_API CHAOSCLOTHASSETENGINE_API

struct FManagedArrayCollection;
struct FChaosClothSimulationModel;
class UChaosClothAssetBase;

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
	 * Assign a Cloth or an Outfit Asset to this clothing data.
	 * @note This is only possible WITH_EDITOR since the Skeletal Mesh might need to be rebuild when the asset is changed.
	 * @param InAsset The new asset to set.
	 */
	UE_API void SetAsset(const UChaosClothAssetBase* InAsset);
#endif

	/** Return the underlaying Cloth or Outfit Asset used in this clothing data. */
	const UChaosClothAssetBase* GetAsset() const
	{
		return Asset;
	}

	/** Return the index of the simulation model used from the Cloth or Outfit Asset. */
	int32 GetClothSimulationModelIndex() const
	{
		return GetSimulationModelIndex();
	}

	UE_API const TSharedPtr<const FChaosClothSimulationModel>& GetTransientSimulationModel() const;

private:
	//~ Begin UDeformableSKMClothingAssetBase Interface
	virtual const UChaosDeformableAssetBase* GetAssetBase() const override;
	virtual int32 GetNumSimulationModels() const override;
	virtual FName GetSimulationModelNameForIndex(int32 ModelIndex) const override;
	virtual FGuid GetSimulationModelGuidForIndex(int32 ModelIndex) const override;
	virtual bool ModelHasBindableData(int32 ModelIndex, int32 LODIndex) const override;
	virtual TArray<FName> GetModelUsedBoneNames(int32 ModelIndex) const override;
#if WITH_EDITOR
	virtual bool GenerateDeformerMappings(USkeletalMesh& SkeletalMesh, FSkeletalMeshLODModel& SkeletalMeshLODModel, FSkelMeshSection& SkelMeshSection, int32 AssetLodIndex) override;
#endif
	virtual void ResetTransientSimulationModel() override
	{
		TransientSimulationModel.Reset();
	}
	virtual void RebuildTransientSimulationModel(const USkeletalMesh& SkeletalMesh) override;
	//~ End UDeformableSKMClothingAssetBase Interface

	//~ Begin UClothingAssetBase Interface
#if WITH_EDITOR
	virtual void GetSimulationMesh(const int32 InMeshLodIndex, TArray<FVector3f>& OutPositions, TArray<uint32>& OutIndices, TArray<float>& OutMaxDistances) const override;
	virtual TArray<TPair<FText, FText>> GetStats() const override;
	virtual USkinnedAsset* GetSkinnedAssetDependency() const override;
#endif  // #if WITH_EDITOR
	virtual FGuid GetRenderDataKeyGuid() const override;
	//~ End UClothingAssetBase Interface

	//~ Begin UObject Interface
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	//~ End UObject Interface

	/** Cloth or Outfit Asset to use with this Skeletal Mesh. */
	UPROPERTY(EditAnywhere, Category = "Chaos Cloth Asset")
	TObjectPtr<const UChaosClothAssetBase> Asset;

	TSharedPtr<const FChaosClothSimulationModel> TransientSimulationModel;
};

#undef UE_API
