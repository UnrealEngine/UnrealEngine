// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChaosDeformableBaseTools/DeformableSKMClothingAssetFactoryBase.h"
#include "DeformableSKMClothingAssetFactory.generated.h"

/** Creates a UDeformableSKMClothingAsset clothing data from a Deformable Asset in the Skeletal Mesh editor. */
UCLASS(MinimalAPI)
class UDeformableSKMClothingAssetFactory : public UDeformableSKMClothingAssetFactoryBase
{
	GENERATED_BODY()
public:
	UDeformableSKMClothingAssetFactory(const FObjectInitializer& ObjectInitializer);

	//~ Begin UClothingAssetFactoryBase Interface
	virtual const UClass* GetSupportedSourceAssetType() const override;
	//~ End UClothingAssetFactoryBase Interface

private:
	//~ Begin UDeformableSKMClothingAssetFactoryBase Interface
	virtual UDeformableSKMClothingAssetBase* CreateClothingAssetForSource(USkeletalMesh* TargetMesh, FName AssetName, const UObject* SourceAsset) const override;
	//~ End UDeformableSKMClothingAssetFactoryBase Interface
};
