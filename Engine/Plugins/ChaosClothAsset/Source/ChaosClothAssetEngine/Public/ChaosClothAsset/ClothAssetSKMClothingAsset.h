// Copyright Epic Games, Inc. All Rights Reserved.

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

	/** Return the underlaying Cloth or Outfit Asset used in this clothing data. */
	virtual const UChaosClothAssetBase* GetAsset() const override  // Use covariant override to return this class' type
	{
		return Cast<const UChaosClothAssetBase>(Super::GetAsset());
	}

	/** Return the index of the simulation model used from the Cloth or Outfit Asset. */
	int32 GetClothSimulationModelIndex() const
	{
		return GetSimulationModelIndex();
	}

	UE_API const TSharedPtr<const FChaosClothSimulationModel>& GetTransientSimulationModel() const;

private:
	//~ Begin UDeformableSKMClothingAssetBase Interface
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

	/** Filter the asset picker to Cloth and Outfit Assets. */
	UFUNCTION()
	TArray<UClass*> GetAssetAllowedClasses() const;

	TSharedPtr<const FChaosClothSimulationModel> TransientSimulationModel;
};

#undef UE_API
