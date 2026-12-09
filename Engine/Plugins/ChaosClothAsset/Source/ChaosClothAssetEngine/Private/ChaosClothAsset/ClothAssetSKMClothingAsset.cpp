// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosClothAsset/ClothAssetSKMClothingAsset.h"
#include "ChaosClothAsset/ClothAssetBase.h"
#include "ChaosClothAsset/ClothSimulationModel.h"

#if WITH_EDITOR
#include "ChaosClothAsset/ClothEngineTools.h"
#endif  // #if WITH_EDITOR

#include UE_INLINE_GENERATED_CPP_BY_NAME(ClothAssetSKMClothingAsset)

UChaosClothAssetSKMClothingAsset::UChaosClothAssetSKMClothingAsset(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

TArray<UClass*> UChaosClothAssetSKMClothingAsset::GetAssetAllowedClasses() const
{
	return { UChaosClothAssetBase::StaticClass() };
}

TArray<FString> UChaosClothAssetSKMClothingAsset::GetClothSimulationModelIds() const
{
	return GetAssetModelSimulationModelIds(0);
}

#if WITH_EDITOR
void UChaosClothAssetSKMClothingAsset::SetAsset(const UChaosClothAssetBase* InAsset)
{
	Super::SetAsset(InAsset);
}

void UChaosClothAssetSKMClothingAsset::OnAssetChanged(const bool bReregisterComponents)
{
	constexpr bool bForceInvalidate = false;
	Super::OnAssetChanged(bReregisterComponents, bForceInvalidate);
}
#endif  // #if WITH_EDITOR

TSharedPtr<const FChaosClothSimulationModel> UChaosClothAssetSKMClothingAsset::GetAssetModelTransientSimulationModel(int32 AssetModelIndex) const
{
	// Every transient model of this Clothing Data is created by CopyAssetModelSimulationModel as a cloth simulation model
	return StaticCastSharedPtr<const FChaosClothSimulationModel>(Super::GetAssetModelTransientSimulationModel(AssetModelIndex));
}

TSharedPtr<FChaosDeformableSimulationModelBase> UChaosClothAssetSKMClothingAsset::CopyAssetModelSimulationModel(int32 AssetModelIndex) const
{
	const UChaosClothAssetBase* const Asset = GetAssetModelAsset(AssetModelIndex);
	const int32 ClothSimulationModelIndex = GetSimulationModelIndex(AssetModelIndex);
	const bool bIsValidModel = Asset && ClothSimulationModelIndex >= 0 && ClothSimulationModelIndex < Asset->GetNumSimulationModels();
	if (const TSharedPtr<const FChaosClothSimulationModel> ClothSimulationModel = bIsValidModel ? Asset->GetClothSimulationModel(ClothSimulationModelIndex) : nullptr)
	{
		return MakeShared<FChaosClothSimulationModel>(*ClothSimulationModel);
	}
	return nullptr;
}

#if WITH_EDITOR
FPointWeightMap UChaosClothAssetSKMClothingAsset::GetModelMaxDistances(const UChaosDeformableAssetBase* Asset, int32 ModelIndex, int32 LODIndex, int32 NumModelVertices) const
{
	const TArray<TSharedRef<const FManagedArrayCollection>>& Collections = Asset->GetCollections(ModelIndex);
	return Collections.IsValidIndex(LODIndex) ?
		UE::Chaos::ClothAsset::FClothEngineTools::GetMaxDistanceWeightMap(Collections[LODIndex], NumModelVertices) :
		Super::GetModelMaxDistances(Asset, ModelIndex, LODIndex, NumModelVertices);
}

void UChaosClothAssetSKMClothingAsset::GetModelCollectionDeformerMappings(const UChaosDeformableAssetBase* Asset, int32 ModelIndex, int32 LODIndex, TArray<TPair<TConstArrayView<FVector3f>, TArray<FMeshToMeshVertData>>>& OutMappings) const
{
	const TArray<TSharedRef<const FManagedArrayCollection>>& Collections = Asset->GetCollections(ModelIndex);
	if (Collections.IsValidIndex(LODIndex))
	{
		UE::Chaos::ClothAsset::FClothEngineTools::GetRenderPatternDeformerMappings(Collections[LODIndex], OutMappings);
	}
}

USkinnedAsset* UChaosClothAssetSKMClothingAsset::GetSkinnedAssetDependency() const
{
	// Legacy singular dependency call; the plural gather covers every asset model
	return const_cast<UChaosClothAssetBase*>(GetAssetModelAsset(0));
}
#endif  // #if WITH_EDITOR
