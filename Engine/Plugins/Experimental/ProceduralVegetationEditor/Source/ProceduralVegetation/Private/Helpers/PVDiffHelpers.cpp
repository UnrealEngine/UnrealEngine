// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Helpers/PVDiffHelpers.h"

#include "GeometryCollection/ManagedArrayCollection.h"

namespace PV::DiffHelpers
{
	FGrowthDataHierarchyAttributes::FGrowthDataHierarchyAttributes(const FManagedArrayCollection& InCollection)
		: PointPosition(FPointPositionAttribute::FindAttribute(InCollection))
		, BranchPoints(FBranchPointsAttribute::FindAttribute(InCollection))
		, BranchParentNumber(FBranchParentNumberAttribute::FindAttribute(InCollection))
		, BranchParents(FBranchParentsAttribute::FindAttribute(InCollection))
		, BranchNumber(FBranchNumberAttribute::FindAttribute(InCollection))
		, BranchChildren(FBranchChildrenAttribute::FindAttribute(InCollection))
		, BranchHierarchyNumber(FBranchHierarchyNumberAttribute::FindAttribute(InCollection))
		, BranchPlantNumber(FBranchPlantNumberAttribute::FindAttribute(InCollection))
	{}

	bool HasSameGrowthDataHierarchy(
		const FGrowthDataHierarchyAttributes& InAttributesA,
		const FGrowthDataHierarchyAttributes& InAttributesB)
	{
		if (InAttributesA.PointPosition.IsValid() != InAttributesB.PointPosition.IsValid()
			|| InAttributesA.BranchPoints.IsValid() != InAttributesB.BranchPoints.IsValid()
			|| InAttributesA.BranchParentNumber.IsValid() != InAttributesB.BranchParentNumber.IsValid()
			|| InAttributesA.BranchParents.IsValid() != InAttributesB.BranchParents.IsValid()
			|| InAttributesA.BranchNumber.IsValid() != InAttributesB.BranchNumber.IsValid()
			|| InAttributesA.BranchChildren.IsValid() != InAttributesB.BranchChildren.IsValid()
			|| InAttributesA.BranchHierarchyNumber.IsValid() != InAttributesB.BranchHierarchyNumber.IsValid()
			|| InAttributesA.BranchPlantNumber.IsValid() != InAttributesB.BranchPlantNumber.IsValid())
		{
			return false;
		}

		if (InAttributesA.PointPosition.Num() != InAttributesB.PointPosition.Num()
			|| InAttributesA.BranchPoints.Num() != InAttributesB.BranchPoints.Num()
			|| InAttributesA.BranchParentNumber.Num() != InAttributesB.BranchParentNumber.Num()
			|| InAttributesA.BranchParents.Num() != InAttributesB.BranchParents.Num()
			|| InAttributesA.BranchNumber.Num() != InAttributesB.BranchNumber.Num()
			|| InAttributesA.BranchChildren.Num() != InAttributesB.BranchChildren.Num()
			|| InAttributesA.BranchHierarchyNumber.Num() != InAttributesB.BranchHierarchyNumber.Num()
			|| InAttributesA.BranchPlantNumber.Num() != InAttributesB.BranchPlantNumber.Num())
		{
			return false;
		}

		for (int32 PointIndex = 0; PointIndex < InAttributesA.PointPosition.Num(); ++PointIndex)
		{
			if (!InAttributesA.PointPosition[PointIndex].Equals(InAttributesB.PointPosition[PointIndex]))
			{
				return false;
			}
		}

		for (int32 BranchIndex = 0; BranchIndex < InAttributesA.BranchPoints.Num(); ++BranchIndex)
		{
			if (InAttributesA.BranchPoints[BranchIndex] != InAttributesB.BranchPoints[BranchIndex])
			{
				return false;
			}
		}

		for (int32 BranchIndex = 0; BranchIndex < InAttributesA.BranchParentNumber.Num(); ++BranchIndex)
		{
			if (InAttributesA.BranchParentNumber[BranchIndex] != InAttributesB.BranchParentNumber[BranchIndex])
			{
				return false;
			}
		}

		for (int32 BranchIndex = 0; BranchIndex < InAttributesA.BranchParents.Num(); ++BranchIndex)
		{
			if (InAttributesA.BranchParents[BranchIndex] != InAttributesB.BranchParents[BranchIndex])
			{
				return false;
			}
		}

		for (int32 BranchIndex = 0; BranchIndex < InAttributesA.BranchNumber.Num(); ++BranchIndex)
		{
			if (InAttributesA.BranchNumber[BranchIndex] != InAttributesB.BranchNumber[BranchIndex])
			{
				return false;
			}
		}

		for (int32 BranchIndex = 0; BranchIndex < InAttributesA.BranchChildren.Num(); ++BranchIndex)
		{
			if (InAttributesA.BranchChildren[BranchIndex] != InAttributesB.BranchChildren[BranchIndex])
			{
				return false;
			}
		}

		for (int32 BranchIndex = 0; BranchIndex < InAttributesA.BranchHierarchyNumber.Num(); ++BranchIndex)
		{
			if (InAttributesA.BranchHierarchyNumber[BranchIndex] != InAttributesB.BranchHierarchyNumber[BranchIndex])
			{
				return false;
			}
		}

		for (int32 BranchIndex = 0; BranchIndex < InAttributesA.BranchPlantNumber.Num(); ++BranchIndex)
		{
			if (InAttributesA.BranchPlantNumber[BranchIndex] != InAttributesB.BranchPlantNumber[BranchIndex])
			{
				return false;
			}
		}

		return true;
	}
}
