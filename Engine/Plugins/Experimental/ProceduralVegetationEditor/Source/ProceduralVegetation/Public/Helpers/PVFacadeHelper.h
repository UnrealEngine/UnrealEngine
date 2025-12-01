// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Facades/PVPlantFacade.h"
#include "Facades/PVFoliageFacade.h"
#include "Facades/PVBranchFacade.h"
#include "Facades/PVPointFacade.h"

namespace PV::FacadeHelper
{
	template <typename StateType>
	void WalkBranches(
		const PV::Facades::FPlantFacade& PlantFacade, 
		const PV::Facades::FBranchFacade& BranchFacade, 
		const StateType& RootBranchState, 
		const TFunction<bool(int32, StateType&)>& Body
	)
	{
		const TFunction<bool(int32, const StateType&)> WalkBranches_Recursive = [&](int32 BranchIndex, const StateType& State) -> bool
		{
			StateType BranchState = State;
			if (!Body(BranchIndex, BranchState))
			{
				return false;
			}

			const TArray<int32>& BranchChildren = BranchFacade.GetChildren(BranchIndex);
			for (int32 BranchChild : BranchChildren)
			{
				const int32 ChildBranchIndex = BranchFacade.GetBranchNumbers().Find(BranchChild);
				check(ChildBranchIndex != INDEX_NONE);

				if (!WalkBranches_Recursive(ChildBranchIndex, BranchState))
				{
					return false;
				}
			}

			return true;
		};

		for (const int32 TrunkIndex : PlantFacade.GetTrunkIndices())
		{
			if (!WalkBranches_Recursive(TrunkIndex, RootBranchState))
			{
				return;
			}
		}
	}

	void WalkBranches(
		const PV::Facades::FPlantFacade& PlantFacade, 
		const PV::Facades::FBranchFacade& BranchFacade, 
		const TFunction<bool(int32 BranchIndex, int32 Depth)>& Body
	)
	{
		int32 Depth = 0;
		WalkBranches<int32>(PlantFacade, BranchFacade, Depth, [&](int32 BranchIndex, int32& Depth) 
		{
			if (!Body(BranchIndex, Depth))
			{
				return false;
			}
			Depth += 1;
			return true;
		});
	}

	void WalkBranches(
		const PV::Facades::FPlantFacade& PlantFacade, 
		const PV::Facades::FBranchFacade& BranchFacade, 
		const TFunction<bool(int32 BranchIndex)>& Body
	)
	{
		WalkBranches<int32>(PlantFacade, BranchFacade, INDEX_NONE, [&](int32 BranchIndex, int32&) 
		{
			if (!Body(BranchIndex))
			{
				return false;
			}
			return true;
		});
	}

	TArray<int32> GetBranchPointFoliageEntryIds(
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

	enum EWalkBranchMode
	{
		FusedPoints,
		SplitPoints
	};

	template<EWalkBranchMode WalkBranchMode = EWalkBranchMode::SplitPoints>
	TArray<int32> GetBranchPointChildPoints(const PV::Facades::FBranchFacade& BranchFacade, const PV::Facades::FPointFacade& PointFacade, int32 BranchIndex, int32 PointIndex);

	template<> TArray<int32> GetBranchPointChildPoints<EWalkBranchMode::FusedPoints>(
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

	template<> TArray<int32> GetBranchPointChildPoints<EWalkBranchMode::SplitPoints>(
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

	template <typename StateType, EWalkBranchMode WalkBranchMode = EWalkBranchMode::SplitPoints>
	bool WalkBranchPoints(
		const PV::Facades::FBranchFacade& BranchFacade,
		const PV::Facades::FPointFacade& PointFacade,
		int32 BranchIndex,
		const StateType& RootPointState,
		const TFunction<bool(int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildPointIndices, StateType& PointState)>& Body
	)
	{
		const TFunction<bool(int32, bool, const StateType&)> WalkPoints = [&](int32 BranchIndex, bool bSkipFirstBranchPoint, const StateType& ParentState) -> bool
		{
			StateType PointState = ParentState;
			const TArray<int32>& CurrentBranchPoints = BranchFacade.GetPoints(BranchIndex);

			const int32 StartIndex = bSkipFirstBranchPoint ? 1 : 0;
			for (int32 Index = StartIndex; Index < CurrentBranchPoints.Num(); ++Index)
			{
				const int32 PointIndex = CurrentBranchPoints[Index];
				const TArray<int32> BranchPointChildren = GetBranchPointChildPoints<WalkBranchMode>(BranchFacade, PointFacade, BranchIndex, PointIndex);

				if (!Body(BranchIndex, Index, PointIndex, BranchPointChildren, PointState))
				{
					return false;
				}

				for (const int32 ChildPointIndex : BranchPointChildren)
				{
					if (!WalkPoints(ChildPointIndex, WalkBranchMode == EWalkBranchMode::FusedPoints, PointState))
					{
						return false;
					}
				}
			}

			return true;
		};

		return WalkPoints(BranchIndex, false, RootPointState);
	}

	template <EWalkBranchMode WalkBranchMode = EWalkBranchMode::SplitPoints>
	bool WalkBranchPoints(
		const PV::Facades::FBranchFacade& BranchFacade,
		const PV::Facades::FPointFacade& PointFacade,
		int32 BranchIndex,
		const TFunction<bool(int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildPointIndices)>& Body
	)
	{
		return WalkBranchPoints<int32, WalkBranchMode>(
			BranchFacade,
			PointFacade,
			BranchIndex,
			0,
			[&](int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildPointIndices, int32& PointState)
			{
				return Body(BranchIndex, BranchPointIndex, PointIndex, ChildPointIndices);
			}
		);
	}

	template <typename StateType, EWalkBranchMode WalkBranchMode = EWalkBranchMode::SplitPoints>
	void WalkPlantPoints(
		const PV::Facades::FPlantFacade& PlantFacade,
		const PV::Facades::FBranchFacade& BranchFacade,
		const PV::Facades::FPointFacade& PointFacade,
		const StateType& RootPointState,
		const TFunction<bool(int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildPointIndices, StateType& PointState)>& Body
	)
	{
		for (const int32 TrunkIndex : PlantFacade.GetTrunkIndices())
		{
			if (!WalkBranchPoints<StateType, WalkBranchMode>(BranchFacade, PointFacade, TrunkIndex, RootPointState, Body))
			{
				return;
			}
		}
	}

	template <EWalkBranchMode WalkBranchMode = EWalkBranchMode::SplitPoints>
	void WalkPlantPoints(
		const PV::Facades::FPlantFacade& PlantFacade,
		const PV::Facades::FBranchFacade& BranchFacade,
		const PV::Facades::FPointFacade& PointFacade,
		const TFunction<bool(int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildPointIndices)>& Body
	)
	{
		WalkPlantPoints<int32, WalkBranchMode>(PlantFacade, BranchFacade, PointFacade, INDEX_NONE, [&](int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildPointIndices, int32&)
		{
			Body(BranchIndex, BranchPointIndex, PointIndex, ChildPointIndices);
		});
	}
}
