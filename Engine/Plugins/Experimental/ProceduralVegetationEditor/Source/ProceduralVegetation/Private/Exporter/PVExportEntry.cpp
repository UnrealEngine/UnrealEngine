// Copyright Epic Games, Inc. All Rights Reserved.

#include "Exporter/PVExportEntry.h"

#include "PCGNode.h"

#include "Facades/PVAttributesNames.h"

#include "GeometryCollection/GeometryCollection.h"

void FPVOutputEntryStats::SetupStats(const FManagedArrayCollection& InCollection)
{
	if (InCollection.HasGroup(PV::GroupNames::PointGroup))
	{
		NumPoints = InCollection.NumElements(PV::GroupNames::PointGroup);
	}
	if (InCollection.HasGroup(PV::GroupNames::BranchGroup))
	{
		NumBranches = InCollection.NumElements(PV::GroupNames::BranchGroup);
	}
	if (InCollection.HasGroup(FGeometryCollection::VerticesGroup))
	{
		NumVertices = InCollection.NumElements(FGeometryCollection::VerticesGroup);
	}
	if (InCollection.HasGroup(FGeometryCollection::FacesGroup))
	{
		NumTris = InCollection.NumElements(FGeometryCollection::FacesGroup);
	}
	if (InCollection.HasGroup(PV::GroupNames::BonesGroup))
	{
		NumBones = InCollection.NumElements(PV::GroupNames::BonesGroup);
	}
	if (InCollection.HasGroup(PV::GroupNames::FoliageNamesGroup))
	{
		NumFoliage = InCollection.NumElements(PV::GroupNames::FoliageNamesGroup);
	}
	if (InCollection.HasGroup(PV::GroupNames::FoliageGroup))
	{
		NumFoliageInstances = InCollection.NumElements(PV::GroupNames::FoliageGroup);
	}
}

void UPVExportEntry::Initialize(
	const TSharedPtr<FManagedArrayCollection>& InCollection,
	const TObjectPtr<UPCGNode> InNode,
	const bool InIsNodeSelected,
	const bool InHasFoliage
)
{
	check(InNode);

	bIsNodeSelected = InIsNodeSelected;
	Node = InNode;
	bExportFoliage = InHasFoliage;
	Settings = CastChecked<UPVExportSettings>(InNode->GetSettings());
	OutputCollection = InCollection;

	check(Settings && OutputCollection);

	Stats.SetupStats(*OutputCollection);
}
