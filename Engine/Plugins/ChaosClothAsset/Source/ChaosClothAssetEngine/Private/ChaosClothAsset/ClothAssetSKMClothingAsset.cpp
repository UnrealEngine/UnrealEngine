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
#include "Engine/SkinnedAssetAsyncCompileUtils.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Utils/ClothingMeshUtils.h"
#endif  // #if WITH_EDITOR

#include UE_INLINE_GENERATED_CPP_BY_NAME(ClothAssetSKMClothingAsset)

#define LOCTEXT_NAMESPACE "ChaosClothAssetSKMClothingAsset"

#if WITH_EDITOR
// One asset model with bindable simulation data at a LOD, and its slot in the concatenated simulation mesh
struct UChaosClothAssetSKMClothingAsset::FBindableAssetModel
{
	const UChaosClothAssetBase* Asset = nullptr;
	int32 ClothSimulationModelIndex = INDEX_NONE;
	TSharedPtr<const FChaosClothSimulationModel> ClothSimulationModel;
	int32 NumVertices = 0;  // Simulation vertices this model contributes at the LOD
	int32 VertexOffset = 0;  // Start of this model's vertices in the concatenated simulation mesh

	// Vertex count of the concatenated simulation mesh the gathered asset models form
	static int32 GetNumConcatenatedVertices(TConstArrayView<FBindableAssetModel> BindableAssetModels)
	{
		return BindableAssetModels.Num() ? BindableAssetModels.Last().VertexOffset + BindableAssetModels.Last().NumVertices : 0;
	}
};

namespace UE::Chaos::ClothAsset::Private
{
	constexpr uint16 FullySkinnedBlend = TNumericLimits<uint16>::Max();  // Blend word of a render vertex the cloth leaves skinned
	constexpr int32 MaxSourceVertexCount = 0xFFFF;  // FMeshToMeshVertData::SourceMeshVertIndices stores source vertices as uint16

	// Record of a render vertex the cloth leaves skinned
	static const FMeshToMeshVertData FullySkinnedVertData =
		{ FVector4f::Zero(), FVector4f::Zero(), FVector4f::Zero(), { 0, 0, 0, FullySkinnedBlend } };

	// A cloth deformer mapping over the bound section's vertices, with the sim indices rebased into the concatenated simulation mesh on read
	struct FSectionDeformerMapping
	{
		int32 AssetModelIndex = INDEX_NONE;  // Bind order index of the owning asset model, for conflict counting. INDEX_NONE means no model set yet
		int32 NumInfluences = 0;  // Records per section vertex, zero until a mapping is set
		int32 VertexOffset = 0;  // Start of the owning model's vertices in the concatenated simulation mesh
		TConstArrayView<FVector3f> SimPositions;  // The owning model's simulation positions at the bound LOD
		TArray<FMeshToMeshVertData> ClothVertData;  // Section vertex major, NumInfluences records per vertex

		uint16 GetBlend(int32 SectionVertexIndex, int32 Influence) const
		{
			return ClothVertData[SectionVertexIndex * NumInfluences + Influence].SourceMeshVertIndices[3];
		}

		// Rebase a record's sim indices into the concatenated simulation mesh
		void Rebase(FMeshToMeshVertData& VertData) const
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				VertData.SourceMeshVertIndices[Corner] = (uint16)(VertData.SourceMeshVertIndices[Corner] + VertexOffset);
			}
		}

		FMeshToMeshVertData GetVertData(int32 SectionVertexIndex, int32 Influence) const
		{
			FMeshToMeshVertData VertData = ClothVertData[SectionVertexIndex * NumInfluences + Influence];
			Rebase(VertData);
			return VertData;
		}

		// Whether a record contributes to its render vertex, since a zero weight slot of a multi influence record may have no triangle
		bool IsWeighted(const FMeshToMeshVertData& VertData) const
		{
			return NumInfluences == 1 || VertData.Weight > 0.f;
		}

		// Whether a record deforms its render vertex
		bool IsDeforming(const FMeshToMeshVertData& VertData) const
		{
			return VertData.SourceMeshVertIndices[3] < FullySkinnedBlend && IsWeighted(VertData);
		}

		// Whether a weighted record of the section vertex lies over its simulation triangle, skinned or not.
		// A fully skinned fill record has zero barycentrics and covers nothing.
		bool IsCovering(int32 SectionVertexIndex) const
		{
			constexpr float BarycentricTolerance = 0.3f;  // Slack past a triangle edge as a fraction of the triangle height, so a vertex just outside a border or crease still counts
			for (int32 Influence = 0; Influence < NumInfluences; ++Influence)
			{
				const FMeshToMeshVertData& VertData = ClothVertData[SectionVertexIndex * NumInfluences + Influence];
				const FVector4f& BarycentricCoords = VertData.PositionBaryCoordsAndDist;
				if (IsWeighted(VertData) &&
					!FMath::IsNearlyZero(BarycentricCoords.X + BarycentricCoords.Y + BarycentricCoords.Z) &&
					FMath::Min3(BarycentricCoords.X, BarycentricCoords.Y, BarycentricCoords.Z) >= -BarycentricTolerance)
				{
					return true;
				}
			}
			return false;
		}

		// Whether every deforming record indexes the owning model's simulation vertices, since a stale mapping must not read another model's particles
		bool HasValidSimIndices(int32 NumModelVertices) const
		{
			for (const FMeshToMeshVertData& VertData : ClothVertData)
			{
				if (IsDeforming(VertData) &&
					FMath::Max3(VertData.SourceMeshVertIndices[0], VertData.SourceMeshVertIndices[1], VertData.SourceMeshVertIndices[2]) >= NumModelVertices)
				{
					return false;
				}
			}
			return true;
		}

		// Squared distance from a section vertex to the nearest simulation triangle of its deforming records
		double GetDistSquared(int32 SectionVertexIndex, const FVector3f& SectionPosition) const
		{
			const FVector Position(SectionPosition);
			double MinDistSquared = TNumericLimits<double>::Max();
			for (int32 Influence = 0; Influence < NumInfluences; ++Influence)
			{
				const FMeshToMeshVertData& VertData = ClothVertData[SectionVertexIndex * NumInfluences + Influence];
				if (IsDeforming(VertData))
				{
					const FVector PointOnTriangle = FMath::ClosestPointOnTriangleToPoint(
						Position,
						(FVector)SimPositions[VertData.SourceMeshVertIndices[0]],
						(FVector)SimPositions[VertData.SourceMeshVertIndices[1]],
						(FVector)SimPositions[VertData.SourceMeshVertIndices[2]]);
					MinDistSquared = FMath::Min(MinDistSquared, FVector::DistSquared(Position, PointOnTriangle));
				}
			}
			return MinDistSquared;
		}

		// Every record rebased into the concatenated simulation mesh
		TArray<FMeshToMeshVertData> ToSectionVertData() const
		{
			TArray<FMeshToMeshVertData> VertData = ClothVertData;
			for (FMeshToMeshVertData& Record : VertData)
			{
				Rebase(Record);
			}
			return VertData;
		}
	};

	// The model's max distance map at the given LOD, or an all dynamic map when the collection is absent
	static FPointWeightMap GetModelMaxDistances(const UChaosClothAssetBase& Asset, int32 ClothSimulationModelIndex, int32 LODIndex, int32 NumModelVertices)
	{
		const TArray<TSharedRef<const FManagedArrayCollection>>& Collections = Asset.GetCollections(ClothSimulationModelIndex);
		if (Collections.IsValidIndex(LODIndex))
		{
			const FCollectionClothConstFacade ClothFacade(Collections[LODIndex]);
			const ::Chaos::Softs::FCollectionPropertyConstFacade PropertyFacade(Collections[LODIndex]);
			return FClothEngineTools::GetMaxDistanceWeightMap(ClothFacade, PropertyFacade, NumModelVertices);
		}
		return FPointWeightMap(NumModelVertices, TNumericLimits<float>::Max());  // One entry per model vertex, every vertex free to move
	}

	// Whether the cloth render vertices are the section's vertices in the same order, so the cloth's records already follow the section vertices
	static bool IsAlignedToSection(TConstArrayView<FVector3f> SectionPositions, TConstArrayView<FVector3f> ClothPositions)
	{
		bool bIsAligned = ClothPositions.Num() == SectionPositions.Num();
		for (int32 VertexIndex = 0; bIsAligned && VertexIndex < SectionPositions.Num(); ++VertexIndex)
		{
			bIsAligned = FVector3f::DistSquared(SectionPositions[VertexIndex], ClothPositions[VertexIndex]) <= UE_SMALL_NUMBER;
		}
		return bIsAligned;
	}

	// Select one deforming candidate per render vertex, by order of preference: 1) lowest average skinning blend, 2) covering the vertex, 3) nearest simulation triangle.
	// A vertex that no candidate deforms stays skinned.
	static TArray<FMeshToMeshVertData> ComposeDeformerMappings(TConstArrayView<FSectionDeformerMapping> Candidates, TConstArrayView<FVector3f> SectionPositions, int32& OutNumConflicts)
	{
		int32 NumInfluences = 0;
		for (const FSectionDeformerMapping& Candidate : Candidates)
		{
			NumInfluences = FMath::Max(NumInfluences, Candidate.NumInfluences);
		}

		const int32 NumSectionVertices = SectionPositions.Num();
		TArray<FMeshToMeshVertData> VertData;
		VertData.Init(FullySkinnedVertData, NumSectionVertices * NumInfluences);
		OutNumConflicts = 0;

		struct FRankedDeformer
		{
			const FSectionDeformerMapping* Mapping = nullptr;
			int32 Deformation = 0;  // Sum of the deforming influences' (FullySkinnedBlend - blend), compared as a stride average
			bool bIsCovering = false;
			double DistSquared = -1.;  // Negative until a tie measures it
		};
		// Cross multiplication compares the average blends of different strides.
		// Strict tests keep a full tie on the first candidate.
		auto RankDeformer = [SectionPositions](FRankedDeformer& Best, const FSectionDeformerMapping& Candidate, int32 Deformation, int32 VertexIndex)
			{
				bool bIsBetter = true;
				const bool bIsCovering = Candidate.IsCovering(VertexIndex);
				double DistSquared = -1.;
				if (const FSectionDeformerMapping* const BestMapping = Best.Mapping)
				{
					const int32 DeformationDifference = Deformation * BestMapping->NumInfluences - Best.Deformation * Candidate.NumInfluences;
					const bool bIsCoverageTie = !DeformationDifference && bIsCovering == Best.bIsCovering;
					if (bIsCoverageTie)
					{
						if (Best.DistSquared < 0.)
						{
							Best.DistSquared = BestMapping->GetDistSquared(VertexIndex, SectionPositions[VertexIndex]);
						}
						DistSquared = Candidate.GetDistSquared(VertexIndex, SectionPositions[VertexIndex]);
					}
					bIsBetter = DeformationDifference > 0 ||
						(!DeformationDifference && bIsCovering && !Best.bIsCovering) ||
						(bIsCoverageTie && DistSquared < Best.DistSquared);
				}
				if (bIsBetter)
				{
					Best = { &Candidate, Deformation, bIsCovering, DistSquared };
				}
			};

		TArray<int32, TInlineAllocator<8>> ClaimingAssetModels;
		for (int32 VertexIndex = 0; VertexIndex < NumSectionVertices; ++VertexIndex)
		{
			FRankedDeformer Selected;
			ClaimingAssetModels.Reset();
			for (const FSectionDeformerMapping& Candidate : Candidates)
			{
				int32 Deformation = 0;
				for (int32 Influence = 0; Influence < Candidate.NumInfluences; ++Influence)
				{
					const uint16 Blend = Candidate.GetBlend(VertexIndex, Influence);
					if (Blend < FullySkinnedBlend)
					{
						Deformation += FullySkinnedBlend - Blend;
					}
				}
				if (Deformation > 0)
				{
					ClaimingAssetModels.AddUnique(Candidate.AssetModelIndex);
					RankDeformer(Selected, Candidate, Deformation, VertexIndex);
				}
			}
			if (ClaimingAssetModels.Num() > 1)
			{
				++OutNumConflicts;
			}
			if (const FSectionDeformerMapping* const Winner = Selected.Mapping)  // An empty selection leaves the vertex on its fully skinned initial records
			{
				FMeshToMeshVertData* const OutVertData = VertData.GetData() + VertexIndex * NumInfluences;
				for (int32 Influence = 0; Influence < Winner->NumInfluences; ++Influence)
				{
					OutVertData[Influence] = Winner->GetVertData(VertexIndex, Influence);
				}
				if (NumInfluences > Winner->NumInfluences)
				{
					// The shader ignores the weight at stride one, so a promoted single record takes the full weight
					if (Winner->NumInfluences == 1)
					{
						OutVertData[0].Weight = 1.f;
					}
					// Pad the stride at zero weight with the winner's average blend, since the shader averages the blend over the whole stride.
					// The template is the first weighted slot, since a zero weight slot may have no triangle.
					int32 TemplateInfluence = 0;
					while (TemplateInfluence + 1 < Winner->NumInfluences && OutVertData[TemplateInfluence].Weight <= 0.f)
					{
						++TemplateInfluence;
					}
					FMeshToMeshVertData PadVertData = OutVertData[TemplateInfluence];
					PadVertData.Weight = 0.f;
					PadVertData.SourceMeshVertIndices[3] = (uint16)(FullySkinnedBlend - Selected.Deformation / Winner->NumInfluences);
					for (int32 Influence = Winner->NumInfluences; Influence < NumInfluences; ++Influence)
					{
						OutVertData[Influence] = PadVertData;
					}
				}
			}
		}
		return VertData;
	}
}  // End namespace UE::Chaos::ClothAsset::Private
#endif  // #if WITH_EDITOR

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
	const int32 ClothSimulationModelIndex = GetSimulationModelIndex(AssetModelIndex);
	const bool bIsValidModel = Asset && ClothSimulationModelIndex >= 0 && ClothSimulationModelIndex < Asset->GetNumClothSimulationModels();
	if (const TSharedPtr<const FChaosClothSimulationModel> ClothSimulationModel = bIsValidModel ? Asset->GetClothSimulationModel(ClothSimulationModelIndex) : nullptr)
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

TArray<UChaosClothAssetSKMClothingAsset::FBindableAssetModel> UChaosClothAssetSKMClothingAsset::GatherBindableAssetModels(int32 LODIndex) const
{
	TArray<FBindableAssetModel> BindableAssetModels;
	int32 NumConcatenatedVertices = 0;
	for (int32 AssetModelIndex = 0; AssetModelIndex < GetNumAssetModels(); ++AssetModelIndex)
	{
		const UChaosClothAssetBase* const Asset = GetAssetModelAsset(AssetModelIndex);
		const int32 ClothSimulationModelIndex = GetSimulationModelIndex(AssetModelIndex);

		// A model contributes only with both vertices and triangles at this LOD, the same rule as the runtime recomposition
		if (ModelHasBindableData(Asset, ClothSimulationModelIndex, LODIndex))
		{
			FBindableAssetModel& BindableAssetModel = BindableAssetModels.AddDefaulted_GetRef();
			BindableAssetModel.Asset = Asset;
			BindableAssetModel.ClothSimulationModelIndex = ClothSimulationModelIndex;
			BindableAssetModel.ClothSimulationModel = Asset->GetClothSimulationModel(ClothSimulationModelIndex);
			BindableAssetModel.NumVertices = BindableAssetModel.ClothSimulationModel->GetNumVertices(LODIndex);
			BindableAssetModel.VertexOffset = NumConcatenatedVertices;
			NumConcatenatedVertices += BindableAssetModel.NumVertices;
		}
	}
	return BindableAssetModels;
}

bool UChaosClothAssetSKMClothingAsset::BindToSkeletalMesh(USkeletalMesh* SkeletalMesh, const int32 MeshLodIndex, const int32 SectionIndex, const int32 AssetLodIndex)
{
	using namespace UE::Chaos::ClothAsset;

	// Reject the bind at every LOD when any LOD's concatenation overflows the mapping's index range, so no bound LOD maps its ray tracing LOD bias into an empty source.
	// This runs ahead of the base bind, since a single asset model copies its mapping without generating the section mappings.
	int32 NumLods = 0;
	for (int32 AssetModelIndex = 0; AssetModelIndex < GetNumAssetModels(); ++AssetModelIndex)
	{
		const UChaosClothAssetBase* const Asset = GetAssetModelAsset(AssetModelIndex);
		const int32 SimulationModelIndex = GetSimulationModelIndex(AssetModelIndex);
		if (ModelHasBindableData(Asset, SimulationModelIndex, INDEX_NONE))
		{
			NumLods = FMath::Max(NumLods, Asset->GetClothSimulationModel(SimulationModelIndex)->GetNumLods());
		}
	}
	for (int32 LodIndex = 0; LodIndex < NumLods; ++LodIndex)
	{
		const int32 NumConcatenatedVertices = FBindableAssetModel::GetNumConcatenatedVertices(GatherBindableAssetModels(LodIndex));
		if (NumConcatenatedVertices > Private::MaxSourceVertexCount)
		{
			const FText Text = FText::Format(
				LOCTEXT("ConcatenatedSimMeshTooLarge",
					"Clothing Data [{0}]: the combined simulation meshes have {1} vertices at LOD{2}, over the {3} limit, so it cannot be bound."),
				FText::FromString(GetName()),
				NumConcatenatedVertices,
				LodIndex,
				Private::MaxSourceVertexCount);
			UE_LOGF(LogChaosClothAsset, Warning, "%ls", *Text.ToString());
			// A bind from within this mesh's own build only logs its issues, since notifying on every rebuild would be noise
			if (SkeletalMesh && FSkinnedAssetAsyncBuildScope::ShouldWaitOnLockedProperties(SkeletalMesh))
			{
				WarningNotification(Text);
			}
			return false;
		}
	}
	return Super::BindToSkeletalMesh(SkeletalMesh, MeshLodIndex, SectionIndex, AssetLodIndex);
}

bool UChaosClothAssetSKMClothingAsset::GenerateDeformerMappings(USkeletalMesh& SkeletalMesh, FSkeletalMeshLODModel& SkeletalMeshLODModel, FSkelMeshSection& SkelMeshSection, int32 AssetLodIndex)
{
	using namespace UE::Chaos::ClothAsset;

	const TArray<FBindableAssetModel> BindableAssetModels = GatherBindableAssetModels(AssetLodIndex);
	if (!BindableAssetModels.Num())
	{
		return false;  // No data at this LOD; the section stays skinned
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

	// Compute a mapping against the model's own simulation mesh, the fallback when the model has no authored Proxy Deformer mapping for this section
	auto GenerateDeformerMapping = [&TargetMesh, NumVertices, AssetLodIndex](const FBindableAssetModel& BindableAssetModel, int32 AssetModelIndex)
		{
			const ClothingMeshUtils::ClothMeshDesc SourceMesh(
				BindableAssetModel.ClothSimulationModel->GetPositions(AssetLodIndex),
				BindableAssetModel.ClothSimulationModel->GetIndices(AssetLodIndex));  // Let it calculate the averaged normals as to match the simulation data output

			const FPointWeightMap MaxDistances = Private::GetModelMaxDistances(
				*BindableAssetModel.Asset,
				BindableAssetModel.ClothSimulationModelIndex,
				AssetLodIndex,
				BindableAssetModel.NumVertices);

			constexpr bool bSmoothTransition = true;
			constexpr bool bUseMultipleInfluences = false;
			constexpr float SkinningKernelRadius = 100.f;
			Private::FSectionDeformerMapping Mapping;
			Mapping.AssetModelIndex = AssetModelIndex;
			Mapping.VertexOffset = BindableAssetModel.VertexOffset;
			Mapping.SimPositions = SourceMesh.GetPositions();
			ClothingMeshUtils::GenerateMeshToMeshVertData(
				Mapping.ClothVertData, TargetMesh, SourceMesh, &MaxDistances,
				bSmoothTransition, bUseMultipleInfluences, SkinningKernelRadius);
			Mapping.NumInfluences = NumVertices ? Mapping.ClothVertData.Num() / NumVertices : 0;
			return Mapping;
		};

	// Gather one candidate mapping per authored source in bind order: the asset's own render sections, else the collection's render patterns, else a computed mapping
	TArray<Private::FSectionDeformerMapping> Candidates;
	for (int32 AssetModelIndex = 0; AssetModelIndex < BindableAssetModels.Num(); ++AssetModelIndex)
	{
		const FBindableAssetModel& BindableAssetModel = BindableAssetModels[AssetModelIndex];
		TArray<Private::FSectionDeformerMapping> ModelCandidates;
		bool bRejectedAuthoredMapping = false;  // One stale source discards the model's authored mappings as a whole, so no region is left silently skinned

		// Keep an authored mapping aligned to the section, unless its indices do not fit the model
		auto AddAuthoredCandidate = [this, &ModelCandidates, &bRejectedAuthoredMapping, &BindableAssetModel, AssetModelIndex, AssetLodIndex, NumVertices](TArray<FMeshToMeshVertData>&& ClothVertData)
			{
				Private::FSectionDeformerMapping Candidate;
				Candidate.AssetModelIndex = AssetModelIndex;
				Candidate.NumInfluences = NumVertices ? ClothVertData.Num() / NumVertices : 0;
				Candidate.VertexOffset = BindableAssetModel.VertexOffset;
				Candidate.SimPositions = BindableAssetModel.ClothSimulationModel->GetPositions(AssetLodIndex);
				Candidate.ClothVertData = MoveTemp(ClothVertData);
				if (Candidate.HasValidSimIndices(BindableAssetModel.NumVertices))
				{
					ModelCandidates.Add(MoveTemp(Candidate));
				}
				else
				{
					bRejectedAuthoredMapping = true;
					UE_LOGF(LogChaosClothAsset, Error, "Clothing Data [%ls]: Asset [%ls] has a Proxy Deformer mapping indexing past its simulation mesh at LOD%d, so its authored mappings are ignored.",
						*GetName(), *BindableAssetModel.Asset->GetName(), AssetLodIndex);
				}
			};

		if (const FSkeletalMeshRenderData* const AssetRenderData = BindableAssetModel.Asset->GetResourceForRendering())
		{
			if (AssetRenderData->LODRenderData.IsValidIndex(AssetLodIndex))
			{
				const FSkeletalMeshLODRenderData& AssetLODRenderData = AssetRenderData->LODRenderData[AssetLodIndex];
				const FPositionVertexBuffer& AssetPositionVertexBuffer = AssetLODRenderData.StaticVertexBuffers.PositionVertexBuffer;

				for (const FSkelMeshRenderSection& AssetRenderSection : AssetLODRenderData.RenderSections)
				{
					// The asset's own sections are keyed by model index, and must have a mapping to copy from
					if (AssetRenderSection.CorrespondClothAssetIndex == BindableAssetModel.ClothSimulationModelIndex &&
						AssetRenderSection.HasClothingData() &&
						AssetRenderSection.GetNumVertices() == NumVertices)
					{
						TArray<FVector3f> AssetPositions;
						AssetPositions.Reserve(NumVertices);
						for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
						{
							AssetPositions.Add(AssetPositionVertexBuffer.VertexPosition(AssetRenderSection.BaseVertexIndex + (uint32)VertexIndex));
						}
						if (Private::IsAlignedToSection(RenderPositions, AssetPositions))
						{
							AddAuthoredCandidate(TArray<FMeshToMeshVertData>(AssetRenderSection.ClothMappingDataLODs[0]));
						}
					}
				}
			}
		}

		// Stripped render data can still provide the Proxy Deformer mapping from the collection's render patterns
		if (!ModelCandidates.Num() && !bRejectedAuthoredMapping)
		{
			const TArray<TSharedRef<const FManagedArrayCollection>>& Collections = BindableAssetModel.Asset->GetCollections(BindableAssetModel.ClothSimulationModelIndex);
			if (Collections.IsValidIndex(AssetLodIndex))
			{
				const FCollectionClothConstFacade ClothFacade(Collections[AssetLodIndex]);
				if (ClothFacade.IsValid(EClothCollectionExtendedSchemas::RenderDeformer))
				{
					for (int32 RenderPatternIndex = 0; RenderPatternIndex < ClothFacade.GetNumRenderPatterns(); ++RenderPatternIndex)
					{
						const FCollectionClothRenderPatternConstFacade RenderPatternFacade = ClothFacade.GetRenderPattern(RenderPatternIndex);
						if (RenderPatternFacade.GetRenderDeformerNumInfluences() > 0)
						{
							TArray<FMeshToMeshVertData> PatternVertData;
							if (Private::IsAlignedToSection(RenderPositions, RenderPatternFacade.GetRenderPosition()) &&
								FClothGeometryTools::BuildRenderDeformerMapping(RenderPatternFacade, PatternVertData))
							{
								AddAuthoredCandidate(MoveTemp(PatternVertData));
							}
						}
					}
				}
			}
		}

		if (ModelCandidates.Num() && !bRejectedAuthoredMapping)
		{
			Candidates.Append(MoveTemp(ModelCandidates));
		}
		else
		{
			UE_LOGF(LogChaosClothAsset, Log, "Clothing Data [%ls]: Asset [%ls] has no Proxy Deformer mapping aligned to the bound section at LOD%d, so one is computed against its simulation mesh.",
				*GetName(), *BindableAssetModel.Asset->GetName(), AssetLodIndex);
			Candidates.Add(GenerateDeformerMapping(BindableAssetModel, AssetModelIndex));
		}
	}

	// A lone candidate keeps its records verbatim, several select per vertex by blend word, coverage, then distance
	const int32 SectionIndex = UE_PTRDIFF_TO_INT32(&SkelMeshSection - SkeletalMeshLODModel.Sections.GetData());
	TArray<FMeshToMeshVertData> MeshToMeshVertData;
	if (Candidates.Num() == 1)
	{
		MeshToMeshVertData = Candidates[0].ToSectionVertData();
	}
	else
	{
		int32 NumConflicts = 0;
		MeshToMeshVertData = Private::ComposeDeformerMappings(Candidates, RenderPositions, NumConflicts);
		if (NumConflicts)
		{
			const FText Text = FText::Format(
				LOCTEXT("MultiAssetModelDeformerConflict",
					"Clothing Data [{0}]: {1} render vertices of section {2} at LOD{3} are deformed by more than one asset model; the one with the lowest SkinningBlend weight took precedence, then a model whose simulation mesh lies under the vertex, then the nearest one."),
				FText::FromString(GetName()),
				NumConflicts,
				SectionIndex,
				AssetLodIndex);
			UE_LOGF(LogChaosClothAsset, Warning, "%ls", *Text.ToString());
			// A bind from within this mesh's own build only logs its issues, since notifying on every rebuild would be noise
			if (FSkinnedAssetAsyncBuildScope::ShouldWaitOnLockedProperties(&SkeletalMesh))
			{
				WarningNotification(Text);
			}
		}
	}
	if (!MeshToMeshVertData.Num())
	{
		return false;  // An empty mapping must not be installed, or the section is left partially bound
	}

	// Log the vertices no asset model deforms, since the vertices out of every simulation mesh's reach stay skinned by design
	const int32 NumInfluences = NumVertices ? MeshToMeshVertData.Num() / NumVertices : 0;
	int32 NumSkinnedVertices = 0;
	for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
	{
		bool bIsSkinned = true;
		for (int32 Influence = 0; Influence < NumInfluences && bIsSkinned; ++Influence)
		{
			bIsSkinned = MeshToMeshVertData[VertexIndex * NumInfluences + Influence].SourceMeshVertIndices[3] == Private::FullySkinnedBlend;
		}
		NumSkinnedVertices += bIsSkinned ? 1 : 0;
	}
	UE_CLOGF(NumSkinnedVertices, LogChaosClothAsset, Log, "Clothing Data [%ls]: %d of %d render vertices of section %d at LOD%d are deformed by no asset model and stay skinned.",
		*GetName(), NumSkinnedVertices, NumVertices, SectionIndex, AssetLodIndex);

	SkelMeshSection.ClothMappingDataLODs.SetNum(1);
	SkelMeshSection.ClothMappingDataLODs[0] = MoveTemp(MeshToMeshVertData);

	return true;
}

void UChaosClothAssetSKMClothingAsset::GetSimulationMesh(const int32 InMeshLodIndex, TArray<FVector3f>& OutPositions, TArray<uint32>& OutIndices, TArray<float>& OutMaxDistances) const
{
	using namespace UE::Chaos::ClothAsset;

	OutPositions.Reset();
	OutIndices.Reset();
	OutMaxDistances.Reset();

	// An over-limit concatenation was already reported by the bind, which refused every LOD
	const TArray<FBindableAssetModel> BindableAssetModels = GatherBindableAssetModels(InMeshLodIndex);
	if (FBindableAssetModel::GetNumConcatenatedVertices(BindableAssetModels) > Private::MaxSourceVertexCount)
	{
		return;
	}

	// Concatenate every bound asset model's simulation mesh in bind order. This must stay the order the runtime recomposes the group's data in.
	for (const FBindableAssetModel& BindableAssetModel : BindableAssetModels)
	{
		const FChaosClothSimulationModel& ClothSimulationModel = *BindableAssetModel.ClothSimulationModel;
		OutPositions.Append(ClothSimulationModel.GetPositions(InMeshLodIndex));

		const TConstArrayView<uint32> ModelIndices = ClothSimulationModel.GetIndices(InMeshLodIndex);
		OutIndices.Reserve(OutIndices.Num() + ModelIndices.Num());
		for (const uint32 Index : ModelIndices)
		{
			OutIndices.Add(Index + (uint32)BindableAssetModel.VertexOffset);
		}

		OutMaxDistances.Append(Private::GetModelMaxDistances(
			*BindableAssetModel.Asset,
			BindableAssetModel.ClothSimulationModelIndex,
			InMeshLodIndex,
			BindableAssetModel.NumVertices).Values);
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
