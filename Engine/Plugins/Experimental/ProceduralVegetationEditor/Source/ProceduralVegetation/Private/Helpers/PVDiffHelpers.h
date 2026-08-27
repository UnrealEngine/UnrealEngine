// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Utils/PVAttributes.h"

namespace PV::DiffHelpers
{
	// The hierarchy attributes that define "the same plant": point positions plus the full branch topology.
	// The converting constructor is deliberate - callers pass collections straight to HasSameGrowthDataHierarchy.
	struct FGrowthDataHierarchyAttributes
	{
		FPointPositionAttributeConstView PointPosition;
		FBranchPointsAttributeConstView BranchPoints;
		FBranchParentNumberAttributeConstView BranchParentNumber;
		FBranchParentsAttributeConstView BranchParents;
		FBranchNumberAttributeConstView BranchNumber;
		FBranchChildrenAttributeConstView BranchChildren;
		FBranchHierarchyNumberAttributeConstView BranchHierarchyNumber;
		FBranchPlantNumberAttributeConstView BranchPlantNumber;

		FGrowthDataHierarchyAttributes() = default;
		FGrowthDataHierarchyAttributes(const FManagedArrayCollection& InCollection);
	};

	// True when both collections describe the same plant hierarchy: same attributes present, same element counts,
	// same values. Rejects unrelated Growth Data Diff inputs, and LODs traced from different sources on Combine.
	bool HasSameGrowthDataHierarchy(
		const FGrowthDataHierarchyAttributes& InAttributesA,
		const FGrowthDataHierarchyAttributes& InAttributesB);
}
