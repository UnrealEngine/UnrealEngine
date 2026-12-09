// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Exporter/PVExportEntry.h"

#include "PCGNode.h"

#include "DynamicMesh/DynamicMesh3.h"

#include "Facades/PVAttributesNames.h"

void FPVOutputEntryStats::SetupStats(const FManagedArrayCollection& InOriginalSkeleton, const TConstArrayView<FPVLODData> InLODs)
{
	if (InOriginalSkeleton.HasGroup(PV::GroupNames::PointGroup))
	{
		NumPoints = InOriginalSkeleton.NumElements(PV::GroupNames::PointGroup);
	}
	if (InOriginalSkeleton.HasGroup(PV::GroupNames::BranchGroup))
	{
		NumBranches = InOriginalSkeleton.NumElements(PV::GroupNames::BranchGroup);
	}
	if (InOriginalSkeleton.HasGroup(PV::GroupNames::BonesGroup))
	{
		NumBones = InOriginalSkeleton.NumElements(PV::GroupNames::BonesGroup);
	}

	LODStats.Reset();

	const int32 NumLODs = InLODs.Num();
	if (NumLODs == 0)
	{
		return;
	}

	LODStats.Reserve(NumLODs);
	TotalNumVertices = 0;
	TotalNumTris = 0;
	TotalNumFoliageInstances = 0;

	for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
	{
		const FPVLODData& LOD = InLODs[LODIndex];

		FPVOutputLODStats& LODStat = LODStats.AddDefaulted_GetRef();
		LODStat.LODIndex = LODIndex;

		if (LOD.Mesh.IsValid())
		{
			LODStat.NumVertices = LOD.Mesh->VertexCount();
			LODStat.NumTris = LOD.Mesh->TriangleCount();

			TotalNumVertices += LODStat.NumVertices;
			TotalNumTris += LODStat.NumTris;
		}

		if (LOD.Skeleton.IsValid())
		{
			if (LOD.Skeleton->HasGroup(PV::GroupNames::FoliageNamesGroup))
			{
				LODStat.NumFoliage = LOD.Skeleton->NumElements(PV::GroupNames::FoliageNamesGroup);
			}
			if (LOD.Skeleton->HasGroup(PV::GroupNames::FoliageGroup))
			{
				LODStat.NumFoliageInstances = LOD.NumFoliageInstances();
				TotalNumFoliageInstances += LODStat.NumFoliageInstances;
			}
		}
	}
}

void UPVExportEntry::Initialize(
	const TSharedPtr<FManagedArrayCollection>& InCollection,
	const TObjectPtr<UPCGNode> InNode,
	const bool InIsNodeSelected,
	const bool InHasFoliage,
	const TConstArrayView<FPVLODData> InLODs
)
{
	check(InNode);

	bIsNodeSelected = InIsNodeSelected;
	Node = InNode;
	bExportFoliage = InHasFoliage;
	Settings = CastChecked<UPVExportSettings>(InNode->GetSettings());
	OutputCollection = InCollection;

	LODs.Reset(InLODs.Num());
	LODs.Append(InLODs);

	check(Settings && OutputCollection);

	Stats.SetupStats(*OutputCollection, LODs);
}
