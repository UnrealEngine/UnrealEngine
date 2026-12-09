// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ClothingAssetFactoryInterface.h"
#include "DeformableSKMClothingAssetFactoryBase.generated.h"

class UDeformableSKMClothingAssetBase;

/**
 * Base factory creating deformable-family clothing data from a source asset in the Skeletal Mesh editor.
 * Derived factories supply the supported source asset type and the typed clothing data creation.
 */
UCLASS(Abstract, MinimalAPI)
class UDeformableSKMClothingAssetFactoryBase : public UClothingAssetFactoryBase
{
	GENERATED_BODY()
public:
	//~ Begin UClothingAssetFactoryBase Interface
	CHAOSDEFORMABLEBASETOOLS_API virtual TArray<UClothingAssetBase*> CreateFromSourceAsset(USkeletalMesh* TargetMesh, const UObject* SourceAsset) const override;

	virtual UClothingAssetBase* CreateFromSkeletalMesh(USkeletalMesh* TargetMesh, FSkeletalMeshClothBuildParams& Params) override
	{
		return nullptr;
	}

	virtual UClothingAssetBase* ImportLodToClothing(USkeletalMesh* TargetMesh, FSkeletalMeshClothBuildParams& Params) override
	{
		return nullptr;
	}
	//~ End UClothingAssetFactoryBase Interface

protected:
	/** Create and initialize the typed clothing data for the given source asset. */
	virtual UDeformableSKMClothingAssetBase* CreateClothingAssetForSource(USkeletalMesh* TargetMesh, FName AssetName, const UObject* SourceAsset) const
	PURE_VIRTUAL(UDeformableSKMClothingAssetFactoryBase::CreateClothingAssetForSource, return nullptr;);
};

namespace UE::Chaos::Deformable
{
	/** Modular-feature provider returning the given clothing asset factory's default object. */
	template<typename FactoryType>
	class TClothingAssetFactoryProvider final : public IClothingAssetFactoryProvider
	{
	public:
		virtual UClothingAssetFactoryBase* GetFactory() override
		{
			return FactoryType::StaticClass()->template GetDefaultObject<UClothingAssetFactoryBase>();
		}
	};
}
