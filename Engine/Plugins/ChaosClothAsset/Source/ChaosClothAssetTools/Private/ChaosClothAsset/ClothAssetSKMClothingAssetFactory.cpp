// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/ClothAssetSKMClothingAssetFactory.h"
#include "ChaosClothAsset/ClothAssetBase.h"
#include "ChaosClothAsset/ClothAssetSKMClothingAsset.h"
#include "Engine/SkeletalMesh.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ClothAssetSKMClothingAssetFactory)

UChaosClothAssetSKMClothingAssetFactory::UChaosClothAssetSKMClothingAssetFactory(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

const UClass* UChaosClothAssetSKMClothingAssetFactory::GetSupportedSourceAssetType() const
{
	return UChaosClothAssetBase::StaticClass();
}

UDeformableSKMClothingAssetBase* UChaosClothAssetSKMClothingAssetFactory::CreateClothingAssetForSource(USkeletalMesh* TargetMesh, FName AssetName, const UObject* SourceAsset) const
{
	UChaosClothAssetSKMClothingAsset* const ClothAssetSKMClothingAsset = NewObject<UChaosClothAssetSKMClothingAsset>(TargetMesh, AssetName);
	ClothAssetSKMClothingAsset->SetAsset(CastChecked<UChaosClothAssetBase>(SourceAsset));
	return ClothAssetSKMClothingAsset;
}
