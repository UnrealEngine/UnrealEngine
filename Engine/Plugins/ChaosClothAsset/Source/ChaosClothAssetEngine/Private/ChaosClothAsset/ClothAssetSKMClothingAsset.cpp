// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/ClothAssetSKMClothingAsset.h"
#include "ChaosClothAsset/ClothAssetBase.h"
#include "ChaosClothAsset/ClothAssetPrivate.h"
#include "ChaosClothAsset/ClothSimulationModel.h"

#include "Engine/SkeletalMesh.h"

#if WITH_EDITOR
#include "Chaos/CollectionPropertyFacade.h"
#include "ChaosClothAsset/ClothEngineTools.h"
#include "ChaosClothAsset/ClothGeometryTools.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Utils/ClothingMeshUtils.h"
#endif  // #if WITH_EDITOR

#include UE_INLINE_GENERATED_CPP_BY_NAME(ClothAssetSKMClothingAsset)

#define LOCTEXT_NAMESPACE "ChaosClothAssetSKMClothingAsset"

UChaosClothAssetSKMClothingAsset::UChaosClothAssetSKMClothingAsset(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

TArray<UClass*> UChaosClothAssetSKMClothingAsset::GetAssetAllowedClasses() const
{
	return { UChaosClothAssetBase::StaticClass() };
}

int32 UChaosClothAssetSKMClothingAsset::GetNumSimulationModels() const
{
	const UChaosClothAssetBase* const Asset = GetAsset();
	return Asset ? Asset->GetNumClothSimulationModels() : 0;
}

FName UChaosClothAssetSKMClothingAsset::GetSimulationModelNameForIndex(int32 ModelIndex) const
{
	const UChaosClothAssetBase* const Asset = GetAsset();
	return Asset ? Asset->GetClothSimulationModelName(ModelIndex) : NAME_None;
}

FGuid UChaosClothAssetSKMClothingAsset::GetSimulationModelGuidForIndex(int32 ModelIndex) const
{
	const UChaosClothAssetBase* const Asset = GetAsset();
	return Asset ? Asset->GetAssetGuid(ModelIndex) : FGuid();
}

bool UChaosClothAssetSKMClothingAsset::ModelHasBindableData(int32 ModelIndex, int32 LODIndex) const
{
	const UChaosClothAssetBase* const Asset = GetAsset();
	if (Asset && ModelIndex >= 0 && ModelIndex < Asset->GetNumClothSimulationModels())
	{
		if (const TSharedPtr<const FChaosClothSimulationModel> ClothSimulationModel = Asset->GetClothSimulationModel(ModelIndex))
		{
			if (LODIndex == INDEX_NONE)
			{
				return ClothSimulationModel->GetNumLods() > 0;
			}
			return
				ClothSimulationModel->IsValidLodIndex(LODIndex) &&
				ClothSimulationModel->GetNumVertices(LODIndex) > 0 &&
				ClothSimulationModel->GetNumTriangles(LODIndex) > 0;
		}
	}
	return false;
}

TArray<FName> UChaosClothAssetSKMClothingAsset::GetModelUsedBoneNames(int32 ModelIndex) const
{
	const UChaosClothAssetBase* const Asset = GetAsset();
	if (Asset)
	{
		if (const TSharedPtr<const FChaosClothSimulationModel> ClothSimulationModel = Asset->GetClothSimulationModel(ModelIndex))
		{
			return ClothSimulationModel->UsedBoneNames;
		}
	}
	return {};
}

const TSharedPtr<const FChaosClothSimulationModel>& UChaosClothAssetSKMClothingAsset::GetTransientSimulationModel() const
{
	return TransientSimulationModel;
}

void UChaosClothAssetSKMClothingAsset::RebuildTransientSimulationModel(const USkeletalMesh& SkeletalMesh)
{
	const UChaosClothAssetBase* const Asset = GetAsset();
	if (const TSharedPtr<const FChaosClothSimulationModel> ClothSimulationModel = Asset ? Asset->GetClothSimulationModel(GetSimulationModelIndex()) : nullptr)
	{
		FChaosDeformableBoneRemapTables BoneRemapTables;
		if (ClothSimulationModel->BuildBoneRemapTables(SkeletalMesh, BoneRemapTables))
		{
			// Always create a new transient simulation model to prevent races with other references
			const TSharedRef<FChaosClothSimulationModel> RemappedModel = MakeShared<FChaosClothSimulationModel>(*ClothSimulationModel);
			RemappedModel->ApplyBoneRemapTables(MoveTemp(BoneRemapTables));
			TransientSimulationModel = RemappedModel;
		}
	}
}

FGuid UChaosClothAssetSKMClothingAsset::GetRenderDataKeyGuid() const
{
	// Rolls whenever the cloth simulation model is rebuilt, so bound meshes re-key on a cloth change
	const UChaosClothAssetBase* const Asset = GetAsset();
	const int32 ClothSimulationModelIndex = GetSimulationModelIndex();
	if (Asset && ClothSimulationModelIndex >= 0 && ClothSimulationModelIndex < Asset->GetNumClothSimulationModels())
	{
		return Asset->GetAssetGuid(ClothSimulationModelIndex);
	}
	return FGuid();
}

#if WITH_EDITOR
USkinnedAsset* UChaosClothAssetSKMClothingAsset::GetSkinnedAssetDependency() const
{
	return const_cast<UChaosClothAssetBase*>(GetAsset());
}

bool UChaosClothAssetSKMClothingAsset::GenerateDeformerMappings(USkeletalMesh& SkeletalMesh, FSkeletalMeshLODModel& SkeletalMeshLODModel, FSkelMeshSection& SkelMeshSection, int32 AssetLodIndex)
{
	using namespace UE::Chaos::ClothAsset;

	const UChaosClothAssetBase* const Asset = GetAsset();
	if (!Asset)
	{
		return false;
	}
	const int32 ClothSimulationModelIndex = GetSimulationModelIndex();
	const TSharedPtr<const FChaosClothSimulationModel> ClothSimulationModel = Asset->GetClothSimulationModel(ClothSimulationModelIndex);
	if (!ClothSimulationModel)
	{
		return false;
	}

	TArray<FSoftSkinVertex> SkelMeshVertices;
	SkeletalMeshLODModel.GetVertices(SkelMeshVertices);
	const int32 SkelMeshVertexOffset = SkelMeshSection.BaseVertexIndex;

	const TArray<TSharedRef<const FManagedArrayCollection>>& Collections = Asset->GetCollections(ClothSimulationModelIndex);
	if (!Collections.IsValidIndex(AssetLodIndex))
	{
		return false;
	}

	// Fallback: the asset's render data resource is absent (e.g. stripped at Build via the Proxy Deformer flag).
	// Walk the cloth collection's render patterns and pack the Proxy Deformer mapping from there.
	const TSharedRef<const FManagedArrayCollection>& Collection = Collections[AssetLodIndex];
	FCollectionClothConstFacade ClothFacade(Collection);
	if (ClothFacade.IsValid(EClothCollectionExtendedSchemas::RenderDeformer))
	{
		for (int32 RenderPatternIndex = 0; RenderPatternIndex < ClothFacade.GetNumRenderPatterns(); ++RenderPatternIndex)
		{
			const FCollectionClothRenderPatternConstFacade RenderPatternFacade = ClothFacade.GetRenderPattern(RenderPatternIndex);
			if (RenderPatternFacade.GetRenderDeformerNumInfluences() > 0 &&
				RenderPatternFacade.GetNumRenderVertices() == SkelMeshSection.GetNumVertices())
			{
				const TConstArrayView<FVector3f> RenderPositions = RenderPatternFacade.GetRenderPosition();

				bool bVertexPositionsMatch = true;
				for (int32 VertexIndex = 0; VertexIndex < RenderPositions.Num(); ++VertexIndex)
				{
					if (UE_SMALL_NUMBER < FVector3f::DistSquared(
						RenderPositions[VertexIndex],
						SkelMeshVertices[SkelMeshVertexOffset + VertexIndex].Position))
					{
						bVertexPositionsMatch = false;
						break;
					}
				}
				if (bVertexPositionsMatch)
				{
					TArray<FMeshToMeshVertData> MeshToMeshVertData;
					if (FClothGeometryTools::BuildRenderDeformerMapping(RenderPatternFacade, MeshToMeshVertData))
					{
						SkelMeshSection.ClothMappingDataLODs.SetNum(1);
						SkelMeshSection.ClothMappingDataLODs[0] = MoveTemp(MeshToMeshVertData);
						return true;
					}
				}
			}
		}
	}

	// Calculate the deformer mappings instead if no matching section or render pattern was found
	const int32 NumIndices = SkelMeshSection.NumTriangles * 3;
	const int32 NumVertices = SkelMeshSection.SoftVertices.Num();
	const uint32 BaseIndex = SkelMeshSection.BaseIndex;
	const uint32 BaseVertexIndex = SkelMeshSection.BaseVertexIndex;

	TArray<FVector3f> RenderPositions;
	TArray<FVector3f> RenderNormals;
	TArray<FVector3f> RenderTangents;
	RenderPositions.Reserve(NumVertices);
	RenderNormals.Reserve(NumVertices);
	RenderTangents.Reserve(NumVertices);
	for (const FSoftSkinVertex& SoftSkinVertex : SkelMeshSection.SoftVertices)
	{
		RenderPositions.Add(SoftSkinVertex.Position);
		RenderNormals.Add(SoftSkinVertex.TangentZ);
		RenderTangents.Add(SoftSkinVertex.TangentX);
	}

	const TConstArrayView<uint32> SectionRenderIndices(SkeletalMeshLODModel.IndexBuffer.GetData() + BaseIndex, NumIndices);
	TArray<uint32> RenderIndices;
	RenderIndices.Reserve(SectionRenderIndices.Num());
	for (const uint32 SectionRenderIndex : SectionRenderIndices)
	{
		RenderIndices.Add(SectionRenderIndex - BaseVertexIndex);
	}

	const ClothingMeshUtils::ClothMeshDesc TargetMesh(RenderPositions, RenderNormals, RenderTangents, RenderIndices);
	const ClothingMeshUtils::ClothMeshDesc SourceMesh(
		ClothSimulationModel->GetPositions(AssetLodIndex),
		ClothSimulationModel->GetIndices(AssetLodIndex));  // Let it calculate the averaged normals as to match the simulation data output

	::Chaos::Softs::FCollectionPropertyConstFacade PropertyFacade(Collection);
	const FPointWeightMap MaxDistances = FClothEngineTools::GetMaxDistanceWeightMap(ClothFacade, PropertyFacade, ClothSimulationModel->GetNumVertices(AssetLodIndex));

	constexpr bool bSmoothTransition = true;
	constexpr bool bUseMultipleInfluences = false;
	constexpr float SkinningKernelRadius = 100.f;
	TArray<FMeshToMeshVertData> MeshToMeshData;
	ClothingMeshUtils::GenerateMeshToMeshVertData(
		MeshToMeshData, TargetMesh, SourceMesh, &MaxDistances,
		bSmoothTransition, bUseMultipleInfluences, SkinningKernelRadius);

	SkelMeshSection.ClothMappingDataLODs.SetNum(1);
	SkelMeshSection.ClothMappingDataLODs[0] = MoveTemp(MeshToMeshData);

	return true;
}

void UChaosClothAssetSKMClothingAsset::GetSimulationMesh(const int32 InMeshLodIndex, TArray<FVector3f>& OutPositions, TArray<uint32>& OutIndices, TArray<float>& OutMaxDistances) const
{
	using namespace UE::Chaos::ClothAsset;

	OutPositions.Reset();
	OutIndices.Reset();
	OutMaxDistances.Reset();

	const UChaosClothAssetBase* const Asset = GetAsset();
	const int32 ClothSimulationModelIndex = GetSimulationModelIndex();
	if (Asset && ClothSimulationModelIndex >= 0 && ClothSimulationModelIndex < Asset->GetNumClothSimulationModels())
	{
		const TSharedPtr<const FChaosClothSimulationModel> ClothSimulationModel = Asset->GetClothSimulationModel(ClothSimulationModelIndex);
		if (ClothSimulationModel && InMeshLodIndex >= 0 && InMeshLodIndex < ClothSimulationModel->GetNumLods())
		{
			OutPositions = ClothSimulationModel->GetPositions(InMeshLodIndex);
			OutIndices = ClothSimulationModel->GetIndices(InMeshLodIndex);

			const TArray<TSharedRef<const FManagedArrayCollection>>& Collections = Asset->GetCollections(ClothSimulationModelIndex);
			if (Collections.IsValidIndex(InMeshLodIndex))
			{
				const TSharedRef<const FManagedArrayCollection>& Collection = Collections[InMeshLodIndex];
				FCollectionClothConstFacade ClothFacade(Collection);
				::Chaos::Softs::FCollectionPropertyConstFacade PropertyFacade(Collection);

				FPointWeightMap MaxDistances = FClothEngineTools::GetMaxDistanceWeightMap(ClothFacade, PropertyFacade, ClothSimulationModel->GetNumVertices(InMeshLodIndex));
				OutMaxDistances = MoveTemp(MaxDistances.Values);
			}
		}
	}
}

TArray<TPair<FText, FText>> UChaosClothAssetSKMClothingAsset::GetStats() const
{
	TArray<TPair<FText, FText>> Stats;
	const UChaosClothAssetBase* const Asset = GetAsset();
	const int32 ClothSimulationModelIndex = GetSimulationModelIndex();
	if (Asset && ClothSimulationModelIndex != INDEX_NONE)
	{
		if (const TSharedPtr<const FChaosClothSimulationModel> ClothSimulationModel = Asset->GetClothSimulationModel(ClothSimulationModelIndex))
		{
			for (int32 LodIndex = 0; LodIndex < ClothSimulationModel->GetNumLods(); ++LodIndex)
			{
				Stats.Emplace(FText::Format(LOCTEXT("LodIndexLabel", "LOD {0}"), FText::AsNumber(LodIndex)), FText{});
				Stats.Emplace(LOCTEXT("VertexCount", "Vertices"), FText::AsNumber(ClothSimulationModel->GetNumVertices(LodIndex)));
				Stats.Emplace(LOCTEXT("TriangleCount", "Triangles"), FText::AsNumber(ClothSimulationModel->GetNumTriangles(LodIndex)));
				const FChaosClothSimulationLodModel& ClothSimulationLodModel = ClothSimulationModel->DeformableSimulationLodModels[LodIndex];
				Stats.Emplace(LOCTEXT("WeightMapCount", "Weight Maps"), FText::AsNumber(ClothSimulationLodModel.WeightMaps.Num()));
				Stats.Emplace(LOCTEXT("MaxBoneWeights", "Bone Weights"), FText::AsNumber(ClothSimulationLodModel.CalcMaxBoneInfluences()));
			}
		}
	}
	return Stats;
}
#endif  // #if WITH_EDITOR

#undef LOCTEXT_NAMESPACE
