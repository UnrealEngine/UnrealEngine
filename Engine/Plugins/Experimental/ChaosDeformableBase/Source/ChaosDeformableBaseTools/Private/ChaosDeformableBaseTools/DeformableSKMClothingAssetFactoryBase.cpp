// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformableBaseTools/DeformableSKMClothingAssetFactoryBase.h"
#include "ChaosDeformableBase/DeformableSKMClothingAssetBase.h"
#include "Engine/SkeletalMesh.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DeformableSKMClothingAssetFactoryBase)

TArray<UClothingAssetBase*> UDeformableSKMClothingAssetFactoryBase::CreateFromSourceAsset(USkeletalMesh* TargetMesh, const UObject* SourceAsset) const
{
	TArray<UClothingAssetBase*> ClothingAssets;
	if (TargetMesh && SourceAsset && SourceAsset->GetClass()->IsChildOf(GetSupportedSourceAssetType()))
	{
		const FName AssetName = StaticFindObject(UClothingAssetBase::StaticClass(), TargetMesh, *SourceAsset->GetName()) ?
			MakeUniqueObjectName(TargetMesh, UClothingAssetBase::StaticClass(), SourceAsset->GetFName()) :
			SourceAsset->GetFName();
		if (UDeformableSKMClothingAssetBase* const SKMClothingAsset = CreateClothingAssetForSource(TargetMesh, AssetName, SourceAsset))
		{
			ClothingAssets.Emplace(SKMClothingAsset);
		}
	}
	return ClothingAssets;
}
