// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVPlantDescription.h"

FPVBranchHierarchyDescription::EValidateHierarchyResult FPVBranchHierarchyDescription::ValidateHierarchy() const
{
	if (!Branches.IsValidIndex(RootBranchIndex))
	{
		return EValidateHierarchyResult::InvalidRootBranchIndex;
	}
	
	if (Branches[RootBranchIndex].ParentBranchIndex != INDEX_NONE)
	{
		return EValidateHierarchyResult::InvalidRootBranchParentIndex;
	}
	
	for (int32 BranchIndex = 0; BranchIndex < Branches.Num(); BranchIndex++)
	{
		const FPVBranchDescription& Branch = Branches[BranchIndex];
		if (Branch.BranchIndex != BranchIndex)
		{
			return EValidateHierarchyResult::BranchIndexMismatch;
		}
		
		if (Branch.ParentBranchIndex != INDEX_NONE
			&& !Branches.IsValidIndex(Branch.ParentBranchIndex))
		{
			return EValidateHierarchyResult::InvalidParentBranchIndex;
		}
		
		if (Branch.ParentBranchIndex == INDEX_NONE
			&& RootBranchIndex != Branch.BranchIndex)
		{
			return EValidateHierarchyResult::InvalidRootBranchIndex;
		}
		
		for (int32 ChildBranchIndex : Branch.ChildBranchIndices)
		{
			if (!Branches.IsValidIndex(ChildBranchIndex))
			{
				return EValidateHierarchyResult::InvalidChildBranchIndex;
			}
		}
		
		for (int32 PointIndex : Branch.PointIndices)
		{
			if (!Points.IsValidIndex(PointIndex))
			{
				return EValidateHierarchyResult::InvalidPointIndex; 
			}
		}
	}

	TSet<int32> FoundBranches;
	FoundBranches.Reserve(Branches.Num());

	const TFunction<bool(int32)> WalkHierarchyRecursive = [&](int32 BranchIndex)->bool
	{
		bool bAlreadyAdded = false;
		FoundBranches.Add(BranchIndex, &bAlreadyAdded);

		if (bAlreadyAdded)
		{
			return false;
		}

		for (int32 ChildIndex : Branches[BranchIndex].ChildBranchIndices)
		{
			if (!WalkHierarchyRecursive(ChildIndex))
			{
				return false;
			}
		}

		return true;
	};

	if (!WalkHierarchyRecursive(RootBranchIndex))
	{
		return EValidateHierarchyResult::CircularHierarchy;
	}

	if (FoundBranches.Num() != Branches.Num())
	{
		return EValidateHierarchyResult::DisjointedHierarchy;
	}

	return EValidateHierarchyResult::Success;
}
