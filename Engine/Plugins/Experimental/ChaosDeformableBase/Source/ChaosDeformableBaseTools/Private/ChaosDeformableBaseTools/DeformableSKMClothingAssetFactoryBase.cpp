// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosDeformableBaseTools/DeformableSKMClothingAssetFactoryBase.h"
#include "ChaosDeformableBase/DeformableSKMClothingAssetBase.h"
#include "Engine/SkeletalMesh.h"
#include "Modules/ModuleManager.h"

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

IMPLEMENT_MODULE(FDefaultModuleImpl, ChaosDeformableBaseTools);
