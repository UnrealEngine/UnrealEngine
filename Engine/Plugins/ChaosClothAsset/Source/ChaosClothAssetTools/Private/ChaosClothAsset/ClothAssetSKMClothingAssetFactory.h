// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ChaosDeformableBaseTools/DeformableSKMClothingAssetFactoryBase.h"
#include "ClothAssetSKMClothingAssetFactory.generated.h"

UCLASS(MinimalAPI)
class UChaosClothAssetSKMClothingAssetFactory : public UDeformableSKMClothingAssetFactoryBase
{
	GENERATED_BODY()
public:
	UChaosClothAssetSKMClothingAssetFactory(const FObjectInitializer& ObjectInitializer);

	//~ Begin UClothingAssetFactoryBase Interface
	virtual const UClass* GetSupportedSourceAssetType() const override;
	//~ End UClothingAssetFactoryBase Interface

private:
	//~ Begin UDeformableSKMClothingAssetFactoryBase Interface
	virtual UDeformableSKMClothingAssetBase* CreateClothingAssetForSource(USkeletalMesh* TargetMesh, FName AssetName, const UObject* SourceAsset) const override;
	//~ End UDeformableSKMClothingAssetFactoryBase Interface
};
