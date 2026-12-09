// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PVMeshBuilder.h"

#include "GeometryCollectionToDynamicMesh.h"
#include "MaterialDomain.h"
#include "ProceduralVegetationModule.h"

#include "Algo/MaxElement.h"

#include "Async/ParallelFor.h"

#include "DataTypes/PVData.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"

#include "Facades/PVAttributesNames.h"
#include "Facades/PVBranchFacade.h"
#include "Facades/PVPlantFacade.h"
#include "Facades/PVPointFacade.h"
#include "Facades/PVProfileFacade.h"
#include "Facades/PVTreeFacade.h"

#include "Helpers/PVAttributesHelper.h"
#include "Helpers/PVMeshBuffer.h"
#include "Helpers/PVMeshSkinning.h"
#include "Helpers/PVPlantTraversalHelper.h"
#include "Helpers/PVUtilities.h"

#include "Implementations/PVMeshImport.h"

#include "Materials/Material.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "UObject/SoftObjectPath.h"

#include "Utils/PVAttributes.h"
#include "Utils/PVDynamicMeshVertexAttribute.h"

#if WITH_EDITOR
#include "RenderCooker/TextureBuildData.h"
#endif

namespace PV::MeshBuilder::Internal
{
	// Smallest number of branches worth handing to a worker.
	constexpr int32 MinParallelBranchBatchSize = 8;

	// A quadratic mean, not an arithmetic one, so the swept profile keeps the cross-sectional area of the circle it replaces.
	float ComputeProfileEffectiveRadius(const float InScale, const float InProfileFallOff, const TConstArrayView<float> InProfileMultipliers)
	{
		double MeanRadiusSquared = 0.0;
		for (const float ProfileMultiplier : InProfileMultipliers)
		{
			const float SampleMultiplier = FMath::Lerp(1.0f, ProfileMultiplier, InProfileFallOff);
			MeanRadiusSquared += FMath::Square(InScale * SampleMultiplier);
		}

		return FMath::Sqrt(static_cast<float>(MeanRadiusSquared / static_cast<double>(InProfileMultipliers.Num())));
	}

	// Matches the fallback PV::Export::Internal::ResolveMaterialSlots uses for an unassigned section.
	FSoftObjectPath GetDefaultMaterialPath()
	{
		TObjectPtr<UMaterialInterface> DefaultMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
		if (!DefaultMaterial)
		{
			DefaultMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial"));
		}
		check(DefaultMaterial);

		return FSoftObjectPath(DefaultMaterial);
	}

	// Keyed on the material pointer. The first branch to claim a material gets its id.
	void MergeMaterials(const TArray<FTrunkGenerationMaterialSetup>& InMaterialSetups, TArray<FLocalDynamicMeshData>& MeshDatas)
	{
		TMap<const UMaterialInterface*, int32> CanonicalIdByMaterial;
		CanonicalIdByMaterial.Reserve(InMaterialSetups.Num() + 1);

		for (FLocalDynamicMeshData& MeshData : MeshDatas)
		{
			const UMaterialInterface* Material = InMaterialSetups.IsValidIndex(MeshData.MaterialID)
				? InMaterialSetups[MeshData.MaterialID].Material.Get()
				: nullptr;

			if (const int32* CanonicalId = CanonicalIdByMaterial.Find(Material))
			{
				MeshData.MaterialID = *CanonicalId;
			}
			else
			{
				CanonicalIdByMaterial.Add(Material, MeshData.MaterialID);
			}
		}
	}

	// Bud number to refined point index.
	void BuildBudToRefinedPointMap(const FManagedArrayCollection& InOriginalSkeleton, TConstArrayView<int32> InRefinedToOriginalPoint,
		TArray<int32>& OutBudToRefinedPoint)
	{
		const PV::FPointBudNumberAttributeConstView OriginalBudNumbers = PV::FPointBudNumberAttribute::FindAttribute(InOriginalSkeleton);
		if (!OriginalBudNumbers)
		{
			return;
		}

		const int32 NumOriginalPoints = OriginalBudNumbers.Num();

		int32 MaxBudNumber = INDEX_NONE;
		for (int32 OriginalPoint = 0; OriginalPoint < NumOriginalPoints; ++OriginalPoint)
		{
			MaxBudNumber = FMath::Max(MaxBudNumber, OriginalBudNumbers[OriginalPoint]);
		}
		if (MaxBudNumber < 0)
		{
			return;
		}

		TArray<int32> OriginalToRefinedPoint;
		OriginalToRefinedPoint.Init(INDEX_NONE, NumOriginalPoints);
		for (int32 RefinedPoint = 0; RefinedPoint < InRefinedToOriginalPoint.Num(); ++RefinedPoint)
		{
			const int32 OriginalPoint = InRefinedToOriginalPoint[RefinedPoint];
			if (OriginalToRefinedPoint.IsValidIndex(OriginalPoint))
			{
				OriginalToRefinedPoint[OriginalPoint] = RefinedPoint;
			}
		}

		OutBudToRefinedPoint.Init(INDEX_NONE, MaxBudNumber + 1);
		for (int32 OriginalPoint = 0; OriginalPoint < NumOriginalPoints; ++OriginalPoint)
		{
			const int32 BudNumber = OriginalBudNumbers[OriginalPoint];
			if (BudNumber >= 0)
			{
				OutBudToRefinedPoint[BudNumber] = OriginalToRefinedPoint[OriginalPoint];
			}
		}
	}

	// Refined point to its branch and index within that branch. For a shared root, the last branch wins.
	void BuildRefinedPointToBranchLocation(const FManagedArrayCollection& InBaseSkeleton, TArray<int32>& OutPointToBranch,
		TArray<int32>& OutPointToBranchPoint)
	{
		const int32 NumPoints = InBaseSkeleton.NumElements(PV::GroupNames::PointGroup);
		OutPointToBranch.Init(INDEX_NONE, NumPoints);
		OutPointToBranchPoint.Init(INDEX_NONE, NumPoints);

		const PV::FBranchPointsAttributeConstView BranchPoints = PV::FBranchPointsAttribute::FindAttribute(InBaseSkeleton);
		if (!BranchPoints)
		{
			return;
		}

		for (int32 BranchIndex = 0; BranchIndex < BranchPoints.Num(); ++BranchIndex)
		{
			const TArray<int32>& PointIndices = BranchPoints[BranchIndex];
			for (int32 BranchPointIndex = 0; BranchPointIndex < PointIndices.Num(); ++BranchPointIndex)
			{
				const int32 PointIndex = PointIndices[BranchPointIndex];
				if (OutPointToBranch.IsValidIndex(PointIndex))
				{
					OutPointToBranch[PointIndex] = BranchIndex;
					OutPointToBranchPoint[PointIndex] = BranchPointIndex;
				}
			}
		}
	}

	// The bud a bound vertex is closest to, or INDEX_NONE when it is unbound.
	int32 FindDominantBud(const TArray<int32>& InBudNumbers, const TArray<float>& InWeights)
	{
		int32 DominantBud = INDEX_NONE;
		float BestWeight = -1.0f;
		for (int32 InfluenceIndex = 0; InfluenceIndex < InBudNumbers.Num(); ++InfluenceIndex)
		{
			const float Weight = InWeights.IsValidIndex(InfluenceIndex) ? InWeights[InfluenceIndex] : 0.0f;
			if (Weight > BestWeight)
			{
				BestWeight = Weight;
				DominantBud = InBudNumbers[InfluenceIndex];
			}
		}

		return DominantBud;
	}
}

bool FPVMeshBuilder::BuildSharedBaseSkeleton(
	const FManagedArrayCollection& InSkeletonCollection,
 	const FManagedArrayCollection& InPlantProfileCollection,
	const FPVMeshBuilderParams& InMeshBuilderParams,
	const int32 InSkeletonResolution,
	FManagedArrayCollection& OutBaseSkeleton
)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVMeshBuilder::BuildSharedBaseSkeleton);

	InSkeletonCollection.CopyTo(&OutBaseSkeleton);

	PV::Facades::FBranchFacade BranchFacade(OutBaseSkeleton);
	if (BranchFacade.GetElementCount() == 0)
	{
		UE_LOGF(LogProceduralVegetation, Log, "No branch data available for generating mesh.");
		return false;
	}

	BranchFacade.RecomputeBranchChildren();

	ApplyDaVinciRule(OutBaseSkeleton, InMeshBuilderParams);
	ApplyBranchGenerationRamps(OutBaseSkeleton, InMeshBuilderParams);
	ApplyMinRadius(OutBaseSkeleton, InMeshBuilderParams);
	ApplyBranchGenerationScales(OutBaseSkeleton, InMeshBuilderParams);

	AddPointsToSkeleton(OutBaseSkeleton, InSkeletonResolution);
	ApplyNoiseToSkeleton(OutBaseSkeleton, InMeshBuilderParams);

	if (!PV::FPointNjordPixelIndexAttribute::HasAttribute(OutBaseSkeleton))
	{
		PV::FPointNjordPixelIndexAttribute::AddAttribute(OutBaseSkeleton);
	}

	PV::AttributesHelper::ComputeNjordPixelIndex(OutBaseSkeleton);
	PV::AttributesHelper::ComputeLengthFromRoot(OutBaseSkeleton);
	PV::AttributesHelper::ComputePointPlantGradient(OutBaseSkeleton);

	InMeshBuilderParams.MaterialDetails.ApplyMaterialSettings(OutBaseSkeleton);

	PV::FPointGroundGradientAttributeView GroundGradientAttribute = PV::FPointGroundGradientAttribute::AddAttribute(OutBaseSkeleton);
	PV::FPointScaleGradientAttributeView PointScaleGradientAttribute = PV::FPointScaleGradientAttribute::AddAttribute(OutBaseSkeleton);
	PV::FPointHullGradientAttributeView HullGradientAttribute = PV::FPointHullGradientAttribute::AddAttribute(OutBaseSkeleton);
	PV::FPointMainTrunkGradientAttributeView MainTrunkGradientAttribute = PV::FPointMainTrunkGradientAttribute::AddAttribute(OutBaseSkeleton);

	PV::FPointPositionAttributeConstView PointPositionAttribute = PV::FPointPositionAttribute::FindAttribute(OutBaseSkeleton);
	PV::FPointScaleAttributeConstView PointScaleAttribute = PV::FPointScaleAttribute::FindAttribute(OutBaseSkeleton);
	PV::FBranchPointsAttributeConstView BranchPointsAttribute = PV::FBranchPointsAttribute::FindAttribute(OutBaseSkeleton);
	PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute = PV::FBranchParentNumberAttribute::FindAttribute(OutBaseSkeleton);
	PV::FBranchPlantNumberAttributeConstView BranchPlantNumberAttribute = PV::FBranchPlantNumberAttribute::FindAttribute(OutBaseSkeleton);
	PV::FBudDevelopmentAttributeConstView BudDevelopmentAttribute = PV::FBudDevelopmentAttribute::FindAttribute(OutBaseSkeleton);
	PV::FPointNjordPixelIndexAttributeConstView NjordPixelIndexAttribute = PV::FPointNjordPixelIndexAttribute::FindAttribute(OutBaseSkeleton);

	if (!PV::ValidateAttributeCollection(
		PointPositionAttribute,
		PointScaleAttribute,
		BranchPointsAttribute,
		BranchParentNumberAttribute,
		BranchPlantNumberAttribute,
		BudDevelopmentAttribute,
		NjordPixelIndexAttribute
	))
	{
		UE_LOGF(LogProceduralVegetation, Warning, "Fail to evaluate, InCollection dose not match the schema.");
		return false;
	}

	PV::AttributesHelper::ComputePointGroundGradient({ GroundGradientAttribute, PointPositionAttribute });
	PV::AttributesHelper::ComputePointScaleGradient({ PointScaleGradientAttribute, PointScaleAttribute });
	PV::AttributesHelper::ComputePointHullGradient({ HullGradientAttribute, PointPositionAttribute, BranchPointsAttribute, BranchParentNumberAttribute });
	PV::AttributesHelper::ComputePointMainTrunkGradient({ MainTrunkGradientAttribute, PointPositionAttribute, BranchPointsAttribute, BranchParentNumberAttribute, BranchPlantNumberAttribute, BudDevelopmentAttribute });

	// Must stay last: the radii it bakes read the final PointScale and LengthFromRoot.
	ComputeEffectiveRadiusAttribute(OutBaseSkeleton, InPlantProfileCollection, InMeshBuilderParams);

	return true;
}

FSharedSkeletonData FPVMeshBuilder::BuildSharedSkeletonData(const FManagedArrayCollection& InBaseSkeleton)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVMeshBuilder::BuildSharedSkeletonData);

	const PV::Facades::FBranchFacade BranchFacade(InBaseSkeleton);
	const PV::Facades::FPointFacade PointFacade(InBaseSkeleton);
	const PV::Facades::FPlantFacade PlantFacade(InBaseSkeleton);

	FSharedSkeletonData SharedData;
	if (!BranchFacade.IsValid() || !PointFacade.IsValid() || !PlantFacade.IsValid())
	{
		return SharedData;
	}

	const PV::FPointScaleAttributeConstView PointScaleAttribute = PV::FPointScaleAttribute::FindAttribute(InBaseSkeleton);
	SharedData.MaxPointScale = PointScaleAttribute.Num() > 0 ? *Algo::MaxElement(PointScaleAttribute) : 0.0f;

	const PV::FPointNjordPixelIndexAttributeConstView NjordPixelIndexAttribute = PV::FPointNjordPixelIndexAttribute::FindAttribute(InBaseSkeleton);
	SharedData.HardPoints = CollectHardPoints(BranchFacade, PointFacade, PlantFacade, NjordPixelIndexAttribute);
	SharedData.MaxDeltaBetweenHardPoints = GetMaxDeltaBetweenHardPoints(BranchFacade, PointFacade, SharedData.HardPoints);

	return SharedData;
}

bool FPVMeshBuilder::CanReuseImportedEntry(const FManagedArrayCollection& InEntry)
{
	return InEntry.NumElements(PV::GroupNames::VerticesGroup) > 0
		&& PV::FBindBudNumbersAttribute::HasAttribute(InEntry)
		&& InEntry.NumElements(PV::GroupNames::BindPoseGroup) > 0;
}

void FPVMeshBuilder::GenerateMeshLODs(FManagedArrayCollection&& InBaseSkeleton, const FManagedArrayCollection& InPlantProfileCollection,
                                      const FPVMeshBuilderParams& InMeshBuilderParams, TConstArrayView<FPVMeshBuilderLODParams> InLODParams,
                                      TArray<FPVLODData>& OutLODs)
{
	GenerateMeshLODs(MoveTemp(InBaseSkeleton), InPlantProfileCollection, InMeshBuilderParams, InLODParams,
		TConstArrayView<const FManagedArrayCollection*>(), nullptr, TConstArrayView<int32>(), OutLODs);
}

void FPVMeshBuilder::GenerateMeshLODs(FManagedArrayCollection&& InBaseSkeleton, const FManagedArrayCollection& InPlantProfileCollection,
                                      const FPVMeshBuilderParams& InMeshBuilderParams, TConstArrayView<FPVMeshBuilderLODParams> InLODParams,
                                      TConstArrayView<const FManagedArrayCollection*> InImportedLODMeshes,
                                      const FManagedArrayCollection* InOriginalSkeleton, TConstArrayView<int32> InRefinedToOriginalPoint,
                                      TArray<FPVLODData>& OutLODs)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVMeshBuilder::GenerateMeshLODs);

	if (InLODParams.IsEmpty())
	{
		UE_LOGF(LogProceduralVegetation, Log, "No LOD parameters supplied for generating mesh.");
		return;
	}

	const FSharedSkeletonData SharedData = BuildSharedSkeletonData(InBaseSkeleton);

	FSharedDeformData SharedDeformData;
	if (InOriginalSkeleton != nullptr)
	{
		PV::MeshBuilder::Internal::BuildBudToRefinedPointMap(*InOriginalSkeleton, InRefinedToOriginalPoint, SharedDeformData.BudToRefinedPoint);
		PV::MeshBuilder::Internal::BuildRefinedPointToBranchLocation(InBaseSkeleton, SharedDeformData.RefinedPointToBranch,
			SharedDeformData.RefinedPointToBranchPoint);
	}

	OutLODs.Reserve(OutLODs.Num() + InLODParams.Num());

	TArray<FLocalDynamicMeshData> MeshesData;

	const int32 LastLODIndex = InLODParams.Num() - 1;
	for (int32 LODIndex = 0; LODIndex <= LastLODIndex; ++LODIndex)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*FString::Printf(TEXT("FPVMeshBuilder::GenerateLOD %d"), LODIndex));

		FPVLODData& LOD = OutLODs.AddDefaulted_GetRef();

		LOD.Skeleton = LODIndex == LastLODIndex
			? MakeShared<FManagedArrayCollection>(MoveTemp(InBaseSkeleton))
			: MakeShared<FManagedArrayCollection>(InBaseSkeleton);
		LOD.Mesh = MakeShared<UE::Geometry::FDynamicMesh3>();

		const bool bHasEntry = InLODParams[LODIndex].bUseImportedMesh
			&& InOriginalSkeleton != nullptr
			&& InImportedLODMeshes.IsValidIndex(LODIndex)
			&& InImportedLODMeshes[LODIndex] != nullptr;

		const bool bReuseImported = bHasEntry && CanReuseImportedEntry(*InImportedLODMeshes[LODIndex]);

		UE_CLOGF(bHasEntry && !bReuseImported, LogProceduralVegetation, Warning,
			"LOD %i synthesizes: its imported entry carries no geometry the deform can reuse (%i vertex/vertices, %i bind-pose frame(s)).",
			LODIndex, InImportedLODMeshes[LODIndex]->NumElements(PV::GroupNames::VerticesGroup),
			InImportedLODMeshes[LODIndex]->NumElements(PV::GroupNames::BindPoseGroup));

		if (bReuseImported)
		{
			GenerateDeformedLODInternal(*InImportedLODMeshes[LODIndex], *InOriginalSkeleton, InPlantProfileCollection,
				InMeshBuilderParams, InLODParams[LODIndex], SharedData, SharedDeformData, MeshesData, LOD);
		}
		else
		{
			GenerateLOD(InPlantProfileCollection, InMeshBuilderParams, InLODParams[LODIndex], SharedData, MeshesData, LOD);
		}
	}
}

void FPVMeshBuilder::GenerateLOD(const FManagedArrayCollection& InPlantProfileCollection, const FPVMeshBuilderParams& InMeshBuilderParams,
                                 const FPVMeshBuilderLODParams& InLODParams, const FSharedSkeletonData& InSharedData,
                                 TArray<FLocalDynamicMeshData>& InOutMeshesData, FPVLODData& InOutLOD)
{
	check(InOutLOD.IsValid());

	FManagedArrayCollection& Skeleton = *InOutLOD.Skeleton;

	GetLocalDynamicMeshData(Skeleton, InPlantProfileCollection, InMeshBuilderParams, InLODParams, InSharedData, InOutMeshesData,
		InOutLOD.MeshedPoints);

	PV::Export::FPVMeshBuffer MeshBuffer;
	TArray<int32> VertexBranchIds;
	TArray<int32> VertexBranchPointIds;
	BuildMeshBuffer(InMeshBuilderParams, InOutMeshesData, MeshBuffer, VertexBranchIds, VertexBranchPointIds);

	PV::Export::FCopyToDynamicMeshOptions CopyOptions;
	CopyOptions.VertexIntAttributes.Add(PV::MeshVertexBranchIdsAttribute.AttributeName, VertexBranchIds);
	CopyOptions.VertexIntAttributes.Add(PV::MeshVertexBranchPointIdsAttribute.AttributeName, VertexBranchPointIds);

	MeshBuffer.CopyToDynamicMesh(*InOutLOD.Mesh, CopyOptions);

	InOutLOD.MaterialPaths = MeshBuffer.GetUniqueMaterials();
}

void FPVMeshBuilder::GenerateDeformedLODInternal(const FManagedArrayCollection& InImportedMeshCollection, const FManagedArrayCollection& InOriginalSkeleton,
                                                 const FManagedArrayCollection& InPlantProfileCollection,
                                                 const FPVMeshBuilderParams& InMeshBuilderParams, const FPVMeshBuilderLODParams& InLODParams,
                                                 const FSharedSkeletonData& InSharedData, const FSharedDeformData& InSharedDeformData,
                                                 TArray<FLocalDynamicMeshData>& InOutMeshesData, FPVLODData& InOutLOD)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVMeshBuilder::GenerateDeformedLODInternal);

	check(InOutLOD.IsValid());

	FGeometryCollection DeformedGeometry;
	GenerateDeformedGeometryCollection(*InOutLOD.Skeleton, InOriginalSkeleton, InImportedMeshCollection, InPlantProfileCollection,
		InMeshBuilderParams, InLODParams, InSharedData, InSharedDeformData, InOutMeshesData, DeformedGeometry, InOutLOD.MeshedPoints);

	const FName MaterialPathAttributeName("MaterialPath");
	TArray<FSoftObjectPath> MaterialPaths;
	if (const TManagedArray<FString>* const CollectionMaterialPaths =
		DeformedGeometry.FindAttribute<FString>(MaterialPathAttributeName, FGeometryCollection::MaterialGroup))
	{
		MaterialPaths.Reserve(CollectionMaterialPaths->Num());
		for (const FString& MaterialPath : *CollectionMaterialPaths)
		{
			MaterialPaths.Emplace(MaterialPath);
		}
	}

	PV::Export::FAppendFromMeshOptions AppendOptions;
	AppendOptions.SetMaterials(MaterialPaths);

	AppendOptions.bCopyBones = false;
	AppendOptions.bCreateDefaultBoneHierarchy = false;

	PV::Export::FPVMeshBuffer MeshBuffer;
	MeshBuffer.AppendFromGeometryCollection(DeformedGeometry, AppendOptions);

	TArray<int32> MeshPartTypes;
	if (const TManagedArray<uint8>* const CollectionPartTypes =
		DeformedGeometry.FindAttribute<uint8>(PV::AttributeNames::MeshPartType, FGeometryCollection::VerticesGroup))
	{
		MeshPartTypes.Reserve(CollectionPartTypes->Num());
		for (const uint8 PartType : CollectionPartTypes->GetConstArray())
		{
			MeshPartTypes.Add(static_cast<int32>(PartType));
		}
	}

	TArray<int32> VertexBranchIds;
	TArray<int32> VertexBranchPointIds;
	{
		const PV::FVerticesBranchIdsAttributeConstView CollectionBranchIds = PV::FVerticesBranchIdsAttribute::FindAttribute(DeformedGeometry);
		const PV::FVerticesBranchPointIdsAttributeConstView CollectionBranchPointIds =
			PV::FVerticesBranchPointIdsAttribute::FindAttribute(DeformedGeometry);
		if (CollectionBranchIds && CollectionBranchPointIds)
		{
			const int32 NumCollectionVertices = FMath::Min(CollectionBranchIds.Num(), CollectionBranchPointIds.Num());
			VertexBranchIds.Reserve(NumCollectionVertices);
			VertexBranchPointIds.Reserve(NumCollectionVertices);
			for (int32 VertexIndex = 0; VertexIndex < NumCollectionVertices; ++VertexIndex)
			{
				VertexBranchIds.Add(CollectionBranchIds[VertexIndex]);
				VertexBranchPointIds.Add(CollectionBranchPointIds[VertexIndex]);
			}
		}
	}

	PV::Export::FCopyToDynamicMeshOptions CopyOptions;
	if (!MeshPartTypes.IsEmpty())
	{
		CopyOptions.VertexIntAttributes.Add(PV::AttributeNames::MeshPartType, MeshPartTypes);
	}
	if (!VertexBranchIds.IsEmpty())
	{
		CopyOptions.VertexIntAttributes.Add(PV::MeshVertexBranchIdsAttribute.AttributeName, VertexBranchIds);
		CopyOptions.VertexIntAttributes.Add(PV::MeshVertexBranchPointIdsAttribute.AttributeName, VertexBranchPointIds);
	}

	MeshBuffer.CopyToDynamicMesh(*InOutLOD.Mesh, CopyOptions);

	InOutLOD.MaterialPaths = MeshBuffer.GetUniqueMaterials();
}

void FPVMeshBuilder::BuildMeshBuffer(const FPVMeshBuilderParams& InMeshBuilderParams, TArray<FLocalDynamicMeshData>& InOutMeshesData,
                                     PV::Export::FPVMeshBuffer& OutBuffer, TArray<int32>& OutVertexBranchIds, TArray<int32>& OutVertexBranchPointIds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVMeshBuilder::BuildMeshBuffer);

	int32 VertexCount = 0;
	int32 TriangleCount = 0;
	for (const FLocalDynamicMeshData& MeshData : InOutMeshesData)
	{
		VertexCount += MeshData.Vertices.Num();
		TriangleCount += MeshData.Triangles.Num();
	}

	const TArray<FTrunkGenerationMaterialSetup>& MaterialSetups = InMeshBuilderParams.MaterialDetails.MaterialSetups;

	//Merge MaterialIds based on material Paths
	PV::MeshBuilder::Internal::MergeMaterials(MaterialSetups, InOutMeshesData);

	//Sorting by material id so sections are created according to material ids
	InOutMeshesData.Sort([](const FLocalDynamicMeshData& A, const FLocalDynamicMeshData& B)
		{
			return A.MaterialID > B.MaterialID;
		});

	constexpr int32 NumUVChannels = 3;
	static_assert(NumUVChannels <= PV::Export::MaxNumUVChannels,
		"FLocalDynamicMeshData::FVertex carries three UV sets, which the buffer must have room for.");

	OutBuffer.SetBufferSizes(VertexCount, TriangleCount, VertexCount);
	OutBuffer.SetNumUVChannels(NumUVChannels);

	TArray<FVector2d>& UVs = OutBuffer.GetUVs(0);
	TArray<FVector2d>& UVs1 = OutBuffer.GetUVs(1);
	TArray<FVector2d>& UVs2 = OutBuffer.GetUVs(2);
	UVs.SetNumUninitialized(VertexCount);
	UVs1.SetNumUninitialized(VertexCount);
	UVs2.SetNumUninitialized(VertexCount);

	OutVertexBranchIds.SetNumUninitialized(VertexCount);
	OutVertexBranchPointIds.SetNumUninitialized(VertexCount);

	const int32 NumMeshes = InOutMeshesData.Num();
	TArray<int32> MeshVertexOffsets;
	TArray<int32> MeshTriangleOffsets;
	TArray<int32> MeshMaterialIndices;
	MeshVertexOffsets.SetNumUninitialized(NumMeshes);
	MeshTriangleOffsets.SetNumUninitialized(NumMeshes);
	MeshMaterialIndices.SetNumUninitialized(NumMeshes);

	int32 VertexIndex = 0;
	int32 FaceIndex = 0;

	TOptional<int32> PrevMaterialID;
	int32 SectionId = INDEX_NONE;
	for (int32 MeshIndex = NumMeshes - 1; MeshIndex >= 0; --MeshIndex)
	{
		const FLocalDynamicMeshData& MeshData = InOutMeshesData[MeshIndex];
		const int32 MaterialID = MeshData.MaterialID;
		if (!PrevMaterialID.IsSet() || PrevMaterialID.GetValue() != MaterialID)
		{
			PrevMaterialID = MaterialID;

			TObjectPtr<UMaterialInterface> SectionMaterial;

			if (MaterialSetups.IsValidIndex(MaterialID))
			{
				SectionMaterial = MaterialSetups[MaterialID].Material;
			}
			else
			{
				UE_LOGF(LogProceduralVegetation, Warning, "MaterialID %i not found in MaterialSetups; section %i falls back to the default material.",
					MaterialID, OutBuffer.NumMaterials());
			}

			if (!SectionMaterial)
			{
				UE_LOGF(LogProceduralVegetation, Warning, "Null Material for section %i, Assign Material slot no %i in MaterialSetups.",
					OutBuffer.NumMaterials(), MaterialID);
			}

			const FSoftObjectPath SectionMaterialPath = SectionMaterial
				? FSoftObjectPath(SectionMaterial)
				: PV::MeshBuilder::Internal::GetDefaultMaterialPath();

			SectionId = OutBuffer.AddUniqueMaterial(SectionMaterialPath);
		}

		MeshVertexOffsets[MeshIndex] = VertexIndex;
		MeshTriangleOffsets[MeshIndex] = FaceIndex;
		MeshMaterialIndices[MeshIndex] = SectionId;

		VertexIndex += MeshData.Vertices.Num();
		FaceIndex += MeshData.Triangles.Num();
	}

	ParallelForTemplate(
		TEXT("FPVMeshBuilder::BuildMeshBuffer"),
		NumMeshes,
		PV::MeshBuilder::Internal::MinParallelBranchBatchSize,
		[&InOutMeshesData, &MeshVertexOffsets, &MeshTriangleOffsets, &MeshMaterialIndices, &OutBuffer, &UVs, &UVs1, &UVs2,
			&OutVertexBranchIds, &OutVertexBranchPointIds](const int32 MeshIndex)
			{
				const FLocalDynamicMeshData& MeshData = InOutMeshesData[MeshIndex];
				const int32 VertexOffset = MeshVertexOffsets[MeshIndex];
				const int32 TriangleOffset = MeshTriangleOffsets[MeshIndex];
				const int32 MaterialIndex = MeshMaterialIndices[MeshIndex];

				for (int32 LocalTriangleIndex = 0; LocalTriangleIndex < MeshData.Triangles.Num(); ++LocalTriangleIndex)
				{
					const FIntVector4 OffsetTriangle = MeshData.Triangles[LocalTriangleIndex] + FIntVector4(VertexOffset);
					const UE::Geometry::FIndex3i Corners(OffsetTriangle.X, OffsetTriangle.Y, OffsetTriangle.Z);

					PV::Export::FPVMeshTriangle BufferTriangle;
					BufferTriangle.Indices = Corners;
					BufferTriangle.VertexInstanceIndices = Corners;
					for (int32 UVChannelIndex = 0; UVChannelIndex < NumUVChannels; ++UVChannelIndex)
					{
						BufferTriangle.UVIndices[UVChannelIndex] = Corners;
					}
					BufferTriangle.MaterialID = MaterialIndex;

					OutBuffer.SetTriangle(TriangleOffset + LocalTriangleIndex, BufferTriangle);
				}

				for (int32 LocalVertexIndex = 0; LocalVertexIndex < MeshData.Vertices.Num(); ++LocalVertexIndex)
				{
					const FLocalDynamicMeshData::FVertex& Vertex = MeshData.Vertices[LocalVertexIndex];
					const int32 BufferVertexIndex = VertexOffset + LocalVertexIndex;

					PV::Export::FPVMeshVertexInstance BufferInstance;
					BufferInstance.ParentVertex = BufferVertexIndex;
					BufferInstance.Normal = FVector3d(Vertex.Normal);
					BufferInstance.Tangent = FVector4d(FVector3d(Vertex.Tangent), 1.0);

					OutBuffer.SetVertexPosition(BufferVertexIndex, FVector3d(Vertex.Position));
					OutBuffer.SetVertexInstance(BufferVertexIndex, BufferInstance);

					UVs[BufferVertexIndex] = FVector2d(Vertex.UV);
					UVs1[BufferVertexIndex] = FVector2d(Vertex.UV1);
					UVs2[BufferVertexIndex] = FVector2d(Vertex.UV2);

					OutVertexBranchIds[BufferVertexIndex] = Vertex.BranchIndex;
					OutVertexBranchPointIds[BufferVertexIndex] = Vertex.BranchPointIndex;
				}
			},
		EParallelForFlags::Unbalanced
	);
}

// Synthesize tube geometry for skeleton points grown beyond the imported mesh (BudNumber absent from the
// bind pose) and append it, anchored at each branch's last imported point so it meets the deformed geometry.
void FPVMeshBuilder::AppendGrownGeometry(FManagedArrayCollection& InBaseSkeleton, const FManagedArrayCollection& InPlantProfileCollection,
	const FPVMeshBuilderParams& MeshBuilderParams, const FPVMeshBuilderLODParams& InLODParams,
	const FSharedSkeletonData& InSharedData, const FManagedArrayCollection& InImportedMeshCollection,
	TArray<FLocalDynamicMeshData>& InOutMeshesData, FGeometryCollection& OutGeometryCollection, TBitArray<>& InOutMeshedPoints)
{
		using namespace PV::MeshSkinning;

		// A point is "grown" iff its BudNumber is absent from the bind pose. Resample reuses the segment start
		// point's BudNumber for insertions, so the classification survives it (the vertex binding is done elsewhere).
		TArray<FSkeletonFrame> BindFrames;
		TMap<int32, int32> BudToBind;
		if (!ReadBindPose(InImportedMeshCollection, BindFrames, BudToBind))
		{
			// No bind pose means nothing to classify grown regions against; an imported-mesh package that reaches
			// here without one is an upstream plumbing bug (the Graft Distributor / Combine paths rebuild the payload).
			UE_LOGF(LogProceduralVegetation, Warning,
				"AppendGrownGeometry: imported mesh has no bind pose - no grown geometry will be synthesized.");
			return;
		}


		// START bud, so a per-point test misclassifies junction insertions as imported and drops that geometry.
		const PV::FPointBudNumberAttributeConstView BudNumbers = PV::FPointBudNumberAttribute::FindAttribute(InBaseSkeleton);
		if (!BudNumbers)
		{
			UE_LOGF(LogProceduralVegetation, Warning,
				"AppendGrownGeometry: edited skeleton has no BudNumber attribute - no grown geometry will be synthesized.");
			return;
		}
		const PV::Facades::FBranchFacade SynthBranchFacade(InBaseSkeleton);

		int32 NumGrownBranches = 0;

		// A "graft" point's bud maps to a bind-pose entry a graft payload appended: it carries its own imported
		// geometry, so it is neither synthesized nor eligible as the tip anchor.
		auto IsGraftPoint = [&BudNumbers, &BudToBind, &BindFrames](int32 PointIndex) -> bool
		{
			if (!BudNumbers.IsValidIndex(PointIndex))
			{
				return false;
			}
			const int32* Frame = BudToBind.Find(BudNumbers[PointIndex]);
			return Frame && BindFrames.IsValidIndex(*Frame) && BindFrames[*Frame].bIsGraft;
		};

		// Raw contiguity test used to walk a grown run. Deliberately pure: an attachment point embedded in a
		// genuine grown run (see GraftAttachmentBuds) must not split the run.
		auto IsGrown = [&BudNumbers, &BudToBind](int32 PointIndex) -> bool
		{
			return BudNumbers.IsValidIndex(PointIndex) && !BudToBind.Contains(BudNumbers[PointIndex]);
		};

		// Buds of graft ATTACHMENT points (a graft branch's fused root, point[0]). A freshly-interpolated
		// attachment is absent from the bind pose, so it classifies as grown despite already being covered geometry.
		TSet<int32> GraftAttachmentBuds;
		for (int32 BranchIndex = 0; BranchIndex < SynthBranchFacade.GetElementCount(); ++BranchIndex)
		{
			const TArray<int32>& BranchPoints = SynthBranchFacade.GetPoints(BranchIndex);
			if (BranchPoints.Num() == 0 || !BudNumbers.IsValidIndex(BranchPoints[0]))
			{
				continue;
			}
			bool bHasGraft = false;
			for (int32 PointIndex : BranchPoints)
			{
				if (IsGraftPoint(PointIndex))
				{
					bHasGraft = true;
					break;
				}
			}
			if (bHasGraft)
			{
				GraftAttachmentBuds.Add(BudNumbers[BranchPoints[0]]);
			}
		}

		// A "genuine" grown point is grown AND not a graft attachment artifact - i.e. actually authored by a Grower.
		// A grown run must contain at least one of these to be worth synthesizing.
		auto IsGenuineGrown = [&BudNumbers, &IsGrown, &GraftAttachmentBuds](int32 PointIndex) -> bool
		{
			return IsGrown(PointIndex) && BudNumbers.IsValidIndex(PointIndex) && !GraftAttachmentBuds.Contains(BudNumbers[PointIndex]);
		};

		// Diagnostic tally: genuinely-grown points only. Non-zero here with no branch classified grown below means
		// the tip-anchored classification and the payload's bind pose disagree ("only the imported mesh shows").
		int32 NumGrownPoints = 0;
		for (int32 PointIndex = 0; PointIndex < BudNumbers.Num(); ++PointIndex)
		{
			if (IsGenuineGrown(PointIndex))
			{
				++NumGrownPoints;
			}
		}

		// Returns the ordinal where grown geometry starts (OutGrownEnd = last grown ordinal), else INDEX_NONE.
		// Anchored on the tip-most NON-graft point, then walked back over equal buds to regroup resample insertions.
		auto ComputeGrownStart = [&BudNumbers, &IsGrown, &IsGenuineGrown, &IsGraftPoint](const TArray<int32>& BranchPoints, int32& OutGrownEnd) -> int32
		{
			OutGrownEnd = INDEX_NONE;
			const int32 NumPoints = BranchPoints.Num();
			if (NumPoints == 0)
			{
				return INDEX_NONE;
			}
			// Skip trailing graft points (a tip-instance graft's appended trunk): they carry their own imported
			// geometry and are not synthesized. The tip-most non-graft point is the effective tip.
			int32 TipEnd = NumPoints - 1;
			while (TipEnd >= 0 && IsGraftPoint(BranchPoints[TipEnd]))
			{
				--TipEnd;
			}
			if (TipEnd < 0)
			{
				return INDEX_NONE; // whole branch is graft geometry
			}
			// Effective tip not grown => branch (minus its graft suffix) is covered by the deformed imported mesh.
			if (!IsGrown(BranchPoints[TipEnd]))
			{
				return INDEX_NONE;
			}
			OutGrownEnd = TipEnd;
			// IsGrown is pure here so the walk passes straight through a graft attachment sorted into the run: splitting
			// there would orphan the lower grown points and start the weld on a bud with no imported ring to bridge.
			int32 FirstGrown = TipEnd;
			while (FirstGrown > 0 && IsGrown(BranchPoints[FirstGrown - 1]))
			{
				--FirstGrown;
			}
			// The run must contain at least one GENUINE grown point: a run of only attachment artifacts is a graft
			// fused-root collar, already covered by the deformed imported + graft geometry (the grey band at graft bases).
			bool bAnyGenuineGrown = false;
			for (int32 PointOrdinal = FirstGrown; PointOrdinal <= TipEnd; ++PointOrdinal)
			{
				if (IsGenuineGrown(BranchPoints[PointOrdinal]))
				{
					bAnyGenuineGrown = true;
					break;
				}
			}
			if (!bAnyGenuineGrown)
			{
				OutGrownEnd = INDEX_NONE;
				return INDEX_NONE;
			}
			if (FirstGrown == 0)
			{
				return 0; // branch grows from its root (e.g. a brand-new child branch)
			}
			const int32 BoundaryBud = BudNumbers.IsValidIndex(BranchPoints[FirstGrown - 1]) ? BudNumbers[BranchPoints[FirstGrown - 1]] : INDEX_NONE;
			int32 Start = FirstGrown - 1;
			while (Start > 0)
			{
				const int32 PreviousPointIndex = BranchPoints[Start - 1];
				const int32 PreviousBud = BudNumbers.IsValidIndex(PreviousPointIndex) ? BudNumbers[PreviousPointIndex] : INDEX_NONE;
				if (PreviousBud != BoundaryBud)
				{
					break;
				}
				--Start;
			}
			return Start;
		};

		const int32 NumBranches = SynthBranchFacade.GetElementCount();
		TArray<int32> BranchGrownStart;
		TArray<int32> BranchGrownEnd;
		BranchGrownStart.Init(INDEX_NONE, NumBranches);
		BranchGrownEnd.Init(INDEX_NONE, NumBranches);
		for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
		{
			BranchGrownStart[BranchIndex] = ComputeGrownStart(SynthBranchFacade.GetPoints(BranchIndex), BranchGrownEnd[BranchIndex]);
			NumGrownBranches += BranchGrownStart[BranchIndex] != INDEX_NONE ? 1 : 0;
		}

		if (NumGrownBranches == 0)
		{
			UE_CLOGF(NumGrownPoints > 0, LogProceduralVegetation, Warning,
				"AppendGrownGeometry: %d skeleton point(s) are grown beyond the imported mesh but no branch classified as grown "
				"(bind pose has %d frame(s), skeleton has %d point(s) / %d branch(es)).",
				NumGrownPoints, BindFrames.Num(), BudNumbers.Num(), NumBranches);
			return;
		}

		TArray<FLocalDynamicMeshData>& MeshesData = InOutMeshesData;

		TBitArray<> DiscardedMeshedPoints;
		GetLocalDynamicMeshData(InBaseSkeleton, InPlantProfileCollection, MeshBuilderParams, InLODParams, InSharedData,
			MeshesData, DiscardedMeshedPoints);
		if (MeshesData.Num() == 0)
		{
			return;
		}

		TBitArray<> GrownMeshedPoints(false, InOutMeshedPoints.Num());

		// Grown faces carry MeshBuilder ATLAS UVs, so they must use the MeshBuilder atlas material: pairing them
		// with the imported bark material samples the wrong atlas region and shows as a seam. One entry per slot.
		const auto& MaterialSetups = MeshBuilderParams.MaterialDetails.MaterialSetups;
		const FName MaterialPathAttributeName("MaterialPath");
		TManagedArray<FString>* MaterialPaths = OutGeometryCollection.FindOrAddAttributeTyped<FString>(MaterialPathAttributeName, FGeometryCollection::MaterialGroup);
		TMap<int32, int32> SetupToCollectionMaterial;
		auto ResolveMaterial = [&](const int32 SetupIndex) -> int32
		{
			if (const int32* Found = SetupToCollectionMaterial.Find(SetupIndex))
			{
				return *Found;
			}
			FString Path;
			if (MaterialSetups.IsValidIndex(SetupIndex) && MaterialSetups[SetupIndex].Material)
			{
				Path = MaterialSetups[SetupIndex].Material->GetPathName();
			}
			int32 CollectionIndex = INDEX_NONE;
			for (int32 MaterialIndex = 0; MaterialIndex < MaterialPaths->Num(); ++MaterialIndex)
			{
				if ((*MaterialPaths)[MaterialIndex] == Path)
				{
					CollectionIndex = MaterialIndex;
					break;
				}
			}
			if (CollectionIndex == INDEX_NONE)
			{
				CollectionIndex = OutGeometryCollection.AddElements(1, FGeometryCollection::MaterialGroup);
				(*MaterialPaths)[CollectionIndex] = Path;
			}
			SetupToCollectionMaterial.Add(SetupIndex, CollectionIndex);
			return CollectionIndex;
		};

		// One overlay element per vertex reproduces the normal path exactly (it already bakes ring seams as
		// duplicate vertices). Only triangles lying entirely in a branch's grown region are kept.
		UE::Geometry::FDynamicMesh3 GrownMesh;
		GrownMesh.EnableAttributes();
		GrownMesh.Attributes()->SetNumUVLayers(3);
		GrownMesh.Attributes()->EnableMaterialID();
		UE::Geometry::FDynamicMeshNormalOverlay* NormalOverlay = GrownMesh.Attributes()->PrimaryNormals();
		UE::Geometry::FDynamicMeshUVOverlay* UV0 = GrownMesh.Attributes()->GetUVLayer(0);
		UE::Geometry::FDynamicMeshUVOverlay* UV1 = GrownMesh.Attributes()->GetUVLayer(1);
		UE::Geometry::FDynamicMeshUVOverlay* UV2 = GrownMesh.Attributes()->GetUVLayer(2);
		UE::Geometry::FDynamicMeshMaterialAttribute* MaterialIDAttr = GrownMesh.Attributes()->GetMaterialID();

		// Overlay element ids, indexed by dynamic-mesh vertex id (vertex ids are sequential from AppendVertex).
		TArray<int32> NormalElem;
		TArray<int32> UV0Elem;
		TArray<int32> UV1Elem;
		TArray<int32> UV2Elem;
		// Provenance per GrownMesh vertex id, kept in lockstep with the overlay-element arrays above (one entry per
		// AppendVertex). Copied into the collection's MeshPartType attribute at the end of this function.
		TArray<uint8> GrownVertexPartType;
		TArray<int32> GrownVertexBranchIds;
		TArray<int32> GrownVertexBranchPointIds;
		bool bAnyGrown = false;

		const PV::FVerticesBranchIdsAttributeConstView ImportedBranchIds = PV::FVerticesBranchIdsAttribute::FindAttribute(OutGeometryCollection);
		const PV::FVerticesBranchPointIdsAttributeConstView ImportedBranchPointIds =
			PV::FVerticesBranchPointIdsAttribute::FindAttribute(OutGeometryCollection);

		// Group imported verts by DOMINANT bind bud: the group for a branch's boundary bud is its last imported ring,
		// the open loop to bridge. Read from OutGeometryCollection - post-deform, and the cull pass reindexed it.
		const PV::FBindBudNumbersAttributeConstView WeldBudNumbers = PV::FBindBudNumbersAttribute::FindAttribute(OutGeometryCollection);
		const PV::FBindWeightsAttributeConstView WeldWeights = PV::FBindWeightsAttribute::FindAttribute(OutGeometryCollection);
		TMap<int32, TArray<int32>> BoundaryBudToImportedVerts;
		if (WeldBudNumbers && WeldWeights)
		{
			const int32 NumImportedVerts = OutGeometryCollection.Vertex.Num();
			for (int32 VertexIndex = 0; VertexIndex < NumImportedVerts; ++VertexIndex)
			{
				if (!WeldBudNumbers.IsValidIndex(VertexIndex))
				{
					continue;
				}
				const int32 DominantBud = PV::MeshBuilder::Internal::FindDominantBud(WeldBudNumbers[VertexIndex], WeldWeights[VertexIndex]);
				if (DominantBud != INDEX_NONE)
				{
					BoundaryBudToImportedVerts.FindOrAdd(DominantBud).Add(VertexIndex);
				}
			}
		}

		// Imported vertex -> touching faces, built while OutGeometryCollection is still imported-only. Lets the blend
		// snap below project onto the true imported SURFACE instead of a mean-radius circle (non-circular sections).
		const int32 NumImportedVerts = OutGeometryCollection.Vertex.Num();
		const TManagedArray<FIntVector>& ImportedIndices = OutGeometryCollection.Indices;
		TArray<TArray<int32>> ImportedVertToFaces;
		ImportedVertToFaces.SetNum(NumImportedVerts);
		for (int32 FaceIndex = 0; FaceIndex < ImportedIndices.Num(); ++FaceIndex)
		{
			const FIntVector& Tri = ImportedIndices[FaceIndex];
			if (ImportedVertToFaces.IsValidIndex(Tri.X)) { ImportedVertToFaces[Tri.X].Add(FaceIndex); }
			if (ImportedVertToFaces.IsValidIndex(Tri.Y)) { ImportedVertToFaces[Tri.Y].Add(FaceIndex); }
			if (ImportedVertToFaces.IsValidIndex(Tri.Z)) { ImportedVertToFaces[Tri.Z].Add(FaceIndex); }
		}

		for (int32 BranchIndex = 0; BranchIndex < MeshesData.Num(); ++BranchIndex)
		{
			const FLocalDynamicMeshData& BranchMeshData = MeshesData[BranchIndex];
			if (BranchMeshData.Vertices.Num() == 0 || BranchMeshData.Triangles.Num() == 0)
			{
				continue;
			}

			// Grown region = this branch's points from the boundary ordinal onward, as a point-index set so the triangle
			// test below is a lookup. Scoped per branch so a fused root shared with a parent is classified on each side.
			const TArray<int32>& BranchPointList = SynthBranchFacade.GetPoints(BranchIndex);
			if (!BranchGrownStart.IsValidIndex(BranchIndex) || BranchGrownStart[BranchIndex] == INDEX_NONE)
			{
				continue;
			}
			const int32 GrownStart = BranchGrownStart[BranchIndex];
			const int32 GrownEnd = BranchGrownEnd[BranchIndex];

			// Start the grown tube EARLIER so it overlays the deformed imported surface and hides the seam. The region
			// is exactly the last imported segment; BlendStart fades the overlay in, and at 0 gates it off entirely.
			const FPVMeshBuilderImportBlendParams& BlendParams = MeshBuilderParams.ImportBlend;
			int32 EffectiveStart = GrownStart;
			if (BlendParams.bEnableBlend && GrownStart > 0 && BlendParams.BlendStart > KINDA_SMALL_NUMBER)
			{
				const int32 PreviousBud = BudNumbers.IsValidIndex(BranchPointList[GrownStart - 1]) ? BudNumbers[BranchPointList[GrownStart - 1]] : INDEX_NONE;
				int32 SecondLastRunStart = GrownStart - 1;
				while (SecondLastRunStart > 0)
				{
					const int32 PreviousPointIndex = BranchPointList[SecondLastRunStart - 1];
					const int32 Bud = BudNumbers.IsValidIndex(PreviousPointIndex) ? BudNumbers[PreviousPointIndex] : INDEX_NONE;
					if (Bud != PreviousBud)
					{
						break;
					}
					--SecondLastRunStart;
				}
				EffectiveStart = SecondLastRunStart;
			}
			// True only when the grown tube actually reaches back over the imported surface (a real overlap).
			const bool bDoOverlap = (EffectiveStart < GrownStart);

			// Span ends at GrownEnd, not the branch's raw end: points beyond it are a tip-instance graft's appended
			// trunk, which deforms itself and must not be tube-synthesized on top.
			TSet<int32> BranchGrownPoints;
			BranchGrownPoints.Reserve(GrownEnd - EffectiveStart + 1);
			for (int32 PointOrdinal = EffectiveStart; PointOrdinal <= GrownEnd; ++PointOrdinal)
			{
				BranchGrownPoints.Add(BranchPointList[PointOrdinal]);
			}

			// Points tagged "Blend" for provenance (PVDataVisualization): the overlay region, which collapses to the
			// boundary ring when !bDoOverlap. Everything else in BranchGrownPoints is "Generated".
			TSet<int32> BranchBlendPoints;
			for (int32 PointOrdinal = EffectiveStart; PointOrdinal <= GrownStart; ++PointOrdinal)
			{
				BranchBlendPoints.Add(BranchPointList[PointOrdinal]);
			}

			// Seam ring = the grown region's first point. Its bud is the imported boundary bud (resample keeps existing
			// buds), so it also selects the imported open-tip loop to bridge to.
			const int32 BoundaryPointIndex = BranchPointList[GrownStart];
			const int32 BoundaryBud = BudNumbers.IsValidIndex(BoundaryPointIndex) ? BudNumbers[BoundaryPointIndex] : INDEX_NONE;
			// UV.V anchor: subtract the seam V so the grown atlas cell boundary lands on the ring where grown geometry
			// first becomes visible, instead of mid-cell (a hard V jump). A true cross-fade needs a blend material.
			const int32 AnchorPointIndex = bDoOverlap ? BranchPointList[EffectiveStart] : BoundaryPointIndex;
			float SeamV = 0.0f;
			{
				double SeamVSum = 0.0;
				int32 SeamVCount = 0;
				for (const FLocalDynamicMeshData::FVertex& SourceVertex : BranchMeshData.Vertices)
				{
					if (FMath::RoundToInt(SourceVertex.PointIndex) == AnchorPointIndex)
					{
						SeamVSum += SourceVertex.UV.Y;
						++SeamVCount;
					}
				}
				if (SeamVCount > 0)
				{
					SeamV = static_cast<float>(SeamVSum / SeamVCount);
				}
			}

			// This branch's MeshBuilder MaterialSetups slot (BranchMeshData.MaterialID), resolved to a collection
			// MaterialGroup entry - matching the atlas UVs the synthesizer wrote for these faces.
			const int32 CollectionMaterial = ResolveMaterial(BranchMeshData.MaterialID);

			// Lazily map each source vertex to a dynamic-mesh vertex id, appending its overlay elements the
			// first time it is referenced by a kept triangle. Reset per branch (source indices are local).
			TArray<int32> LocalToVid;
			LocalToVid.Init(INDEX_NONE, BranchMeshData.Vertices.Num());
			auto GetVid = [&](const int32 LocalVertex) -> int32
			{
				if (LocalToVid[LocalVertex] != INDEX_NONE)
				{
					return LocalToVid[LocalVertex];
				}
				const FLocalDynamicMeshData::FVertex& Vertex = BranchMeshData.Vertices[LocalVertex];
				const int32 Vid = GrownMesh.AppendVertex(FVector(Vertex.Position));
				check(Vid == NormalElem.Num());
				NormalElem.Add(NormalOverlay->AppendElement(Vertex.Normal));
				UV0Elem.Add(UV0->AppendElement(FVector2f(Vertex.UV.X, Vertex.UV.Y - SeamV)));
				UV1Elem.Add(UV1->AppendElement(Vertex.UV1));
				UV2Elem.Add(UV2->AppendElement(Vertex.UV2));
				GrownVertexPartType.Add(static_cast<uint8>(
					BranchBlendPoints.Contains(FMath::RoundToInt(Vertex.PointIndex)) ? EPVMeshPartType::Blend : EPVMeshPartType::Generated));
				GrownVertexBranchIds.Add(Vertex.BranchIndex);
				GrownVertexBranchPointIds.Add(Vertex.BranchPointIndex);
				LocalToVid[LocalVertex] = Vid;
				return Vid;
			};

			for (const FIntVector4& Tri : BranchMeshData.Triangles)
			{
				const int32 LocalVertexA = Tri.X;
				const int32 LocalVertexB = Tri.Y;
				const int32 LocalVertexC = Tri.Z;
				if (!LocalToVid.IsValidIndex(LocalVertexA) || !LocalToVid.IsValidIndex(LocalVertexB) || !LocalToVid.IsValidIndex(LocalVertexC))
				{
					continue;
				}

				// Require ALL three vertices grown (not any) so the tube starts exactly at the boundary point and meets the
				// imported mesh instead of overlapping it by a segment. PointIndex is integral, so its float round-trip is exact.
				const bool bAllGrown =
					BranchGrownPoints.Contains(FMath::RoundToInt(BranchMeshData.Vertices[LocalVertexA].PointIndex)) &&
					BranchGrownPoints.Contains(FMath::RoundToInt(BranchMeshData.Vertices[LocalVertexB].PointIndex)) &&
					BranchGrownPoints.Contains(FMath::RoundToInt(BranchMeshData.Vertices[LocalVertexC].PointIndex));
				if (!bAllGrown)
				{
					continue;
				}

				const int32 VertexIdA = GetVid(LocalVertexA);
				const int32 VertexIdB = GetVid(LocalVertexB);
				const int32 VertexIdC = GetVid(LocalVertexC);
				const int32 Tid = GrownMesh.AppendTriangle(UE::Geometry::FIndex3i(VertexIdA, VertexIdB, VertexIdC));
				if (Tid < 0)
				{
					// Rejected as non-manifold/degenerate - skip; leaves only unused vertices behind.
					continue;
				}
				NormalOverlay->SetTriangle(Tid, UE::Geometry::FIndex3i(NormalElem[VertexIdA], NormalElem[VertexIdB], NormalElem[VertexIdC]));
				UV0->SetTriangle(Tid, UE::Geometry::FIndex3i(UV0Elem[VertexIdA], UV0Elem[VertexIdB], UV0Elem[VertexIdC]));
				UV1->SetTriangle(Tid, UE::Geometry::FIndex3i(UV1Elem[VertexIdA], UV1Elem[VertexIdB], UV1Elem[VertexIdC]));
				UV2->SetTriangle(Tid, UE::Geometry::FIndex3i(UV2Elem[VertexIdA], UV2Elem[VertexIdB], UV2Elem[VertexIdC]));
				MaterialIDAttr->SetValue(Tid, CollectionMaterial);
				bAnyGrown = true;

				for (const int32 LocalVertex : { LocalVertexA, LocalVertexB, LocalVertexC })
				{
					const int32 GrownPointIndex = FMath::RoundToInt(BranchMeshData.Vertices[LocalVertex].PointIndex);
					if (GrownMeshedPoints.IsValidIndex(GrownPointIndex))
					{
						GrownMeshedPoints[GrownPointIndex] = true;
					}
				}
			}

			// Pull BOTH rings onto a common center and mean radius across the overlap (t: 0 at overlap start -> 1 at the
			// junction) so they coincide ring-for-ring; otherwise thin grown rings hide inside the fatter imported mesh.
			if (bDoOverlap)
			{
				// Grown vids grouped by their skeleton point (collection point index).
				TMap<int32, TArray<int32>> RingVidsByPoint;
				for (int32 LocalVertexIndex = 0; LocalVertexIndex < LocalToVid.Num(); ++LocalVertexIndex)
				{
					if (LocalToVid[LocalVertexIndex] == INDEX_NONE)
					{
						continue;
					}
					RingVidsByPoint.FindOrAdd(FMath::RoundToInt(BranchMeshData.Vertices[LocalVertexIndex].PointIndex)).Add(LocalToVid[LocalVertexIndex]);
				}

				const int32 Span = FMath::Max(1, GrownStart - EffectiveStart);

				// Slide each overlay ring toward the junction so the overlay occupies only axis-param [1-BlendAmount, 1] and its
				// start lerps continuously with BlendStart. SegmentAxis is read before the conform below mutates positions.
				auto ImportedRingCentroid = [&](int32 PointOrdinal, FVector3f& OutCentroid) -> bool
				{
					const int32 PointIndex = BranchPointList[PointOrdinal];
					const int32 BudNumber = BudNumbers.IsValidIndex(PointIndex) ? BudNumbers[PointIndex] : INDEX_NONE;
					const TArray<int32>* ImportedVerts = (BudNumber != INDEX_NONE) ? BoundaryBudToImportedVerts.Find(BudNumber) : nullptr;
					if (!ImportedVerts || ImportedVerts->Num() == 0) { return false; }
					FVector3f Accumulated = FVector3f::ZeroVector;
					for (int32 ImportedVertexIndex : *ImportedVerts) { Accumulated += OutGeometryCollection.Vertex[ImportedVertexIndex]; }
					OutCentroid = Accumulated / static_cast<float>(ImportedVerts->Num());
					return true;
				};
				FVector3f SegmentStartCentroid, SegmentEndCentroid;
				FVector3f SegmentAxis = FVector3f::ZeroVector;
				if (ImportedRingCentroid(EffectiveStart, SegmentStartCentroid) && ImportedRingCentroid(GrownStart, SegmentEndCentroid))
				{
					SegmentAxis = SegmentEndCentroid - SegmentStartCentroid;
				}

				for (int32 PointOrdinal = EffectiveStart; PointOrdinal <= GrownStart; ++PointOrdinal)
				{
					const int32 PointIndex = BranchPointList[PointOrdinal];
					const int32 Bud = BudNumbers.IsValidIndex(PointIndex) ? BudNumbers[PointIndex] : INDEX_NONE;
					const TArray<int32>* Ring = RingVidsByPoint.Find(PointIndex);
					const TArray<int32>* ImportedVerts = (Bud != INDEX_NONE) ? BoundaryBudToImportedVerts.Find(Bud) : nullptr;

					// Grown ring centroid + mean radius.
					FVector3f GrownCentroid = FVector3f::ZeroVector;
					double GrownRadius = 0.0;
					const bool bHaveGrown = (Ring && Ring->Num() > 0);
					if (bHaveGrown)
					{
						for (int32 Vid : *Ring) { GrownCentroid += FVector3f(GrownMesh.GetVertex(Vid)); }
						GrownCentroid /= static_cast<float>(Ring->Num());
						for (int32 Vid : *Ring) { GrownRadius += (FVector3f(GrownMesh.GetVertex(Vid)) - GrownCentroid).Size(); }
						GrownRadius /= Ring->Num();
					}

					// Imported ring centroid + mean radius (deformed positions).
					FVector3f ImportedCentroid = FVector3f::ZeroVector;
					double ImportedRadius = 0.0;
					const bool bHaveImported = (ImportedVerts && ImportedVerts->Num() > 0);
					if (bHaveImported)
					{
						for (int32 ImportedVertexIndex : *ImportedVerts) { ImportedCentroid += OutGeometryCollection.Vertex[ImportedVertexIndex]; }
						ImportedCentroid /= static_cast<float>(ImportedVerts->Num());
						for (int32 ImportedVertexIndex : *ImportedVerts) { ImportedRadius += (OutGeometryCollection.Vertex[ImportedVertexIndex] - ImportedCentroid).Size(); }
						ImportedRadius /= ImportedVerts->Num();
					}

					// BaseAlpha: 0 at the second-last imported point, 1 at the junction. The slid axis-param
					// u = (1-BlendAmount) + BlendAmount*BaseAlpha is monotonic in BaseAlpha, so rings never invert.
					const float BaseAlpha = FMath::Clamp(static_cast<float>(PointOrdinal - EffectiveStart) / static_cast<float>(Span), 0.0f, 1.0f);
					const float BlendAmount = FMath::Clamp(BlendParams.BlendStart, 0.0f, 1.0f);
					const float Alpha = FMath::Clamp(BaseAlpha * BlendAmount, 0.0f, 1.0f);
					const float SlideAmount = (1.0f - BlendAmount) * (1.0f - BaseAlpha);
					const FVector3f SlideDelta = SegmentAxis * SlideAmount;

					// Common center + target radius. If one side is missing/degenerate, fall back to the other so
					// we never conform toward a zero/garbage target (and leave the present side unchanged).
					const bool bGrownValid = bHaveGrown && GrownRadius > KINDA_SMALL_NUMBER;
					const bool bImportedValid = bHaveImported && ImportedRadius > KINDA_SMALL_NUMBER;
					FVector3f Center;
					double TargetRadius;
					if (bGrownValid && bImportedValid)
					{
						Center = FMath::Lerp(ImportedCentroid, GrownCentroid, Alpha);
						TargetRadius = FMath::Lerp(ImportedRadius, GrownRadius, static_cast<double>(Alpha));
					}
					else if (bGrownValid)
					{
						Center = GrownCentroid;
						TargetRadius = GrownRadius;
					}
					else if (bImportedValid)
					{
						Center = ImportedCentroid;
						TargetRadius = ImportedRadius;
					}
					else
					{
						continue;
					}

					if (bGrownValid)
					{
						// Keep the grown ring's own center (Pass 2 re-snaps it onto the imported surface anyway) but slide it
						// toward the junction; only the radius conforms toward TargetRadius.
						const float Scale = static_cast<float>(TargetRadius / GrownRadius);
						const FVector3f GrownCenter = GrownCentroid + SlideDelta;
						for (int32 Vid : *Ring)
						{
							const FVector3f Position = FVector3f(GrownMesh.GetVertex(Vid));
							GrownMesh.SetVertex(Vid, FVector(GrownCenter + (Position - GrownCentroid) * Scale));
						}
					}
					if (bImportedValid)
					{
						const float Scale = static_cast<float>(TargetRadius / ImportedRadius);
						for (int32 ImportedVertexIndex : *ImportedVerts)
						{
							const FVector3f Position = OutGeometryCollection.Vertex[ImportedVertexIndex];
							OutGeometryCollection.Vertex[ImportedVertexIndex] = Center + (Position - ImportedCentroid) * Scale;
						}
					}
				}

				// Pass 2: mean-radius rings still diverge from a non-circular imported contour, leaving a gap. Project each
				// overlap-ring vertex onto the closest point of a nearby imported face, after the conform pass above.
				for (int32 PointOrdinal = EffectiveStart; PointOrdinal <= GrownStart; ++PointOrdinal)
				{
					const TArray<int32>* Ring = RingVidsByPoint.Find(BranchPointList[PointOrdinal]);
					if (!Ring || Ring->Num() == 0)
					{
						continue;
					}

					// Candidates from EVERY bud in the segment, not just neighbours: the longitudinal slide moves a ring away
					// from its own bud, so it must be able to land on imported surface anywhere along the segment.
					TSet<int32> CandidateFaces;
					for (int32 NeighbourOrdinal = EffectiveStart; NeighbourOrdinal <= GrownStart; ++NeighbourOrdinal)
					{
						const int32 NeighbourPointIndex = BranchPointList[NeighbourOrdinal];
						const int32 NeighbourBud = BudNumbers.IsValidIndex(NeighbourPointIndex) ? BudNumbers[NeighbourPointIndex] : INDEX_NONE;
						const TArray<int32>* NeighbourVerts = (NeighbourBud != INDEX_NONE) ? BoundaryBudToImportedVerts.Find(NeighbourBud) : nullptr;
						if (!NeighbourVerts)
						{
							continue;
						}
						for (int32 ImportedVertexIndex : *NeighbourVerts)
						{
							if (ImportedVertToFaces.IsValidIndex(ImportedVertexIndex))
							{
								CandidateFaces.Append(ImportedVertToFaces[ImportedVertexIndex]);
							}
						}
					}
					if (CandidateFaces.Num() == 0)
					{
						continue;
					}

					// Ring centroid (post-conform) for the small outward bias.
					FVector3f RingCentroid = FVector3f::ZeroVector;
					for (int32 Vid : *Ring) { RingCentroid += FVector3f(GrownMesh.GetVertex(Vid)); }
					RingCentroid /= static_cast<float>(Ring->Num());

					for (int32 Vid : *Ring)
					{
						const FVector GrownPosition(FVector3f(GrownMesh.GetVertex(Vid)));
						FVector BestSurfacePoint = GrownPosition;
						double BestDistSq = TNumericLimits<double>::Max();
						for (int32 FaceIndex : CandidateFaces)
						{
							const FIntVector& Tri = ImportedIndices[FaceIndex];
							const FVector VertexA(OutGeometryCollection.Vertex[Tri.X]);
							const FVector VertexB(OutGeometryCollection.Vertex[Tri.Y]);
							const FVector VertexC(OutGeometryCollection.Vertex[Tri.Z]);
							const FVector SurfacePoint = FMath::ClosestPointOnTriangleToPoint(GrownPosition, VertexA, VertexB, VertexC);
							const double DistSq = FVector::DistSquared(GrownPosition, SurfacePoint);
							if (DistSq < BestDistSq)
							{
								BestDistSq = DistSq;
								BestSurfacePoint = SurfacePoint;
							}
						}
						// Bias the surface target 1% outward from the ring centroid so the grown surface covers
						// the imported one instead of coinciding with it (avoids z-fighting / imported pokethrough).
						FVector3f Target = FVector3f(BestSurfacePoint);
						Target = RingCentroid + (Target - RingCentroid) * 1.01f;
						GrownMesh.SetVertex(Vid, FVector(Target));
					}
				}
			}

			// Bridge the imported open-tip loop to this grown tube's first ring to close the seam. Skipped when blending
			// (the overlay already covers it); any degenerate case just skips, leaving the pre-existing unwelded look.
			const TArray<int32>* ImportedLoopPtr = (BoundaryBud != INDEX_NONE) ? BoundaryBudToImportedVerts.Find(BoundaryBud) : nullptr;
			TArray<int32> GrownRingVids;
			for (int32 LocalVertexIndex = 0; LocalVertexIndex < LocalToVid.Num(); ++LocalVertexIndex)
			{
				if (LocalToVid[LocalVertexIndex] != INDEX_NONE && FMath::RoundToInt(BranchMeshData.Vertices[LocalVertexIndex].PointIndex) == BoundaryPointIndex)
				{
					GrownRingVids.Add(LocalToVid[LocalVertexIndex]);
				}
			}
			if (!bDoOverlap && ImportedLoopPtr && ImportedLoopPtr->Num() >= 3 && GrownRingVids.Num() >= 3)
			{
				const TArray<int32>& ImportedLoop = *ImportedLoopPtr;

				// Grown ring centroid + tube axis. The axis only defines the plane both loops are sorted around, so its sign
				// is irrelevant; fall back to the imported->grown direction, then skip if still degenerate.
				FVector3f GrownCentroid = FVector3f::ZeroVector;
				for (int32 Vid : GrownRingVids) { GrownCentroid += FVector3f(GrownMesh.GetVertex(Vid)); }
				GrownCentroid /= static_cast<float>(GrownRingVids.Num());
				FVector3f ImportedCentroid = FVector3f::ZeroVector;
				for (int32 ImportedVertexIndex : ImportedLoop) { ImportedCentroid += OutGeometryCollection.Vertex[ImportedVertexIndex]; }
				ImportedCentroid /= static_cast<float>(ImportedLoop.Num());

				FVector3f Axis = FVector3f::ZeroVector;
				if (GrownStart + 1 < BranchPointList.Num())
				{
					const int32 NextPointIndex = BranchPointList[GrownStart + 1];
					FVector3f NextRingCentroid = FVector3f::ZeroVector;
					int32 NextRingCount = 0;
					for (int32 LocalVertexIndex = 0; LocalVertexIndex < LocalToVid.Num(); ++LocalVertexIndex)
					{
						if (LocalToVid[LocalVertexIndex] != INDEX_NONE && FMath::RoundToInt(BranchMeshData.Vertices[LocalVertexIndex].PointIndex) == NextPointIndex)
						{
							NextRingCentroid += FVector3f(GrownMesh.GetVertex(LocalToVid[LocalVertexIndex]));
							++NextRingCount;
						}
					}
					if (NextRingCount > 0)
					{
						NextRingCentroid /= static_cast<float>(NextRingCount);
						Axis = NextRingCentroid - GrownCentroid;
					}
				}
				if (Axis.SizeSquared() < KINDA_SMALL_NUMBER)
				{
					Axis = GrownCentroid - ImportedCentroid;
				}
				if (Axis.Normalize())
				{
					// Orthonormal basis in the ring plane, shared by both loops so their angles are comparable.
					const FVector3f ReferenceAxis = (FMath::Abs(Axis.X) < 0.9f) ? FVector3f(1.0f, 0.0f, 0.0f) : FVector3f(0.0f, 1.0f, 0.0f);
					FVector3f BasisU = ReferenceAxis - Axis * FVector3f::DotProduct(ReferenceAxis, Axis);
					if (BasisU.Normalize())
					{
						const FVector3f BasisV = FVector3f::CrossProduct(Axis, BasisU);
						auto AngleOf = [&](const FVector3f& Position, const FVector3f& Center) -> float
						{
							const FVector3f Delta = Position - Center;
							return FMath::Atan2(FVector3f::DotProduct(Delta, BasisV), FVector3f::DotProduct(Delta, BasisU));
						};

						// Sort grown ring vids and imported loop verts by angle around the shared axis.
						TArray<int32> GrownRing = GrownRingVids;
						GrownRing.Sort([&](const int32& VertexIdA, const int32& VertexIdB)
						{
							return AngleOf(FVector3f(GrownMesh.GetVertex(VertexIdA)), GrownCentroid) < AngleOf(FVector3f(GrownMesh.GetVertex(VertexIdB)), GrownCentroid);
						});
						TArray<int32> ImportedRing = ImportedLoop;
						ImportedRing.Sort([&](const int32& VertexIdA, const int32& VertexIdB)
						{
							return AngleOf(OutGeometryCollection.Vertex[VertexIdA], ImportedCentroid) < AngleOf(OutGeometryCollection.Vertex[VertexIdB], ImportedCentroid);
						});

						// Append the imported-loop verts to the grown mesh (V=0 so the collar matches the seam ring). Overlay-element
						// arrays must stay in lockstep with vertex ids - the invariant GetVid relies on (NormalElem.Num() == vid).
						TArray<int32> ImportedLoopVids;
						ImportedLoopVids.Reserve(ImportedRing.Num());
						for (int32 ImportedVertexIndex : ImportedRing)
						{
							const FVector3f ImportedPosition = OutGeometryCollection.Vertex[ImportedVertexIndex];
							const FVector3f ImportedNormal = OutGeometryCollection.Normal.IsValidIndex(ImportedVertexIndex) ? OutGeometryCollection.Normal[ImportedVertexIndex] : Axis;
							const int32 Vid = GrownMesh.AppendVertex(FVector(ImportedPosition));
							check(Vid == NormalElem.Num());
							NormalElem.Add(NormalOverlay->AppendElement(ImportedNormal));
							UV0Elem.Add(UV0->AppendElement(FVector2f(0.0f, 0.0f)));
							UV1Elem.Add(UV1->AppendElement(FVector2f(0.0f, 0.0f)));
							UV2Elem.Add(UV2->AppendElement(FVector2f(0.0f, 0.0f)));
							// Seam-bridge collar vertex: duplicates the imported-surface loop to hide the gap, so
							// it's provenance-tagged Blend regardless of the branch's blend-region classification.
							GrownVertexPartType.Add(static_cast<uint8>(EPVMeshPartType::Blend));
							GrownVertexBranchIds.Add(
								ImportedBranchIds.IsValidIndex(ImportedVertexIndex) ? ImportedBranchIds[ImportedVertexIndex] : INDEX_NONE);
							GrownVertexBranchPointIds.Add(
								ImportedBranchPointIds.IsValidIndex(ImportedVertexIndex) ? ImportedBranchPointIds[ImportedVertexIndex] : INDEX_NONE);
							ImportedLoopVids.Add(Vid);
						}

						auto AddBridgeTri = [&](const int32 VertexId0, const int32 VertexId1, const int32 VertexId2)
						{
							const int32 Tid = GrownMesh.AppendTriangle(UE::Geometry::FIndex3i(VertexId0, VertexId1, VertexId2));
							if (Tid < 0)
							{
								return;
							}
							NormalOverlay->SetTriangle(Tid, UE::Geometry::FIndex3i(NormalElem[VertexId0], NormalElem[VertexId1], NormalElem[VertexId2]));
							UV0->SetTriangle(Tid, UE::Geometry::FIndex3i(UV0Elem[VertexId0], UV0Elem[VertexId1], UV0Elem[VertexId2]));
							UV1->SetTriangle(Tid, UE::Geometry::FIndex3i(UV1Elem[VertexId0], UV1Elem[VertexId1], UV1Elem[VertexId2]));
							UV2->SetTriangle(Tid, UE::Geometry::FIndex3i(UV2Elem[VertexId0], UV2Elem[VertexId1], UV2Elem[VertexId2]));
							MaterialIDAttr->SetValue(Tid, CollectionMaterial);
							bAnyGrown = true;
						};

						// Advance whichever loop's next vertex has the smaller unwrapped angle, so the strip follows the tighter loop
						// and never crosses itself; NumGrownRing + NumImportedRing triangles close the full collar.
						const int32 NumGrownRing = GrownRing.Num();
						const int32 NumImportedRing = ImportedRing.Num();
						const auto GrownAngleAt = [&](int32 Index) { return AngleOf(FVector3f(GrownMesh.GetVertex(GrownRing[Index % NumGrownRing])), GrownCentroid) + 2.0f * PI * static_cast<float>(Index / NumGrownRing); };
						const auto ImportedAngleAt = [&](int32 Index) { return AngleOf(OutGeometryCollection.Vertex[ImportedRing[Index % NumImportedRing]], ImportedCentroid) + 2.0f * PI * static_cast<float>(Index / NumImportedRing); };
						int32 GrownCursor = 0, ImportedCursor = 0;
						for (int32 Step = 0; Step < NumGrownRing + NumImportedRing; ++Step)
						{
							bool bAdvanceGrown;
							if (GrownCursor >= NumGrownRing) { bAdvanceGrown = false; }
							else if (ImportedCursor >= NumImportedRing) { bAdvanceGrown = true; }
							else { bAdvanceGrown = GrownAngleAt(GrownCursor + 1) <= ImportedAngleAt(ImportedCursor + 1); }
							if (bAdvanceGrown)
							{
								AddBridgeTri(GrownRing[GrownCursor % NumGrownRing], GrownRing[(GrownCursor + 1) % NumGrownRing], ImportedLoopVids[ImportedCursor % NumImportedRing]);
								++GrownCursor;
							}
							else
							{
								AddBridgeTri(GrownRing[GrownCursor % NumGrownRing], ImportedLoopVids[(ImportedCursor + 1) % NumImportedRing], ImportedLoopVids[ImportedCursor % NumImportedRing]);
								++ImportedCursor;
							}
						}
					}
				}
			}
		}

		if (NumGrownPoints > 0 && GrownMesh.TriangleCount() == 0)
		{
			// The skeleton grew past the imported mesh but nothing was synthesized, so the Mesh Builder emits only
			// the deformed imported geometry - the grown branches are silently missing.
			UE_LOGF(LogProceduralVegetation, Warning,
				"AppendGrownGeometry: %d skeleton point(s) are grown beyond the imported mesh across %d branch(es), "
				"but no grown geometry was synthesized (bind pose has %d frame(s), skeleton has %d point(s) / %d branch(es)).",
				NumGrownPoints, NumGrownBranches, BindFrames.Num(), BudNumbers.Num(), NumBranches);
		}
		else
		{
			UE_LOGF(LogProceduralVegetation, Verbose,
				"AppendGrownGeometry: synthesized %d triangle(s) for %d grown branch(es) (%d grown point(s)).",
				GrownMesh.TriangleCount(), NumGrownBranches, NumGrownPoints);
		}

		if (bAnyGrown && GrownMesh.TriangleCount() > 0)
		{
			// Not PV::ImportHelper::AddDynamicMeshToCollection: its RemoveGroup + CopyTo is only safe on a plain
			// FManagedArrayCollection and would destroy TransformToGeometryIndex here. bAllowAppendAsRoot adds a root.
			UE::Geometry::FGeometryCollectionToDynamicMeshes::FToCollectionOptions AppendOptions;
			AppendOptions.bAllowAppendAsRoot = true;
			UE::Geometry::FGeometryCollectionToDynamicMeshes::AppendMeshToCollection(
				OutGeometryCollection, GrownMesh, FTransform::Identity, AppendOptions);

			// AppendMeshToCollection assigns one collection vertex per GrownMesh vertex id in ascending order from
			// NumImportedVerts (one overlay element per layer each, so none can split), giving this 1:1 mapping.
			if (TManagedArray<uint8>* MeshPartTypeAttr = OutGeometryCollection.FindOrAddAttributeTyped<uint8>(
				PV::AttributeNames::MeshPartType, FGeometryCollection::VerticesGroup))
			{
				for (int32 Index = 0; Index < GrownVertexPartType.Num(); ++Index)
				{
					const int32 CollectionIndex = NumImportedVerts + Index;
					if (MeshPartTypeAttr->IsValidIndex(CollectionIndex))
					{
						(*MeshPartTypeAttr)[CollectionIndex] = GrownVertexPartType[Index];
					}
				}
			}

			const PV::FVerticesBranchIdsAttributeView GrownBranchIds =
				PV::FVerticesBranchIdsAttribute::AddAttribute(OutGeometryCollection, INDEX_NONE);
			const PV::FVerticesBranchPointIdsAttributeView GrownBranchPointIds =
				PV::FVerticesBranchPointIdsAttribute::AddAttribute(OutGeometryCollection, INDEX_NONE);
			for (int32 Index = 0; Index < GrownVertexBranchIds.Num(); ++Index)
			{
				const int32 CollectionIndex = NumImportedVerts + Index;
				if (GrownBranchIds.IsValidIndex(CollectionIndex) && GrownBranchPointIds.IsValidIndex(CollectionIndex))
				{
					GrownBranchIds[CollectionIndex] = GrownVertexBranchIds[Index];
					GrownBranchPointIds[CollectionIndex] = GrownVertexBranchPointIds[Index];
				}
			}

			InOutMeshedPoints.CombineWithBitwiseOR(GrownMeshedPoints, EBitwiseOperatorFlags::MaintainSize);
		}
	}

namespace PV::MeshBuilder::Internal
{
	// Diagnostic only: flipping caps from Imported to Blend isolates them in "Mesh - Blend only", answering
	// "did a cap land on THIS hole?" directly. TODO: remove along with the PV HoleFill warning logs.
	static bool GPVHoleFillShowCaps = false;
	static FAutoConsoleVariableRef CVarPVHoleFillShowCaps(
		TEXT("pv.HoleFill.ShowCaps"),
		GPVHoleFillShowCaps,
		TEXT("Tag generated hole-cap geometry as Blend instead of Imported so it can be isolated in the viewport."),
		ECVF_Default);

	// bFillHoles and bRestoreIntactShells were CVars; they are node settings (FPVMeshBuilderImportCullParams)
	// because they are per-plant authoring decisions and a CVar cannot be saved with the graph or cooked.

	// Finer-grained companion to the intact-shell rule, for fused junctions where a per-shell fraction is blind
	// (see its use site). TODO: fold into node settings, or hard-enable, once confirmed.
	static bool GPVCullRestoreSeverance = true;
	static FAutoConsoleVariableRef CVarPVCullRestoreSeverance(
		TEXT("pv.Cull.RestoreSeverance"),
		GPVCullRestoreSeverance,
		TEXT("Un-cull vertices whose removal would cut a branch in two, so a cull can only ever detach a "
			 "terminal piece and never sever a surface that continues past the gap."),
		ECVF_Default);

	// One edge of a socket rim, already wound for an outward-facing cap (see FindCullExposedHoles).
	struct FPVCapEdge
	{
		int32 CanonFrom = INDEX_NONE;	// position-welded index the cap edge leaves
		int32 CanonTo = INDEX_NONE;		// position-welded index it arrives at
		int32 VertFrom = INDEX_NONE;	// real collection vertex to use for CanonFrom on THIS edge
		int32 VertTo = INDEX_NONE;		// real collection vertex to use for CanonTo on THIS edge
		int32 Face = INDEX_NONE;		// the surviving face that exposed this edge
	};

	// A closed rim, i.e. one hole to patch.
	struct FPVHoleLoop
	{
		TArray<FPVCapEdge> Edges;
		int32 MaterialID = 0;
	};

	// One skipped rim, kept only so the log can describe the biggest thing this pass declined to patch.
	struct FPVRimReport
	{
		int32 NumEdges = 0;
		int32 NumNewlyExposed = 0;
		FVector3f Centroid = FVector3f::ZeroVector;
	};

	// The biggest cap this pass actually built: the visible sockets are the big ones, so this says whether the
	// cap that landed there was domed or flat and how far its apex moved - unanswerable from a triangle count.
	struct FPVCapReport
	{
		int32 NumEdges = 0;
		FVector3f Centroid = FVector3f::ZeroVector;
		float MeanRadius = 0.0f;
		float NormalCoherence = 0.0f;	// 0 = rim normals cancel (tube cut), 1 = all parallel (flat wall)
		float Lift = 0.0f;
		int32 NumRings = 0;				// 0 = flat fan, >0 = tessellated dome

		// Pass-wide: how many caps the geometric orientation test pointed opposite to the rim's shading normals.
		// Non-zero means the normal-only test had been inverting caps into the surface (a dark socket).
		int32 NumAxisDisagreements = 0;

		// Pass-wide: caps wound backwards to face the way their axis points. An inside-out cap is invisible to the
		// renderer but present in wireframe, so this is the only number that tells the two apart from a log.
		int32 NumWindingReversals = 0;

		// Pass-wide: caps that got no dome because the curvature fit gave too little lift. These can still read as
		// a dent - a lift-free disc across a curved branch sits on a chord of it, below its surface.
		int32 NumFlatFans = 0;

		// Pass-wide: caps whose apex direction had to come from the rim's shading normals because the positional
		// orientation test could not commit. Those are the caps whose axis can still be inverted.
		int32 NumAxisAbstentions = 0;

		// Pass-wide: how many caps had their lift raised so the apex clears the rim's own highest point. High
		// counts mean the rims are saddles rather than the flat circles the sagitta formulas assume.
		int32 NumLiftsRaisedToRim = 0;

		// Pass-wide: how many vertices had their normal rebuilt from the post-cap topology. Covers the rims as
		// well as the patches, since the seam is only gone once both sides of it agree.
		int32 NumSeamVertsReshaded = 0;
	};

	// Why a rim was found but not patched. Split by stage so that a "capped 0" result says which stage to look
	// at instead of leaving the choice between "detection found nothing" and "the filter threw it all away".
	struct FPVHoleFillStats
	{
		int32 RimsUnclosed = 0;			// walked but never returned to its start - malformed neighbourhood
		int32 RimsPreExisting = 0;		// a boundary the source mesh already had, with nothing removed in its mouth
		int32 RimsUnplugged = 0;		// pre-existing, but the geometry that was filling it is being culled
		int32 LargestAcceptedEdges = 0;	// compare against the skipped rims below to see which bucket is wrong
		TArray<FPVRimReport> LargestSkipped;
	};

	uint64 MakePVEdgeKey(int32 InVertexA, int32 InVertexB)
	{
		const uint32 LowIndex = static_cast<uint32>(FMath::Min(InVertexA, InVertexB));
		const uint32 HighIndex = static_cast<uint32>(FMath::Max(InVertexA, InVertexB));
		return (static_cast<uint64>(HighIndex) << 32) | static_cast<uint64>(LowIndex);
	}

	/** Finds boundary loops the deform cull leaves exposed: rims it cut open (before/after edge counts) and
	 *  pre-existing rims it unplugged (spatial, at BIND POSE). Position-welded; run BEFORE RemoveElements. */
	void FindCullExposedHoles(
		const FGeometryCollection& InCollection,
		const TArray<FVector3f>& InBindPositions,
		const TBitArray<>& InFaceRemoved,
		TArray<FPVHoleLoop>& OutLoops,
		FPVHoleFillStats& OutStats)
	{
		const int32 NumVerts = InCollection.Vertex.Num();
		const int32 NumFaces = InCollection.Indices.Num();

		// Weld by exact position: the duplicates to collapse are render splits of one source vertex, and
		// DeformVertices is a pure function of (position, binding), so a distance tolerance would risk false merges.
		TArray<int32> VertToCanon;
		VertToCanon.SetNumUninitialized(NumVerts);
		{
			TMap<FVector3f, int32> PosToCanon;
			PosToCanon.Reserve(NumVerts);
			for (int32 VertexIndex = 0; VertexIndex < NumVerts; ++VertexIndex)
			{
				if (const int32* Existing = PosToCanon.Find(InCollection.Vertex[VertexIndex]))
				{
					VertToCanon[VertexIndex] = *Existing;
				}
				else
				{
					PosToCanon.Add(InCollection.Vertex[VertexIndex], VertexIndex);
					VertToCanon[VertexIndex] = VertexIndex;
				}
			}
		}

		// How many faces used each welded edge BEFORE the cull. An edge that is a boundary afterwards but had a
		// neighbour here is one this cull opened; an edge that was already at one was always a boundary.
		TMap<uint64, int32> EdgeCountAll;
		EdgeCountAll.Reserve(NumFaces * 2);

		// Surviving half-edges, indexed 3*Face+Corner and keyed by their DIRECTED welded pair. Keeping direction
		// is the whole point: it is what lets the rim be walked per-corner instead of per-vertex further down.
		TMap<uint64, int32> DirectedToHalfEdge;
		DirectedToHalfEdge.Reserve(NumFaces * 3);

		auto DirectedKey = [](int32 InCanonFrom, int32 InCanonTo) -> uint64
		{
			return (static_cast<uint64>(static_cast<uint32>(InCanonFrom)) << 32) | static_cast<uint64>(static_cast<uint32>(InCanonTo));
		};
		auto HalfEdgeTail = [&InCollection](int32 HalfEdge) { return InCollection.Indices[HalfEdge / 3][HalfEdge % 3]; };
		auto HalfEdgeHead = [&InCollection](int32 HalfEdge) { return InCollection.Indices[HalfEdge / 3][(HalfEdge % 3 + 1) % 3]; };
		auto NextInFace = [](int32 HalfEdge) { return (HalfEdge / 3) * 3 + (HalfEdge % 3 + 1) % 3; };

		for (int32 FaceIndex = 0; FaceIndex < NumFaces; ++FaceIndex)
		{
			const FIntVector& Tri = InCollection.Indices[FaceIndex];

			// A triangle whose welded corners collapse has no area. Letting it take part would give the fan rotation
			// below a corner with no twin, inventing a rim where the surface is closed - so drop it from both counts.
			bool bDegenerate = false;
			for (int32 EdgeIndex = 0; EdgeIndex < 3 && !bDegenerate; ++EdgeIndex)
			{
				bDegenerate = VertToCanon[Tri[EdgeIndex]] == VertToCanon[Tri[(EdgeIndex + 1) % 3]];
			}
			if (bDegenerate)
			{
				continue;
			}

			const bool bKept = !InFaceRemoved[FaceIndex];
			for (int32 EdgeIndex = 0; EdgeIndex < 3; ++EdgeIndex)
			{
				const int32 CanonA = VertToCanon[Tri[EdgeIndex]];
				const int32 CanonB = VertToCanon[Tri[(EdgeIndex + 1) % 3]];

				++EdgeCountAll.FindOrAdd(MakePVEdgeKey(CanonA, CanonB));
				if (bKept)
				{
					DirectedToHalfEdge.Add(DirectedKey(CanonA, CanonB), 3 * FaceIndex + EdgeIndex);
				}
			}
		}

		auto FindTwin = [&](int32 HalfEdge) -> int32
		{
			const int32* Twin = DirectedToHalfEdge.Find(DirectedKey(VertToCanon[HalfEdgeHead(HalfEdge)], VertToCanon[HalfEdgeTail(HalfEdge)]));
			return Twin ? *Twin : INDEX_NONE;
		};

		// Successor of a rim half-edge: rotate around its head vertex through twins until the rotation falls off the
		// surface. Per-corner handles PINCH vertices, and makes the successor a permutation - hence disjoint loops.
		constexpr int32 MaxFanRotations = 512;
		auto RimSuccessor = [&](int32 HalfEdge) -> int32
		{
			int32 Current = NextInFace(HalfEdge);
			for (int32 Rotation = 0; Rotation < MaxFanRotations; ++Rotation)
			{
				const int32 Twin = FindTwin(Current);
				if (Twin == INDEX_NONE)
				{
					return Current;
				}
				Current = NextInFace(Twin);
			}
			return INDEX_NONE;
		};

		// Bind-pose positions of everything the cull is about to remove, for the "was this rim plugged?" test. A
		// vertex shared with a surviving face still counts as removed: the question is where the geometry SAT.
		const bool bHaveBindPose = InBindPositions.Num() == NumVerts;
		TArray<FVector3f> RemovedBindPositions;
		if (bHaveBindPose)
		{
			TBitArray<> RemovedVert(false, NumVerts);
			for (int32 FaceIndex = 0; FaceIndex < NumFaces; ++FaceIndex)
			{
				if (InFaceRemoved[FaceIndex])
				{
					const FIntVector& Tri = InCollection.Indices[FaceIndex];
					RemovedVert[Tri.X] = true;
					RemovedVert[Tri.Y] = true;
					RemovedVert[Tri.Z] = true;
				}
			}
			RemovedBindPositions.Reserve(RemovedVert.CountSetBits());
			for (int32 VertexIndex = 0; VertexIndex < NumVerts; ++VertexIndex)
			{
				if (RemovedVert[VertexIndex])
				{
					RemovedBindPositions.Add(InBindPositions[VertexIndex]);
				}
			}
		}

		// Sizing the search by the rim's own mean radius keeps one constant honest from trunk socket to twig tip.
		// Slightly over 1 so a base ring seated proud still registers; erring long is cheap, erring short leaves a hole.
		constexpr float PlugSearchFactor = 1.25f;
		auto WasPluggedByRemovedGeometry = [&](const TArray<int32>& InLoopHalfEdges) -> bool
		{
			if (!bHaveBindPose || RemovedBindPositions.IsEmpty())
			{
				return false;
			}

			FVector3f Centroid = FVector3f::ZeroVector;
			for (const int32 HalfEdge : InLoopHalfEdges)
			{
				Centroid += InBindPositions[HalfEdgeTail(HalfEdge)];
			}
			Centroid /= static_cast<float>(InLoopHalfEdges.Num());

			float MeanRadius = 0.0f;
			for (const int32 HalfEdge : InLoopHalfEdges)
			{
				MeanRadius += FVector3f::Dist(InBindPositions[HalfEdgeTail(HalfEdge)], Centroid);
			}
			MeanRadius /= static_cast<float>(InLoopHalfEdges.Num());

			const float SearchRadiusSq = FMath::Square(MeanRadius * PlugSearchFactor);
			if (SearchRadiusSq <= UE_SMALL_NUMBER)
			{
				return false;	// collapsed rim - no mouth to plug
			}
			for (const FVector3f& RemovedPos : RemovedBindPositions)
			{
				if (FVector3f::DistSquared(RemovedPos, Centroid) <= SearchRadiusSq)
				{
					return true;
				}
			}
			return false;
		};

		// Only a runaway guard - a rim is bounded by the perimeter of the removed region, not by mesh size.
		constexpr int32 MaxLoopEdges = 65536;

		TSet<int32> VisitedHalfEdges;
		for (const TPair<uint64, int32>& Entry : DirectedToHalfEdge)
		{
			const int32 Start = Entry.Value;
			if (VisitedHalfEdges.Contains(Start) || FindTwin(Start) != INDEX_NONE)
			{
				continue;	// interior to the surviving surface, or already walked as part of another rim
			}

			TArray<int32> LoopHalfEdges;
			int32 Current = Start;
			bool bClosed = false;
			while (LoopHalfEdges.Num() < MaxLoopEdges)
			{
				LoopHalfEdges.Add(Current);
				VisitedHalfEdges.Add(Current);

				Current = RimSuccessor(Current);

				// Closing the loop must be tested BEFORE the visited test: Start was marked visited on the first pass, so
				// checking visited first rejects every loop at the moment it succeeds.
				if (Current == Start)
				{
					bClosed = true;
					break;
				}
				if (Current == INDEX_NONE || VisitedHalfEdges.Contains(Current))
				{
					break;	// only reachable on malformed input; loops are disjoint so this strands no other rim
				}
			}

			if (!bClosed || LoopHalfEdges.Num() < 3)
			{
				++OutStats.RimsUnclosed;
				continue;
			}

			// Rule 1 - did the cull cut this rim open? A majority rather than all edges, so a socket that breaks into
			// an existing tip opening is still recognised instead of abandoned over one shared edge.
			int32 NumNewlyExposed = 0;
			for (const int32 HalfEdge : LoopHalfEdges)
			{
				const int32* AllCount = EdgeCountAll.Find(MakePVEdgeKey(VertToCanon[HalfEdgeTail(HalfEdge)], VertToCanon[HalfEdgeHead(HalfEdge)]));
				if (AllCount && *AllCount >= 2)
				{
					++NumNewlyExposed;
				}
			}
			const bool bCullOpened = NumNewlyExposed * 2 >= LoopHalfEdges.Num();

			// Rule 2 - was it already a rim, but plugged by something the cull is removing? This is the case
			// the edge counts are blind to, and on this asset it is the overwhelming majority of them.
			const bool bWasPlugged = !bCullOpened && WasPluggedByRemovedGeometry(LoopHalfEdges);

			if (!bCullOpened && !bWasPlugged)
			{
				++OutStats.RimsPreExisting;

				FPVRimReport& Report = OutStats.LargestSkipped.AddDefaulted_GetRef();
				Report.NumEdges = LoopHalfEdges.Num();
				Report.NumNewlyExposed = NumNewlyExposed;
				for (const int32 HalfEdge : LoopHalfEdges)
				{
					Report.Centroid += InCollection.Vertex[HalfEdgeTail(HalfEdge)];
				}
				Report.Centroid /= static_cast<float>(LoopHalfEdges.Num());
				continue;
			}

			OutStats.RimsUnplugged += bWasPlugged ? 1 : 0;
			OutStats.LargestAcceptedEdges = FMath::Max(OutStats.LargestAcceptedEdges, LoopHalfEdges.Num());

			// Flip to cap winding: the hole is on the far side of the surviving triangles, so the cap must traverse the
			// rim the other way round. Reversing the walk and swapping each edge's ends does both and still chains.
			FPVHoleLoop& OutLoop = OutLoops.AddDefaulted_GetRef();
			const int32 SeedFace = LoopHalfEdges[0] / 3;
			OutLoop.MaterialID = InCollection.MaterialID.IsValidIndex(SeedFace) ? InCollection.MaterialID[SeedFace] : 0;
			OutLoop.Edges.Reserve(LoopHalfEdges.Num());
			for (int32 LoopEdgeIndex = LoopHalfEdges.Num() - 1; LoopEdgeIndex >= 0; --LoopEdgeIndex)
			{
				const int32 HalfEdge = LoopHalfEdges[LoopEdgeIndex];
				FPVCapEdge& Cap = OutLoop.Edges.AddDefaulted_GetRef();
				Cap.VertFrom = HalfEdgeHead(HalfEdge);
				Cap.VertTo = HalfEdgeTail(HalfEdge);
				Cap.CanonFrom = VertToCanon[Cap.VertFrom];
				Cap.CanonTo = VertToCanon[Cap.VertTo];
				Cap.Face = HalfEdge / 3;
			}
		}

		// Keep only the biggest few skipped rims - enough to say whether the filter is rejecting something
		// large, without dumping a line per open twig tip.
		OutStats.LargestSkipped.Sort([](const FPVRimReport& InLeft, const FPVRimReport& InRight) { return InLeft.NumEdges > InRight.NumEdges; });
		constexpr int32 MaxReportedSkips = 4;
		if (OutStats.LargestSkipped.Num() > MaxReportedSkips)
		{
			OutStats.LargestSkipped.SetNum(MaxReportedSkips);
		}
	}

	/** Builds the old-index to new-index map a RemoveElements call implies. Rims are found in pre-cull
	 *  indexing, so anything they recorded must be rewritten through this; removed elements map to INDEX_NONE. */
	void BuildRemovalRemap(const TArray<int32>& InSortedRemoved, int32 InNumOld, TArray<int32>& OutOldToNew)
	{
		OutOldToNew.SetNumUninitialized(InNumOld);
		int32 NextRemoval = 0;
		int32 RemovedSoFar = 0;
		for (int32 Index = 0; Index < InNumOld; ++Index)
		{
			if (NextRemoval < InSortedRemoved.Num() && InSortedRemoved[NextRemoval] == Index)
			{
				++NextRemoval;
				++RemovedSoFar;
				OutOldToNew[Index] = INDEX_NONE;
				continue;
			}
			OutOldToNew[Index] = Index - RemovedSoFar;
		}
	}

	/** Rewrites each rim edge's exposing-face index through the cull's face compaction - left unremapped it
	 *  silently names an unrelated triangle. Must run after the face removal and before the vertex removal. */
	void RemapHoleLoopFaces(TArray<FPVHoleLoop>& InOutLoops, const TArray<int32>& InSortedRemovedFaces, int32 InNumOldFaces)
	{
		TArray<int32> OldToNew;
		BuildRemovalRemap(InSortedRemovedFaces, InNumOldFaces, OldToNew);

		for (FPVHoleLoop& Loop : InOutLoops)
		{
			for (FPVCapEdge& Edge : Loop.Edges)
			{
				// A rim edge is by definition exposed by a surviving face, so this should never resolve to a removed one.
				// Fall back to INDEX_NONE rather than a stale index: the orientation tests skip invalid faces.
				Edge.Face = OldToNew.IsValidIndex(Edge.Face) ? OldToNew[Edge.Face] : INDEX_NONE;
			}
		}
	}

	/** Rewrites rim vertex indices through the cull's unreferenced-vertex compaction: RemoveElements
	 *  reindexes everything after each removed vertex, and the rims were found in pre-cull indexing. */
	void RemapHoleLoops(TArray<FPVHoleLoop>& InOutLoops, const TArray<int32>& InSortedRemovedVerts, int32 InNumOldVerts)
	{
		TArray<int32> OldToNew;
		BuildRemovalRemap(InSortedRemovedVerts, InNumOldVerts, OldToNew);

		for (FPVHoleLoop& Loop : InOutLoops)
		{
			for (FPVCapEdge& Edge : Loop.Edges)
			{
				Edge.VertFrom = OldToNew.IsValidIndex(Edge.VertFrom) ? OldToNew[Edge.VertFrom] : INDEX_NONE;
				Edge.VertTo = OldToNew.IsValidIndex(Edge.VertTo) ? OldToNew[Edge.VertTo] : INDEX_NONE;
			}
		}

		// Every rim vertex is referenced by the surviving face that exposed it, so none can have been dropped as
		// unreferenced - but a stale index would corrupt the index buffer, so verify and discard the rim instead.
		InOutLoops.RemoveAll([](const FPVHoleLoop& Loop)
		{
			return Loop.Edges.ContainsByPredicate([](const FPVCapEdge& Edge)
			{
				return Edge.VertFrom == INDEX_NONE || Edge.VertTo == INDEX_NONE;
			});
		});
	}

	/** Fans a cap over each rim, sharing the rim's own vertices so the patched surface is genuinely closed. */
	int32 AppendHoleCaps(FGeometryCollection& InOutCollection, const TArray<FPVHoleLoop>& InLoops, FPVCapReport& OutLargestCap)
	{
		if (InLoops.IsEmpty())
		{
			return 0;
		}

		// The caps are welded into the existing geometry rather than appended as their own transform, which only
		// works while the collection holds exactly one geometry (AddElements appends to the end of a group).
		if (InOutCollection.VertexCount.Num() != 1 || InOutCollection.FaceCount.Num() != 1)
		{
			return 0;
		}

		// A cap whose apex sits above a curvature radius this many times the rim's own radius is flat for all
		// practical purposes; past that the sagitta is sub-pixel and the fit is only amplifying noise.
		constexpr float MaxUsefulCurvatureRatio = 40.0f;

		// Rim-normal coherence, |sum(Ni)|/n, at or above which the rim counts as a socket in a curved wall.
		constexpr float WallRimCoherence = 0.5f;

		// A cut tube gets a rounded end, not a flat disc: a disc across the end of a branch is lit edge-on and goes
		// dark exactly where the branch stops. Well under a hemisphere, so a pruned twig ends bluntly.
		constexpr float TubeCapDomeFraction = 0.35f;

		// How far the ring of surface behind a rim has to sit off the rim's own plane, as a fraction of the rim
		// radius, before the geometric orientation test will commit to a sign (see the axis block below).
		constexpr float MinAxialSeparationFraction = 0.05f;

		// A dome shallower than this fraction of the rim radius is indistinguishable from a flat fan at the
		// scale these are seen, so it is not worth spending concentric rings on.
		constexpr float MinDomeFraction = 0.1f;

		// Concentric rings between rim and apex on a domed cap. A single fan to a lifted apex is a CONE and reads
		// as a spike on a 16-edge socket; two rings reads as a dome and costs ~2x the rim in vertices.
		constexpr int32 NumDomeRings = 2;

		// Everything about a cap must be worked out before anything is allocated: a domed cap carries concentric
		// rings of extra vertices and a flat one does not, so the element counts are unknown until the fit has run.
		struct FPVCapPlan
		{
			FVector3f Centroid = FVector3f::ZeroVector;
			FVector3f Axis = FVector3f::UpVector;			// unit, pointing out of the surface
			FVector3f SphereCentre = FVector3f::ZeroVector;	// only meaningful when NumRings > 0
			float SphereRadius = 0.0f;
			float MeanRadius = 0.0f;
			float NormalCoherence = 0.0f;
			float Lift = 0.0f;
			int32 NumRings = 0;
			bool bReverseWinding = false;					// rim order runs the wrong way round for this Axis
		};

		// Which way this mesh winds a front face. The engine is not self-consistent (GeometryCollection builds face
		// normals as Edge2^Edge1, CollectionRenderingFacade as AB^AC), so measure it against the authored normals.
		float ConventionScore = 0.0f;
		{
			const TManagedArray<FVector3f>& SrcVertices = InOutCollection.Vertex;
			const TManagedArray<FVector3f>& SrcNormals = InOutCollection.Normal;
			const TManagedArray<FIntVector>& SrcIndices = InOutCollection.Indices;

			for (const FPVHoleLoop& Loop : InLoops)
			{
				for (const FPVCapEdge& Edge : Loop.Edges)
				{
					if (!SrcIndices.IsValidIndex(Edge.Face))
					{
						continue;
					}
					const FIntVector& Tri = SrcIndices[Edge.Face];
					const FVector3f RightHanded = FVector3f::CrossProduct(
						SrcVertices[Tri.Y] - SrcVertices[Tri.X], SrcVertices[Tri.Z] - SrcVertices[Tri.X]).GetSafeNormal();
					const FVector3f Authored = (SrcNormals[Tri.X] + SrcNormals[Tri.Y] + SrcNormals[Tri.Z]).GetSafeNormal();
					ConventionScore += FVector3f::DotProduct(RightHanded, Authored);
				}
			}
		}
		const float ConventionSign = ConventionScore < 0.0f ? -1.0f : 1.0f;

		TArray<FPVCapPlan> Plans;
		Plans.Reserve(InLoops.Num());

		int32 NumNewVerts = 0;
		int32 NumNewFaces = 0;
		{
			const TManagedArray<FVector3f>& SrcVertices = InOutCollection.Vertex;
			const TManagedArray<FVector3f>& SrcNormals = InOutCollection.Normal;
			const TManagedArray<FIntVector>& SrcIndices = InOutCollection.Indices;

			for (const FPVHoleLoop& Loop : InLoops)
			{
				const float NumRim = static_cast<float>(Loop.Edges.Num());
				FPVCapPlan& Plan = Plans.AddDefaulted_GetRef();

				// Perimeter-weighted, not a plain vertex average: these rims are unevenly tessellated, and a plain average
				// is dragged toward the densely subdivided side, which puts the apex off the socket axis.
				FVector3f Centroid = FVector3f::ZeroVector;
				float Perimeter = 0.0f;
				for (const FPVCapEdge& Edge : Loop.Edges)
				{
					const FVector3f& FromPosition = SrcVertices[Edge.VertFrom];
					const FVector3f& ToPosition = SrcVertices[Edge.VertTo];
					const float EdgeLength = FVector3f::Dist(FromPosition, ToPosition);
					Centroid += (FromPosition + ToPosition) * (0.5f * EdgeLength);
					Perimeter += EdgeLength;
				}
				if (Perimeter > UE_SMALL_NUMBER)
				{
					Centroid /= Perimeter;
				}
				else
				{
					// Fully degenerate rim, every vertex on top of the next - there is nothing to weight by.
					Centroid = FVector3f::ZeroVector;
					for (const FPVCapEdge& Edge : Loop.Edges)
					{
						Centroid += SrcVertices[Edge.VertFrom];
					}
					Centroid /= NumRim;
				}
				Plan.Centroid = Centroid;

				FVector3f WindingNormal = FVector3f::ZeroVector;
				FVector3f SumNormals = FVector3f::ZeroVector;
				FVector3f SumPositions = FVector3f::ZeroVector;
				float SumNormalDotPosition = 0.0f;
				float MeanRadius = 0.0f;
				for (const FPVCapEdge& Edge : Loop.Edges)
				{
					const FVector3f FromOffset = SrcVertices[Edge.VertFrom] - Centroid;
					const FVector3f ToOffset = SrcVertices[Edge.VertTo] - Centroid;
					WindingNormal += FVector3f::CrossProduct(FromOffset, ToOffset);
					MeanRadius += FromOffset.Size();

					SumNormals += SrcNormals[Edge.VertFrom];
					SumPositions += SrcVertices[Edge.VertFrom];
					SumNormalDotPosition += FVector3f::DotProduct(SrcNormals[Edge.VertFrom], SrcVertices[Edge.VertFrom]);
				}
				MeanRadius /= NumRim;
				Plan.MeanRadius = MeanRadius;

				// Newell recovers the axis LINE robustly on a non-planar rim, but its SIGN only records the walk direction;
				// take the sign from the exposing face's third corner (the solid side). This orients the APEX ONLY.
				FVector3f BehindSum = FVector3f::ZeroVector;
				int32 NumBehind = 0;
				for (const FPVCapEdge& Edge : Loop.Edges)
				{
					if (!SrcIndices.IsValidIndex(Edge.Face))
					{
						continue;
					}
					const FIntVector& Tri = SrcIndices[Edge.Face];
					for (int32 Corner = 0; Corner < 3; ++Corner)
					{
						if (Tri[Corner] != Edge.VertFrom && Tri[Corner] != Edge.VertTo)
						{
							BehindSum += SrcVertices[Tri[Corner]];
							++NumBehind;
						}
					}
				}

				WindingNormal = WindingNormal.GetSafeNormal();
				FVector3f Axis = WindingNormal.IsNearlyZero() ? FVector3f::UpVector : WindingNormal;

				const bool bNormalsSayFlip = !SumNormals.IsNearlyZero() && FVector3f::DotProduct(Axis, SumNormals) < 0.0f;
				bool bOriented = false;
				if (NumBehind > 0)
				{
					const FVector3f OutOfSurface = Centroid - BehindSum / static_cast<float>(NumBehind);
					const float AxialSeparation = FVector3f::DotProduct(Axis, OutOfSurface);

					// Below this the surface behind the rim is level with it and genuinely says nothing about which side is
					// solid (a socket in a flat wall). Scaled by the rim's own radius so one constant covers every size.
					if (FMath::Abs(AxialSeparation) > MeanRadius * MinAxialSeparationFraction)
					{
						const bool bGeometrySaysFlip = AxialSeparation < 0.0f;
						if (bGeometrySaysFlip)
						{
							Axis = -Axis;
						}
						bOriented = true;
						OutLargestCap.NumAxisDisagreements += bGeometrySaysFlip != bNormalsSayFlip ? 1 : 0;
					}
				}
				if (!bOriented)
				{
					// Flat neighbourhood: fall back to the rim's shading normals, which on a flat wall are all
					// parallel and unambiguous - precisely the case the positional test has to abstain from.
					++OutLargestCap.NumAxisAbstentions;
					if (bNormalsSayFlip)
					{
						Axis = -Axis;
					}
				}
				Plan.Axis = Axis;

				// Lift = the sagitta of the surface the hole was cut out of. Rim-normal coherence separates the two rim
				// shapes: a socket in a wall fits the sphere its rim implies (closed form below); a cut tube cannot.
				const float NormalCoherence = SumNormals.Size() / NumRim;
				Plan.NormalCoherence = NormalCoherence;
				if (NormalCoherence >= WallRimCoherence)
				{
					// Denominator vanishes as the rim normals become parallel, i.e. as the surface flattens
					// and the radius it implies runs off to infinity. A flat surface wants a flat cap.
					const float Denominator = NumRim * NumRim - SumNormals.SizeSquared();
					if (Denominator > UE_KINDA_SMALL_NUMBER)
					{
						const float FittedRadius = FMath::Abs(
							(NumRim * SumNormalDotPosition - FVector3f::DotProduct(SumNormals, SumPositions)) / Denominator);

						// Below the rim's own radius the fit has degenerated (a sphere smaller than the hole
						// in it); clamp up so the worst case is a hemisphere, not a NaN out of the sqrt.
						const float SafeRadius = FMath::Max(FittedRadius, MeanRadius);
						if (SafeRadius < MeanRadius * MaxUsefulCurvatureRatio)
						{
							Plan.SphereRadius = SafeRadius;
							Plan.Lift = SafeRadius - FMath::Sqrt(FMath::Max(0.0f, SafeRadius * SafeRadius - MeanRadius * MeanRadius));
						}
					}
				}
				else if (MeanRadius > UE_SMALL_NUMBER)
				{
					// Tube cut: round the end by a fixed fraction of its own radius, then invert the sagitta to get the sphere
					// the rings sit on, so both cases share one construction from here on.
					Plan.Lift = MeanRadius * TubeCapDomeFraction;
					Plan.SphereRadius = (MeanRadius * MeanRadius + Plan.Lift * Plan.Lift) / (2.0f * Plan.Lift);
				}

				// Floor the lift at the rim's own high point: a branch socket rim is a saddle whose extremes already stand
				// proud of the centroid plane, so an apex below them is dished. Max, so this can only ever raise a cap.
				float MaxAxial = 0.0f;
				for (const FPVCapEdge& Edge : Loop.Edges)
				{
					MaxAxial = FMath::Max(MaxAxial, FVector3f::DotProduct(SrcVertices[Edge.VertFrom] - Centroid, Axis));
				}
				if (MaxAxial > Plan.Lift)
				{
					Plan.Lift = MaxAxial;
					++OutLargestCap.NumLiftsRaisedToRim;

					// Re-derive the sphere from the raised sagitta so the rings still land on one surface with
					// the apex, instead of bulging to a pole the profile underneath them never reaches.
					Plan.SphereRadius = (MeanRadius * MeanRadius + Plan.Lift * Plan.Lift) / (2.0f * Plan.Lift);
				}

				// Centre of that fitted sphere, so the ring vertices can be placed ON the sphere rather than
				// interpolated toward the apex - which is the whole difference between a dome and a cone.
				Plan.SphereCentre = Centroid - Axis * (Plan.SphereRadius - Plan.Lift);
				Plan.NumRings = Plan.Lift > MeanRadius * MinDomeFraction ? NumDomeRings : 0;
				OutLargestCap.NumFlatFans += Plan.NumRings == 0 ? 1 : 0;

				// Winding must agree with the axis or the cap is built inside-out - drawn in wireframe, culled by the
				// renderer. The rim order's right-hand normal is the cap front, corrected by the convention measured above.
				Plan.bReverseWinding = FVector3f::DotProduct(WindingNormal, Axis) * ConventionSign < 0.0f;
				OutLargestCap.NumWindingReversals += Plan.bReverseWinding ? 1 : 0;

				NumNewVerts += Plan.NumRings * Loop.Edges.Num() + 1;
				NumNewFaces += (2 * Plan.NumRings + 1) * Loop.Edges.Num();

				if (Loop.Edges.Num() > OutLargestCap.NumEdges)
				{
					OutLargestCap.NumEdges = Loop.Edges.Num();
					OutLargestCap.Centroid = Centroid;
					OutLargestCap.MeanRadius = MeanRadius;
					OutLargestCap.NormalCoherence = NormalCoherence;
					OutLargestCap.Lift = Plan.Lift;
					OutLargestCap.NumRings = Plan.NumRings;
				}
			}
		}

		int32 VertexIndex = InOutCollection.Vertex.Num();
		int32 FaceIndex = InOutCollection.Indices.Num();
		const int32 FirstCapVertex = VertexIndex;
		InOutCollection.AddElements(NumNewVerts, FGeometryCollection::VerticesGroup);
		InOutCollection.AddElements(NumNewFaces, FGeometryCollection::FacesGroup);

		TManagedArray<FVector3f>& Vertices = InOutCollection.Vertex;
		TManagedArray<FVector3f>& Normals = InOutCollection.Normal;
		TManagedArray<FVector3f>& TangentsU = InOutCollection.TangentU;
		TManagedArray<FVector3f>& TangentsV = InOutCollection.TangentV;
		TManagedArray<FLinearColor>& Colors = InOutCollection.Color;
		TManagedArray<int32>& BoneMap = InOutCollection.BoneMap;
		TManagedArray<FIntVector>& Indices = InOutCollection.Indices;
		TManagedArray<int32>& MaterialIDs = InOutCollection.MaterialID;
		TManagedArray<bool>& Visible = InOutCollection.Visible;
		const int32 NumUVLayers = InOutCollection.NumUVLayers();

		const PV::FVerticesBranchIdsAttributeView BranchIds = PV::FVerticesBranchIdsAttribute::AddAttribute(InOutCollection);
		const PV::FVerticesBranchPointIdsAttributeView BranchPointIds = PV::FVerticesBranchPointIdsAttribute::AddAttribute(InOutCollection);

		for (int32 LoopIndex = 0; LoopIndex < InLoops.Num(); ++LoopIndex)
		{
			const FPVHoleLoop& Loop = InLoops[LoopIndex];
			const FPVCapPlan& Plan = Plans[LoopIndex];
			const int32 NumRim = Loop.Edges.Num();
			const float InvNumRim = 1.0f / static_cast<float>(NumRim);

			// The rim vertices keep their own UVs; only the vertices this pass adds need one. Averaging the rim keeps
			// the patch sampling bark near the surrounding surface instead of snapping to an unrelated island.
			TArray<FVector2f, TInlineAllocator<4>> CentreUVs;
			CentreUVs.SetNumZeroed(NumUVLayers);
			for (int32 Layer = 0; Layer < NumUVLayers; ++Layer)
			{
				if (const TManagedArray<FVector2f>* UVLayer = InOutCollection.FindUVLayer(Layer))
				{
					FVector2f UVSum = FVector2f::ZeroVector;
					for (const FPVCapEdge& Edge : Loop.Edges)
					{
						UVSum += (*UVLayer)[Edge.VertFrom];
					}
					CentreUVs[Layer] = UVSum * InvNumRim;
				}
			}

			auto WriteCapVertex = [&](int32 Dest, const FVector3f& Position, const FVector3f& Normal, int32 SrcVert, float UVBlend)
			{
				Vertices[Dest] = Position;
				Normals[Dest] = Normal;

				// Carry the bark's tangent frame across the patch: re-orthogonalise the rim vertex's tangent against the
				// new normal, rather than inventing a frame, which would make normal-mapped bark swim over the cap.
				FVector3f Tangent = TangentsU[SrcVert] - Normal * FVector3f::DotProduct(Normal, TangentsU[SrcVert]);
				Tangent = Tangent.GetSafeNormal();
				if (Tangent.IsNearlyZero())
				{
					FVector3f Unused;
					Normal.FindBestAxisVectors(Tangent, Unused);
				}
				TangentsU[Dest] = Tangent;
				TangentsV[Dest] = FVector3f::CrossProduct(Normal, Tangent).GetSafeNormal();

				Colors[Dest] = Colors[SrcVert];
				BoneMap[Dest] = BoneMap[SrcVert];
				BranchIds[Dest] = BranchIds[SrcVert];
				BranchPointIds[Dest] = BranchPointIds[SrcVert];

				for (int32 Layer = 0; Layer < NumUVLayers; ++Layer)
				{
					if (TManagedArray<FVector2f>* UVLayer = InOutCollection.FindUVLayer(Layer))
					{
						(*UVLayer)[Dest] = FMath::Lerp((*UVLayer)[SrcVert], CentreUVs[Layer], UVBlend);
					}
				}
			};

			// Rings outermost first, then the apex, placed by shrink-and-lift along the fitted sphere rather than a
			// slerp from its centre: a rim wrapping past 90 degrees makes the slerp sweep right across the interior.
			const float SinAlpha = Plan.SphereRadius > UE_SMALL_NUMBER
				? FMath::Clamp(Plan.MeanRadius / Plan.SphereRadius, 0.0f, 1.0f) : 0.0f;
			const float Alpha = FMath::Asin(SinAlpha);
			const float CosAlpha = FMath::Cos(Alpha);

			const int32 RingBase = VertexIndex;
			for (int32 Ring = 1; Ring <= Plan.NumRings; ++Ring)
			{
				const float RingFraction = static_cast<float>(Ring) / static_cast<float>(Plan.NumRings + 1);

				// Polar angle on the fitted sphere, rim (RingFraction 0) to pole (1). Scale is the fraction of its rim
				// radius this ring sits at, Rise its height above the rim plane; at 1 the pair degenerate to the apex.
				const float RingAlpha = Alpha * (1.0f - RingFraction);
				const float Scale = SinAlpha > UE_SMALL_NUMBER ? FMath::Sin(RingAlpha) / SinAlpha : 0.0f;
				const float Rise = Plan.SphereRadius * (FMath::Cos(RingAlpha) - CosAlpha);

				for (int32 Slot = 0; Slot < NumRim; ++Slot)
				{
					const int32 SrcVert = Loop.Edges[Slot].VertFrom;
					const FVector3f Offset = Vertices[SrcVert] - Plan.Centroid;
					const float Axial = FVector3f::DotProduct(Offset, Plan.Axis);
					const FVector3f Radial = Offset - Plan.Axis * Axial;

					const FVector3f Position = Plan.Centroid + Radial * Scale + Plan.Axis * (Axial * Scale + Rise);
					const FVector3f Normal = (Position - Plan.SphereCentre).GetSafeNormal(UE_SMALL_NUMBER, Plan.Axis);

					WriteCapVertex(VertexIndex, Position, Normal, SrcVert, RingFraction);
					++VertexIndex;
				}
			}

			const int32 ApexIndex = VertexIndex;
			WriteCapVertex(ApexIndex, Plan.Centroid + Plan.Axis * Plan.Lift, Plan.Axis, Loop.Edges[0].VertFrom, 1.0f);
			++VertexIndex;

			// Every cap triangle goes through here so the "does this rim run the right way round" decision is applied
			// in one place. Reversing the last two corners mirrors the face without changing which vertices it uses.
			auto EmitCapTriangle = [&](int32 InCornerA, int32 InCornerB, int32 InCornerC)
			{
				Indices[FaceIndex] = Plan.bReverseWinding ? FIntVector(InCornerA, InCornerC, InCornerB) : FIntVector(InCornerA, InCornerB, InCornerC);
				MaterialIDs[FaceIndex] = Loop.MaterialID;
				Visible[FaceIndex] = true;
				++FaceIndex;
			};

			// OuterRowStart == INDEX_NONE means the outer row is the rim itself, which is not a contiguous block: each
			// edge carries its own VertFrom/VertTo (UV seams split a position), and those keep the patch welded.
			int32 OuterRowStart = INDEX_NONE;
			for (int32 Ring = 1; Ring <= Plan.NumRings; ++Ring)
			{
				const int32 InnerRowStart = RingBase + (Ring - 1) * NumRim;
				for (int32 Slot = 0; Slot < NumRim; ++Slot)
				{
					const int32 NextSlot = (Slot + 1) % NumRim;
					const int32 OuterFrom = OuterRowStart == INDEX_NONE ? Loop.Edges[Slot].VertFrom : OuterRowStart + Slot;
					const int32 OuterTo = OuterRowStart == INDEX_NONE ? Loop.Edges[Slot].VertTo : OuterRowStart + NextSlot;

					EmitCapTriangle(OuterFrom, OuterTo, InnerRowStart + NextSlot);
					EmitCapTriangle(OuterFrom, InnerRowStart + NextSlot, InnerRowStart + Slot);
				}
				OuterRowStart = InnerRowStart;
			}

			for (int32 Slot = 0; Slot < NumRim; ++Slot)
			{
				const int32 NextSlot = (Slot + 1) % NumRim;
				const int32 OuterFrom = OuterRowStart == INDEX_NONE ? Loop.Edges[Slot].VertFrom : OuterRowStart + Slot;
				const int32 OuterTo = OuterRowStart == INDEX_NONE ? Loop.Edges[Slot].VertTo : OuterRowStart + NextSlot;

				EmitCapTriangle(OuterFrom, OuterTo, ApexIndex);
			}
		}

		// Rebuild the normal of every vertex the patch touches from the faces that reference it NOW: rim normals
		// were authored for the geometry the cull removed. Not normalising each cross product area-weights it.
		{
			TSet<int32> Affected;
			Affected.Reserve((Vertices.Num() - FirstCapVertex) * 2);
			for (int32 Vert = FirstCapVertex; Vert < Vertices.Num(); ++Vert)
			{
				Affected.Add(Vert);
			}
			for (const FPVHoleLoop& Loop : InLoops)
			{
				for (const FPVCapEdge& Edge : Loop.Edges)
				{
					Affected.Add(Edge.VertFrom);
					Affected.Add(Edge.VertTo);
				}
			}

			// Accumulate per welded POSITION, matching the exact-position weld the rim search uses: a rim vertex split
			// by a UV seam is two entries for one surface point, each otherwise seeing only its own side's faces.
			TMap<FVector3f, FVector3f> Accumulated;
			Accumulated.Reserve(Affected.Num());
			for (int32 Face = 0; Face < Indices.Num(); ++Face)
			{
				const FIntVector& Tri = Indices[Face];
				if (!Affected.Contains(Tri.X) && !Affected.Contains(Tri.Y) && !Affected.Contains(Tri.Z))
				{
					continue;
				}

				const FVector3f FaceNormal = FVector3f::CrossProduct(
					Vertices[Tri.Y] - Vertices[Tri.X], Vertices[Tri.Z] - Vertices[Tri.X]);
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					if (Affected.Contains(Tri[Corner]))
					{
						Accumulated.FindOrAdd(Vertices[Tri[Corner]], FVector3f::ZeroVector) += FaceNormal;
					}
				}
			}

			for (const int32 Vert : Affected)
			{
				const FVector3f* Sum = Accumulated.Find(Vertices[Vert]);
				if (Sum == nullptr)
				{
					continue;
				}

				FVector3f Normal = Sum->GetSafeNormal();
				if (Normal.IsNearlyZero())
				{
					// Everything around this vertex cancelled - a fold, or a ring of degenerate slivers. Keeping
					// the old normal is wrong by a little; writing a zero-length one is wrong by everything.
					continue;
				}

				// Sign against what the vertex already had: the accumulated direction follows the asset's winding
				// convention, and the old normal - unreliable as a direction - is still reliable about which side is out.
				if (FVector3f::DotProduct(Normal, Normals[Vert]) < 0.0f)
				{
					Normal = -Normal;
				}
				Normals[Vert] = Normal;
				++OutLargestCap.NumSeamVertsReshaded;

				// Re-orthogonalise the bark's tangent frame against the normal it now has, or normal-mapped
				// detail shears against the very seam this is trying to hide.
				FVector3f Tangent = TangentsU[Vert] - Normal * FVector3f::DotProduct(Normal, TangentsU[Vert]);
				Tangent = Tangent.GetSafeNormal();
				if (Tangent.IsNearlyZero())
				{
					FVector3f Unused;
					Normal.FindBestAxisVectors(Tangent, Unused);
				}
				TangentsU[Vert] = Tangent;
				TangentsV[Vert] = FVector3f::CrossProduct(Normal, Tangent).GetSafeNormal();
			}
		}

		// AddElements appended to the end of each group, which is the end of geometry 0's range.
		InOutCollection.VertexCount[0] = InOutCollection.Vertex.Num() - InOutCollection.VertexStart[0];
		InOutCollection.FaceCount[0] = InOutCollection.Indices.Num() - InOutCollection.FaceStart[0];

		return NumNewFaces;
	}
}

void FPVMeshBuilder::GenerateDeformedGeometryCollection(
	FManagedArrayCollection& InBaseSkeleton,
	const FManagedArrayCollection& InOriginalSkeleton,
	const FManagedArrayCollection& InImportedMeshCollection,
	const FManagedArrayCollection& InPlantProfileCollection,
	const FPVMeshBuilderParams& MeshBuilderParams,
	const FPVMeshBuilderLODParams& InLODParams,
	const FSharedSkeletonData& InSharedData,
	const FSharedDeformData& InSharedDeformData,
	TArray<FLocalDynamicMeshData>& InOutMeshesData,
	FGeometryCollection& OutGeometryCollection,
	TBitArray<>& OutMeshedPoints)
{
	using namespace PV::MeshBuilder::Internal;

	OutMeshedPoints.Init(false, InBaseSkeleton.NumElements(PV::GroupNames::PointGroup));

	PV::MeshImport::ConvertImportedMeshToMeshData(InImportedMeshCollection, OutGeometryCollection, nullptr);

	const int32 NumVertices = OutGeometryCollection.Vertex.Num();
	if (NumVertices == 0)
	{
		OutGeometryCollection.UpdateBoundingBox();
		return;
	}

	TArray<FVector3f> Positions;
	Positions.SetNumUninitialized(NumVertices);
	TArray<FVector3f> Normals;
	Normals.SetNumUninitialized(NumVertices);
	for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
	{
		Positions[VertexIndex] = OutGeometryCollection.Vertex[VertexIndex];
		Normals[VertexIndex] = OutGeometryCollection.Normal[VertexIndex];
	}

	// Keep the bind pose before the deform overwrites Positions in place: it is the only space where the imported
	// shells still interpenetrate as authored, so the only one where "is this opening plugged?" has an answer.
	const TArray<FVector3f> BindPositions = Positions;

	const bool bDeformed = PV::MeshSkinning::DeformVertices(InImportedMeshCollection, InOriginalSkeleton, Positions, Normals);
	if (bDeformed)
	{
		for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
		{
			OutGeometryCollection.Vertex[VertexIndex] = Positions[VertexIndex];
			OutGeometryCollection.Normal[VertexIndex] = Normals[VertexIndex];
		}
	}

	{
		const PV::FBindBudNumbersAttributeConstView SourceBindBuds = PV::FBindBudNumbersAttribute::FindAttribute(InImportedMeshCollection);
		const PV::FBindWeightsAttributeConstView SourceBindWeights = PV::FBindWeightsAttribute::FindAttribute(InImportedMeshCollection);
		if (SourceBindBuds && SourceBindWeights)
		{
			PV::FBindBudNumbersAttributeView DestBindBuds = PV::FBindBudNumbersAttribute::AddAttribute(OutGeometryCollection);
			PV::FBindWeightsAttributeView DestBindWeights = PV::FBindWeightsAttribute::AddAttribute(OutGeometryCollection);
			for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
			{
				if (SourceBindBuds.IsValidIndex(VertexIndex) && SourceBindWeights.IsValidIndex(VertexIndex))
				{
					DestBindBuds[VertexIndex] = SourceBindBuds[VertexIndex];
					DestBindWeights[VertexIndex] = SourceBindWeights[VertexIndex];
				}
			}

			const PV::FVerticesBranchIdsAttributeView BranchIds = PV::FVerticesBranchIdsAttribute::AddAttribute(OutGeometryCollection, INDEX_NONE);
			const PV::FVerticesBranchPointIdsAttributeView BranchPointIds =
				PV::FVerticesBranchPointIdsAttribute::AddAttribute(OutGeometryCollection, INDEX_NONE);

			for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
			{
				int32 BranchIndex = INDEX_NONE;
				int32 BranchPointIndex = INDEX_NONE;
				if (SourceBindBuds.IsValidIndex(VertexIndex) && SourceBindWeights.IsValidIndex(VertexIndex))
				{
					const int32 DominantBud = FindDominantBud(SourceBindBuds[VertexIndex], SourceBindWeights[VertexIndex]);
					const int32 RefinedPoint = InSharedDeformData.BudToRefinedPoint.IsValidIndex(DominantBud)
						? InSharedDeformData.BudToRefinedPoint[DominantBud]
						: INDEX_NONE;
					if (InSharedDeformData.RefinedPointToBranch.IsValidIndex(RefinedPoint))
					{
						BranchIndex = InSharedDeformData.RefinedPointToBranch[RefinedPoint];
						BranchPointIndex = InSharedDeformData.RefinedPointToBranchPoint[RefinedPoint];
					}
				}

				if (BranchIds.IsValidIndex(VertexIndex) && BranchPointIds.IsValidIndex(VertexIndex))
				{
					BranchIds[VertexIndex] = BranchIndex;
					BranchPointIds[VertexIndex] = BranchPointIndex;
				}
			}
		}
	}

	// Cull imported geometry whose skeleton support was removed upstream (e.g. Carve): the geometry rides the
	// separate MeshData pin, and the deform only DROPS missing influences. Policy: majority of bind weight lost.
	int32 CapVertexStart = INDEX_NONE;	// diagnostic: range of appended cap vertices, for pv.HoleFill.ShowCaps
	int32 CapVertexEnd = INDEX_NONE;
	{
		const PV::FBindBudNumbersAttributeConstView BindBudNumbers = PV::FBindBudNumbersAttribute::FindAttribute(InImportedMeshCollection);
		const PV::FBindWeightsAttributeConstView BindWeights = PV::FBindWeightsAttribute::FindAttribute(InImportedMeshCollection);
		const PV::FPointBudNumberAttributeConstView CurrentBudNumbers = PV::FPointBudNumberAttribute::FindAttribute(InOriginalSkeleton);

		if (BindBudNumbers && BindWeights && CurrentBudNumbers)
		{
			TSet<int32> LiveBuds;
			LiveBuds.Reserve(CurrentBudNumbers.Num());
			for (int32 PointIndex = 0; PointIndex < CurrentBudNumbers.Num(); ++PointIndex)
			{
				LiveBuds.Add(CurrentBudNumbers[PointIndex]);
			}

			TBitArray<> VertexCulled(false, NumVertices);
			bool bAnyCulled = false;
			for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
			{
				if (!BindBudNumbers.IsValidIndex(VertexIndex))
				{
					continue;
				}
				const TArray<int32>& Buds = BindBudNumbers[VertexIndex];
				const TArray<float>& Weights = BindWeights[VertexIndex];
				if (Buds.Num() == 0)
				{
					// Unbound vertex: no skeleton support to lose, so nothing to cull.
					continue;
				}

				// Cull on the SURVIVING WEIGHT FRACTION, not the dominant influence: weights are 1/dist, so the dominant one
				// is merely the nearest point - at a junction often a side twig, whose loss would hole its healthy parent.
				float LiveWeight = 0.0f;
				float TotalWeight = 0.0f;
				for (int32 InfluenceIndex = 0; InfluenceIndex < Buds.Num(); ++InfluenceIndex)
				{
					const float Weight = Weights.IsValidIndex(InfluenceIndex) ? Weights[InfluenceIndex] : 0.0f;
					TotalWeight += Weight;
					if (LiveBuds.Contains(Buds[InfluenceIndex]))
					{
						LiveWeight += Weight;
					}
				}

				constexpr float MinSurvivingWeightFraction = 0.5f;
				if (TotalWeight <= UE_SMALL_NUMBER || (LiveWeight / TotalWeight) < MinSurvivingWeightFraction)
				{
					VertexCulled[VertexIndex] = true;
					bAnyCulled = true;
				}
			}

			// A shell reduced to a fringe is a remnant, not a stump: the per-vertex test keeps a dead branch's base
			// collar, which crumples and keeps the socket reading "plugged". Shell topology owes the binding nothing.
			int32 NumShells = 0;
			int32 NumShellsFinished = 0;
			int32 NumPromotedVerts = 0;
			int32 NumShellsRestored = 0;
			int32 NumRestoredVerts = 0;
			int32 NumSeverancePasses = 0;
			int32 NumSeveranceVertsRestored = 0;
			if (bAnyCulled)
			{
				// Weld by exact position first, for the same reason the rim pass does (see FindCullExposedHoles):
				// render-split duplicates along every UV seam make one shell look like several in raw index space.
				TArray<int32> Parent;
				Parent.SetNumUninitialized(NumVertices);
				for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
				{
					Parent[VertexIndex] = VertexIndex;
				}

				TFunction<int32(int32)> FindRoot = [&Parent](int32 Vertex)
				{
					int32 Root = Vertex;
					while (Parent[Root] != Root)
					{
						Root = Parent[Root];
					}
					while (Parent[Vertex] != Root)	// path compression
					{
						const int32 Next = Parent[Vertex];
						Parent[Vertex] = Root;
						Vertex = Next;
					}
					return Root;
				};
				auto Union = [&Parent, &FindRoot](int32 InA, int32 InB)
				{
					const int32 RootA = FindRoot(InA);
					const int32 RootB = FindRoot(InB);
					if (RootA != RootB)
					{
						Parent[RootB] = RootA;
					}
				};

				{
					TMap<FVector3f, int32> PosToFirst;
					PosToFirst.Reserve(NumVertices);
					for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
					{
						if (const int32* First = PosToFirst.Find(OutGeometryCollection.Vertex[VertexIndex]))
						{
							Union(*First, VertexIndex);
						}
						else
						{
							PosToFirst.Add(OutGeometryCollection.Vertex[VertexIndex], VertexIndex);
						}
					}
				}
				for (int32 FaceIndex = 0; FaceIndex < OutGeometryCollection.Indices.Num(); ++FaceIndex)
				{
					const FIntVector& Tri = OutGeometryCollection.Indices[FaceIndex];
					Union(Tri.X, Tri.Y);
					Union(Tri.X, Tri.Z);
				}

				TArray<int32> VertShell;
				VertShell.SetNumUninitialized(NumVertices);
				TMap<int32, TPair<int32, int32>> ShellCounts;	// root -> (total verts, culled verts)
				for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
				{
					VertShell[VertexIndex] = FindRoot(VertexIndex);
					TPair<int32, int32>& Counts = ShellCounts.FindOrAdd(VertShell[VertexIndex]);
					++Counts.Key;
					Counts.Value += VertexCulled[VertexIndex] ? 1 : 0;
				}
				NumShells = ShellCounts.Num();

				// DIAGNOSTIC (temporary): is the cull removing dead branches or wounding healthy ones? The two have
				// opposite shell-level signatures - a removed branch loses its WHOLE shell, a wounded wall a few verts.
				int32 DiagCulledOnIntactShells = 0;			// >=90% of the shell survives - healthy geometry damaged
				int32 DiagCulledOnPartialShells = 0;		// 50-90% - plausible mid-branch break
				int32 DiagCulledOnMostlyGoneShells = 0;		// 10-50%
				int32 DiagCulledOnRemnantShells = 0;		// <10% left - the remnant pass below finishes these off
				int32 DiagCulledOnDeadShells = 0;			// nothing left - a branch that really was removed
				int32 DiagIntactShellsDamaged = 0;
				int32 DiagWorstIntactShellVerts = 0;		// the largest shell taking damage while otherwise whole
				int32 DiagWorstIntactShellCulled = 0;
				for (const TPair<int32, TPair<int32, int32>>& Shell : ShellCounts)
				{
					const int32 ShellVerts = Shell.Value.Key;
					const int32 ShellCulled = Shell.Value.Value;
					if (ShellCulled == 0)
					{
						continue;
					}

					if (ShellCulled == ShellVerts)
					{
						DiagCulledOnDeadShells += ShellCulled;
						continue;
					}

					const float Survived = 1.0f - static_cast<float>(ShellCulled) / static_cast<float>(ShellVerts);
					if (Survived >= 0.9f)
					{
						DiagCulledOnIntactShells += ShellCulled;
						++DiagIntactShellsDamaged;
						if (ShellVerts > DiagWorstIntactShellVerts)
						{
							DiagWorstIntactShellVerts = ShellVerts;
							DiagWorstIntactShellCulled = ShellCulled;
						}
					}
					else if (Survived >= 0.5f)
					{
						DiagCulledOnPartialShells += ShellCulled;
					}
					else if (Survived >= 0.1f)
					{
						DiagCulledOnMostlyGoneShells += ShellCulled;
					}
					else
					{
						DiagCulledOnRemnantShells += ShellCulled;
					}
				}

				// TODO: remove along with the other PV HoleFill diagnostics.
				UE_LOGF(LogProceduralVegetation, Verbose,
					"PV CullAudit: culled verts by how much of their own shell survived - %i on intact shells "
					"(>=90%% left, %i shell(s) damaged), %i on partial (50-90%%), %i on mostly-gone (10-50%%), "
					"%i on remnants (<10%%), %i on shells removed entirely | worst intact shell lost %i of %i verts.",
					DiagCulledOnIntactShells, DiagIntactShellsDamaged, DiagCulledOnPartialShells,
					DiagCulledOnMostlyGoneShells, DiagCulledOnRemnantShells, DiagCulledOnDeadShells,
					DiagWorstIntactShellCulled, DiagWorstIntactShellVerts);

				// Mirror of the remnant rule below: put back the few vertices culled from an otherwise intact shell (a wall
				// wounded at a junction). Kept far from ShellRemnantFraction so the two rules can never contend.
				constexpr float ShellIntactFraction = 0.9f;

				if (MeshBuilderParams.ImportCull.bRestoreIntactShells)
				{
					TSet<int32> ShellsToRestore;
					for (const TPair<int32, TPair<int32, int32>>& Shell : ShellCounts)
					{
						const int32 ShellVerts = Shell.Value.Key;
						const int32 ShellCulled = Shell.Value.Value;
						if (ShellCulled == 0 || ShellCulled == ShellVerts)
						{
							continue;	// untouched, or genuinely gone in its entirety
						}
						if (ShellCulled > ShellVerts * (1.0f - ShellIntactFraction))
						{
							continue;	// lost enough of itself to be a real break - leave the weight test alone
						}
						ShellsToRestore.Add(Shell.Key);
					}
					NumShellsRestored = ShellsToRestore.Num();

					if (NumShellsRestored > 0)
					{
						for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
						{
							if (VertexCulled[VertexIndex] && ShellsToRestore.Contains(VertShell[VertexIndex]))
							{
								// Restored vertices whose every influence died are left at their imported position by DeformVertices
								// rather than collapsed, so this puts the wall back exactly where the source mesh had it.
								VertexCulled[VertexIndex] = false;
								++NumRestoredVerts;
							}
						}
					}
				}

				// How much of itself a shell must have lost before the remainder is written off. High on purpose: a branch
				// broken part-way through leaves a legitimate stump, which loses only about half its shell and must survive.
				constexpr float ShellRemnantFraction = 0.85f;

				// Never write off a shell that is a large share of the whole plant: an asset arriving as one welded surface
				// instead of separate tubes would otherwise be deleted entirely the moment the cull passed its threshold.
				constexpr float MaxFinishableShellFraction = 0.2f;
				const int32 MaxFinishableShellVerts = FMath::Max(1, FMath::FloorToInt(NumVertices * MaxFinishableShellFraction));

				TSet<int32> ShellsToFinish;
				for (const TPair<int32, TPair<int32, int32>>& Shell : ShellCounts)
				{
					const int32 ShellVerts = Shell.Value.Key;
					const int32 ShellCulled = Shell.Value.Value;
					if (ShellCulled == ShellVerts || ShellVerts > MaxFinishableShellVerts)
					{
						continue;	// already gone entirely, or too big to write off
					}
					if (ShellCulled < ShellVerts * ShellRemnantFraction)
					{
						continue;	// a real stump - leave the weight test's answer alone
					}
					ShellsToFinish.Add(Shell.Key);
				}
				NumShellsFinished = ShellsToFinish.Num();

				if (NumShellsFinished > 0)
				{
					for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
					{
						if (!VertexCulled[VertexIndex] && ShellsToFinish.Contains(VertShell[VertexIndex]))
						{
							VertexCulled[VertexIndex] = true;
							++NumPromotedVerts;
						}
					}
				}

				// Both shell rules are blind inside a FUSED junction, where parent and children are one welded shell. Finer
				// grain: a cull may DETACH a terminal lobe but never SEVER a surface, so give back the bridging vertices.
				constexpr int32 MaxSeveranceIterations = 8;

				// Ignore specks when deciding "two pieces": a few stray vertices left by the face removal are not a branch
				// continuing past the gap, and reattaching them would re-grow a ring nobody wanted.
				constexpr int32 MinSeveredPieceVerts = 8;

				if (GPVCullRestoreSeverance)
				{
					for (int32 Iteration = 0; Iteration < MaxSeveranceIterations; ++Iteration)
					{
						// Connectivity of the SURVIVORS alone: the same weld-then-union idiom as the shell pass above, but only
						// over faces whose every corner is still alive - a face with a culled corner joins nothing.
						TArray<int32> SurvivorParent;
						SurvivorParent.SetNumUninitialized(NumVertices);
						for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
						{
							SurvivorParent[VertexIndex] = VertexIndex;
						}

						TFunction<int32(int32)> SurvivorFindRoot = [&SurvivorParent](int32 Vertex)
						{
							int32 Root = Vertex;
							while (SurvivorParent[Root] != Root)
							{
								Root = SurvivorParent[Root];
							}
							while (SurvivorParent[Vertex] != Root)	// path compression
							{
								const int32 Next = SurvivorParent[Vertex];
								SurvivorParent[Vertex] = Root;
								Vertex = Next;
							}
							return Root;
						};
						auto SurvivorUnion = [&SurvivorParent, &SurvivorFindRoot](int32 InA, int32 InB)
						{
							const int32 RootA = SurvivorFindRoot(InA);
							const int32 RootB = SurvivorFindRoot(InB);
							if (RootA != RootB)
							{
								SurvivorParent[RootB] = RootA;
							}
						};

						{
							TMap<FVector3f, int32> PosToFirst;
							PosToFirst.Reserve(NumVertices);
							for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
							{
								if (VertexCulled[VertexIndex])
								{
									continue;
								}
								if (const int32* First = PosToFirst.Find(OutGeometryCollection.Vertex[VertexIndex]))
								{
									SurvivorUnion(*First, VertexIndex);
								}
								else
								{
									PosToFirst.Add(OutGeometryCollection.Vertex[VertexIndex], VertexIndex);
								}
							}
						}
						for (int32 FaceIndex = 0; FaceIndex < OutGeometryCollection.Indices.Num(); ++FaceIndex)
						{
							const FIntVector& Tri = OutGeometryCollection.Indices[FaceIndex];
							if (VertexCulled[Tri.X] || VertexCulled[Tri.Y] || VertexCulled[Tri.Z])
							{
								continue;
							}
							SurvivorUnion(Tri.X, Tri.Y);
							SurvivorUnion(Tri.X, Tri.Z);
						}

						TMap<int32, int32> ComponentSize;
						for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
						{
							if (!VertexCulled[VertexIndex])
							{
								++ComponentSize.FindOrAdd(SurvivorFindRoot(VertexIndex));
							}
						}

						// Key the bridge test by POSITION, for the same reason the shell pass welds: a culled vertex on a UV seam
						// exists several times over, and each copy only ever sees the faces on its own side of the seam.
						TMap<FVector3f, int32> BridgeFirstComponent;
						TSet<FVector3f> BridgePositions;
						for (int32 FaceIndex = 0; FaceIndex < OutGeometryCollection.Indices.Num(); ++FaceIndex)
						{
							const FIntVector& Tri = OutGeometryCollection.Indices[FaceIndex];
							const int32 Corners[3] = { Tri.X, Tri.Y, Tri.Z };

							int32 FaceComponents[3];
							int32 NumFaceComponents = 0;
							for (const int32 Corner : Corners)
							{
								if (VertexCulled[Corner])
								{
									continue;
								}
								const int32 Component = SurvivorFindRoot(Corner);
								const int32* Size = ComponentSize.Find(Component);
								if (!Size || *Size < MinSeveredPieceVerts)
								{
									continue;
								}
								FaceComponents[NumFaceComponents++] = Component;
							}
							if (NumFaceComponents == 0)
							{
								continue;
							}

							for (const int32 Corner : Corners)
							{
								if (!VertexCulled[Corner])
								{
									continue;
								}
								const FVector3f& Position = OutGeometryCollection.Vertex[Corner];
								for (int32 ComponentIndex = 0; ComponentIndex < NumFaceComponents; ++ComponentIndex)
								{
									if (int32* First = BridgeFirstComponent.Find(Position))
									{
										if (*First != FaceComponents[ComponentIndex])
										{
											BridgePositions.Add(Position);
										}
									}
									else
									{
										BridgeFirstComponent.Add(Position, FaceComponents[ComponentIndex]);
									}
								}
							}
						}

						if (BridgePositions.IsEmpty())
						{
							break;
						}

						int32 NumRestoredThisPass = 0;
						for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
						{
							if (VertexCulled[VertexIndex] && BridgePositions.Contains(OutGeometryCollection.Vertex[VertexIndex]))
							{
								VertexCulled[VertexIndex] = false;
								++NumRestoredThisPass;
							}
						}
						if (NumRestoredThisPass == 0)
						{
							break;
						}
						NumSeveranceVertsRestored += NumRestoredThisPass;
						++NumSeverancePasses;
					}
				}
			}

			if (bAnyCulled)
			{
				// Remove every face that touches a culled vertex (RemoveElements fixes up the geometry-group
				// face counts and reindexes the face group for us).
				TArray<int32> FacesToRemove;
				for (int32 FaceIndex = 0; FaceIndex < OutGeometryCollection.Indices.Num(); ++FaceIndex)
				{
					const FIntVector& Tri = OutGeometryCollection.Indices[FaceIndex];
					if (VertexCulled[Tri.X] || VertexCulled[Tri.Y] || VertexCulled[Tri.Z])
					{
						FacesToRemove.Add(FaceIndex);
					}
				}

				if (FacesToRemove.Num() > 0)
				{
					// Find the sockets this removal is about to open while the mesh is still whole: the rims are only
					// recognisable by comparing each edge's before/after face counts. See FindCullExposedHoles.
					TBitArray<> FaceRemoved(false, OutGeometryCollection.Indices.Num());
					for (const int32 FaceToRemove : FacesToRemove)
					{
						FaceRemoved[FaceToRemove] = true;
					}
					TArray<FPVHoleLoop> HoleLoops;
					FPVHoleFillStats HoleStats;
					if (MeshBuilderParams.ImportCull.bFillHoles)
					{
						FindCullExposedHoles(OutGeometryCollection, BindPositions, FaceRemoved, HoleLoops, HoleStats);
					}
					// Leaving HoleLoops empty is all it takes to disable capping: the remaps below and
					// AppendHoleCaps all iterate it, so they become no-ops and the sockets stay open.

					// The rims recorded which surviving face exposed each of their edges, in pre-cull face
					// indexing, so rewrite those before the removal shifts them out from under us.
					RemapHoleLoopFaces(HoleLoops, FacesToRemove, OutGeometryCollection.Indices.Num());
					OutGeometryCollection.RemoveElements(FGeometryCollection::FacesGroup, FacesToRemove);

					// Drop vertices no longer referenced by any surviving face so they don't inflate the
					// bounds or linger as stray points (RemoveElements reindexes the surviving faces' indices).
					TBitArray<> VertexUsed(false, OutGeometryCollection.Vertex.Num());
					for (int32 FaceIndex = 0; FaceIndex < OutGeometryCollection.Indices.Num(); ++FaceIndex)
					{
						const FIntVector& Tri = OutGeometryCollection.Indices[FaceIndex];
						VertexUsed[Tri.X] = true;
						VertexUsed[Tri.Y] = true;
						VertexUsed[Tri.Z] = true;
					}
					TArray<int32> VerticesToRemove;
					for (int32 VertexIndex = 0; VertexIndex < VertexUsed.Num(); ++VertexIndex)
					{
						if (!VertexUsed[VertexIndex])
						{
							VerticesToRemove.Add(VertexIndex);
						}
					}
					if (VerticesToRemove.Num() > 0)
					{
						RemapHoleLoops(HoleLoops, VerticesToRemove, OutGeometryCollection.Vertex.Num());
						OutGeometryCollection.RemoveElements(FGeometryCollection::VerticesGroup, VerticesToRemove);
					}

					// Patch the sockets shut here - after the compaction, before the MeshPartType tagging - so the cap vertices
					// are tagged Imported and show up in the very render type the holes were diagnosed in.
					CapVertexStart = OutGeometryCollection.Vertex.Num();
					FPVCapReport LargestCap;
					const int32 NumCapTris = AppendHoleCaps(OutGeometryCollection, HoleLoops, LargestCap);
					CapVertexEnd = OutGeometryCollection.Vertex.Num();

					// TODO: remove along with the pv.Skinning.Diagnostics counters.
					UE_LOGF(LogProceduralVegetation, Verbose,
						"PV HoleFill: %i shell(s), restored %i intact shell(s) (-%i verts), unsevered %i vert(s) in "
						"%i pass(es), finished off %i remnant(s) (+%i verts) | culled %i faces | "
						"capped %i hole(s) with %i triangle(s), largest rim %i edges (%i cut open, %i unplugged) | "
						"skipped %i unclosed, %i still-plugged.",
						NumShells, NumShellsRestored, NumRestoredVerts,
						NumSeveranceVertsRestored, NumSeverancePasses, NumShellsFinished, NumPromotedVerts,
						FacesToRemove.Num(), HoleLoops.Num(), NumCapTris, HoleStats.LargestAcceptedEdges,
						HoleLoops.Num() - HoleStats.RimsUnplugged, HoleStats.RimsUnplugged,
						HoleStats.RimsUnclosed, HoleStats.RimsPreExisting);

					UE_LOGF(LogProceduralVegetation, Verbose,
						"PV HoleFill:   largest cap - %i edges, radius %.3f, rim-normal coherence %.3f, apex lift %.3f, "
						"%i dome ring(s), centroid %ls | %i cap(s) re-aimed against their rim normals, %i wound backwards, "
						"%i left flat, %i could not orient positionally, %i raised to clear their rim, %i vert(s) reshaded",
						LargestCap.NumEdges, LargestCap.MeanRadius, LargestCap.NormalCoherence, LargestCap.Lift,
						LargestCap.NumRings, *LargestCap.Centroid.ToString(), LargestCap.NumAxisDisagreements,
						LargestCap.NumWindingReversals, LargestCap.NumFlatFans, LargestCap.NumAxisAbstentions,
						LargestCap.NumLiftsRaisedToRim, LargestCap.NumSeamVertsReshaded);

					for (const FPVRimReport& Report : HoleStats.LargestSkipped)
					{
						UE_LOGF(LogProceduralVegetation, Verbose,
							"PV HoleFill:   skipped rim - %i edges, %i newly exposed, centroid %ls",
							Report.NumEdges, Report.NumNewlyExposed, *Report.Centroid.ToString());
					}
				}
			}
		}
	}

	{
		const PV::FBindBudNumbersAttributeConstView RetainedBindBuds = PV::FBindBudNumbersAttribute::FindAttribute(OutGeometryCollection);
		const PV::FBindWeightsAttributeConstView RetainedBindWeights = PV::FBindWeightsAttribute::FindAttribute(OutGeometryCollection);
		if (RetainedBindBuds && RetainedBindWeights)
		{
			TBitArray<> VertexReferenced(false, OutGeometryCollection.Vertex.Num());
			for (const FIntVector& Tri : OutGeometryCollection.Indices.GetConstArray())
			{
				VertexReferenced[Tri.X] = true;
				VertexReferenced[Tri.Y] = true;
				VertexReferenced[Tri.Z] = true;
			}

			for (int32 VertexIndex = 0; VertexIndex < VertexReferenced.Num(); ++VertexIndex)
			{
				if (!VertexReferenced[VertexIndex] || !RetainedBindBuds.IsValidIndex(VertexIndex)
					|| !RetainedBindWeights.IsValidIndex(VertexIndex))
				{
					continue;
				}

				const int32 DominantBud = FindDominantBud(RetainedBindBuds[VertexIndex], RetainedBindWeights[VertexIndex]);
				const int32 RefinedPoint = InSharedDeformData.BudToRefinedPoint.IsValidIndex(DominantBud)
					? InSharedDeformData.BudToRefinedPoint[DominantBud]
					: INDEX_NONE;
				if (OutMeshedPoints.IsValidIndex(RefinedPoint))
				{
					OutMeshedPoints[RefinedPoint] = true;
				}
			}
		}
	}

	// Tag every retained imported vertex "Imported" so the part-filtered debug render types (PVDataVisualization)
	// can tell it from what AppendGrownGeometry appends below. Must run after the cull, which reindexes.
	const int32 NumImportedVerts = OutGeometryCollection.Vertex.Num();
	{
		TManagedArray<uint8>* MeshPartTypeAttr = OutGeometryCollection.FindOrAddAttributeTyped<uint8>(
			PV::AttributeNames::MeshPartType, FGeometryCollection::VerticesGroup);
		for (int32 VertexIndex = 0; VertexIndex < NumImportedVerts; ++VertexIndex)
		{
			(*MeshPartTypeAttr)[VertexIndex] = static_cast<uint8>(EPVMeshPartType::Imported);
		}

		// Diagnostic re-tag: lift the caps out of the Imported bucket so "Mesh - Blend only" shows the patches alone.
		// Only the vertices this pass added are in this range; shared rim vertices stay Imported. TODO: remove.
		if (GPVHoleFillShowCaps && CapVertexStart != INDEX_NONE)
		{
			for (int32 VertexIndex = CapVertexStart; VertexIndex < CapVertexEnd && VertexIndex < NumImportedVerts; ++VertexIndex)
			{
				(*MeshPartTypeAttr)[VertexIndex] = static_cast<uint8>(EPVMeshPartType::Blend);
			}
		}
	}

	AppendGrownGeometry(InBaseSkeleton, InPlantProfileCollection, MeshBuilderParams, InLODParams, InSharedData,
		InImportedMeshCollection, InOutMeshesData, OutGeometryCollection, OutMeshedPoints);

	OutGeometryCollection.UpdateBoundingBox();
}

void FPVMeshBuilder::AddPointsToSkeleton(FManagedArrayCollection& OutCollection, int32 SkeletonResolution)
{
	PV::Facades::FBranchFacade BranchFacade(OutCollection);
	PV::Facades::FPointFacade PointFacade(OutCollection);
	
	const int32 NumOfBranches = BranchFacade.GetElementCount();
	const int32 NumOfPoints = PointFacade.GetElementCount();

	int32 LongestBranchIndex = -1;
	float LongestBranchLength = TNumericLimits<float>::Lowest();
	TMap<int32, TArray<int32>> BranchIndexToBranchPoints;
	BranchIndexToBranchPoints.Reserve(NumOfPoints);
	
	for (int32 BranchIndex = 0; BranchIndex < NumOfBranches; BranchIndex++)
	{
		const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);
		TArray<int32> SortedPointIndices = BranchPoints;
		SortedPointIndices.Sort([&PointFacade](const int32& A, const int32& B)
			{
				return PointFacade.GetLengthFromRoot(A) < PointFacade.GetLengthFromRoot(B);
			});
		BranchIndexToBranchPoints.Add(BranchIndex, SortedPointIndices);
		
		if (BranchPoints.Num() < 2)
		[[unlikely]]
		{
			continue;
		}

		const float BranchLength = PointFacade.GetLengthFromRoot(SortedPointIndices.Last()) - PointFacade.GetLengthFromRoot(SortedPointIndices[0]);
		if (BranchLength > LongestBranchLength)
		{
			LongestBranchLength = BranchLength;
			LongestBranchIndex = BranchIndex;
		}
	}
	
	if (LongestBranchIndex == -1)
	{
		return;
	}
	
	const float DivisionUnitLength = LongestBranchLength / (10.0f * static_cast<float>(SkeletonResolution));
	
	for (int32 BranchIndex = 0; BranchIndex < NumOfBranches; BranchIndex++)
	{
		const TArray<int32>& BranchPoints = BranchIndexToBranchPoints[BranchIndex];
		TArray<int32> BranchPointsUpdated(BranchPoints);
		if (BranchPoints.Num() < 2)
		[[unlikely]]
		{
			continue;
		}
		
		for (int32 i = 0; i < BranchPoints.Num() - 1; i++)
		{
			const int32 CurrentPointIndex = BranchPoints[i];
			const int32 NextPointIndex = BranchPoints[i + 1];
			const int32 CurrentPointBudNumber = PointFacade.GetBudNumber(CurrentPointIndex);

			const float DistanceBetweenPoints = PointFacade.GetLengthFromRoot(NextPointIndex) - PointFacade.GetLengthFromRoot(CurrentPointIndex);
			const int32 NumOfSections = FMath::RoundToInt32(DistanceBetweenPoints / DivisionUnitLength);
		
			if (NumOfSections <= 1)
			[[unlikely]]
			{
				continue;
			}
		
			const float SectionLength = DistanceBetweenPoints / NumOfSections;
			const int32 NumberOfPointsToAdd = NumOfSections - 1;
		
			for (int32 j = 0; j < NumberOfPointsToAdd; j++)
			{
				const float Alpha = (SectionLength * (j + 1)) / DistanceBetweenPoints;
				const int32 NewPointIndex = PV::Utilities::AddInterpolatedPointToCollection(
					OutCollection,
					BranchIndex,
					CurrentPointIndex,
					NextPointIndex,
					Alpha,
					CurrentPointBudNumber);
				
				BranchPointsUpdated.Add(NewPointIndex);
			}
		}
		
		BranchPointsUpdated.Sort([&PointFacade](const int32& A, const int32& B)
			{
				return PointFacade.GetLengthFromRoot(A) < PointFacade.GetLengthFromRoot(B);
			});
		BranchFacade.SetPoints(BranchIndex, MoveTemp(BranchPointsUpdated));
	}
}

void FPVMeshBuilder::ApplyNoiseToSkeleton(FManagedArrayCollection& OutCollection, const FPVMeshBuilderParams& MeshBuilderParams)
{
	if (MeshBuilderParams.SkeletonShaping.Entries.IsEmpty())
	{
		return;
	}

	const PV::FBranchPointsAttributeConstView BranchPointsAttr = PV::FBranchPointsAttribute::FindAttribute(OutCollection);
	const PV::FBranchParentsAttributeConstView BranchParentsAttr = PV::FBranchParentsAttribute::FindAttribute(OutCollection);
	const PV::FBranchParentNumberAttributeView BranchParentNumberAttr = PV::FBranchParentNumberAttribute::FindAttribute(OutCollection);
	const PV::FBranchNumberAttributeConstView BranchNumbersAttr = PV::FBranchNumberAttribute::FindAttribute(OutCollection);
	const PV::FBranchHierarchyNumberAttributeConstView BranchHierarchyNumbersAttr = PV::FBranchHierarchyNumberAttribute::FindAttribute(OutCollection);
	PV::FPointPositionAttributeView PointPositionsAttr = PV::FPointPositionAttribute::FindAttribute(OutCollection);

	if (!BranchPointsAttr.IsValid() || !BranchParentsAttr.IsValid() || !BranchNumbersAttr.IsValid()
		|| !BranchHierarchyNumbersAttr.IsValid() || !PointPositionsAttr.IsValid() || !BranchParentNumberAttr.IsValid())
	{
		return;
	}

	const int32 NumBranches = BranchPointsAttr.Num();
	const int32 TotalPoints = PointPositionsAttr.Num();
	if (NumBranches == 0 || TotalPoints == 0)
	{
		return;
	}

	// Sort entries once by generation ascending so the per-branch lookup can use a
	// simple linear scan with early termination and always sees fallback candidates
	// in order from lowest to highest generation.
	TArray<FPVSkeletonShapingEntry> SortedEntries = MeshBuilderParams.SkeletonShaping.Entries;
	SortedEntries.Sort([](const FPVSkeletonShapingEntry& A, const FPVSkeletonShapingEntry& B)
	{
		return A.Generation < B.Generation;
	});

	// Returns the entry that governs a branch of the given hierarchy generation, or
	// nullptr when no entry covers it (no noise should be applied to that branch).
	//
	// Priority rules:
	//   1. An entry whose Generation == BranchGen is an exact match and wins outright.
	//   2. Otherwise, the highest-generation entry whose Generation < BranchGen AND
	//      bImpactRemainingGenerations == true acts as the fallback ("cascade down").
	//   A higher-generation exact match always beats a lower-generation cascade entry.
	auto FindEntryForGeneration = [&SortedEntries](const int32 BranchGen) -> const FPVSkeletonShapingEntry*
	{
		const FPVSkeletonShapingEntry* BestFallback = nullptr;
		for (const FPVSkeletonShapingEntry& Entry : SortedEntries)
		{
			if (Entry.Generation > BranchGen)
			{
				break; // Entries are sorted; nothing further can match.
			}
			if (Entry.Generation == BranchGen)
			{
				return &Entry; // Exact match — highest possible priority.
			}
			// Entry.Generation < BranchGen
			if (Entry.bImpactRemainingGenerations)
			{
				BestFallback = &Entry; // Overwrite each time; last one is highest gen.
			}
		}
		return BestFallback;
	};

	// ---- Pass 1: Compute the lateral noise displacement for every point ----
	//
	// Every point — including branch-first attachment points — gets a displacement
	// derived from its own world position so the field is spatially coherent.
	// Points whose branch has no applicable noise entry keep a zero displacement.
	// Storing everything in a flat array (indexed by point index) lets pass 2
	// replace attachment displacements in O(1).
	TArray<FVector3f> Displacements;
	Displacements.SetNumZeroed(TotalPoints);

	TSet<int32> FusedAttachmentPoints;
	FusedAttachmentPoints.Reserve(NumBranches);
	
	for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
	{
		const int32 ParentBranchIndex = PV::PlantTraversalHelper::GetBranchParentIndex(BranchParentNumberAttr, BranchNumbersAttr, BranchIndex);
		if (ParentBranchIndex == INDEX_NONE)
		{
			continue;
		}
		const TArray<int32>& ChildBranchPoints = BranchPointsAttr[BranchIndex];
		if (ChildBranchPoints.IsEmpty())
		{
			continue;
		}
		if (BranchPointsAttr[ParentBranchIndex].Contains(ChildBranchPoints[0]))
		{
			FusedAttachmentPoints.Add(ChildBranchPoints[0]);
		}
	}

	for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
	{
		// Resolve which noise entry governs this branch's hierarchy generation.
		// Branches with no applicable entry contribute zero displacement.
		const int32 BranchGen = BranchHierarchyNumbersAttr[BranchIndex];
		const FPVSkeletonShapingEntry* Entry = FindEntryForGeneration(BranchGen);
		if (!Entry)
		{
			continue;
		}

		const TArray<int32>& BranchPoints = BranchPointsAttr[BranchIndex];
		const int32 NumPoints = BranchPoints.Num();
		if (NumPoints < 2)
		{
			continue;
		}

		const float Strength  = Entry->NoiseStrength;
		const float Frequency = Entry->NoiseFrequency;
		const float SeedScale = static_cast<float>(Entry->NoiseSeed);
		const FVector SeedOffset(SeedScale * 127.1f, SeedScale * 311.7f, SeedScale * 74.7f);

		// Snapshot original positions so the tangent used for lateral projection
		// always comes from the unperturbed skeleton — this prevents compounding
		// errors on densely interpolated branches.
		TArray<FVector3f> OrigPos;
		OrigPos.Reserve(NumPoints);
		for (int32 i = 0; i < NumPoints; ++i)
		{
			OrigPos.Add(PointPositionsAttr[BranchPoints[i]]);
		}

		// For non-trunk branches, BranchPoints[0] is the attachment point.
		// • Fused topology: that index is shared with the parent branch; writing
		//   child-generation noise here would overwrite the correct parent value.
		// • Split topology: the displacement will be replaced by the parent's in Pass 2.
		// Starting from index 1 is safe and correct for both topologies; OrigPos[0] is
		// still captured above so that the tangent at i=1 can use central-differencing.
		const bool bHasParentBranch = (PV::PlantTraversalHelper::GetBranchParentIndex(BranchParentNumberAttr, BranchNumbersAttr, BranchIndex) != INDEX_NONE);
		const int32 NoiseStartIndex = bHasParentBranch ? 1 : 0;

		for (int32 i = NoiseStartIndex; i < NumPoints; ++i)
		{
			// Sample three independent Perlin channels at domain-offset coordinates
			// for a coherent, non-axis-aligned 3D displacement field.
			const FVector SamplePos = FVector(OrigPos[i]) * Frequency + SeedOffset;
			FVector3f NoiseVec(
				static_cast<float>(FMath::PerlinNoise3D(SamplePos)),
				static_cast<float>(FMath::PerlinNoise3D(FVector(SamplePos.Y + 31.41, SamplePos.Z + 159.27, SamplePos.X + 26.53))),
				static_cast<float>(FMath::PerlinNoise3D(FVector(SamplePos.Z + 271.83, SamplePos.X + 182.84, SamplePos.Y + 14.14)))
			);

			// Central-difference tangent (forward/backward at the ends).
			FVector3f Tangent;
			if (i > 0 && i < NumPoints - 1)
			{
				Tangent = (OrigPos[i + 1] - OrigPos[i - 1]).GetSafeNormal();
			}
			else if (i == NumPoints - 1)
			{
				Tangent = (OrigPos[i] - OrigPos[i - 1]).GetSafeNormal();
			}
			else
			{
				Tangent = (OrigPos[i + 1] - OrigPos[i]).GetSafeNormal();
			}

			// Project out the along-tangent component so displacement is purely
			// lateral — this prevents the tangent direction from flipping between
			// consecutive points, which is the primary cause of vertex-ring twisting.
			if (!Tangent.IsNearlyZero())
			{
				NoiseVec -= Tangent * FVector3f::DotProduct(NoiseVec, Tangent);
			}

			Displacements[BranchPoints[i]] = NoiseVec * Strength;
		}
	}

	// ---- Pass 2: Synchronise child attachment displacements with the parent ----
	//
	// The first point of a child branch is spatially coincident with a point on the
	// parent branch.  If their displacements differ, the child tube visually detaches
	// from the parent surface.  The fix: replace the child's first-point displacement
	// with the displacement of the nearest parent-branch point.
	//
	// Branches are visited in hierarchy order (root → tips) so that when a chain of
	// branches is present (grandparent → parent → child) the parent's first-point
	// displacement is already the corrected value by the time the child is visited.
	TArray<int32> HierarchySortedBranches;
	HierarchySortedBranches.Reserve(NumBranches);
	for (int32 Index = 0; Index < NumBranches; ++Index)
	{
		HierarchySortedBranches.Add(Index);
	}
	HierarchySortedBranches.Sort([&BranchParentsAttr](int32 Index1, int32 Index2)
	{
		const int32 Index1Hierarchy = BranchParentsAttr[Index1].Num();
		const int32 Index2Hierarchy = BranchParentsAttr[Index2].Num();
		if (Index1Hierarchy == Index2Hierarchy)
		{
			return Index1 < Index2;
		}
		return Index1Hierarchy < Index2Hierarchy;
	});

	for (const int32 BranchIndex : HierarchySortedBranches)
	{
		const int32 ParentBranchIndex = PV::PlantTraversalHelper::GetBranchParentIndex(BranchParentNumberAttr, BranchNumbersAttr, BranchIndex);
		if (ParentBranchIndex == INDEX_NONE)
		{
			continue; // Trunk / root — no parent to sync with.
		}

		const TArray<int32>& ChildPoints = BranchPointsAttr[BranchIndex];
		if (ChildPoints.Num() == 0)
		{
			continue;
		}

		const TArray<int32>& ParentPoints = BranchPointsAttr[ParentBranchIndex];
		if (ParentPoints.Num() == 0)
		{
			continue;
		}

		const int32 ChildFirstPoint = ChildPoints[0];
		const FVector3f ChildFirstPos = PointPositionsAttr[ChildFirstPoint];

		// Find the parent point whose original position is closest to the child
		// attachment so we match the displacement of the correct parent point.
		const int32* ClosestParentPoint = Algo::MinElement(ParentPoints,
			[&ChildFirstPos, &PointPositionsAttr](const int32 A, const int32 B)
			{
				return FVector3f::DistSquared(PointPositionsAttr[A], ChildFirstPos) <
				       FVector3f::DistSquared(PointPositionsAttr[B], ChildFirstPos);
			});

		if (ClosestParentPoint)
		{
			// Overwrite the child first-point displacement with the parent's so
			// both the parent tube and the child's root ring move identically.
			Displacements[ChildFirstPoint] = Displacements[*ClosestParentPoint];
		}
	}

	// ---- Pass 3: Apply displacements ----
	for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
	{
		const TArray<int32>& BranchPoints = BranchPointsAttr[BranchIndex];
		const int32 NumPoints = BranchPoints.Num();
		if (NumPoints < 2)
		{
			continue;
		}

		// For fused-topology branches BranchPoints[0] is the same point index as the
		// parent's attachment point.  The parent branch's loop above has already applied
		// the displacement to it; applying it here a second time would double-displace
		// that shared point while all neighbouring points move only once.
		// For split-topology branches BranchPoints[0] is a unique index that is not
		// present in FusedAttachmentPoints, so it must be displaced here as normal.
		const bool bFirstPointFused = (PV::PlantTraversalHelper::GetBranchParentIndex(BranchParentNumberAttr, BranchNumbersAttr, BranchIndex) != INDEX_NONE)
		                           && FusedAttachmentPoints.Contains(BranchPoints[0]);
		const int32 ApplyStartIndex = bFirstPointFused ? 1 : 0;

		for (int32 i = ApplyStartIndex; i < NumPoints; ++i)
		{
			const int32 PointIndex = BranchPoints[i];
			PointPositionsAttr[PointIndex] = PointPositionsAttr[PointIndex] + Displacements[PointIndex];
		}
	}

	// ---- Pass 4: Smooth point positions along each branch ----
	//
	// Iterative Laplacian smoothing is applied to the final point positions so that
	// Smoothness produces a visible smooth curve regardless of whether NoiseStrength
	// is zero.  Operating on positions (rather than displacements) means the pass
	// succeeds even when the entire noise amplitude is 0.
	// The attachment point and tip are pinned so branches remain geometrically connected.
	PV::Facades::FBranchFacade BranchFacade(OutCollection);

	TArray<int32> BranchIndices;
	BranchFacade.GetSortedBranchIndicesByHierarchy(BranchIndices);
	for (int32 BranchIndex : BranchIndices)
	{
		const int32 BranchGen = BranchHierarchyNumbersAttr[BranchIndex];
		const FPVSkeletonShapingEntry* Entry = FindEntryForGeneration(BranchGen);
		if (!Entry || Entry->Smoothness <= 0.0f)
		{
			continue;
		}

		const TArray<int32>& BranchPoints = BranchPointsAttr[BranchIndex];
		const int32 NumPoints = BranchPoints.Num();

		// Need at least one interior point between the two pinned endpoints.
		if (NumPoints < 3)
		{
			continue;
		}

		// Map Smoothness [0,1] to iteration count [1,10].
		const int32 SmoothIterations = FMath::Max(1, FMath::RoundToInt(Entry->Smoothness * 10.0f));

		// Extract positions into a local double-buffer for in-place smoothing.
		TArray<FVector3f> BranchPositions;
		BranchPositions.SetNum(NumPoints);
		for (int32 i = 0; i < NumPoints; ++i)
		{
			BranchPositions[i] = PointPositionsAttr[BranchPoints[i]];
		}
		TArray<FVector3f> TempPositions = BranchPositions;

		for (int32 Iter = 0; Iter < SmoothIterations; ++Iter)
		{
			// Smooth interior points only; the attachment (1) and
			// tip (NumPoints-1) are never written so their values carry forward
			// unchanged through every Swap, keeping the branch connected.
			for (int32 i = 1; i < NumPoints - 1; ++i)
			{
				TempPositions[i] = (BranchPositions[i - 1] + BranchPositions[i] + BranchPositions[i + 1]) / 3.0f;
			}
			Swap(BranchPositions, TempPositions);
		}

		// Write smoothed positions back.
		for (int32 i = 1; i < NumPoints - 1; ++i)
		{
			PointPositionsAttr[BranchPoints[i]] = BranchPositions[i];
		}
	}
}

TBitArray<> FPVMeshBuilder::CollectHardPoints(const PV::Facades::FBranchFacade& BranchFacade, const PV::Facades::FPointFacade& PointFacade,
                                              const PV::Facades::FPlantFacade& PlantFacade, PV::FPointNjordPixelIndexAttributeConstView NjordPixelIndexAttribute)
{
	TBitArray<> HardPoints(false, PointFacade.GetElementCount());
	TSet<int32> BranchSourceBudNumbers;
	BranchSourceBudNumbers.Reserve(BranchFacade.GetElementCount());
	TSet<int32> BranchSourcePointIndices;
	BranchSourcePointIndices.Reserve(BranchFacade.GetElementCount());

	for (int32 BranchIndex = 0; BranchIndex < BranchFacade.GetElementCount(); ++BranchIndex)
	{
		const int32 SourceBudNumber = BranchFacade.GetBranchSourceBudNumber(BranchIndex);
		BranchSourceBudNumbers.Add(SourceBudNumber);

		const int32 ParentBranchIndex = BranchFacade.GetParentBranchIndex(BranchIndex);

		if (const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);
			ParentBranchIndex != INDEX_NONE
			&& BranchPoints.Num() > 0)
		{
			const FVector3f FirstPointPosition = PointFacade.GetPosition(BranchPoints[0]);
			const TArray<int32>& ParentBranchPoints = BranchFacade.GetPoints(ParentBranchIndex);
			const int32* Closest = Algo::MinElement(ParentBranchPoints,
				[FirstPointPosition, PointFacade](const int32& PointIndexA, const int32& PointIndexB)
					{
						return FVector3f::Dist(PointFacade.GetPosition(PointIndexA), FirstPointPosition) <
							FVector3f::Dist(PointFacade.GetPosition(PointIndexB), FirstPointPosition);
					});
			const int32 ClosestPointIndex = Closest
				? *Closest
				: INDEX_NONE;

			if (ClosestPointIndex != INDEX_NONE)
			{
				BranchSourcePointIndices.Add(ClosestPointIndex);
			}
		}
	}

	for (int32 BranchIndex = 0; BranchIndex < BranchFacade.GetElementCount(); ++BranchIndex)
	{
		const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);
		if (BranchPoints.Num() == 0)
		{
			continue;
		}

		const int32 LastPointIndex = BranchPoints.Last();
		const int32 FirstPointIndex = BranchPoints[0];

		for (int32 i = 0; i < BranchPoints.Num(); ++i)
		{
			const int32 PointIndex = BranchPoints[i];
			const int32 PointBudNumber = PointFacade.GetBudNumber(PointIndex);
			const float NjordPixelIndex = NjordPixelIndexAttribute[PointIndex];

			bool bIsSeedPoint = PlantFacade.IsTrunkIndex(BranchIndex) && PointIndex == FirstPointIndex;
			bool bIsBranchJoint = (PV::AttributesHelper::IsOriginalSkeletonPoint(NjordPixelIndex)
					&& BranchSourceBudNumbers.Contains(PointBudNumber))
				|| BranchSourcePointIndices.Contains(PointIndex);

			if (PointIndex == FirstPointIndex ||
				PointIndex == LastPointIndex ||
				bIsSeedPoint ||
				bIsBranchJoint
			)
			{
				HardPoints[PointIndex] = true;
			}
		}
	}

	return HardPoints;
}

TSet<int32> FPVMeshBuilder::ComputePointGradients(PV::FPointHullGradientAttributeConstView HullGradientAttribute,
                                                  PV::FPointMainTrunkGradientAttributeConstView MainTrunkGradientAttribute,
                                                  PV::FPointGroundGradientAttributeConstView GroundGradientAttribute,
                                                  PV::FPointScaleGradientAttributeConstView ScaleGradientAttribute,
                                                  const FPVMeshBuilderLODParams& InLODParams, const TBitArray<>& HardPoints,
                                                  const float MaxPointScale, TArray<float>& OutMeshDivisionsGradients,
                                                  TArray<float>& OutDeltaModifiers)
{
	TSet<int32> PointsToRemove;
	OutMeshDivisionsGradients.Reserve(HullGradientAttribute.Num());
	OutDeltaModifiers.Reserve(HullGradientAttribute.Num());

	const FPVMeshBuilderMeshDetailParams& MeshDetails = InLODParams.MeshDetails;
	const FRichCurve* const HullRetentionCurve = MeshDetails.HullRetentionGradient.GetRichCurveConst();
	const FRichCurve* const MainTrunkRetentionCurve = MeshDetails.MainTrunkRetentionGradient.GetRichCurveConst();
	const FRichCurve* const GroundRetentionCurve = MeshDetails.GroundRetentionGradient.GetRichCurveConst();
	const FRichCurve* const ScaleRetentionCurve = MeshDetails.ScaleRetentionGradient.GetRichCurveConst();

	for (int32 PointIndex = 0; PointIndex < HullGradientAttribute.Num(); ++PointIndex)
	{
		const float HullGradient = HullGradientAttribute[PointIndex];
		const float MainTrunkGradient = MainTrunkGradientAttribute[PointIndex];
		const float GroundGradient = GroundGradientAttribute[PointIndex];
		const float ScaleGradient = ScaleGradientAttribute[PointIndex];

		const float SampledScaleGradient = ScaleRetentionCurve->Eval(1.0f - ScaleGradient);
		const float SampledHullGradient = HullRetentionCurve->Eval(1.0f - HullGradient);
		const float SampledMainTrunkGradient = MainTrunkRetentionCurve->Eval(1.0f - MainTrunkGradient);
		const float SampledGroundGradient = GroundRetentionCurve->Eval(1.0f - GroundGradient);

		// Compute scale removal gradient
		const float PointHullGradient = SampledHullGradient * MeshDetails.HullRetention;
		const float PointMainTrunkGradient = SampledMainTrunkGradient * MeshDetails.MainTrunkRetention;
		const float PointGroundGradient = SampledGroundGradient * MeshDetails.GroundRetention;

		const float ScaleRemovalGradient =
			(ScaleGradient + PointHullGradient + PointMainTrunkGradient + PointGroundGradient) * MaxPointScale / 100.0f;

		// Compute mesh divisions gradient
		const float InterpolatedHullGradient = FMath::GetMappedRangeValueClamped(
			FVector2f(0.0f, 1.0f),
			FVector2f(SampledHullGradient, 1.0f),
			1.0f - MeshDetails.HullRetention);
		const float InterpolatedMainTrunkGradient = FMath::GetMappedRangeValueClamped(
			FVector2f(0.0f, 1.0f),
			FVector2f(SampledMainTrunkGradient, 1.0f),
			1.0f - MeshDetails.MainTrunkRetention);
		const float InterpolatedGroundGradient = FMath::GetMappedRangeValueClamped(
			FVector2f(0.0f, 1.0f),
			FVector2f(SampledGroundGradient, 1.0f),
			1.0f - MeshDetails.GroundRetention);

		const float MeshDivisionsGradient = SampledScaleGradient * InterpolatedHullGradient * InterpolatedMainTrunkGradient *
			InterpolatedGroundGradient;
		OutMeshDivisionsGradients.Add(MeshDivisionsGradient);

		// Compute delta modifier gradient
		const float DeltaModifierGradient =
			(SampledScaleGradient * MeshDetails.ScaleRetention) +
			(SampledHullGradient * MeshDetails.HullRetention) +
			(SampledMainTrunkGradient * MeshDetails.MainTrunkRetention) +
			(SampledGroundGradient * MeshDetails.GroundRetention);

		const bool bIsHardPoint = HardPoints[PointIndex];

		// Should the point be removed per scale gradient
		if (!bIsHardPoint && MeshDetails.PointRemoval > 0.0f && ScaleRemovalGradient < MeshDetails.PointRemoval)
		{
			PointsToRemove.Add(PointIndex);
		}

		// Compute delta modifier
		float DeltaModifier = 1.0f;
		if (!bIsHardPoint)
		{
			DeltaModifier = MeshDetails.SegmentRetentionImpact * DeltaModifierGradient;
		}
		OutDeltaModifiers.Add(DeltaModifier);
	}

	return PointsToRemove;
}

float FPVMeshBuilder::GetMaxDeltaBetweenHardPoints(const PV::Facades::FBranchFacade& BranchFacade, const PV::Facades::FPointFacade& PointFacade,
                                                   const TBitArray<>& HardPoints)
{
	float MaxDeltaBetweenHardPoints = 0.0f;

	for (int32 BranchIndex = 0; BranchIndex < BranchFacade.GetElementCount(); ++BranchIndex)
	{
		const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);

		if (BranchPoints.Num() < 2)
		{
			continue;
		}

		TArray<int32> IndicesOfHardPointsForBranch;
		IndicesOfHardPointsForBranch.Add(0);

		for (int32 Idx = 1; Idx < BranchPoints.Num() - 1; ++Idx)
		{
			if (HardPoints[BranchPoints[Idx]])
			{
				IndicesOfHardPointsForBranch.Add(Idx);
			}
		}

		IndicesOfHardPointsForBranch.Add(BranchPoints.Num() - 1);

		for (int32 Idx = 0; Idx < IndicesOfHardPointsForBranch.Num() - 1; ++Idx)
		{
			const int32 Pt0Index = BranchPoints[IndicesOfHardPointsForBranch[Idx]];
			const int32 Pt2Index = BranchPoints[IndicesOfHardPointsForBranch[Idx + 1]];
			const FVector Pt0Position = FVector(PointFacade.GetPosition(Pt0Index));
			const FVector Pt2Position = FVector(PointFacade.GetPosition(Pt2Index));

			for (int32 k = IndicesOfHardPointsForBranch[Idx]; k < IndicesOfHardPointsForBranch[Idx + 1]; ++k)
			{
				const int32 Pt1Index = BranchPoints[k];
				const FVector Pt1Position = FVector(PointFacade.GetPosition(Pt1Index));

				if (const float Delta = FMath::PointDistToLine(Pt1Position, Pt2Position - Pt0Position, Pt0Position);
					Delta > MaxDeltaBetweenHardPoints)
				{
					MaxDeltaBetweenHardPoints = Delta;
				}
			}
		}
	}

	return MaxDeltaBetweenHardPoints;
}

void FPVMeshBuilder::PerformPathSimplification(const PV::Facades::FBranchFacade& BranchFacade,
                                               const PV::Facades::FPointFacade& PointFacade, const FPVMeshBuilderLODParams& InLODParams,
                                               const FSharedSkeletonData& InSharedData, const TArray<float>& DeltaModifiers,
                                               TSet<int32>& InOutPointsToRemove)
{
	const TBitArray<>& HardPoints = InSharedData.HardPoints;
	const float MaxDeltaBetweenHardPoints = InSharedData.MaxDeltaBetweenHardPoints;

	const int32 Iterations = InLODParams.MeshDetails.Accuracy;
	// Epsilon is the maximum allowed curvature error
	const float Epsilon = FMath::Pow(InLODParams.MeshDetails.SegmentReduction, 2) / static_cast<float>(Iterations);

	for (int32 BranchIndex = 0; BranchIndex < BranchFacade.GetElementCount(); ++BranchIndex)
	{
		TArray<int32> BranchPoints = BranchFacade.GetPoints(BranchIndex).FilterByPredicate(
			[&InOutPointsToRemove](const int32 PointIndex)
				{
					return !InOutPointsToRemove.Contains(PointIndex);
				});

		for (int32 j = 0; j < Iterations; ++j)
		{
			const float IterationEpsilon = Epsilon * (j + 1);
			for (int32 i = 1; i < BranchPoints.Num() - 1; ++i)
			{
				const int32 Pt0Index = BranchPoints[i - 1],
				            Pt1Index = BranchPoints[i],
				            Pt2Index = BranchPoints[i + 1];
				const FVector Pt0Position = FVector(PointFacade.GetPosition(Pt0Index)),
				              Pt1Position = FVector(PointFacade.GetPosition(Pt1Index)),
				              Pt2Position = FVector(PointFacade.GetPosition(Pt2Index));
				const float DeltaModifier = DeltaModifiers[Pt1Index];
				const float Delta = FMath::PointDistToLine(Pt1Position, Pt2Position - Pt0Position, Pt0Position);

				const float NormalizedDelta = FMath::GetMappedRangeValueClamped(
					FVector2f(0.0f, MaxDeltaBetweenHardPoints),
					FVector2f(0.0f, 1.0f),
					Delta);

				if (NormalizedDelta + DeltaModifier < IterationEpsilon && !HardPoints[Pt1Index])
				{
					InOutPointsToRemove.Add(Pt1Index);
					BranchPoints.Remove(Pt1Index);
					i--;
				}
			}
		}

		// Ensure long chains of removed points do not exceed a maximum threshold
		BranchPoints = BranchFacade.GetPoints(BranchIndex);
		if (BranchPoints.Num() == 0)
		{
			continue;
		}

		FVector3f PreviousPointPosition = PointFacade.GetPosition(BranchPoints[0]);
		float TravelDistance = 0.0f;

		for (int32 i = 0; i < BranchPoints.Num(); ++i)
		{
			const int32 CurrentPointIndex = BranchPoints[i];
			FVector3f CurrentPointPosition = PointFacade.GetPosition(CurrentPointIndex);
			const float Distance = FVector3f::Distance(PreviousPointPosition, CurrentPointPosition) / 100.0f;

			if (InOutPointsToRemove.Contains(CurrentPointIndex))
			{
				TravelDistance += Distance;
			}
			else
			{
				TravelDistance = 0.0f;
			}

			if (TravelDistance > InLODParams.MeshDetails.LongestSegmentLength)
			{
				InOutPointsToRemove.Remove(CurrentPointIndex);
				TravelDistance = 0.0f;
			}

			PreviousPointPosition = CurrentPointPosition;
		}

		// Ensure two kept points are never closer than a minimum threshold
		BranchPoints = BranchFacade.GetPoints(BranchIndex).FilterByPredicate(
			[&InOutPointsToRemove](const int32 PointIndex)
				{
					return !InOutPointsToRemove.Contains(PointIndex);
				});
		PreviousPointPosition = PointFacade.GetPosition(BranchPoints[0]);

		for (int32 i = 0; i < BranchPoints.Num(); ++i)
		{
			const int32 CurrentPointIndex = BranchPoints[i];
			FVector3f CurrentPointPosition = PointFacade.GetPosition(CurrentPointIndex);
			const float Distance = FVector3f::Distance(PreviousPointPosition, CurrentPointPosition) / 100.0f;

			if (Distance < InLODParams.MeshDetails.ShortestSegmentLength && !HardPoints[CurrentPointIndex])
			{
				InOutPointsToRemove.Add(CurrentPointIndex);
			}
			else
			{
				PreviousPointPosition = CurrentPointPosition;
			}
		}
	}
}

TArray<int32> FPVMeshBuilder::ComputeMeshDivisions(const PV::Facades::FBranchFacade& BranchFacade,
                                                   const FPVMeshBuilderLODParams& InLODParams, const TArray<float>& MeshDivisionsGradients,
                                                   const int32 PointCount)
{
	TArray<int32> TargetMeshDivisions;
	static constexpr int32 MinimumDivisions = 3;
	TargetMeshDivisions.Init(MinimumDivisions, PointCount);

	for (int32 BranchIndex = 0; BranchIndex < BranchFacade.GetElementCount(); ++BranchIndex)
	{
		const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);
		const float MinDivisions = static_cast<float>(InLODParams.MeshDetails.MinDivisions);
		const float MaxDivisions = static_cast<float>(InLODParams.MeshDetails.MaxDivisions);
		const FVector2f NormalRange(0.0f, 1.0f);
		const FVector2f DivisionsRange(MinDivisions, MaxDivisions);

		for (int32 i = 0; i < BranchPoints.Num(); ++i)
		{
			const int32 CurrentPointIndex = BranchPoints[i];
			const float MeshDivisionsGradient = MeshDivisionsGradients[CurrentPointIndex];

			const int32 TargetMeshDivisionsForCurrentPoint = FMath::RoundToInt32(
				FMath::GetMappedRangeValueClamped(
					NormalRange,
					DivisionsRange,
					MeshDivisionsGradient));

			TargetMeshDivisions[CurrentPointIndex] = TargetMeshDivisionsForCurrentPoint;
		}
	}

	return TargetMeshDivisions;
}

void FPVMeshBuilder::TriangulateRings(const TArray<int32>& PreviousIndices, const TArray<int32>& CurrentIndices, int32& InOutPolyGroupIndex,
                                      FLocalDynamicMeshData& OutMeshData)
{
	if (!PreviousIndices.IsEmpty())
	[[likely]]
	{
		const float IndexDelta1 = PreviousIndices.Num() < CurrentIndices.Num()
			? static_cast<float>(PreviousIndices.Num()) / CurrentIndices.Num()
			: 1.0f;
		const float IndexDelta2 = CurrentIndices.Num() < PreviousIndices.Num()
			? static_cast<float>(CurrentIndices.Num()) / PreviousIndices.Num()
			: 1.0f;

		for (
			float Index1 = 0.0f, Index2 = 0.0f;
			FMath::RoundToInt32(Index1 + IndexDelta1) <= PreviousIndices.Num() && FMath::RoundToInt32(Index2 + IndexDelta2) <=
			CurrentIndices.Num();
			Index1 += IndexDelta1, Index2 += IndexDelta2
		)
		{
			int32 VertexIndices[4] = {
				PreviousIndices[FMath::RoundToInt32(Index1) % PreviousIndices.Num()],
				CurrentIndices[FMath::RoundToInt32(Index2) % CurrentIndices.Num()],
				PreviousIndices[FMath::RoundToInt32(Index1 + IndexDelta1) % PreviousIndices.Num()],
				CurrentIndices[FMath::RoundToInt32(Index2 + IndexDelta2) % CurrentIndices.Num()],
			};

			if (VertexIndices[0] != VertexIndices[2])
			{
				OutMeshData.Triangles.Emplace(VertexIndices[0], VertexIndices[1], VertexIndices[2], InOutPolyGroupIndex);
			}
			if (VertexIndices[1] != VertexIndices[3])
			{
				OutMeshData.Triangles.Emplace(VertexIndices[1], VertexIndices[3], VertexIndices[2], InOutPolyGroupIndex);
			}

			++InOutPolyGroupIndex;
		}
	}
}

void FPVMeshBuilder::ComputeEffectiveRadiusAttribute(FManagedArrayCollection& InOutSkeleton,
                                                     const FManagedArrayCollection& InPlantProfileCollection,
                                                     const FPVMeshBuilderParams& InMeshBuilderParams)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVMeshBuilder::ComputeEffectiveRadiusAttribute);

	using namespace PV::MeshBuilder::Internal;

	const PV::FPointEffectiveRadiusAttributeView EffectiveRadiusAttribute = PV::FPointEffectiveRadiusAttribute::AddAttribute(InOutSkeleton);
	const PV::FBranchRootEffectiveRadiusAttributeView BranchRootEffectiveRadiusAttribute =
		PV::FBranchRootEffectiveRadiusAttribute::AddAttribute(InOutSkeleton);

	// Const alias: the mutable GetAttribute overload deep-copies the shared branch point arrays.
	const FManagedArrayCollection& ReadOnlySkeleton = InOutSkeleton;
	const PV::FPointScaleAttributeConstView PointScaleAttribute = PV::FPointScaleAttribute::GetAttribute(ReadOnlySkeleton);
	const PV::FPointLengthFromRootAttributeConstView LengthFromRootAttribute = PV::FPointLengthFromRootAttribute::GetAttribute(ReadOnlySkeleton);
	const PV::FBranchPointsAttributeConstView BranchPointsAttribute = PV::FBranchPointsAttribute::GetAttribute(ReadOnlySkeleton);
	const PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute = PV::FBranchParentNumberAttribute::GetAttribute(ReadOnlySkeleton);

	// AddAttribute keeps pre-existing contents, and downstream selection prefers any stale radius above 0 over its own fallback.
	for (float& PointEffectiveRadius : EffectiveRadiusAttribute)
	{
		PointEffectiveRadius = 0.0f;
	}
	for (float& BranchRootRadius : BranchRootEffectiveRadiusAttribute)
	{
		BranchRootRadius = 0.0f;
	}

	const int32 NumBranches = BranchPointsAttribute.Num();

	const PV::Facades::FPlantProfileFacade PlantProfileFacade(InPlantProfileCollection);
	const bool bHasProfile = PlantProfileFacade.NumProfileEntries() > 0;
	const FRichCurve* const FallOffCurve = InMeshBuilderParams.ProfileDetails.FallOff.GetRichCurveConst();
	const bool bProfileAvailable = bHasProfile && FallOffCurve != nullptr;

	// Under-samples the ~101 entry table GetProfileMultiplier indexes via U * 100, but the count is baked into shipped radii.
	constexpr int32 ProfileSamples = 64;

	// The profile sweep depends only on the sample position, so every point reuses the same set of multipliers.
	TArray<float> ProfileMultipliers;
	if (bProfileAvailable)
	{
		const TArray<float>& ProfilePoints = PlantProfileFacade.GetProfilePoints(0);
		ProfileMultipliers.Reserve(ProfileSamples);
		for (int32 SampleIndex = 0; SampleIndex < ProfileSamples; ++SampleIndex)
		{
			const float SampleU = static_cast<float>(SampleIndex) / static_cast<float>(ProfileSamples);
			ProfileMultipliers.Add(GetProfileMultiplier(ProfilePoints, SampleU) * InMeshBuilderParams.ProfileDetails.Scale);
		}
	}

	ParallelForTemplate(
		TEXT("FPVMeshBuilder::ComputeEffectiveRadiusAttribute"),
		NumBranches,
		MinParallelBranchBatchSize,
		[PointScaleAttribute, LengthFromRootAttribute, BranchPointsAttribute, BranchParentNumberAttribute,
			EffectiveRadiusAttribute, BranchRootEffectiveRadiusAttribute, &ProfileMultipliers, &InMeshBuilderParams,
			FallOffCurve, bProfileAvailable](const int32 BranchIndex)
			{
				const TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];
				if (BranchPoints.IsEmpty())
				{
					return;
				}

				const bool bIsTrunk = PV::PlantTraversalHelper::IsTrunk(BranchParentNumberAttribute, BranchIndex);
				const bool bApplyProfile = bProfileAvailable && (InMeshBuilderParams.ProfileDetails.bApplyToBranches || bIsTrunk);

				// Gradient is inlined rather than via GetBranchPointBranchGradient so the two lengths hoist out of the point loop.
				const float BaseLength = LengthFromRootAttribute[BranchPoints[0]];
				const float TipLength = LengthFromRootAttribute[BranchPoints.Last()];

				if (!bIsTrunk)
				{
					const float RootScale = PV::AttributesHelper::GetBranchPointScale(
						PointScaleAttribute, BranchPointsAttribute, BranchParentNumberAttribute, BranchIndex, 0);

					// The root is the branch base, so it samples its own range at the lower bound.
					const float RootGradient = FMath::GetMappedRangeValueClamped(
						FVector2f(BaseLength, TipLength), FVector2f(0.0f, 1.0f), BaseLength);

					float RootEffectiveRadius = RootScale;
					if (bApplyProfile && RootScale > 0.0f)
					{
						RootEffectiveRadius = ComputeProfileEffectiveRadius(RootScale, FallOffCurve->Eval(RootGradient), ProfileMultipliers);
					}

					BranchRootEffectiveRadiusAttribute[BranchIndex] = RootEffectiveRadius;
				}

				for (int32 LocalPointIndex = 0; LocalPointIndex < BranchPoints.Num(); ++LocalPointIndex)
				{
					// Ring 0 of a non-trunk branch is the fused point owned by the parent, recovered on demand via GetBranchPointScale.
					if (LocalPointIndex == 0 && !bIsTrunk)
					{
						continue;
					}

					const int32 PointIndex = BranchPoints[LocalPointIndex];
					const float PointScale = PointScaleAttribute[PointIndex];
					float EffectiveRadius = PointScale;

					if (bApplyProfile && PointScale > 0.0f)
					{
						const float BranchGradient = FMath::GetMappedRangeValueClamped(
							FVector2f(BaseLength, TipLength), FVector2f(0.0f, 1.0f), LengthFromRootAttribute[PointIndex]);
						EffectiveRadius = ComputeProfileEffectiveRadius(PointScale, FallOffCurve->Eval(BranchGradient), ProfileMultipliers);
					}

					EffectiveRadiusAttribute[PointIndex] = FMath::Max(EffectiveRadius, 0.0f);
				}
			},
		EParallelForFlags::Unbalanced
	);
}

float FPVMeshBuilder::GetProfileMultiplier(const TArray<float>& InProfilePoints, const float ProfileUV_U)
{
	if (InProfilePoints.IsEmpty())
	{
		return 1.0f;
	}

	const int32 MaxPointsIndex = InProfilePoints.Num() - 1;
	const int32 ProfileIndex0 = FMath::Min(FMath::FloorToInt(ProfileUV_U * 100), MaxPointsIndex);
	const int32 ProfileIndex1 = FMath::Min(FMath::CeilToInt(ProfileUV_U * 100), MaxPointsIndex);

	const float Scale0 = InProfilePoints[ProfileIndex0];
	const float Scale1 = InProfilePoints[ProfileIndex1];

	const float BlendValue = FMath::GetMappedRangeValueClamped(
		FVector2f(static_cast<float>(ProfileIndex0), static_cast<float>(ProfileIndex1)),
		FVector2f(0.0f, 1.0f),
		ProfileUV_U * 100);

	const float ProfileMultiplier = FMath::Lerp(Scale0, Scale1, BlendValue);

	return ProfileMultiplier;
}

FMeshPointUVData FPVMeshBuilder::ComputePointUVData(const int32 PointIndex, const int32 BranchPointIndex, const bool bPrimitiveIsTrunk,
                                               const TArray<int32>& PrimitivePoints, const PV::Facades::FPointFacade& PointFacade,
                                               const TManagedArray<FVector3f>& PointPositions, const float PointScale)
{
	// For non-trunk branches, the 0th branch ring is the fused point shared with the parent.
	// Its UV attributes belong to the parent, so read UV from BranchPoints[1] and extrapolate
	// backward by the B0→B1 segment length to recover the child's origin UV.
	const bool bRootBranchPoint = !bPrimitiveIsTrunk && BranchPointIndex == 0;

#if DO_ENSURE
	if (bRootBranchPoint)
	{
		ensureMsgf(PrimitivePoints.IsValidIndex(1),
			TEXT("Non-trunk branch at PrimitiveIndex 0 has fewer than 2 points"));
	}
#endif

	const int32 UVPointIndex = (bRootBranchPoint && PrimitivePoints.IsValidIndex(1)) ? PrimitivePoints[1] : PointIndex;

	float TextureCoordV = PointFacade.GetTextureCoordV(UVPointIndex);
	const float TextureCoordUOffset = PointFacade.GetTextureCoordUOffset(UVPointIndex);
	const FVector2f URange = PointFacade.GetURange(UVPointIndex);

	const float Interval = URange.GetMax() - URange.GetMin();
	const float URatio = FMath::IsNearlyZero(Interval) ? 1.0f : 1.0f / Interval;
	TextureCoordV /= URatio;

	if (bRootBranchPoint && PrimitivePoints.IsValidIndex(1))
	{
		// TextureCoordV decreases from root to tip (SetOutputUVs applies UV.Y *= -1), so ring 0
		// must have a higher value than ring 1 to sit "behind" it in texture space.
		// We extrapolate backward by ADDING the B0→B1 segment's UV contribution to ring 1's value.
		// TODO: We need to figure out why changing the root point flips all the branch UVs 
		const float DistToFirstChild = FVector3f::Dist(PointPositions[PointIndex], PointPositions[UVPointIndex]);
		const float SegLength = PointScale > 0.0f ? DistToFirstChild / (PointScale * UE_TWO_PI) : 0.0f;
		TextureCoordV += SegLength * Interval;
	}

	return { TextureCoordV, TextureCoordUOffset, URange };
}

void FPVMeshBuilder::GenerateBranchMeshData(const bool bPrimitiveIsTrunk, const int32 GenerationNumber, const int32 BranchIndex, const TArray<int32>& PrimitivePoints,
                                            const TArray<int32>& BranchLocalPointIndices,
                                            const FDisplacementData& DisplacementData, const FPVMeshBuilderParams& MeshBuilderParams,
                                            const FPVMeshBuilderLODParams& InLODParams, const float MaxPointScale,
                                            const TArray<int32>& TargetMeshDivisions, const FManagedArrayCollection& Collection, const FManagedArrayCollection& InPlantProfileCollection,
                                            FLocalDynamicMeshData& OutLocalMeshData)
{
	if (PrimitivePoints.Num() < 2)
	{
		return;
	}
	
	const PV::Facades::FPointFacade PointFacade(Collection);
	const PV::Facades::FPlantProfileFacade PlantProfileFacade(InPlantProfileCollection);

	bool bShouldApplyProfile =
		PlantProfileFacade.NumProfileEntries() > 0
		&& (MeshBuilderParams.ProfileDetails.bApplyToBranches || bPrimitiveIsTrunk);

	TArray<float> ProfilePoints;
	if (bShouldApplyProfile)
	{
		ProfilePoints = PlantProfileFacade.GetProfilePoints(0);
	}

	const auto PointScaleAttribute = PV::FPointScaleAttribute::GetAttribute(Collection);
	const auto BranchPointsAttribute = PV::FBranchPointsAttribute::GetAttribute(Collection);
	const auto BranchParentNumberAttribute = PV::FBranchParentNumberAttribute::GetAttribute(Collection);

	// A skeleton with no points leaves MaxPointScale at zero.
	const float MaxScaleRatio = MaxPointScale > UE_KINDA_SMALL_NUMBER
		? 1.0f / (MaxPointScale * UE_TWO_PI)
		: 0.0f;
	int32 PolyGroupIndex = 0;
	TArray<int32> CurrentIndices;
	TArray<int32> PreviousIndices;

	bool bShouldApplyDisplacement =
		DisplacementData.Values.Num() > 0
		&& DisplacementData.TextureWidth > 0
		&& DisplacementData.TextureHeight > 0
		&& GenerationNumber <= MeshBuilderParams.Displacement.GenerationUpperLimit;

	const PV::FBudDirectionAttributeConstView BudDirectionAttribute = PV::FBudDirectionAttribute::FindAttribute(Collection);
	const PV::FPointPositionAttributeConstView PointPositionAttribute = PV::FPointPositionAttribute::FindAttribute(Collection);

	const TArray<FVector3f> RootBudDirectionData = PV::AttributesHelper::GetBudDirection(
		BudDirectionAttribute, BranchPointsAttribute, BranchParentNumberAttribute, PointPositionAttribute, BranchIndex, 0);
	
	const PV::FBudDirectionConstView RootBudDirection(RootBudDirectionData);

	FVector3f PreviousUpVector = RootBudDirection.UpVector.GetUnsafeNormal();

	float Displacement_UV_V = 0.0f;
	FVector3f PreviousPosition = PointPositionAttribute[PrimitivePoints[0]];

	auto SafeDivide = [](const double InNumerator, const double InDenominator)
	{
		return FMath::IsNearlyZero(InDenominator) ? InNumerator : (InNumerator / InDenominator);
	};

	const float BaseLengthFromRoot = PointFacade.GetLengthFromRoot(PrimitivePoints[0]);
	const float TipLengthFromRoot = PointFacade.GetLengthFromRoot(PrimitivePoints.Last());

	FVector3f TangentVector = FVector3f::UpVector;
	for (int32 BranchPointIndex = 0; BranchPointIndex < PrimitivePoints.Num(); ++BranchPointIndex)
	{
		const int32& PointIndex = PrimitivePoints[BranchPointIndex];
		const float LengthFromRoot = PointFacade.GetLengthFromRoot(PointIndex);
		const FVector3f& PointPosition = PointPositionAttribute[PointIndex];

		const bool bIsFusedRootPoint = BranchPointIndex == 0 && !bPrimitiveIsTrunk;
		const float PointScale = bIsFusedRootPoint
			? PV::AttributesHelper::GetBranchPointScale(PointScaleAttribute, BranchPointsAttribute, BranchParentNumberAttribute, BranchIndex, 0)
			: PointScaleAttribute[PointIndex];
		
		const auto [TextureCoordV, TextureCoordUOffset, NewRange] =
			ComputePointUVData(PointIndex, BranchPointIndex, bPrimitiveIsTrunk, PrimitivePoints, PointFacade, PointPositionAttribute.ManagedArray->GetConstArray(), PointScale);
		
		const FVector2f OldRange = FVector2f(0, 1.0f);
		
		if (PointScale > UE_KINDA_SMALL_NUMBER)
		{
			Displacement_UV_V += FVector3f::Dist(PointPosition, PreviousPosition) * MaxScaleRatio * (MaxPointScale / PointScale);
		}
		
		if (PrimitivePoints.IsValidIndex(BranchPointIndex - 1) && PrimitivePoints.IsValidIndex(BranchPointIndex + 1))
		[[likely]]
		{
			const FVector3f PreviousTangent = (PointPosition - PointPositionAttribute[PrimitivePoints[BranchPointIndex - 1]]).GetSafeNormal();
			const FVector3f NextTangent = (PointPositionAttribute[PrimitivePoints[BranchPointIndex + 1]] - PointPosition).GetSafeNormal();
			TangentVector = FVector3f::SlerpNormals(PreviousTangent, NextTangent, 0.5f);
		}
		else if (BranchPointIndex == PrimitivePoints.Num() - 1)
		[[unlikely]]
		{
			const int32 PreviousPointIndex = PrimitivePoints[BranchPointIndex - 1];
			const FVector3f& PreviousPointPosition = PointPositionAttribute[PreviousPointIndex];
			TangentVector = (PointPosition - PreviousPointPosition).GetSafeNormal();
		}
		else if (BranchPointIndex == 0)
		[[unlikely]]
		{
			const int32 NextPointIndex = PrimitivePoints[BranchPointIndex + 1];
			const FVector3f& NextPointPosition = PointPositionAttribute[NextPointIndex];
			TangentVector = (NextPointPosition - PointPosition).GetSafeNormal();
		}
		
		// Guard against near-zero tangent when consecutive branch points are coincident
		if (TangentVector.IsNearlyZero())
		{
			for (int32 SearchIndex = BranchPointIndex + 1; SearchIndex < PrimitivePoints.Num(); ++SearchIndex)
			{
				TangentVector = (PointPositionAttribute[PrimitivePoints[SearchIndex]] - PointPosition).GetSafeNormal();
				if (!TangentVector.IsNearlyZero())
				{
					break;
				}
			}
			if (TangentVector.IsNearlyZero())
			{
				const TArray<FVector3f> FallbackBudDirData = bIsFusedRootPoint
				? PV::AttributesHelper::GetBudDirection(BudDirectionAttribute, BranchPointsAttribute, BranchParentNumberAttribute, PointPositionAttribute, BranchIndex, 0)
				: BudDirectionAttribute[PointIndex].Array;
				TangentVector = PV::FBudDirectionConstView(FallbackBudDirData).Apical.GetSafeNormal();
			}
			if (TangentVector.IsNearlyZero())
			{
				TangentVector = FVector3f::UpVector;
			}
		}

		/*
		 * This creates a perpendicular Up Vector to the Current Tangent
		 * The current Tangent and Previous Up Vector is crossed to get a perpendicular vector to both
		 * Then that vector is crossed again with the Tangent Vector to get a third perpendicular vector which becomes the Up Vector
		 *       Tangent
		 *          |
		 *          | 90°
		 *      90° O------- Cross
		 *         / 90°
		 *        /
		 *       Up 
		 */
		FVector3f CrossVector = FVector3f::CrossProduct(TangentVector, PreviousUpVector);
		FVector3f UpVector = FVector3f::CrossProduct(CrossVector, TangentVector);

		if (UpVector.IsNearlyZero())
		{
			FVector Axis1, Axis2;
			FVector(TangentVector).FindBestAxisVectors(Axis1, Axis2);
			UpVector = FVector3f(Axis1);
		}
		
		PVE_DEBUG_LOCK()
			PVE_PARAM_DEBUG_DIRECTION_PARAM("UpVector", PointPosition, UpVector);
			PVE_PARAM_DEBUG_VECTOR_PARAM("TangentVector", PointPosition, PointPosition + TangentVector);
			PVE_PARAM_DEBUG_TEXT_PARAM("PointScale", PointPosition, FText::FromString(FString::Printf(TEXT("%f"), PointScale)));
		PVE_DEBUG_UNLOCK()

		PreviousUpVector = UpVector;

		FVector2f UV1 = FVector2f(0, 1.0 - Displacement_UV_V);
		const FVector2f UV2 = FVector2f(LengthFromRoot * 0.01, SafeDivide(PointScale, MaxPointScale));
		const float UVOGenerationOffset = GenerationNumber - 1;

		const float BranchGradient = FMath::GetMappedRangeValueClamped(
			FVector2f(BaseLengthFromRoot, TipLengthFromRoot),
			FVector2f(0.0f, 1.0f),
			LengthFromRoot);

		const float ProfileFallOff = MeshBuilderParams.ProfileDetails.FallOff.GetRichCurveConst()->Eval(BranchGradient);
		if (PointScale == 0.0f)
		[[unlikely]]
		{
			CurrentIndices.Add(OutLocalMeshData.Vertices.Emplace(
				PointPosition,
				TangentVector,
				FVector2f(UVOGenerationOffset, TextureCoordV),
				UV1,
				UV2,
				UpVector,
				BranchIndex,
				BranchLocalPointIndices[BranchPointIndex],
				PointIndex));
		}
		else
		[[likely]]
		{
			const int32 PointDivisions = TargetMeshDivisions[PointIndex];
			const float RotationDelta = UE_TWO_PI / PointDivisions;
			for (int32 Division = 0; Division < PointDivisions; ++Division)
			{
				float UV_U = (1 - (static_cast<float>(Division) / PointDivisions)) + TextureCoordUOffset;
				UV_U = FMath::GetMappedRangeValueUnclamped(OldRange, NewRange, FMath::Wrap(UV_U, OldRange.X, OldRange.Y));
				UV_U += UVOGenerationOffset;

				float Displacement_UV_U = (static_cast<float>(Division) / PointDivisions);
				UV1.X = 1 - Displacement_UV_U;
				
				float ProfileMultiplier = 1.0f;
				if (bShouldApplyProfile)
				{
					ProfileMultiplier = GetProfileMultiplier(ProfilePoints, Displacement_UV_U);
					ProfileMultiplier = FMath::Lerp(1.0f, ProfileMultiplier * MeshBuilderParams.ProfileDetails.Scale, ProfileFallOff);
				}

				const FVector3f Direction = FQuat4f(TangentVector, RotationDelta * Division).RotateVector(UpVector).GetSafeNormal();
				FVector3f RadialPoint = PointPosition + (Direction * PointScale * ProfileMultiplier);

				if (bShouldApplyDisplacement)
				{
					const int32 X = FMath::Clamp(
						FMath::FloorToInt(
							Displacement_UV_U * MeshBuilderParams.Displacement.UVScale.X * (DisplacementData.TextureWidth - 1)
						) % DisplacementData.TextureWidth,
						0, DisplacementData.TextureWidth - 1
					);
					const int32 Y = FMath::Clamp(
						FMath::FloorToInt(
							Displacement_UV_V * MeshBuilderParams.Displacement.UVScale.Y * (DisplacementData.TextureHeight - 1)
						) % DisplacementData.TextureHeight,
						0, DisplacementData.TextureHeight - 1
					);

					const int32 Idx = Y * DisplacementData.TextureWidth + X;
					float DisplacementMultiplier =
						MeshBuilderParams.Displacement.Strength * (DisplacementData.Values[Idx] - MeshBuilderParams.Displacement.Bias);
					DisplacementMultiplier = DisplacementMultiplier * PointScale / MaxPointScale;

					RadialPoint = RadialPoint + (Direction * DisplacementMultiplier);
				}

				const FVector3f Normal = FVector3f((RadialPoint - PointPosition).GetSafeNormal(UE_SMALL_NUMBER, Direction));
				const FVector3f VertexTangent = FVector3f::CrossProduct(Normal, TangentVector).GetSafeNormal();

				CurrentIndices.Add(OutLocalMeshData.Vertices.Emplace(
					RadialPoint,
					Normal,
					FVector2f(UV_U, TextureCoordV),
					UV1,
					UV2,
					VertexTangent,
					BranchIndex,
					BranchLocalPointIndices[BranchPointIndex],
					PointIndex
				));
			}
		}

		FVector2f UV0 = FVector2f(FMath::GetMappedRangeValueUnclamped(OldRange, NewRange, FMath::Wrap(TextureCoordUOffset, OldRange.X, OldRange.Y)),
				TextureCoordV);
		UV0.X += UVOGenerationOffset;

		UV1.X = 0;

		const FLocalDynamicMeshData::FVertex FirstVertex = OutLocalMeshData.Vertices[CurrentIndices[0]];
		CurrentIndices.Add(OutLocalMeshData.Vertices.Emplace(
			FirstVertex.Position,
			FirstVertex.Normal,
			UV0,
			UV1,
			UV2,
			FirstVertex.Tangent,
			BranchIndex,
			BranchLocalPointIndices[BranchPointIndex],
			PointIndex
		));

		PreviousPosition = PointPosition;
		
		TriangulateRings(PreviousIndices, CurrentIndices, PolyGroupIndex, OutLocalMeshData);

		PreviousIndices = MoveTemp(CurrentIndices);
		CurrentIndices.Empty();
	}
	
	// Add End-cap
	const int32 NumOfLastRingVertices = PreviousIndices.Num();
	if (NumOfLastRingVertices >= 3 && InLODParams.MeshDetails.AddEndCaps)
	{
		const int32 LastBranchPointIndex = BranchLocalPointIndices.Last();
		const int32 LastPointIndex = PrimitivePoints.Last();
		float CurrentLengthFromRoot = PointFacade.GetLengthFromRoot(LastPointIndex);
		float CurrentScale = PointScaleAttribute[LastPointIndex];
		const int32 CapDivisions = TargetMeshDivisions[LastPointIndex];
		float StepSize = CurrentScale * 0.5f;
		
		float CurrentRawTextureV = PointFacade.GetTextureCoordV(LastPointIndex);
		float LastTextureCoordUOffset = PointFacade.GetTextureCoordUOffset(LastPointIndex);
		FVector2f LastURange = PointFacade.GetURange(LastPointIndex);
		FVector2f OldRange = FVector2f(0, 1.0f);
		
		// URatio matches the main branch's computation
		float Interval = LastURange.Y - LastURange.X;
		float URatio = FMath::IsNearlyZero(Interval) ? 1.0f : 1.0f / Interval;
		
		const float UVOGenerationOffset = GenerationNumber - 1;
		
		for (int32 CapStep = 1; CapStep <= 3; ++CapStep)
		{
			FVector3f CurrentPosition = PreviousPosition + (TangentVector * StepSize);
			CurrentLengthFromRoot += StepSize;
			
			// Keeping displacement V and texture V aligned
			const float TextureScaleV = FMath::Max(CurrentScale, UE_KINDA_SMALL_NUMBER);
			const float CapStrideV = StepSize * MaxScaleRatio * (MaxPointScale / TextureScaleV);
			Displacement_UV_V += CapStrideV;
			CurrentRawTextureV += CapStrideV;
			float FinalTextureV = CurrentRawTextureV / URatio;
			
			StepSize *= 0.25f;
			
			if (CapStep == 3)
			{
				CurrentScale = 0.0f;
			}
			else
			{
				CurrentScale *= 0.5f; 
			}

			FVector2f UV1 = FVector2f(0, 1.0 - Displacement_UV_V);
			FVector2f UV2 = FVector2f(CurrentLengthFromRoot * 0.01, SafeDivide(CurrentScale, MaxPointScale));
			
			if (CurrentScale <= UE_KINDA_SMALL_NUMBER)
			[[unlikely]]
			{
				// A unique vertex for each tri at the tip.
				check(NumOfLastRingVertices >= 2);
				const float U_DivisionDenominator = static_cast<float>(NumOfLastRingVertices - 1);
				for (int32 Division = 0; Division < NumOfLastRingVertices; ++Division)
				{
					const float U_Division = static_cast<float>(Division) / U_DivisionDenominator;
					float UV_U = (1 - U_Division) + LastTextureCoordUOffset;
					UV_U = FMath::GetMappedRangeValueUnclamped(
							OldRange,
							LastURange,
							FMath::Wrap(UV_U, OldRange.X, OldRange.Y))
						+ UVOGenerationOffset;
					
					UV1.X = 1.0f - U_Division;
				
					CurrentIndices.Add(OutLocalMeshData.Vertices.Emplace(
						CurrentPosition,
						TangentVector,
						FVector2f(UV_U, FinalTextureV),
						UV1,
						UV2,
						PreviousUpVector,
						BranchIndex,
						LastBranchPointIndex,
						LastPointIndex
					));
				}
			}
			else
			[[likely]]
			{
				const float RotationDelta = UE_TWO_PI / CapDivisions;
				
				for (int32 Division = 0; Division < CapDivisions; ++Division)
				{
					float UV_U = (1 - (static_cast<float>(Division) / CapDivisions)) + LastTextureCoordUOffset;
					UV_U = FMath::GetMappedRangeValueUnclamped(
						OldRange,
						LastURange,
						FMath::Wrap(UV_U, OldRange.X, OldRange.Y));
					UV_U += UVOGenerationOffset;
					
					float Displacement_UV_U = (static_cast<float>(Division) / CapDivisions);
					UV1.X = 1 - Displacement_UV_U;

					const FVector3f Direction = FQuat4f(TangentVector, RotationDelta * Division).RotateVector(PreviousUpVector).GetSafeNormal();
					
					FVector3f RadialPoint = CurrentPosition + (Direction * CurrentScale);
					const FVector3f Normal = FVector3f((RadialPoint - CurrentPosition).GetSafeNormal(UE_SMALL_NUMBER, Direction));
					const FVector3f VertexTangent = FVector3f::CrossProduct(Normal, TangentVector).GetSafeNormal();

					CurrentIndices.Add(OutLocalMeshData.Vertices.Emplace(
						RadialPoint,
						Normal,
						FVector2f(UV_U, FinalTextureV),
						UV1,
						UV2,
						VertexTangent,
						BranchIndex,
						LastBranchPointIndex,
						LastPointIndex
					));
				}

				const auto FirstVertex = OutLocalMeshData.Vertices[CurrentIndices[0]];
				float UV_U = FMath::GetMappedRangeValueUnclamped(
					OldRange, LastURange, FMath::Wrap(LastTextureCoordUOffset, OldRange.X, OldRange.Y)
				);
				UV_U += UVOGenerationOffset;

				UV1.X = 0;

				CurrentIndices.Add(OutLocalMeshData.Vertices.Emplace(
					FirstVertex.Position,
					FirstVertex.Normal,
					FVector2f(UV_U, FinalTextureV),
					UV1,
					UV2,
					FirstVertex.Tangent,
					BranchIndex,
					LastBranchPointIndex,
					LastPointIndex
				));
			}
			
			PreviousPosition = CurrentPosition;

			TriangulateRings(PreviousIndices, CurrentIndices, PolyGroupIndex, OutLocalMeshData);

			PreviousIndices = MoveTemp(CurrentIndices);
			CurrentIndices.Empty();
		}
	}
}

static bool IsDisplacementTextureValid(const TObjectPtr<UTexture2D>& Texture)
{
#if WITH_EDITOR
	return Texture && Texture->GetPartial<FTextureBuildData>().Source.IsValid();
#else
	return false;
#endif
}

void FPVMeshBuilder::GetLocalDynamicMeshData(FManagedArrayCollection& Collection, const FManagedArrayCollection& InPlantProfileCollection, const FPVMeshBuilderParams& MeshBuilderParams,
                                             const FPVMeshBuilderLODParams& InLODParams, const FSharedSkeletonData& InSharedData,
                                             TArray<FLocalDynamicMeshData>& MeshesData, TBitArray<>& OutMeshedPoints)
{
	OutMeshedPoints.Empty();

	const PV::Facades::FBranchFacade BranchFacade(Collection);
	const PV::Facades::FPointFacade PointFacade(Collection);
	const PV::Facades::FPlantFacade PlantFacade(Collection);

	if (!BranchFacade.IsValid() || !PointFacade.IsValid() || !PlantFacade.IsValid())
	{
		UE_LOGF(LogProceduralVegetation, Warning, "Fail to evaluate, InCollection dose not match the schema.");
		MeshesData.Reset();
		return;
	}

	PV::FPointGroundGradientAttributeConstView GroundGradientAttribute = PV::FPointGroundGradientAttribute::FindAttribute(Collection);
	PV::FPointScaleGradientAttributeConstView PointScaleGradientAttribute = PV::FPointScaleGradientAttribute::FindAttribute(Collection);
	PV::FPointHullGradientAttributeConstView HullGradientAttribute = PV::FPointHullGradientAttribute::FindAttribute(Collection);
	PV::FPointMainTrunkGradientAttributeConstView MainTrunkGradientAttribute = PV::FPointMainTrunkGradientAttribute::FindAttribute(Collection);

	if (!PV::ValidateAttributeCollection(
		GroundGradientAttribute,
		PointScaleGradientAttribute,
		HullGradientAttribute,
		MainTrunkGradientAttribute
	))
	{
		UE_LOGF(LogProceduralVegetation, Warning, "Fail to evaluate, the shared skeleton carries no reduction gradients.");
		MeshesData.Reset();
		return;
	}

	TArray<float> MeshDivisionsGradientsForPoints;
	TArray<float> DeltaModifiersForPoints;
	TSet<int32> PointsToRemove = ComputePointGradients(
		HullGradientAttribute,
		MainTrunkGradientAttribute,
		GroundGradientAttribute,
		PointScaleGradientAttribute,
		InLODParams,
		InSharedData.HardPoints,
		InSharedData.MaxPointScale,
		MeshDivisionsGradientsForPoints,
		DeltaModifiersForPoints
	);

	PerformPathSimplification(BranchFacade, PointFacade, InLODParams, InSharedData, DeltaModifiersForPoints, PointsToRemove);

	OutMeshedPoints.Init(true, PointFacade.GetElementCount());
	for (const int32 PointIndex : PointsToRemove)
	{
		OutMeshedPoints[PointIndex] = false;
	}

	const TArray<int32> TargetMeshDivisions = ComputeMeshDivisions(BranchFacade, InLODParams, MeshDivisionsGradientsForPoints,
		PointFacade.GetElementCount());

	MeshesData.SetNum(BranchFacade.GetElementCount());

	int32 DisplacementWidth = 0;
	int32 DisplacementHeight = 0;
	if (MeshBuilderParams.Displacement.Texture
		&& IsDisplacementTextureValid(MeshBuilderParams.Displacement.Texture)
		&& MeshBuilderParams.DisplacementValues.Num() > 0
		&& MeshBuilderParams.Displacement.Strength > 0.0f)
	{
#if WITH_EDITOR
		DisplacementWidth = MeshBuilderParams.Displacement.Texture->GetPartial<FTextureBuildData>().Source.GetSizeX();
		DisplacementHeight = MeshBuilderParams.Displacement.Texture->GetPartial<FTextureBuildData>().Source.GetSizeY();
#endif
		if (MeshBuilderParams.Displacement.Texture->SRGB)
		{
			UE_LOGF(LogProceduralVegetation, Warning,
				"Displacement texture selected has sRGB enabled! This will corrupt displacement data. Please disable it.");
		}
	}

	const FDisplacementData DisplacementData(MeshBuilderParams.DisplacementValues, DisplacementWidth, DisplacementHeight);

	ParallelForTemplate(
		TEXT("FPVMeshBuilder::GetLocalDynamicMeshData"),
		BranchFacade.GetElementCount(),
		PV::MeshBuilder::Internal::MinParallelBranchBatchSize,
		[&BranchFacade, &PlantFacade, &Collection, &InPlantProfileCollection, &MeshBuilderParams, &InLODParams, &OutMeshedPoints,
			&TargetMeshDivisions, &DisplacementData, &MeshesData, MaxPointScale = InSharedData.MaxPointScale](const int32 PrimitiveIndex)
			{
				// Track where each surviving point sat in the branch's original list, so that meshing can emit an
				// index that still resolves against the collection once the removed points are gone.
				const TArray<int32>& BranchPoints = BranchFacade.GetPoints(PrimitiveIndex);
				TArray<int32> PrimitivePoints;
				TArray<int32> BranchLocalPointIndices;
				PrimitivePoints.Reserve(BranchPoints.Num());
				BranchLocalPointIndices.Reserve(BranchPoints.Num());
				for (int32 BranchPointIndex = 0; BranchPointIndex < BranchPoints.Num(); ++BranchPointIndex)
				{
					const int32 PointIndex = BranchPoints[BranchPointIndex];
					if (OutMeshedPoints[PointIndex])
					{
						PrimitivePoints.Add(PointIndex);
						BranchLocalPointIndices.Add(BranchPointIndex);
					}
				}

				const bool PrimitiveIsTrunk = PlantFacade.IsTrunkIndex(PrimitiveIndex);
				const int32 GenerationNumber = PV::Facades::FTreeFacade::GetBranchGenerationNumber(Collection, PrimitiveIndex);

				FLocalDynamicMeshData& BranchMeshData = MeshesData[PrimitiveIndex];
				BranchMeshData.Vertices.Reset();
				BranchMeshData.Triangles.Reset();
				BranchMeshData.MaterialID = BranchFacade.GetBranchUVMaterial(PrimitiveIndex);

				GenerateBranchMeshData(PrimitiveIsTrunk, GenerationNumber, PrimitiveIndex, PrimitivePoints, BranchLocalPointIndices, DisplacementData,
					MeshBuilderParams, InLODParams, MaxPointScale, TargetMeshDivisions, Collection, InPlantProfileCollection, BranchMeshData);
			},
		EParallelForFlags::Unbalanced
	);

	TBitArray<> PointsWithGeometry(false, OutMeshedPoints.Num());
	for (int32 BranchIndex = 0; BranchIndex < MeshesData.Num(); ++BranchIndex)
	{
		if (MeshesData[BranchIndex].Vertices.IsEmpty())
		{
			continue;
		}

		for (const int32 PointIndex : BranchFacade.GetPoints(BranchIndex))
		{
			if (PointsWithGeometry.IsValidIndex(PointIndex))
			{
				PointsWithGeometry[PointIndex] = true;
			}
		}
	}
	OutMeshedPoints.CombineWithBitwiseAND(PointsWithGeometry, EBitwiseOperatorFlags::MaintainSize);
}

bool FPVMeshBuilder::ExtractDisplacementData(const TObjectPtr<UTexture2D>& Texture, TArray<float>& OutValues, FString& OutError)
{
	OutValues.Empty();

#if WITH_EDITOR
	if (!Texture)
	{
		OutError = "ExtractDisplacementData: Texture is null.";
		UE_LOGF(LogProceduralVegetation, Warning, "%ls", *OutError);
		return false;
	}

	FTextureSource& Source = Texture->GetPartial<FTextureBuildData>().Source;
	if (!Source.IsValid())
	{
		OutError = FString::Printf(TEXT("ExtractDisplacementData: No source data found on texture %s."), *Texture->GetName());
		UE_LOGF(LogProceduralVegetation, Warning, "%ls", *OutError);
		return false;
	}

	if (!Source.AreAllBlocksPowerOfTwo())
	{
		OutError = FString::Printf(TEXT("ExtractDisplacementData: Texture %s is not power of two, Only Power of 2 textures are supported."), *Texture->GetName());
		UE_LOGF(LogProceduralVegetation, Warning, "%ls", *OutError);
		return false;
	}

	const int32 Width = Source.GetSizeX();
	const int32 Height = Source.GetSizeY();
	const int32 NumPix = Width * Height;
	OutValues.SetNumZeroed(NumPix);

	const uint8* RawData = Source.LockMipReadOnly(0);

	bool bSuccess = true;
	switch (Source.GetFormat())
	{
	case TSF_RGBA32F:
		{
			const float* FloatData = reinterpret_cast<const float*>(RawData);
			for (int32 i = 0; i < NumPix; ++i)
			{
				OutValues[i] = FloatData[i * 4];
			}
		}
		break;
	case TSF_R32F:
		{
			const float* FloatData = reinterpret_cast<const float*>(RawData);
			for (int32 i = 0; i < NumPix; ++i)
			{
				OutValues[i] = FloatData[i];
			}
		}
		break;
	case TSF_RGBA16F:
		{
			const FFloat16* HalfData = reinterpret_cast<const FFloat16*>(RawData);
			for (int32 i = 0; i < NumPix; ++i)
			{
				OutValues[i] = HalfData[i * 4].GetFloat();
			}
		}
		break;
	case TSF_R16F:
		{
			const FFloat16* HalfData = reinterpret_cast<const FFloat16*>(RawData);
			for (int32 i = 0; i < NumPix; ++i)
			{
				OutValues[i] = HalfData[i].GetFloat();
			}
		}
		break;
	case TSF_BGRA8:
		{
			const FColor* ColorData = reinterpret_cast<const FColor*>(RawData);
			constexpr float Inv255 = 1.0f / 255.0f;
			for (int32 i = 0; i < NumPix; ++i)
			{
				OutValues[i] = ColorData[i].R * Inv255;
			}
		}
		break;
		case TSF_G8:
		{
			const uint8* ColorData = reinterpret_cast<const uint8*>(RawData);
			constexpr float Inv255 = 1.0f / 255.0f;
			for (int32 i = 0; i < NumPix; ++i)
			{
				OutValues[i] = *ColorData * Inv255;
				ColorData++;
			}
		}
		break;
	default:
		OutError = FString::Printf(TEXT("ExtractDisplacementData: Unsupported source format %d on texture %s."), Source.GetFormat(), *Texture->GetName());
		UE_LOGF(LogProceduralVegetation, Warning, "%ls",*OutError);
		bSuccess = false;
		break;
	}


	Source.UnlockMip(0);
	return bSuccess;
#else
	OutError = "ExtractDisplacementData only works in editor builds (WITH_EDITOR).";
	UE_LOGF(LogProceduralVegetation, Warning, "%ls", *OutError);
	return false;
#endif
}

void FPVMeshBuilder::ApplyDaVinciRule(FManagedArrayCollection& OutCollection, const FPVMeshBuilderParams& MeshBuilderParams)
{
	if (FMath::IsNearlyZero(MeshBuilderParams.BranchRadius.DaVinciRuleStrength))
	{
		return;
	}

	auto BranchPointsAttr = PV::FBranchPointsAttribute::FindAttribute(OutCollection);
	auto BranchPlantNumberAttr = PV::FBranchPlantNumberAttribute::FindAttribute(OutCollection);
	auto PointScaleAttr = PV::FPointScaleAttribute::FindAttribute(OutCollection);
	auto BudLateralMeristemAttr = PV::FBudLateralMeristemAttribute::FindAttribute(OutCollection);
	auto SeedPScaleAttr = PV::FPointSeedPScaleAttribute::FindAttribute(OutCollection);
	auto BranchHierarchyNumberAttr = PV::FBranchHierarchyNumberAttribute::FindAttribute(OutCollection);
	auto BranchParentNumberAttr = PV::FBranchParentNumberAttribute::FindAttribute(OutCollection);

	if (!PV::ValidateAttributeCollection(BranchPointsAttr,
		BranchPlantNumberAttr,
		PointScaleAttr,
		BudLateralMeristemAttr,
		SeedPScaleAttr,
		BranchHierarchyNumberAttr,
		BranchParentNumberAttr))
	{
		return;
	}

	const int32 NumBranches = BranchPointsAttr.Num();

	TArray<int32> SortedBranchIndices;
	SortedBranchIndices.Reserve(NumBranches);
	for (int32 i = 0; i < NumBranches; ++i) { SortedBranchIndices.Add(i); }
	SortedBranchIndices.Sort([&BranchHierarchyNumberAttr](int32 A, int32 B)
	{
		return BranchHierarchyNumberAttr[A] < BranchHierarchyNumberAttr[B];
	});

	// Build per-plant branch lists and find the per-plant max Davinci pscale
	TMap<int32, float> PlantMaxDavinci;
	TMap<int32, TArray<int32>> PlantToBranches;
	for (int32 BranchIndex : SortedBranchIndices)
	{
		const int32 PlantNumber = BranchPlantNumberAttr[BranchIndex];
		PlantToBranches.FindOrAdd(PlantNumber).Add(BranchIndex);
		float& MaxDavinci = PlantMaxDavinci.FindOrAdd(PlantNumber);
		for (const int32 PointIndex : BranchPointsAttr[BranchIndex])
		{
		  MaxDavinci = FMath::Max(MaxDavinci, BudLateralMeristemAttr[PointIndex].Davinci);
		}
	}

	const float Bias = MeshBuilderParams.BranchRadius.DaVinciRuleStrength;
	for (auto& [PlantNumber, PlantBranches] : PlantToBranches)
	{
		float MaxDavinciPscale = PlantMaxDavinci[PlantNumber];
		if (FMath::IsNearlyZero(MaxDavinciPscale))
		{
			continue;
		}
		TArray<int32> ExcludePoints;

		float RootScale = 1.0f;
		for (const int32 BranchIndex : PlantBranches)
		{
			if (BranchParentNumberAttr[BranchIndex] == INDEX_NONE && !BranchPointsAttr[BranchIndex].IsEmpty())
			{
				RootScale = PointScaleAttr[BranchPointsAttr[BranchIndex][0]];
				break;
			}
		}

		for (const int32 BranchIndex : PlantBranches)
		{
			for (const int32 PointIndex : BranchPointsAttr[BranchIndex])
			{
				if (!ExcludePoints.Contains(PointIndex))
				{
					float DavinciPscale = FMath::GetMappedRangeValueClamped(FVector2f(0.0f, MaxDavinciPscale), FVector2f(0.0f, 1.0f), BudLateralMeristemAttr[PointIndex].Davinci);
					DavinciPscale *= RootScale;
					PointScaleAttr[PointIndex] = FMath::Lerp(PointScaleAttr[PointIndex], DavinciPscale, Bias);
					ExcludePoints.Add(PointIndex);
				}
			}
		}
	}
}

void FPVMeshBuilder::ApplyBranchGenerationRamps(FManagedArrayCollection& OutCollection, const FPVMeshBuilderParams& MeshBuilderParams)
{
	if (MeshBuilderParams.BranchRadius.GenerationRamps.IsEmpty())
	{
		return;
	}

	auto BranchPointsAttr          = PV::FBranchPointsAttribute::FindAttribute(OutCollection);
	auto BranchHierarchyNumberAttr = PV::FBranchHierarchyNumberAttribute::FindAttribute(OutCollection);
	auto BranchSourceBudNumberAttr = PV::FBranchSourceBudNumberAttribute::FindAttribute(OutCollection);
	auto BranchChildrenAttr        = PV::FBranchChildrenAttribute::FindAttribute(OutCollection);
	auto BranchNumberAttr          = PV::FBranchNumberAttribute::FindAttribute(OutCollection);
	auto PointBudNumberAttr        = PV::FPointBudNumberAttribute::FindAttribute(OutCollection);
	auto PointScaleAttr            = PV::FPointScaleAttribute::FindAttribute(OutCollection);

	if (!ValidateAttributeCollection(BranchPointsAttr,
		BranchHierarchyNumberAttr,
		BranchSourceBudNumberAttr,
		BranchChildrenAttr,
		BranchNumberAttr,
		PointBudNumberAttr,
		PointScaleAttr))
	{
		return;
	}

	const int32 NumBranches = BranchPointsAttr.Num();
	const int32 NumPoints   = PointScaleAttr.Num();
	const int32 NumRamps    = MeshBuilderParams.BranchRadius.GenerationRamps.Num();

	// BranchNumber (logical ID) -> branch array index
	TMap<int32, int32> BranchNumberToIndex;
	BranchNumberToIndex.Reserve(NumBranches);
	for (int32 i = 0; i < NumBranches; ++i)
	{
		BranchNumberToIndex.Add(BranchNumberAttr[i], i);
	}

	// BudNumber -> branch indices of branches spawned by that bud
	TMap<int32, TArray<int32>> BudToChildBranches;
	for (int32 i = 0; i < NumBranches; ++i)
	{
		BudToChildBranches.FindOrAdd(BranchSourceBudNumberAttr[i]).Add(i);
	}

	// Working copy of pscale so we don't read back partially-written values mid-pass
	TArray<float> PScaleArray;
	PScaleArray.SetNum(NumPoints);
	for (int32 i = 0; i < NumPoints; ++i)
	{
		PScaleArray[i] = PointScaleAttr[i];
	}

	const TArray<float> OriginalPScaleArray = PScaleArray;

	// Track points that have already had a ramp applied across passes.
	// Junction points are shared between the last point of a parent branch (gen N)
	// and the first point of a child branch (gen N+1). Processing in ascending generation
	// order and skipping already-seen points ensures each junction is remapped exactly
	// once — by the parent pass that first encounters it.
	TSet<int32> GlobalProcessedPoints;
	GlobalProcessedPoints.Reserve(NumPoints);

	for (int32 RampIdx = 0; RampIdx < NumRamps; ++RampIdx)
	{
		const int32 LookupGeneration = RampIdx + 1; // generations are 1-based
		const bool  bIsLastRamp      = (RampIdx == NumRamps - 1);
		const FRichCurve* RichCurve  = MeshBuilderParams.BranchRadius.GenerationRamps[RampIdx].Ramp.GetRichCurveConst();
		if (!RichCurve)
		{
			continue;
		}

		float MinPScale = TNumericLimits<float>::Max();
		float MaxPScale = TNumericLimits<float>::Lowest();

		// Collect generation points, skipping any already claimed by a lower-generation pass
		TArray<int32> GenerationPoints;
		for (int32 BranchIdx = 0; BranchIdx < NumBranches; ++BranchIdx)
		{
			const int32 BranchGen = BranchHierarchyNumberAttr[BranchIdx];
			if (BranchGen == LookupGeneration || (bIsLastRamp && BranchGen > LookupGeneration))
			{
				for (const int32 Pt : BranchPointsAttr[BranchIdx])
				{
					if(BranchGen == LookupGeneration && OriginalPScaleArray.IsValidIndex(Pt))
					{
						MinPScale = FMath::Min(MinPScale, OriginalPScaleArray[Pt]);
						MaxPScale = FMath::Max(MaxPScale, OriginalPScaleArray[Pt]);
					}
					
					if (!GlobalProcessedPoints.Contains(Pt))
					{
						GenerationPoints.Add(Pt);
					}
				}
			}
		}

		if (GenerationPoints.IsEmpty())
		{
			continue;
		}

		// Register these points now so subsequent ramp passes skip them
		GlobalProcessedPoints.Append(GenerationPoints);

		// Find pscale range across this generation's (deduplicated) points
		

		if (MaxPScale <= 0.0f || FMath::IsNearlyEqual(MinPScale, MaxPScale))
		{
			continue;
		}

		// Exclusion set: prevents child propagation from double-visiting points
		// within a single ramp pass
		TSet<int32> ExclusionSet(GenerationPoints);

		for (const int32 GenPt : GenerationPoints)
		{
			const float BasePScale = OriginalPScaleArray[GenPt];

			// Ramp lookup: normalize pscale within generation range → ramp → fraction of MaxPScale
			const float RelativeT     = FMath::GetRangePct(MinPScale, MaxPScale, BasePScale);
			const float RampVal       = RichCurve->Eval(FMath::Clamp(RelativeT, 0.0f, 1.0f));
			const float NewScale = FMath::Lerp(MinPScale, MaxPScale, RampVal);
			const float Ratio = BasePScale > UE_KINDA_SMALL_NUMBER
				? NewScale / BasePScale
				: 1.0f;

			PScaleArray[GenPt] = NewScale;

			// Find child branches originating at this point's bud, plus their sub-children
			const int32 BudNum = PointBudNumberAttr[GenPt];
			const TArray<int32>* DirectChildren = BudToChildBranches.Find(BudNum);
			if (!DirectChildren)
			{
				continue;
			}

			TArray<int32> AllChildBranchIndices = *DirectChildren;
			for (const int32 ChildBranchIdx : *DirectChildren)
			{
				for (const int32 SubChildBranchNumber : BranchChildrenAttr[ChildBranchIdx])
				{
					if (const int32* SubChildIdx = BranchNumberToIndex.Find(SubChildBranchNumber))
					{
						AllChildBranchIndices.Add(*SubChildIdx);
					}
				}
			}

			// Propagate the scale ratio to child points not yet touched by another ancestor
			for (const int32 ChildBranchIdx : AllChildBranchIndices)
			{
				for (const int32 ChildPt : BranchPointsAttr[ChildBranchIdx])
				{
					bool bAlreadyInSet;
					ExclusionSet.Add(ChildPt, &bAlreadyInSet);
					if (!bAlreadyInSet)
					{
						PScaleArray[ChildPt] *= Ratio;
					}
				}
			}
		}
	}

	// Write adjusted scales back to the collection
	for (int32 i = 0; i < NumPoints; ++i)
	{
		PointScaleAttr[i] = PScaleArray[i];
	}
}

void FPVMeshBuilder::ApplyBranchGenerationScales(FManagedArrayCollection& OutCollection, const FPVMeshBuilderParams& MeshBuilderParams)
{
	if (MeshBuilderParams.BranchRadius.GenerationScales.IsEmpty())
	{
		return;
	}

	auto BranchPointsAttr          = PV::FBranchPointsAttribute::FindAttribute(OutCollection);
	auto BranchHierarchyNumberAttr = PV::FBranchHierarchyNumberAttribute::FindAttribute(OutCollection);
	auto PointScaleAttr            = PV::FPointScaleAttribute::FindAttribute(OutCollection);

	if (!BranchPointsAttr.IsValid() || !BranchHierarchyNumberAttr.IsValid() || !PointScaleAttr.IsValid())
	{
		return;
	}

	const int32 NumBranches     = BranchPointsAttr.Num();
	const int32 NumScaleEntries = MeshBuilderParams.BranchRadius.GenerationScales.Num();

	// Sort by ascending generation so parent branches claim shared junction points first.
	// A junction point is the last point of a gen-N branch AND the first point of a gen-N+1
	// branch. Visiting gen-N first ensures it is scaled exactly once by the parent's factor.
	TArray<int32> SortedBranchIndices;
	SortedBranchIndices.Reserve(NumBranches);
	for (int32 i = 0; i < NumBranches; ++i) { SortedBranchIndices.Add(i); }
	SortedBranchIndices.Sort([&BranchHierarchyNumberAttr](int32 A, int32 B)
	{
		return BranchHierarchyNumberAttr[A] < BranchHierarchyNumberAttr[B];
	});

	TSet<int32> ProcessedPoints;
	ProcessedPoints.Reserve(PointScaleAttr.Num());

	for (const int32 BranchIdx : SortedBranchIndices)
	{
		const int32 BranchGen   = BranchHierarchyNumberAttr[BranchIdx];
		const int32 EntryIdx    = FMath::Clamp(BranchGen - 1, 0, NumScaleEntries - 1);
		const float ScaleFactor = MeshBuilderParams.BranchRadius.GenerationScales[EntryIdx].Scale;

		for (const int32 Pt : BranchPointsAttr[BranchIdx])
		{
			bool bAlreadyProcessed;
			ProcessedPoints.Add(Pt, &bAlreadyProcessed);
			if (!bAlreadyProcessed)
			{
				PointScaleAttr[Pt] *= ScaleFactor;
			}
		}
	}
}

void FPVMeshBuilder::ApplyMinRadius(FManagedArrayCollection& OutCollection, const FPVMeshBuilderParams& MeshBuilderParams)
{
	if (FMath::IsNearlyZero(MeshBuilderParams.BranchRadius.MinRadius))
	{
		return;
	}

	auto PointScaleAttr = PV::FPointScaleAttribute::FindAttribute(OutCollection);
	if (!PointScaleAttr.IsValid() || PointScaleAttr.Num() == 0)
	{
		return;
	}

	float AbsMin = TNumericLimits<float>::Max();
	float AbsMax = TNumericLimits<float>::Lowest();
	for (int32 i = 0; i < PointScaleAttr.Num(); ++i)
	{
		const float Scale = PointScaleAttr[i];
		AbsMin = FMath::Min(AbsMin, Scale);
		AbsMax = FMath::Max(AbsMax, Scale);
	}

	if (FMath::IsNearlyEqual(AbsMin, AbsMax))
	{
		return;
	}

	// Remap the full distribution from [AbsMin, AbsMax] → [MinRadius, AbsMax],
	// matching the Houdini fit() behaviour: thinnest branch is raised to MinRadius,
	// thickest branch stays at AbsMax.
	const float MinRadius = MeshBuilderParams.BranchRadius.MinRadius * 100;
	for (int32 i = 0; i < PointScaleAttr.Num(); ++i)
	{
		const float T = FMath::GetRangePct(AbsMin, AbsMax, PointScaleAttr[i]);
		PointScaleAttr[i] = FMath::Lerp(MinRadius, AbsMax, T);
	}
}

