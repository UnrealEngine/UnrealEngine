// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformable/Asset/DeformableSKMClothingAssetFactory.h"
#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosDeformable/DeformableSKMClothingAsset.h"
#include "Engine/SkeletalMesh.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DeformableSKMClothingAssetFactory)

UDeformableSKMClothingAssetFactory::UDeformableSKMClothingAssetFactory(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

const UClass* UDeformableSKMClothingAssetFactory::GetSupportedSourceAssetType() const
{
	return UDeformableAsset::StaticClass();
}

UDeformableSKMClothingAssetBase* UDeformableSKMClothingAssetFactory::CreateClothingAssetForSource(USkeletalMesh* TargetMesh, FName AssetName, const UObject* SourceAsset) const
{
	UDeformableSKMClothingAsset* const SKMClothingAsset = NewObject<UDeformableSKMClothingAsset>(TargetMesh, AssetName);
	SKMClothingAsset->SetAsset(CastChecked<UDeformableAsset>(SourceAsset));
	return SKMClothingAsset;
}
