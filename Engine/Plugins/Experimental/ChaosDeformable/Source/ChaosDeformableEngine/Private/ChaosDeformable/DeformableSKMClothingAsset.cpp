// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformable/DeformableSKMClothingAsset.h"
#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosDeformable/DeformableAssetPrivate.h"
#include "ChaosDeformableBase/DeformableSimulationModelBase.h"
#include "GeometryCollection/GeometryCollection.h"

#if WITH_EDITOR
#include "ChaosClothAsset/ClothEngineTools.h"
#endif  // #if WITH_EDITOR

#include UE_INLINE_GENERATED_CPP_BY_NAME(DeformableSKMClothingAsset)

namespace UE::Chaos::Deformable::Private
{
	static bool IsFleshModel(const UChaosDeformableAssetBase* InAsset, int32 ModelIndex)
	{
		const UDeformableAsset* const Asset = Cast<const UDeformableAsset>(InAsset);
		return Asset && ModelIndex >= 0 && ModelIndex < Asset->GetNumSimulationModels() && Asset->GetAssetType(ModelIndex) == EChaosDeformablePieceAssetType::Flesh;
	}
}

UDeformableSKMClothingAsset::UDeformableSKMClothingAsset(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

TArray<UClass*> UDeformableSKMClothingAsset::GetAssetAllowedClasses() const
{
	return { UDeformableAsset::StaticClass() };
}

bool UDeformableSKMClothingAsset::ModelHasBindableData(const UChaosDeformableAssetBase* InAsset, int32 ModelIndex, int32 LODIndex) const
{
	if (UE::Chaos::Deformable::Private::IsFleshModel(InAsset, ModelIndex))
	{
		// Flesh pieces carry their simulation geometry in the tetrahedral collections; their sim model has no surface mesh
		const TArray<TSharedRef<const FManagedArrayCollection>>& Collections = InAsset->GetCollections(ModelIndex);
		return LODIndex == INDEX_NONE ? Collections.Num() > 0 : Collections.IsValidIndex(LODIndex);
	}
	return Super::ModelHasBindableData(InAsset, ModelIndex, LODIndex);
}

int32 UDeformableSKMClothingAsset::GetModelNumSimulationVertices(const UChaosDeformableAssetBase* InAsset, int32 ModelIndex, int32 LODIndex) const
{
	if (UE::Chaos::Deformable::Private::IsFleshModel(InAsset, ModelIndex))
	{
		// Flesh simulates every tetrahedral vertex, which its deformer mapping indexes
		const TArray<TSharedRef<const FManagedArrayCollection>>& Collections = InAsset->GetCollections(ModelIndex);
		return Collections.IsValidIndex(LODIndex) && Collections[LODIndex]->HasAttribute("Vertex", FGeometryCollection::VerticesGroup) ?
			Collections[LODIndex]->NumElements(FGeometryCollection::VerticesGroup) : 0;
	}
	return Super::GetModelNumSimulationVertices(InAsset, ModelIndex, LODIndex);
}

TSharedPtr<FChaosDeformableSimulationModelBase> UDeformableSKMClothingAsset::CopyAssetModelSimulationModel(int32 AssetModelIndex) const
{
	const UDeformableAsset* const Asset = GetAssetModelAsset(AssetModelIndex);
	const int32 ModelIndex = GetSimulationModelIndex(AssetModelIndex);
	const bool bIsValidModel = Asset && ModelIndex >= 0 && ModelIndex < Asset->GetNumSimulationModels();
	if (const TSharedPtr<const FChaosDeformableSimulationModelBase> DeformableSimulationModel = bIsValidModel ? Asset->GetSimulationModel(ModelIndex) : nullptr)
	{
		return MakeShared<FChaosDeformableSimulationModelBase>(*DeformableSimulationModel);
	}
	return nullptr;
}

#if WITH_EDITOR
FPointWeightMap UDeformableSKMClothingAsset::GetModelMaxDistances(const UChaosDeformableAssetBase* Asset, int32 ModelIndex, int32 LODIndex, int32 NumModelVertices) const
{
	const TArray<TSharedRef<const FManagedArrayCollection>>& Collections = Asset->GetCollections(ModelIndex);
	if (!UE::Chaos::Deformable::Private::IsFleshModel(Asset, ModelIndex) && Collections.IsValidIndex(LODIndex))
	{
		return UE::Chaos::ClothAsset::FClothEngineTools::GetMaxDistanceWeightMap(Collections[LODIndex], NumModelVertices);
	}
	return Super::GetModelMaxDistances(Asset, ModelIndex, LODIndex, NumModelVertices);
}

void UDeformableSKMClothingAsset::GetModelCollectionDeformerMappings(const UChaosDeformableAssetBase* Asset, int32 ModelIndex, int32 LODIndex, TArray<TPair<TConstArrayView<FVector3f>, TArray<FMeshToMeshVertData>>>& OutMappings) const
{
	const TArray<TSharedRef<const FManagedArrayCollection>>& Collections = Asset->GetCollections(ModelIndex);
	if (!UE::Chaos::Deformable::Private::IsFleshModel(Asset, ModelIndex) && Collections.IsValidIndex(LODIndex))
	{
		UE::Chaos::ClothAsset::FClothEngineTools::GetRenderPatternDeformerMappings(Collections[LODIndex], OutMappings);
	}
}

bool UDeformableSKMClothingAsset::GetModelSourceMesh(const UChaosDeformableAssetBase* Asset, int32 ModelIndex, int32 LODIndex, TConstArrayView<FVector3f>& OutPositions, TArray<uint32>& OutIndices) const
{
	if (!UE::Chaos::Deformable::Private::IsFleshModel(Asset, ModelIndex))
	{
		return Super::GetModelSourceMesh(Asset, ModelIndex, LODIndex, OutPositions, OutIndices);
	}

	// Flesh simulates every tetrahedral vertex, the surface triangles index them directly
	const TArray<TSharedRef<const FManagedArrayCollection>>& Collections = Asset->GetCollections(ModelIndex);
	if (!Collections.IsValidIndex(LODIndex))
	{
		return false;
	}
	const TManagedArray<FVector3f>* const Vertex = Collections[LODIndex]->FindAttribute<FVector3f>("Vertex", FGeometryCollection::VerticesGroup);
	const TManagedArray<FIntVector>* const Triangles = Collections[LODIndex]->FindAttribute<FIntVector>("Indices", FGeometryCollection::FacesGroup);
	if (!Vertex || !Triangles || !Triangles->Num())
	{
		return false;
	}
	OutPositions = Vertex->GetConstArray();
	OutIndices.Reset(Triangles->Num() * 3);
	for (const FIntVector& Triangle : Triangles->GetConstArray())
	{
		OutIndices.Add((uint32)Triangle.X);
		OutIndices.Add((uint32)Triangle.Y);
		OutIndices.Add((uint32)Triangle.Z);
	}
	return true;
}
#endif  // #if WITH_EDITOR
