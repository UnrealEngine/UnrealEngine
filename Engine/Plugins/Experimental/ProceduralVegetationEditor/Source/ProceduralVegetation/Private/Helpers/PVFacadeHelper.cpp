// Copyright Epic Games, Inc. All Rights Reserved.

#include "Helpers/PVFacadeHelper.h"
#include "Facades/PVFoliageFacade.h"

TArray<int32> PV::FacadeHelper::GetBranchPointFoliageEntryIds(
		const PV::Facades::FFoliageFacade& FoliageFacade,
		const PV::Facades::FBranchFacade& BranchFacade,
		const PV::Facades::FPointFacade& PointFacade,
		int32 BranchIndex,
		int32 PointIndex)
{
	const TArray<int32> BranchPoints = BranchFacade.GetPoints(BranchIndex);
	const int32 PointBranchIndex = BranchPoints.Find(PointIndex);
	if (PointBranchIndex == INDEX_NONE)
	{
		return TArray<int32>();
	}

	const int32 PreviousPointBranchIndex = PointBranchIndex > 0 ? PointBranchIndex - 1 : INDEX_NONE;
	if (PreviousPointBranchIndex == INDEX_NONE)
	{
		return TArray<int32>();
	}

	const int32 PreviousPointIndex = BranchPoints[PreviousPointBranchIndex];

	const float BranchPointLengthFromRoot = PointFacade.GetLengthFromRoot(PointIndex);
	const float PreviousBranchPointLengthFromRoot = PointFacade.GetLengthFromRoot(PreviousPointIndex);

	const TArray<int32> FoliageEntryIds = FoliageFacade.GetFoliageEntryIdsForBranch(BranchIndex);

	TArray<int32> OutFoliageEntryIds;
	OutFoliageEntryIds.Reserve(FoliageEntryIds.Num());

	for (const int32 FoliageEntryId : FoliageEntryIds)
	{
		const float FoliageEntryLengthFromRoot = FoliageFacade.GetLengthFromRoot(FoliageEntryId);

		if (FoliageEntryLengthFromRoot <= BranchPointLengthFromRoot && FoliageEntryLengthFromRoot > PreviousBranchPointLengthFromRoot)
		{
			OutFoliageEntryIds.Add(FoliageEntryId);
		}
	}

	return OutFoliageEntryIds;
}

template<> TArray<int32> PV::FacadeHelper::GetBranchPointChildPoints<PV::FacadeHelper::EWalkBranchMode::FusedPoints>(
	const PV::Facades::FBranchFacade& BranchFacade, 
	const PV::Facades::FPointFacade& PointFacade, 
	int32 BranchIndex,
	int32 PointIndex
)
{
	const TArray<int32>& BranchChildren = BranchFacade.GetChildren(BranchIndex);
	const TManagedArray<int32>& BranchNumbers = BranchFacade.GetBranchNumbers();

	TArray<int32> ChildrenIndices;
	ChildrenIndices.Reserve(BranchChildren.Num());

	for (const int32 BranchChild : BranchChildren)
	{
		const int32 ChildIndex = BranchNumbers.Find(BranchChild);
		if (ChildIndex == INDEX_NONE)
		{
			continue;
		}

		const int32 ParentIndex = BranchFacade.GetParentIndex(ChildIndex);
		if (ParentIndex != BranchIndex)
		{
			continue;
		}

		const TArray<int32>& ChildBranchPoints = BranchFacade.GetPoints(ChildIndex);
		if (ChildBranchPoints.Num() == 0)
		{
			continue;
		}

		const int32 FirstChildPointIndex = ChildBranchPoints[0];
		if (FirstChildPointIndex == PointIndex)
		{
			ChildrenIndices.Add(ChildIndex);
		}
	}

	return ChildrenIndices;
};

template<> TArray<int32> PV::FacadeHelper::GetBranchPointChildPoints<PV::FacadeHelper::EWalkBranchMode::SplitPoints>(
	const PV::Facades::FBranchFacade& BranchFacade, 
	const PV::Facades::FPointFacade& PointFacade, 
	int32 BranchIndex, 
	int32 PointIndex
)
{
	const TArray<int32> BranchPoints = BranchFacade.GetPoints(BranchIndex);
	const int32 PointBranchIndex = BranchPoints.Find(PointIndex);
	if (PointBranchIndex == INDEX_NONE)
	{
		return TArray<int32>();
	}

	const int32 PreviousPointBranchIndex = PointBranchIndex > 0 ? PointBranchIndex - 1 : INDEX_NONE;
	if (PreviousPointBranchIndex == INDEX_NONE)
	{
		return TArray<int32>();
	}

	const int32 PreviousPointIndex = BranchPoints[PreviousPointBranchIndex];

	const TArray<int32>& BranchChildren = BranchFacade.GetChildren(BranchIndex);
	const TManagedArray<int32>& BranchNumbers = BranchFacade.GetBranchNumbers();

	const float BranchPointLengthFromRoot = PointFacade.GetLengthFromRoot(PointIndex);
	const float PreviousBranchPointLengthFromRoot = PointFacade.GetLengthFromRoot(PreviousPointIndex);

	TArray<int32> ChildrenIndices;
	ChildrenIndices.Reserve(BranchChildren.Num());

	for (const int32 BranchChild : BranchChildren)
	{
		const int32 ChildIndex = BranchNumbers.Find(BranchChild);
		if (ChildIndex == INDEX_NONE)
		{
			continue;
		}

		const int32 ParentIndex = BranchFacade.GetParentIndex(ChildIndex);
		if (ParentIndex != BranchIndex)
		{
			continue;
		}

		const TArray<int32>& ChildBranchPoints = BranchFacade.GetPoints(ChildIndex);
		if (ChildBranchPoints.Num() == 0)
		{
			continue;
		}

		const int32 FirstChildPointIndex = ChildBranchPoints[0];
		const float ChildLengthFromRoot = PointFacade.GetLengthFromRoot(FirstChildPointIndex);
		if (ChildLengthFromRoot > BranchPointLengthFromRoot || ChildLengthFromRoot <= PreviousBranchPointLengthFromRoot)
		{
			continue;
		}

		ChildrenIndices.Add(ChildIndex);
	}

	return ChildrenIndices;
};
