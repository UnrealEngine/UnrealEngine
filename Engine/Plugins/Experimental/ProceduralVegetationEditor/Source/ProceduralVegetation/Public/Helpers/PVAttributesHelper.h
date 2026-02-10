// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Facades/PVAttributes.h"

namespace PV::AttributesHelper
{
	inline int32 GetBranchParentIndex(
		FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		FBranchNumberAttributeConstView BranchNumberAttribute,
		int32 BranchIndex
	)
	{
		return BranchNumberAttribute.Find(BranchParentNumberAttribute[BranchIndex]);
	}

	inline TArray<int32> GetPlantBranchIndices(
		PV::FBranchPlantNumberAttributeConstView BranchPlantNumberAttribute,
		int32 PlantNumber
	)
	{
		TArray<int32> OutBranchIndices;

		for (int32 i = 0; i < BranchPlantNumberAttribute.Num(); i++)
		{
			if (BranchPlantNumberAttribute[i] == PlantNumber)
			{
				OutBranchIndices.Add(i);
			}
		}

		return OutBranchIndices;
	}

	inline TArray<int32> GetTrunkIndices(FBranchParentNumberAttributeConstView BranchParentNumberAttribute)
	{
		TArray<int32> TrunkIndicesResult;
		for (int32 i = 0; i < BranchParentNumberAttribute.Num(); i++)
		{
			if (BranchParentNumberAttribute[i] == 0)
			{
				TrunkIndicesResult.Add(i);
			}
		}
		return TrunkIndicesResult;
	}

	inline TArray<int32> GetUniquePlantNumbers(PV::FBranchPlantNumberAttributeConstView BranchPlantNumberAttribute)
	{
		TSet<int32> PlantNumberElements;
		for (int32 i = 0; i < BranchPlantNumberAttribute.Num(); i++)
		{
			PlantNumberElements.Add(BranchPlantNumberAttribute[i]);
		}
		return PlantNumberElements.Array();
	}

	enum class EForEachResult
	{
		Break    = 0,
		Continue = 1
	};

	// Walks the branches in hierarchical order (e.g. start with the trunk and recursivly visit the child branches)
	template <typename StateType>
	void RecursiveWalkBranches(
		FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		FBranchChildrenAttributeConstView BranchChildrenAttribute,
		FBranchNumberAttributeConstView BranchNumberAttribute,
		const StateType& RootBranchState,
		const TFunction<EForEachResult(int32, StateType&)>& Body
	)
	{
		const TFunction<EForEachResult(int32, const StateType&)> WalkBranches_Recursive = [&](int32 BranchIndex, const StateType& State) -> EForEachResult
		{
			StateType BranchState = State;
			if (Body(BranchIndex, BranchState) == EForEachResult::Break)
			{
				return EForEachResult::Break;
			}

			const TArray<int32>& BranchChildren = BranchChildrenAttribute[BranchIndex];
			for (int32 BranchChild : BranchChildren)
			{
				const int32 ChildBranchIndex = BranchNumberAttribute.Find(BranchChild);
				check(ChildBranchIndex != INDEX_NONE);

				if (WalkBranches_Recursive(ChildBranchIndex, BranchState) == EForEachResult::Break)
				{
					return EForEachResult::Break;
				}
			}

			return EForEachResult::Continue;
		};

		for (const int32 TrunkIndex : GetTrunkIndices(BranchParentNumberAttribute))
		{
			if (WalkBranches_Recursive(TrunkIndex, RootBranchState) == EForEachResult::Break)
			{
				return;
			}
		}
	}

	inline void RecursiveWalkBranches(
		FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		FBranchChildrenAttributeConstView BranchChildrenAttribute,
		FBranchNumberAttributeConstView BranchNumberAttribute,
		const TFunction<EForEachResult(int32 BranchIndex)>& Body
	)
	{
		RecursiveWalkBranches<int32>(
			BranchParentNumberAttribute,
			BranchChildrenAttribute,
			BranchNumberAttribute,
			INDEX_NONE,
			[&](int32 BranchIndex, int32&) -> EForEachResult
			{
				if (Body(BranchIndex) == EForEachResult::Break)
				{
					return EForEachResult::Break;
				}
				return EForEachResult::Continue;
			}
		);
	}

	// Walks the branches in reversed hierarchical order (e.g. first visit all leaf nodes, then their parents, and so on, visiting the tunk last)
	inline void RecursiveWalkBranches_Reversed(
		FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		FBranchChildrenAttributeConstView BranchChildrenAttribute,
		FBranchNumberAttributeConstView BranchNumberAttribute,
		const TFunction<EForEachResult(int32 BranchIndex)>& Body
	)
	{
		TArray<int32> BranchIndices;
		BranchIndices.Reserve(BranchParentNumberAttribute.Num());

		RecursiveWalkBranches(
			BranchParentNumberAttribute,
			BranchChildrenAttribute,
			BranchNumberAttribute,
			[&](int32 BranchIndex) -> EForEachResult
			{
				BranchIndices.Add(BranchIndex);
				return EForEachResult::Continue;
			}
		);

		for (int32 i = BranchIndices.Num() - 1; i >= 0; --i)
		{
			if (Body(BranchIndices[i]) == EForEachResult::Break)
			{
				break;
			}
		}
	}

	inline TArray<int32> GetBranchPointFoliageEntryIds(
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
		PV::FBranchFoliageIDsAttributeConstView BranchFoliageIDsAttribute,
		PV::FFoliageLengthFromRootAttributeConstView FoliageLengthFromRootAttribute,
		int32 BranchIndex,
		int32 PointIndex)
	{
		const TArray<int32> BranchPoints = BranchPointsAttribute[BranchIndex];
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

		const float BranchPointLengthFromRoot = PointLengthFromRootAttribute[PointIndex];
		const float PreviousBranchPointLengthFromRoot = PointLengthFromRootAttribute[PreviousPointIndex];

		const TArray<int32> FoliageEntryIds = BranchFoliageIDsAttribute[BranchIndex];

		TArray<int32> OutFoliageEntryIds;
		OutFoliageEntryIds.Reserve(FoliageEntryIds.Num());

		for (const int32 FoliageEntryId : FoliageEntryIds)
		{
			const float FoliageEntryLengthFromRoot = FoliageLengthFromRootAttribute[FoliageEntryId];

			if (FoliageEntryLengthFromRoot <= BranchPointLengthFromRoot && FoliageEntryLengthFromRoot > PreviousBranchPointLengthFromRoot)
			{
				OutFoliageEntryIds.Add(FoliageEntryId);
			}
		}

		return OutFoliageEntryIds;
	}

	inline TArray<int32> GetBranchPointChildBranchIndices_SplitPoints(
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
		int32 BranchIndex,
		int32 PointIndex
	)
	{
		const TArray<int32> BranchPoints = BranchPointsAttribute[BranchIndex];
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

		const TArray<int32>& BranchChildren = BranchChildrenAttribute[BranchIndex];

		const float BranchPointLengthFromRoot = PointLengthFromRootAttribute[PointIndex];
		const float PreviousBranchPointLengthFromRoot = PointLengthFromRootAttribute[PreviousPointIndex];

		TArray<int32> ChildrenIndices;
		ChildrenIndices.Reserve(BranchChildren.Num());

		for (const int32 BranchChild : BranchChildren)
		{
			const int32 ChildIndex = BranchNumberAttribute.Find(BranchChild);
			if (ChildIndex == INDEX_NONE)
			{
				continue;
			}

			const int32 ParentIndex = GetBranchParentIndex(BranchParentNumberAttribute, BranchNumberAttribute, ChildIndex);
			if (ParentIndex != BranchIndex)
			{
				continue;
			}

			const TArray<int32>& ChildBranchPoints = BranchPointsAttribute[ChildIndex];
			if (ChildBranchPoints.Num() == 0)
			{
				continue;
			}

			const int32 FirstChildPointIndex = ChildBranchPoints[0];
			const float ChildLengthFromRoot = PointLengthFromRootAttribute[FirstChildPointIndex];
			if (ChildLengthFromRoot > BranchPointLengthFromRoot || ChildLengthFromRoot <= PreviousBranchPointLengthFromRoot)
			{
				continue;
			}

			ChildrenIndices.Add(ChildIndex);
		}

		return ChildrenIndices;
	}

	inline TArray<int32> GetBranchPointChildBranchIndices_FusedPoints(
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		int32 BranchIndex,
		int32 PointIndex
	)
	{
		const TArray<int32>& BranchChildren = BranchChildrenAttribute[BranchIndex];

		TArray<int32> ChildrenIndices;
		ChildrenIndices.Reserve(BranchChildren.Num());

		for (const int32 BranchChild : BranchChildren)
		{
			const int32 ChildIndex = BranchNumberAttribute.Find(BranchChild);
			if (ChildIndex == INDEX_NONE)
			{
				continue;
			}

			const int32 ParentIndex = GetBranchParentIndex(BranchParentNumberAttribute, BranchNumberAttribute, ChildIndex);
			if (ParentIndex != BranchIndex)
			{
				continue;
			}

			const TArray<int32>& ChildBranchPoints = BranchPointsAttribute[ChildIndex];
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
	}

	template <typename StateType>
	inline EForEachResult RecursiveWalkBranchPoints_SplitPoints(
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
		int32 BranchIndex,
		const StateType& RootPointState,
		const TFunction<EForEachResult(int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildBranchIndices, StateType& PointState)>& Body
	)
	{
		const TFunction<EForEachResult(int32, const StateType&)> WalkPoints = [&](int32 BranchIndex, const StateType& ParentState) -> EForEachResult
		{
			StateType PointState = ParentState;
			const TArray<int32>& CurrentBranchPoints = BranchPointsAttribute[BranchIndex];

			for (int32 Index = 0; Index < CurrentBranchPoints.Num(); ++Index)
			{
				const int32 PointIndex = CurrentBranchPoints[Index];
				const TArray<int32> ChildBranchIndices = GetBranchPointChildBranchIndices_SplitPoints(
					BranchChildrenAttribute,
					BranchParentNumberAttribute,
					BranchNumberAttribute,
					BranchPointsAttribute,
					PointLengthFromRootAttribute,
					BranchIndex,
					PointIndex
				);

				if (Body(BranchIndex, Index, PointIndex, ChildBranchIndices, PointState) == EForEachResult::Break)
				{
					return EForEachResult::Break;
				}

				for (const int32 ChildBranchIndex : ChildBranchIndices)
				{
					if (WalkPoints(ChildBranchIndex, PointState) == EForEachResult::Break)
					{
						return EForEachResult::Break;
					}
				}
			}

			return EForEachResult::Continue;
		};

		return WalkPoints(BranchIndex, RootPointState);
	}

	template <typename StateType>
	inline EForEachResult RecursiveWalkBranchPoints_FusedPoints(
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		int32 BranchIndex,
		const StateType& RootPointState,
		const TFunction<EForEachResult(int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildBranchIndices, StateType& PointState)>& Body
	)
	{
		const TFunction<EForEachResult(int32, bool, const StateType&)> WalkPoints = [&](int32 BranchIndex, bool bSkipFirstBranchPoint, const StateType& ParentState) -> EForEachResult
		{
			StateType PointState = ParentState;
			const TArray<int32>& CurrentBranchPoints = BranchPointsAttribute[BranchIndex];

			const int32 StartIndex = bSkipFirstBranchPoint ? 1 : 0;
			for (int32 Index = StartIndex; Index < CurrentBranchPoints.Num(); ++Index)
			{
				const int32 PointIndex = CurrentBranchPoints[Index];
				const TArray<int32> ChildBranchIndices = GetBranchPointChildBranchIndices_FusedPoints(
					BranchChildrenAttribute,
					BranchParentNumberAttribute,
					BranchNumberAttribute,
					BranchPointsAttribute,
					BranchIndex,
					PointIndex
				);

				if (Body(BranchIndex, Index, PointIndex, ChildBranchIndices, PointState) == EForEachResult::Break)
				{
					return EForEachResult::Break;
				}

				for (const int32 ChildBranchIndex : ChildBranchIndices)
				{
					if (WalkPoints(ChildBranchIndex, true, PointState) == EForEachResult::Break)
					{
						return EForEachResult::Break;
					}
				}
			}

			return EForEachResult::Continue;
		};

		return WalkPoints(BranchIndex, false, RootPointState);
	}

	inline EForEachResult RecursiveWalkBranchPoints_FusedPoints(
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		int32 BranchIndex,
		const TFunction<EForEachResult(int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildPointIndices)>& Body
	)
	{
		return RecursiveWalkBranchPoints_FusedPoints<int32>(
			BranchChildrenAttribute,
			BranchParentNumberAttribute,
			BranchNumberAttribute,
			BranchPointsAttribute,
			BranchIndex,
			0,
			[&](int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildPointIndices, int32&) -> EForEachResult
			{
				return Body(BranchIndex, BranchPointIndex, PointIndex, ChildPointIndices);
			}
		);
	}

	template <typename StateType>
	void RecursiveWalkPlantPoints_FusedPoints(
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		const StateType& RootPointState,
		const TFunction<EForEachResult(int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildPointIndices, StateType& PointState)>& Body
	)
	{
		for (const int32 TrunkIndex : GetTrunkIndices(BranchParentNumberAttribute))
		{
			auto Result = RecursiveWalkBranchPoints_FusedPoints(
				BranchChildrenAttribute,
				BranchParentNumberAttribute,
				BranchNumberAttribute,
				BranchPointsAttribute,
				TrunkIndex,
				RootPointState,
				Body
			);
			if (Result == EForEachResult::Break)
			{
				return;
			}
		}
	}

	inline void RecursiveWalkPlantPoints_FusedPoints(
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		const TFunction<EForEachResult(int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildPointIndices)>& Body
	)
	{
		RecursiveWalkPlantPoints_FusedPoints<int32>(
			BranchChildrenAttribute,
			BranchParentNumberAttribute,
			BranchNumberAttribute,
			BranchPointsAttribute,
			INDEX_NONE,
			[&](int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildPointIndices, int32&)
			{
				return Body(BranchIndex, BranchPointIndex, PointIndex, ChildPointIndices);
			}
		);
	}

	inline TArrayView<const int32> GetUniqueBranchPoints_FusedPoints(
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		int32 BranchIndex
	)
	{
		if (GetBranchParentIndex(BranchParentNumberAttribute, BranchNumberAttribute, BranchIndex) == INDEX_NONE)
		{
			return TArrayView<const int32>(BranchPointsAttribute[BranchIndex]);
		}

		const TArray<int32>& Points = BranchPointsAttribute[BranchIndex];
		if (Points.Num() > 1)
		{
			return TArrayView<const int32>(&Points[1], Points.Num() - 1);
		}

		return TArrayView<const int32>();
	}

	inline void ForEachPlantPoint_SplitPoints(
		PV::FBranchPlantNumberAttributeConstView BranchPlantNumberAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		int32 PlantNumber,
		const TFunction<EForEachResult(int32 BranchIndex, int32 PointIndex)>& Body
	)
	{
		const TArray<int32> BranchIndices = GetPlantBranchIndices(BranchPlantNumberAttribute, PlantNumber);
		for (int32 BranchIndex : BranchIndices)
		{
			for (int32 PointIndex : BranchPointsAttribute[BranchIndex])
			{
				if (Body(BranchIndex, PointIndex) == EForEachResult::Break)
				{
					return;
				}
			}
		}
	}

	inline void ForEachUniquePointOnBranches_FusedPoints(
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		const TFunction<EForEachResult(int32 BranchIndex, int32 PointIndex)>& Body
	)
	{
		for (int32 BranchIndex = 0; BranchIndex < BranchPointsAttribute.Num(); ++BranchIndex)
		{
			for (int32 PointIndex : GetUniqueBranchPoints_FusedPoints(BranchPointsAttribute, BranchParentNumberAttribute, BranchNumberAttribute, BranchIndex))
			{
				if (Body(BranchIndex, PointIndex) == EForEachResult::Break)
				{
					return;
				}
			}
		}
	}

	inline void ForEachPlant(
		PV::FBranchPlantNumberAttributeConstView BranchPlantNumberAttribute,
		const TFunction<EForEachResult(int32 PlantNumber)>& Body
	)
	{
		for (int32 PlantNumber : GetUniquePlantNumbers(BranchPlantNumberAttribute))
		{
			if (Body(PlantNumber) == EForEachResult::Break)
			{
				return;
			}
		}
	}

	inline void ForEachPlant(
		const FManagedArrayCollection& Collection,
		const TFunction<EForEachResult(int32 PlantNumber)>& Body
	)
	{
		if (auto BranchPlantNumberAttribute = PV::FBranchPlantNumberAttribute::FindAttribute(Collection))
		{
			ForEachPlant(BranchPlantNumberAttribute, Body);
		}
	}

	inline void ForEachPlantPoint(
		PV::FBranchPlantNumberAttributeConstView BranchPlantNumberAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		int32 PlantNumber,
		const TFunction<EForEachResult(int32 BranchIndex, int32 PointIndex)>& Body
	)
	{
		const TArray<int32> BranchIndices = GetPlantBranchIndices(BranchPlantNumberAttribute, PlantNumber);
		for (int32 BranchIndex : BranchIndices)
		{
			for (int32 PointIndex : BranchPointsAttribute[BranchIndex])
			{
				if (Body(BranchIndex, PointIndex) == EForEachResult::Break)
				{
					return;
				}
			}
		}
	}

	inline void ForEachPlantPoint(
		const FManagedArrayCollection& Collection,
		int32 PlantNumber,
		const TFunction<EForEachResult(int32 BranchIndex, int32 PointIndex)>& Body
	)
	{
		const PV::FBranchPlantNumberAttributeConstView BranchPlantNumberAttribute = FBranchPlantNumberAttribute::FindAttribute(Collection);
		const PV::FBranchPointsAttributeConstView BranchPointsAttribute = FBranchPointsAttribute::FindAttribute(Collection);

		if (BranchPlantNumberAttribute && BranchPointsAttribute)
		{
			ForEachPlantPoint(BranchPlantNumberAttribute, BranchPointsAttribute, PlantNumber, Body);
		}
	}
}
