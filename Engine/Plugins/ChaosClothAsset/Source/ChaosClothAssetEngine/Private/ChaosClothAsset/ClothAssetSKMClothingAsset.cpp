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

TArray<FString> UChaosClothAssetSKMClothingAsset::GetClothSimulationModelIds() const
{
	// Lists the first asset model's ids only; the base's GetSimulationModelIds spans every asset model
	TArray<FString> SimulationModelIds;
	const UChaosClothAssetBase* const Asset = GetAssetModelAsset(0);
	const int32 NumSimulationModels = GetNumSimulationModels(Asset);
	for (int32 ModelIndex = 0; ModelIndex < NumSimulationModels; ++ModelIndex)
	{
		if (ModelHasBindableData(Asset, ModelIndex, INDEX_NONE))
		{
			SimulationModelIds.Add(FString::Format(TEXT("{0}-{1}"),
				{ GetSimulationModelNameForIndex(Asset, ModelIndex).ToString(), GetSimulationModelGuidForIndex(Asset, ModelIndex).ToString() }));
		}
	}
	return SimulationModelIds;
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

int32 UChaosClothAssetSKMClothingAsset::GetNumSimulationModels(const UChaosDeformableAssetBase* InAsset) const
{
	const UChaosClothAssetBase* const Asset = Cast<const UChaosClothAssetBase>(InAsset);
	return Asset ? Asset->GetNumClothSimulationModels() : 0;
}

FName UChaosClothAssetSKMClothingAsset::GetSimulationModelNameForIndex(const UChaosDeformableAssetBase* InAsset, int32 ModelIndex) const
{
	const UChaosClothAssetBase* const Asset = Cast<const UChaosClothAssetBase>(InAsset);
	return Asset ? Asset->GetClothSimulationModelName(ModelIndex) : NAME_None;
}

FGuid UChaosClothAssetSKMClothingAsset::GetSimulationModelGuidForIndex(const UChaosDeformableAssetBase* InAsset, int32 ModelIndex) const
{
	const UChaosClothAssetBase* const Asset = Cast<const UChaosClothAssetBase>(InAsset);
	return Asset ? Asset->GetAssetGuid(ModelIndex) : FGuid();
}

bool UChaosClothAssetSKMClothingAsset::ModelHasBindableData(const UChaosDeformableAssetBase* InAsset, int32 ModelIndex, int32 LODIndex) const
{
	const UChaosClothAssetBase* const Asset = Cast<const UChaosClothAssetBase>(InAsset);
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

TArray<FName> UChaosClothAssetSKMClothingAsset::GetModelUsedBoneNames(const UChaosDeformableAssetBase* InAsset, int32 ModelIndex) const
{
	const UChaosClothAssetBase* const Asset = Cast<const UChaosClothAssetBase>(InAsset);
	if (Asset)
	{
		if (const TSharedPtr<const FChaosClothSimulationModel> ClothSimulationModel = Asset->GetClothSimulationModel(ModelIndex))
		{
			return ClothSimulationModel->UsedBoneNames;
		}
	}
	return {};
}

bool UChaosClothAssetSKMClothingAsset::UsesAsset(const UChaosClothAssetBase* InAsset) const
{
	for (int32 AssetModelIndex = 0; AssetModelIndex < GetNumAssetModels(); ++AssetModelIndex)
	{
		if (GetAssetModelAsset(AssetModelIndex) == InAsset)
		{
			return true;
		}
	}
	return false;
}

TSharedPtr<const FChaosClothSimulationModel> UChaosClothAssetSKMClothingAsset::GetAssetModelTransientSimulationModel(int32 AssetModelIndex) const
{
	return TransientSimulationModels.IsValidIndex(AssetModelIndex) ? TransientSimulationModels[AssetModelIndex] : nullptr;
}

void UChaosClothAssetSKMClothingAsset::RebuildTransientSimulationModel(const USkeletalMesh& SkeletalMesh, int32 AssetModelIndex)
{
	if (TransientSimulationModels.Num() != GetNumAssetModels())
	{
		TransientSimulationModels.SetNum(GetNumAssetModels());
	}
	if (!TransientSimulationModels.IsValidIndex(AssetModelIndex))
	{
		return;
	}

	const UChaosClothAssetBase* const Asset = GetAssetModelAsset(AssetModelIndex);
	if (const TSharedPtr<const FChaosClothSimulationModel> ClothSimulationModel = Asset ? Asset->GetClothSimulationModel(GetSimulationModelIndex(AssetModelIndex)) : nullptr)
	{
		FChaosDeformableBoneRemapTables BoneRemapTables;
		if (ClothSimulationModel->BuildBoneRemapTables(SkeletalMesh, BoneRemapTables))
		{
			// Always create a new transient simulation model to prevent races with other references
			const TSharedRef<FChaosClothSimulationModel> RemappedModel = MakeShared<FChaosClothSimulationModel>(*ClothSimulationModel);
			RemappedModel->ApplyBoneRemapTables(MoveTemp(BoneRemapTables));
			TransientSimulationModels[AssetModelIndex] = RemappedModel;
		}
	}
}

FGuid UChaosClothAssetSKMClothingAsset::GetRenderDataKeyGuid() const
{
	// Rolls whenever a bound cloth simulation model is rebuilt, folding every asset model so a change to any bound cloth re-keys the render data
	auto AssetModelGuid = [this](int32 AssetModelIndex) -> FGuid
		{
			const UChaosClothAssetBase* const Asset = GetAssetModelAsset(AssetModelIndex);
			const int32 ClothSimulationModelIndex = GetSimulationModelIndex(AssetModelIndex);
			return (Asset && ClothSimulationModelIndex >= 0 && ClothSimulationModelIndex < Asset->GetNumClothSimulationModels()) ?
				Asset->GetAssetGuid(ClothSimulationModelIndex) : FGuid();
		};

	const int32 NumAssetModels = GetNumAssetModels();
	if (NumAssetModels <= 1)
	{
		return NumAssetModels == 1 ? AssetModelGuid(0) : FGuid();  // A single asset model keeps the raw guid, so existing content does not re-key
	}

	FGuid CombinedGuid;
	for (int32 AssetModelIndex = 0; AssetModelIndex < NumAssetModels; ++AssetModelIndex)
	{
		CombinedGuid = FGuid::CombineValid(CombinedGuid, AssetModelGuid(AssetModelIndex));  // Skips invalid entries and stays invalid when none contribute
	}
	return CombinedGuid;
}

#if WITH_EDITOR
USkinnedAsset* UChaosClothAssetSKMClothingAsset::GetSkinnedAssetDependency() const
{
	// Legacy singular dependency call; the plural gather covers every asset model
	return const_cast<UChaosClothAssetBase*>(GetAssetModelAsset(0));
}

void UChaosClothAssetSKMClothingAsset::GetSkinnedAssetDependencies(TArray<USkinnedAsset*>& OutDependencies) const
{
	for (int32 AssetModelIndex = 0; AssetModelIndex < GetNumAssetModels(); ++AssetModelIndex)
	{
		if (USkinnedAsset* const Dependency = const_cast<UChaosClothAssetBase*>(GetAssetModelAsset(AssetModelIndex)))
		{
			OutDependencies.AddUnique(Dependency);
		}
	}
}

bool UChaosClothAssetSKMClothingAsset::GenerateDeformerMappings(USkeletalMesh& SkeletalMesh, FSkeletalMeshLODModel& SkeletalMeshLODModel, FSkelMeshSection& SkelMeshSection, int32 AssetLodIndex)
{
	using namespace UE::Chaos::ClothAsset;

	TArray<FSoftSkinVertex> SkelMeshVertices;
	SkeletalMeshLODModel.GetVertices(SkelMeshVertices);
	const int32 SkelMeshVertexOffset = SkelMeshSection.BaseVertexIndex;

	// A single asset model with stripped render data can still copy its Proxy Deformer mapping from the cloth collection's render patterns
	if (GetNumAssetModels() == 1)
	{
		const UChaosClothAssetBase* const Asset = GetAssetModelAsset(0);
		const int32 ClothSimulationModelIndex = GetSimulationModelIndex(0);
		if (Asset && ClothSimulationModelIndex >= 0 && ClothSimulationModelIndex < Asset->GetNumClothSimulationModels())
		{
			const TArray<TSharedRef<const FManagedArrayCollection>>& Collections = Asset->GetCollections(ClothSimulationModelIndex);
			if (Collections.IsValidIndex(AssetLodIndex))
			{
				FCollectionClothConstFacade ClothFacade(Collections[AssetLodIndex]);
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
			}
		}
	}

	// Warn that authored Proxy Deformer mappings are ignored when several asset models recompose the section
	if (GetNumAssetModels() > 1)
	{
		for (int32 AssetModelIndex = 0; AssetModelIndex < GetNumAssetModels(); ++AssetModelIndex)
		{
			const UChaosClothAssetBase* const Asset = GetAssetModelAsset(AssetModelIndex);
			const int32 ClothSimulationModelIndex = GetSimulationModelIndex(AssetModelIndex);
			if (!Asset || ClothSimulationModelIndex < 0 || ClothSimulationModelIndex >= Asset->GetNumClothSimulationModels())
			{
				continue;
			}
			const TArray<TSharedRef<const FManagedArrayCollection>>& Collections = Asset->GetCollections(ClothSimulationModelIndex);
			if (Collections.IsValidIndex(AssetLodIndex) &&
				FCollectionClothConstFacade(Collections[AssetLodIndex]).IsValid(EClothCollectionExtendedSchemas::RenderDeformer))
			{
				const FText Text = FText::Format(
					LOCTEXT("MultiAssetModelIgnoresProxyDeformer",
						"Clothing Data [{0}]: Asset [{1}] has authored Proxy Deformer settings, but a Clothing Data with several asset models recomputes its mapping and ignores them."),
					FText::FromString(GetName()),
					FText::FromName(Asset->GetFName()));
				WarningNotification(Text);
				break;  // One notification covers the bind
			}
		}
	}

	// Build the concatenated source simulation mesh over every bound asset model, in the same order the runtime recomposes them
	TArray<FVector3f> SourcePositions;
	TArray<uint32> SourceIndices;
	TArray<float> SourceMaxDistances;
	GetSimulationMesh(AssetLodIndex, SourcePositions, SourceIndices, SourceMaxDistances);
	if (!SourcePositions.Num())
	{
		return false;  // No data, or GetSimulationMesh dropped an over-limit concatenation; the section stays skinned
	}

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
		SourcePositions,
		SourceIndices);  // Let it calculate the averaged normals as to match the simulation data output

	const FPointWeightMap MaxDistances(SourceMaxDistances);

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

	// Concatenate every bound asset model's simulation mesh in bind order. This must stay the order the runtime recomposes the group's data in.
	for (int32 AssetModelIndex = 0; AssetModelIndex < GetNumAssetModels(); ++AssetModelIndex)
	{
		const UChaosClothAssetBase* const Asset = GetAssetModelAsset(AssetModelIndex);
		const int32 ClothSimulationModelIndex = GetSimulationModelIndex(AssetModelIndex);
		if (!Asset || ClothSimulationModelIndex < 0 || ClothSimulationModelIndex >= Asset->GetNumClothSimulationModels())
		{
			continue;
		}
		const TSharedPtr<const FChaosClothSimulationModel> ClothSimulationModel = Asset->GetClothSimulationModel(ClothSimulationModelIndex);
		if (!ClothSimulationModel || InMeshLodIndex < 0 || InMeshLodIndex >= ClothSimulationModel->GetNumLods())
		{
			continue;
		}

		// Match the bind-time inclusion rule: a model contributes only with both vertices and triangles at this LOD
		const int32 NumModelVertices = ClothSimulationModel->GetNumVertices(InMeshLodIndex);
		if (NumModelVertices <= 0 || ClothSimulationModel->GetNumTriangles(InMeshLodIndex) <= 0)
		{
			continue;
		}

		const uint32 VertexOffset = (uint32)OutPositions.Num();
		OutPositions.Append(ClothSimulationModel->GetPositions(InMeshLodIndex));

		const TConstArrayView<uint32> ModelIndices = ClothSimulationModel->GetIndices(InMeshLodIndex);
		OutIndices.Reserve(OutIndices.Num() + ModelIndices.Num());
		for (const uint32 Index : ModelIndices)
		{
			OutIndices.Add(Index + VertexOffset);
		}

		const TArray<TSharedRef<const FManagedArrayCollection>>& Collections = Asset->GetCollections(ClothSimulationModelIndex);
		if (Collections.IsValidIndex(InMeshLodIndex))
		{
			const TSharedRef<const FManagedArrayCollection>& Collection = Collections[InMeshLodIndex];
			FCollectionClothConstFacade ClothFacade(Collection);
			::Chaos::Softs::FCollectionPropertyConstFacade PropertyFacade(Collection);

			FPointWeightMap MaxDistances = FClothEngineTools::GetMaxDistanceWeightMap(ClothFacade, PropertyFacade, NumModelVertices);
			OutMaxDistances.Append(MaxDistances.Values);
		}
		else
		{
			// Keep the max distance map aligned with the concatenated positions when no collection is present
			for (int32 VertexIndex = 0; VertexIndex < NumModelVertices; ++VertexIndex)
			{
				OutMaxDistances.Add(TNumericLimits<float>::Max());
			}
		}
	}

	// FMeshToMeshVertData::SourceMeshVertIndices stores source vertices as uint16, so the concatenation must stay under that limit.
	// Cap here rather than at the caller so every consumer is guarded, including the ray-tracing LOD-bias mapping generator.
	constexpr int32 MaxSourceVertexCount = 0xFFFF;
	if (OutPositions.Num() > MaxSourceVertexCount)
	{
		const FText Text = FText::Format(
			LOCTEXT("ConcatenatedSimMeshTooLarge",
				"Clothing Data [{0}]: the combined simulation meshes have {1} vertices at LOD{2}, over the {3} limit, so the section will stay skinned."),
			FText::FromString(GetName()),
			OutPositions.Num(),
			InMeshLodIndex,
			MaxSourceVertexCount);
		WarningNotification(Text);
		OutPositions.Reset();
		OutIndices.Reset();
		OutMaxDistances.Reset();
	}
}

TArray<TPair<FText, FText>> UChaosClothAssetSKMClothingAsset::GetStats() const
{
	TArray<TPair<FText, FText>> Stats;
	for (int32 AssetModelIndex = 0; AssetModelIndex < GetNumAssetModels(); ++AssetModelIndex)
	{
		const UChaosClothAssetBase* const Asset = GetAssetModelAsset(AssetModelIndex);
		const int32 ClothSimulationModelIndex = GetSimulationModelIndex(AssetModelIndex);
		if (!Asset || ClothSimulationModelIndex == INDEX_NONE)
		{
			continue;
		}
		if (const TSharedPtr<const FChaosClothSimulationModel> ClothSimulationModel = Asset->GetClothSimulationModel(ClothSimulationModelIndex))
		{
			if (GetNumAssetModels() > 1)
			{
				Stats.Emplace(FText::Format(LOCTEXT("AssetModelLabel", "Asset Model {0}: {1}"), FText::AsNumber(AssetModelIndex), FText::FromName(Asset->GetFName())), FText{});
			}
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
