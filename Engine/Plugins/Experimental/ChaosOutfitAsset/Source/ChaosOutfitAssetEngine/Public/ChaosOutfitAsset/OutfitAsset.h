// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ChaosClothAsset/ClothAssetBase.h"
#include "ChaosOutfitAsset/Outfit.h"
#include "OutfitAsset.generated.h"

struct FChaosOutfitPiece;
struct FSkeletalMaterial;

/**
 * Outfit asset for character clothing and simulation.
 */
UCLASS(Experimental, HideCategories = Object, BlueprintType, PrioritizeCategories = ("Dataflow"))
class CHAOSOUTFITASSETENGINE_API UChaosOutfitAsset final : public UChaosClothAssetBase
{
	GENERATED_BODY()
public:
	UChaosOutfitAsset(const FObjectInitializer& ObjectInitializer);
	UChaosOutfitAsset(FVTableHelper& Helper);  // This is declared so we can use TUniquePtr<FClothSimulationModel> with just a forward declare of that class
	virtual ~UChaosOutfitAsset() override;

	void Build(const TObjectPtr<const UChaosOutfit> Outfit);

	//~ Begin UObject interface
	virtual void Serialize(FArchive& Ar) override;
	virtual void PostLoad() override;
	//~ End UObject interface

	const FManagedArrayCollection& GetOutfitCollection() const
	{
		return OutfitCollection;
	}

private:
	//~ Begin UChaosClothAssetBase interface
	virtual bool HasValidClothSimulationModels() const override;
	virtual int32 GetNumClothSimulationModels() const override
	{
		return Pieces.Num();
	}
	virtual FName GetClothSimulationModelName(int32 ModelIndex) const override;
	virtual TSharedPtr<const FChaosClothSimulationModel> GetClothSimulationModel(int32 ModelIndex) const override;
	virtual const TArray<TSharedRef<const FManagedArrayCollection>>& GetCollections(int32 ModelIndex) const override;
	virtual const UPhysicsAsset* GetPhysicsAssetForModel(int32 ModelIndex) const override;
	virtual FGuid GetAssetGuid(int32 ModelIndex) const override;
	//~ End UChaosClothAssetBase interface

	//~ Begin USkinnedAsset interface
	virtual UPhysicsAsset* GetPhysicsAsset() const override
	{
		return nullptr;  // There isn't a single Physics Asset anymore, this could return the first one but that wouldn't be accurate
	}
	virtual USkeleton* GetSkeleton() override
	{
		return nullptr;  // Note: The USkeleton isn't a reliable source of reference skeleton
	}
	virtual const USkeleton* GetSkeleton() const override
	{
		return nullptr;
	}
	virtual void SetSkeleton(USkeleton* InSkeleton) override {}
#if WITH_EDITOR
	virtual FString BuildDerivedDataKey(const ITargetPlatform* TargetPlatform) override;
	virtual bool IsInitialBuildDone() const override
	{
		return true;
	}
#endif
#if WITH_EDITORONLY_DATA
	virtual class FSkeletalMeshModel* GetImportedModel() const override
	{
		return nullptr;
	}
#endif
	//~ End USkinnedAsset interface

	void CalculateBounds();

	UPROPERTY()
	TArray<FChaosOutfitPiece> Pieces;

	UPROPERTY()
	TArray<TObjectPtr<USkeletalMesh>> Bodies;  // Only contains dependencies, populated from the outfit collection

	UPROPERTY()
	FManagedArrayCollection OutfitCollection;
};
