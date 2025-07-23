// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/ClothAssetSKMClothingAsset.h"
#include "ChaosClothAsset/ClothAssetBase.h"
#include "ChaosClothAsset/ClothAssetPrivate.h"

#if WITH_EDITOR
#include "Chaos/CollectionPropertyFacade.h"
#include "ChaosClothAsset/ClothEngineTools.h"
#include "ChaosClothAsset/ClothSimulationModel.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "Engine/SkeletalMesh.h"
#include "Utils/ClothingMeshUtils.h"
#include "Rendering/SkeletalMeshModel.h"
#endif  // #if WITH_EDITOR

#include UE_INLINE_GENERATED_CPP_BY_NAME(ClothAssetSKMClothingAsset)

#define LOCTEXT_NAMESPACE "ChaosClothAssetSKMClothingAsset"

UChaosClothAssetSKMClothingAsset::UChaosClothAssetSKMClothingAsset(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

void UChaosClothAssetSKMClothingAsset::SetAsset(const UChaosClothAssetBase* InAsset)
{
	if (Asset != InAsset)
	{
		Asset = InAsset;
		OnAssetChanged();
	}
}

#if WITH_EDITOR
void UChaosClothAssetSKMClothingAsset::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UChaosClothAssetSKMClothingAsset, Asset))
	{
		OnAssetChanged();
	}
}

bool UChaosClothAssetSKMClothingAsset::BindToSkeletalMesh(USkeletalMesh* SkeletalMesh, const int32 MeshLodIndex, const int32 SectionIndex, const int32 AssetLodIndex)
{
	using namespace UE::Chaos::ClothAsset;

	if (!ensure(SkeletalMesh) ||
		!ensure(SkeletalMesh == GetOuter()) ||
		!ensure(SkeletalMesh->GetImportedModel()) ||
		!ensure(SkeletalMesh->GetImportedModel()->LODModels.IsValidIndex(MeshLodIndex)) ||
		!ensure(SkeletalMesh->GetImportedModel()->LODModels[MeshLodIndex].Sections.IsValidIndex(SectionIndex)))
	{
		return false;
	}
	if (!Asset)
	{
		const FText Text = FText::Format(
			LOCTEXT("NoValidClothSimulationModel", "Failed to bind Clothing Data [{0}], because no Asset has been set."),
			FText::FromString(GetName()));
		WarningNotification(Text);
		return false;
	}
	const int32 ClothSimulationModelIndex = GetClothSimulationModelIndex();
	if (ClothSimulationModelIndex == INDEX_NONE)
	{
		const FText Text = FText::Format(
			LOCTEXT("NoValidClothSimulationModel", "Failed to bind Clothing Data [{0}], because [{1}] is not an existing Cloth Simulation Model of Asset [{2}]."),
			FText::FromString(GetName()),
			FText::FromName(ClothSimulationModelName),
			FText::FromName(Asset->GetFName()));
		WarningNotification(Text);
		return false;
	}
	const TSharedPtr<const FChaosClothSimulationModel> ClothSimulationModel = Asset->GetClothSimulationModel(ClothSimulationModelIndex);
	if (!ClothSimulationModel ||
		!ClothSimulationModel->GetNumVertices(AssetLodIndex) ||
		!ClothSimulationModel->GetNumTriangles(AssetLodIndex))
	{
		const FText Text = FText::Format(
			LOCTEXT("NoValidClothSimulationModel", "Failed to bind Clothing Data [{0}], because [{1}] is an empty Cloth Simulation Model of Asset [{2}]."),
			FText::FromString(GetName()),
			FText::FromName(ClothSimulationModelName),
			FText::FromName(Asset->GetFName()));
		WarningNotification(Text);
		return false;
	}
	if (!ClothSimulationModel->IsValidLodIndex(AssetLodIndex))
	{
		const FText Text = FText::Format(
			LOCTEXT("NoValidClothSimulationModel", "Failed to bind Clothing Data [{0}], because Cloth Simulation Model [{1}] has no LOD{2} in Asset [{3}]."),
			FText::FromString(GetName()),
			FText::FromName(ClothSimulationModelName),
			AssetLodIndex,
			FText::FromName(Asset->GetFName()));
		WarningNotification(Text);
		return false;
	}

	FSkeletalMeshLODModel& SkeletalMeshLODModel = SkeletalMesh->GetImportedModel()->LODModels[MeshLodIndex];
	FSkelMeshSection& SkelMeshSection = SkeletalMeshLODModel.Sections[SectionIndex];

	// Set the Clothing Data
	SkelMeshSection.CorrespondClothAssetIndex = ClothSimulationModelIndex;
	SkelMeshSection.ClothingData.AssetGuid = AssetGuid;
	SkelMeshSection.ClothingData.AssetLodIndex = AssetLodIndex;

	// Calculate the deformer mappings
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

	const TSharedRef<const FManagedArrayCollection>& Collection = Asset->GetCollections(ClothSimulationModelIndex)[AssetLodIndex];
	FCollectionClothConstFacade ClothFacade(Collection);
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
#endif  // #if WITH_EDITOR

TArray<FName> UChaosClothAssetSKMClothingAsset::GetClothSimulationModelNames() const
{
	TArray<FName> SimulationModels;
	if (Asset)
	{
		const int32 NumSimulationModels = Asset->GetNumClothSimulationModels();
		SimulationModels.Reserve(NumSimulationModels);
		for (int32 Index = 0; Index < NumSimulationModels; ++Index)
		{
			SimulationModels.Add(Asset->GetClothSimulationModelName(Index));
		}
	}
	return SimulationModels;
}

void UChaosClothAssetSKMClothingAsset::OnAssetChanged()
{
	ClothSimulationModelName = Asset && Asset->GetNumClothSimulationModels() ? Asset->GetClothSimulationModelName(0) : NAME_None;
}

#undef LOCTEXT_NAMESPACE
