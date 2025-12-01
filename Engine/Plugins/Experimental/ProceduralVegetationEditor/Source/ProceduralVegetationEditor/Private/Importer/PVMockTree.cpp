// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVMockTree.h"
#include "PVImporter_MockTree.h"
#include "PVImportHelpers.h"
#include "PVPlantDescription.h"

TSharedRef<FPVBranchHierarchyDescription> PV::MockTree::CreateBranchHierarchyDescription()
{
	return MakeShared<FPVBranchHierarchyDescription>(PV::Import::Helper::CreateBranchHierarchyFromPoints(MockTree::Points, MockTree::PointsRadii, MockTree::BranchPointIndices));
}