// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ClothingAssetBase.h"
#include "ClothAssetSKMClothingAsset.generated.h"

#define UE_API CHAOSCLOTHASSETENGINE_API

struct FManagedArrayCollection;
class UChaosClothAssetBase;

/**
 * Clothing Data implementation for the Cloth/Outfit Asset.
 */
UCLASS(BlueprintType, MinimalAPI)
class UChaosClothAssetSKMClothingAsset final : public UClothingAssetBase
{
	GENERATED_BODY()
public:
	UE_API UChaosClothAssetSKMClothingAsset(const FObjectInitializer& ObjectInitializer);

	UE_API void SetAsset(const UChaosClothAssetBase* InAsset);

private:
#if WITH_EDITOR
	//~ Begin UObject Interface
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	//~ EnUObject Interface

	//~ Begin UClothingAssetBase Interface
	virtual bool BindToSkeletalMesh(USkeletalMesh* SkeletalMesh, const int32 MeshLodIndex, const int32 SectionIndex, const int32 AssetLodIndex) override;

	virtual void UnbindFromSkeletalMesh(USkeletalMesh* SkeletalMesh) override
	{
		// TODO
	}

	virtual void UnbindFromSkeletalMesh(USkeletalMesh* SkeletalMesh, const int32 MeshLodIndex) override
	{
		// TODO
	}

	virtual void UpdateAllLODBiasMappings(USkeletalMesh* SkeletalMesh) override
	{
		// TODO
	}
#endif  // #if WITH_EDITOR

	virtual void RefreshBoneMapping(USkeletalMesh* SkeletalMesh) override
	{
	}

	virtual void PostUpdateAllAssets() override
	{
		// TODO
	}
	//~ End UClothingAssetBase Interface

	UFUNCTION(CallInEditor)
	TArray<FName> GetClothSimulationModelNames() const;

	int32 GetClothSimulationModelIndex() const
	{
		return GetClothSimulationModelNames().Find(ClothSimulationModelName);
	}

	void OnAssetChanged();

	/** Cloth or Outfit Asset to use with this Skeletal Mesh. */
	UPROPERTY(EditAnywhere, Setter = "SetAsset", Category = "Chaos Cloth Asset")
	TObjectPtr<const UChaosClothAssetBase> Asset;

	/** The Simulation Model to use for this Clothing Data. Useful for Outfit Assets that may contain multiple models. */
	UPROPERTY(EditAnywhere, Category = "Chaos Cloth Asset", Meta = (DisplayName = "Cloth Simulation Model", GetOptions = "GetClothSimulationModelNames"))
	FName ClothSimulationModelName;
};

#undef UE_API
