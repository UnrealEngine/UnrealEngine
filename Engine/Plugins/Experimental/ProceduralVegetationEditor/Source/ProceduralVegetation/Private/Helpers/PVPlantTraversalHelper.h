// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Utils/PVAttributes.h"

namespace PV::PlantTraversalHelper
{
	inline int32 GetBranchParentIndex(
		FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		FBranchNumberAttributeConstView BranchNumberAttribute,
		int32 BranchIndex
	)
	{
		return BranchParentNumberAttribute.IsValidIndex(BranchIndex) 
			? BranchNumberAttribute.Find(BranchParentNumberAttribute[BranchIndex])
			: INDEX_NONE;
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

	inline bool IsTrunk(FBranchParentNumberAttributeConstView BranchParentNumberAttribute, int32 BranchIndex)
	{
		return BranchParentNumberAttribute.IsValidIndex(BranchIndex) && BranchParentNumberAttribute[BranchIndex] == 0;
	}

	inline TArray<int32> GetTrunkIndices(FBranchParentNumberAttributeConstView BranchParentNumberAttribute)
	{
		TArray<int32> TrunkIndicesResult;
		for (int32 i = 0; i < BranchParentNumberAttribute.Num(); i++)
		{
			if (IsTrunk(BranchParentNumberAttribute, i))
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

	inline bool HasFusedPoints(
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute
	)
	{
		for (int32 BranchIndex = 0; BranchIndex < BranchPointsAttribute.Num(); ++BranchIndex)
		{
			const int32 BranchParentIndex = GetBranchParentIndex(BranchParentNumberAttribute, BranchNumberAttribute, BranchIndex);
			if (BranchParentIndex != INDEX_NONE)
			{
				const TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];
				const TArray<int32>& ParentBranchPoints = BranchPointsAttribute[BranchParentIndex];

				if (BranchPoints.Num() > 0 && ParentBranchPoints.Num() > 0)
				{
					return ParentBranchPoints.Find(BranchPoints[0]) != INDEX_NONE;
				}
			}
		}

		return true;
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
		if (!ValidateAttributeCollection(BranchParentNumberAttribute, BranchChildrenAttribute, BranchNumberAttribute))
		{
			return;
		}

		const TFunction<EForEachResult(int32, const StateType&)> WalkBranches_Recursive = [&](int32 BranchIndex, const StateType& State) -> EForEachResult
		{
			StateType BranchState = State;
			if (Body(BranchIndex, BranchState) == EForEachResult::Break)
			{
				return EForEachResult::Break;
			}

			const TArray<int32>& BranchChildren = BranchChildrenAttribute[BranchIndex];
			for (int32 ChildBranchNumber : BranchChildren)
			{
				const int32 ChildBranchIndex = BranchNumberAttribute.Find(ChildBranchNumber);
				if (!ensure(ChildBranchIndex != INDEX_NONE))
				{
					continue;
				}

				if (BranchParentNumberAttribute[ChildBranchIndex] != BranchNumberAttribute[BranchIndex])
				{
					continue;
				}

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
		int32 BranchPointIndex)
	{
		if (!ValidateAttributeCollection(BranchPointsAttribute, PointLengthFromRootAttribute, BranchFoliageIDsAttribute, FoliageLengthFromRootAttribute))
		{
			return TArray<int32>();
		}

		if (!BranchPointsAttribute.IsValidIndex(BranchIndex) || !BranchFoliageIDsAttribute.IsValidIndex(BranchIndex))
		{
			return TArray<int32>();
		}

		const TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];
		if (!BranchPoints.IsValidIndex(BranchPointIndex))
		{
			return TArray<int32>();
		}

		const int32 PreviousBranchPointIndex = BranchPointIndex > 0 ? BranchPointIndex - 1 : INDEX_NONE;
		if (PreviousBranchPointIndex == INDEX_NONE)
		{
			return TArray<int32>();
		}

		const int32 PointIndex = BranchPoints[BranchPointIndex];
		const int32 PreviousPointIndex = BranchPoints[PreviousBranchPointIndex];

		const float BranchPointLengthFromRoot = PointLengthFromRootAttribute[PointIndex];
		const float PreviousBranchPointLengthFromRoot = PointLengthFromRootAttribute[PreviousPointIndex];

		const TArray<int32>& FoliageEntryIds = BranchFoliageIDsAttribute[BranchIndex];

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
		int32 BranchPointIndex
	)
	{
		if (!ValidateAttributeCollection(BranchChildrenAttribute, BranchParentNumberAttribute, BranchNumberAttribute, BranchPointsAttribute, PointLengthFromRootAttribute))
		{
			return TArray<int32>();
		}

		if (!BranchPointsAttribute.IsValidIndex(BranchIndex))
		{
			return TArray<int32>();
		}

		const TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];
		if (!BranchPoints.IsValidIndex(BranchPointIndex))
		{
			return TArray<int32>();
		}

		const int32 PreviousPointBranchIndex = BranchPointIndex > 0 ? BranchPointIndex - 1 : INDEX_NONE;
		if (PreviousPointBranchIndex == INDEX_NONE)
		{
			return TArray<int32>();
		}

		const int32 PointIndex = BranchPoints[BranchPointIndex];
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
		int32 BranchPointIndex
	)
	{
		if (!ValidateAttributeCollection(BranchChildrenAttribute, BranchParentNumberAttribute, BranchNumberAttribute, BranchPointsAttribute))
		{
			return TArray<int32>();
		}

		if (!BranchPointsAttribute.IsValidIndex(BranchIndex))
		{
			return TArray<int32>();
		}

		const TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];
		if (!BranchPoints.IsValidIndex(BranchPointIndex))
		{
			return TArray<int32>();
		}

		const int32 PointIndex = BranchPoints[BranchPointIndex];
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

	inline TArray<int32> GetBranchPointChildBranchIndices(
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
		int32 BranchIndex,
		int32 BranchPointIndex
	)
	{
		if (HasFusedPoints(BranchPointsAttribute, BranchParentNumberAttribute, BranchNumberAttribute))
		{
			return GetBranchPointChildBranchIndices_FusedPoints(
				BranchChildrenAttribute,
				BranchParentNumberAttribute,
				BranchNumberAttribute,
				BranchPointsAttribute,
				BranchIndex,
				BranchPointIndex
			);
		}
		else
		{
			return GetBranchPointChildBranchIndices_SplitPoints(
				BranchChildrenAttribute,
				BranchParentNumberAttribute,
				BranchNumberAttribute,
				BranchPointsAttribute,
				PointLengthFromRootAttribute,
				BranchIndex,
				BranchPointIndex
			);
		}
	}

	struct FRecursiveWalkBranchPointsParams
	{
		int32 BranchIndex;
		int32 BranchPointIndex; // The index of the point in the branch points attribute
		int32 PointIndex;	    // The global point index of this point
		int32 ParentPointIndex; // The global point index of this points parent point (INDEX_NONE for the first point on the trunk)
		const TArray<int32>& ChildBranchIndices;
		const TArray<int32>& ChildPointIndices;
	};

	template <typename StateType, bool bWalkAxillaryFirst = false>
	inline EForEachResult RecursiveWalkBranchPoints_SplitPoints(
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
		int32 BranchIndex,
		const StateType& RootPointState,
		const TFunction<EForEachResult(const FRecursiveWalkBranchPointsParams& Params, StateType& PointState)>& Body
	)
	{
		if (!ValidateAttributeCollection(BranchChildrenAttribute, BranchParentNumberAttribute, BranchNumberAttribute, BranchPointsAttribute, PointLengthFromRootAttribute))
		{
			return EForEachResult::Break;
		}

		const TFunction<EForEachResult(int32, int32, int32, const StateType&)> WalkPoints = [&](int32 BranchIndex, int32 BranchPointIndex, int32 ParentPointIndex, const StateType& ParentState) -> EForEachResult
		{
			StateType PointState = ParentState;
			
			const TArray<int32>& CurrentBranchPoints = BranchPointsAttribute[BranchIndex];
			const int32 PointIndex = CurrentBranchPoints[BranchPointIndex];

			const TArray<int32> ChildBranchIndices = GetBranchPointChildBranchIndices_SplitPoints(
				BranchChildrenAttribute,
				BranchParentNumberAttribute,
				BranchNumberAttribute,
				BranchPointsAttribute,
				PointLengthFromRootAttribute,
				BranchIndex,
				BranchPointIndex
			);

			TArray<int32> ChildPointIndices;
			ChildPointIndices.SetNum(ChildBranchIndices.Num());
			for (int32 i = 0; i < ChildBranchIndices.Num(); ++i)
			{
				const int32 ChildBranchIndex = ChildBranchIndices[i];
				ChildPointIndices[i] = BranchPointsAttribute[ChildBranchIndex].Num() > 0 ? BranchPointsAttribute[ChildBranchIndex][0] : INDEX_NONE;
			}

			if (Body({ BranchIndex, BranchPointIndex, PointIndex, ParentPointIndex, ChildBranchIndices, ChildPointIndices }, PointState) == EForEachResult::Break)
			{
				return EForEachResult::Break;
			}

			struct FChildPoint
			{
				int32 BranchIndex;
				int32 BranchPointIndex;
			};
			TArray<FChildPoint, TInlineAllocator<3>> Children;
			Children.Reserve(1 + ChildBranchIndices.Num());

			if constexpr (bWalkAxillaryFirst)
			{
				for (int32 ChildBranchIndex : ChildBranchIndices)
				{
					Children.Emplace(ChildBranchIndex, 0);
				}

				if (BranchPointIndex < CurrentBranchPoints.Num() - 1)
				{
					Children.Emplace(BranchIndex, BranchPointIndex + 1);
				}
			}
			else
			{
				if (BranchPointIndex < CurrentBranchPoints.Num() - 1)
				{
					Children.Emplace(BranchIndex, BranchPointIndex + 1);
				}

				for (int32 ChildBranchIndex : ChildBranchIndices)
				{
					Children.Emplace(ChildBranchIndex, 0);
				}
			}

			for (const auto& [ChildBranchIndex, ChildBranchPointIndex] : Children)
			{
				if (WalkPoints(ChildBranchIndex, ChildBranchPointIndex, PointIndex, PointState) == EForEachResult::Break)
				{
					return EForEachResult::Break;
				}
			}

			return EForEachResult::Continue;
		};

		return WalkPoints(BranchIndex, 0, INDEX_NONE, RootPointState);
	}

	template <typename StateType, bool bWalkAxillaryFirst = false>
	inline EForEachResult RecursiveWalkBranchPoints_FusedPoints(
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		int32 BranchIndex,
		const StateType& RootPointState,
		const TFunction<EForEachResult(const FRecursiveWalkBranchPointsParams& Params, StateType& PointState)>& Body
	)
	{
		if (!ValidateAttributeCollection(BranchChildrenAttribute, BranchParentNumberAttribute, BranchNumberAttribute, BranchPointsAttribute))
		{
			return EForEachResult::Break;
		}

		const TFunction<EForEachResult(int32, int32, int32, const StateType&)> WalkPoints = [&](int32 BranchIndex, int32 BranchPointIndex, int32 ParentPointIndex, const StateType& ParentState) -> EForEachResult
		{
			StateType PointState = ParentState;
			
			const TArray<int32>& CurrentBranchPoints = BranchPointsAttribute[BranchIndex];
			const int32 PointIndex = CurrentBranchPoints[BranchPointIndex];

			const TArray<int32> ChildBranchIndices = GetBranchPointChildBranchIndices_FusedPoints(
				BranchChildrenAttribute,
				BranchParentNumberAttribute,
				BranchNumberAttribute,
				BranchPointsAttribute,
				BranchIndex,
				BranchPointIndex
			);

			TArray<int32> ChildPointIndices;
			ChildPointIndices.SetNum(ChildBranchIndices.Num());
			for (int32 i = 0; i < ChildBranchIndices.Num(); ++i)
			{
				const int32 ChildBranchIndex = ChildBranchIndices[i];
				ChildPointIndices[i] = BranchPointsAttribute[ChildBranchIndex].Num() > 1 ? BranchPointsAttribute[ChildBranchIndex][1] : INDEX_NONE;
			}

			if (Body({ BranchIndex, BranchPointIndex, PointIndex, ParentPointIndex, ChildBranchIndices, ChildPointIndices }, PointState) == EForEachResult::Break)
			{
				return EForEachResult::Break;
			}

			struct FChildPoint
			{
				int32 BranchIndex;
				int32 BranchPointIndex;
			};
			TArray<FChildPoint, TInlineAllocator<3>> Children;
			Children.Reserve(1 + ChildBranchIndices.Num());

			if constexpr (bWalkAxillaryFirst)
			{
				for (int32 ChildBranchIndex : ChildBranchIndices)
				{
					Children.Emplace(ChildBranchIndex, 1);
				}

				if (BranchPointIndex < CurrentBranchPoints.Num() - 1)
				{
					Children.Emplace(BranchIndex, BranchPointIndex + 1);
				}
			}
			else
			{
				if (BranchPointIndex < CurrentBranchPoints.Num() - 1)
				{
					Children.Emplace(BranchIndex, BranchPointIndex + 1);
				}

				for (int32 ChildBranchIndex : ChildBranchIndices)
				{
					Children.Emplace(ChildBranchIndex, 1);
				}
			}

			for (const auto& [ChildBranchIndex, ChildBranchPointIndex] : Children)
			{
				if (WalkPoints(ChildBranchIndex, ChildBranchPointIndex, PointIndex, PointState) == EForEachResult::Break)
				{
					return EForEachResult::Break;
				}
			}

			return EForEachResult::Continue;
		};

		return WalkPoints(BranchIndex, 0, INDEX_NONE, RootPointState);
	}

	template<typename StateType, bool bWalkAxillaryFirst = false>
	inline EForEachResult RecursiveWalkBranchPoints(
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
		int32 BranchIndex,
		const StateType& RootPointState,
		const TFunction<EForEachResult(const FRecursiveWalkBranchPointsParams& Params, StateType& PointState)>& Body
	)
	{
		if (HasFusedPoints(BranchPointsAttribute, BranchParentNumberAttribute, BranchNumberAttribute))
		{
			return RecursiveWalkBranchPoints_FusedPoints<StateType, bWalkAxillaryFirst>(
				BranchChildrenAttribute,
				BranchParentNumberAttribute,
				BranchNumberAttribute,
				BranchPointsAttribute,
				BranchIndex,
				RootPointState,
				Body
			);
		}
		else
		{
			return RecursiveWalkBranchPoints_SplitPoints<StateType, bWalkAxillaryFirst>(
				BranchChildrenAttribute,
				BranchParentNumberAttribute,
				BranchNumberAttribute,
				BranchPointsAttribute,
				PointLengthFromRootAttribute,
				BranchIndex,
				RootPointState,
				Body
			);
		}
	}

	template<bool bWalkAxillaryFirst = false>
	inline EForEachResult RecursiveWalkBranchPoints(
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
		int32 BranchIndex,
		const TFunction<EForEachResult(const FRecursiveWalkBranchPointsParams& Params)>& Body
	)
	{
		if (HasFusedPoints(BranchPointsAttribute, BranchParentNumberAttribute, BranchNumberAttribute))
		{
			return RecursiveWalkBranchPoints_FusedPoints<int32, bWalkAxillaryFirst>(
				BranchChildrenAttribute,
				BranchParentNumberAttribute,
				BranchNumberAttribute,
				BranchPointsAttribute,
				BranchIndex,
				0,
				[&](const FRecursiveWalkBranchPointsParams& Params, int32&) -> EForEachResult
				{
					return Body(Params);
				}
			);
		}
		else
		{
			return RecursiveWalkBranchPoints_SplitPoints<int32, bWalkAxillaryFirst>(
				BranchChildrenAttribute,
				BranchParentNumberAttribute,
				BranchNumberAttribute,
				BranchPointsAttribute,
				PointLengthFromRootAttribute,
				BranchIndex,
				0,
				[&](const FRecursiveWalkBranchPointsParams& Params, int32&) -> EForEachResult
				{
					return Body(Params);
				}
			);
		}
	}

	template <typename StateType, bool bWalkAxillaryBranchesFirst = false>
	void RecursiveWalkPlantPoints(
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
		const StateType& RootPointState,
		const TFunction<EForEachResult(const FRecursiveWalkBranchPointsParams& Params, StateType& PointState)>& Body
	)
	{
		if (HasFusedPoints(BranchPointsAttribute, BranchParentNumberAttribute, BranchNumberAttribute))
		{
			for (const int32 TrunkIndex : GetTrunkIndices(BranchParentNumberAttribute))
			{
				auto Result = RecursiveWalkBranchPoints_FusedPoints<StateType, bWalkAxillaryBranchesFirst>(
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
		else
		{
			for (const int32 TrunkIndex : GetTrunkIndices(BranchParentNumberAttribute))
			{
				auto Result = RecursiveWalkBranchPoints_SplitPoints<StateType, bWalkAxillaryBranchesFirst>(
					BranchChildrenAttribute,
					BranchParentNumberAttribute,
					BranchNumberAttribute,
					BranchPointsAttribute,
					PointLengthFromRootAttribute,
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
	}

	template <bool bWalkAxillaryBranchesFirst = false>
	inline void RecursiveWalkPlantPoints(
		PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
		const TFunction<EForEachResult(const FRecursiveWalkBranchPointsParams& Params)>& Body
	)
	{
		RecursiveWalkPlantPoints<int32, bWalkAxillaryBranchesFirst>(
			BranchChildrenAttribute,
			BranchParentNumberAttribute,
			BranchNumberAttribute,
			BranchPointsAttribute,
			PointLengthFromRootAttribute,
			INDEX_NONE,
			[&](const FRecursiveWalkBranchPointsParams& Params, int32&)
			{
				return Body(Params);
			}
		);
	}

	inline void ForEachUniquePointOnBranches(
		PV::FBranchPointsAttributeConstView BranchPointsAttribute,
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		const TFunction<EForEachResult(int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex)>& Body
	)
	{
		if (!ValidateAttributeCollection(BranchPointsAttribute, BranchParentNumberAttribute, BranchNumberAttribute))
		{
			return;
		}

		const bool bHasFusedPoints = HasFusedPoints(BranchPointsAttribute, BranchParentNumberAttribute, BranchNumberAttribute);
		for (int32 BranchIndex = 0; BranchIndex < BranchPointsAttribute.Num(); ++BranchIndex)
		{
			const bool bSkipFirstPoint = bHasFusedPoints && !IsTrunk(BranchParentNumberAttribute, BranchIndex);

			const int32 StartBranchPointIndex = bSkipFirstPoint ? 1 : 0;
			const TArray<int32>& PointIndices = BranchPointsAttribute[BranchIndex];
			for (int32 BranchPointIndex = StartBranchPointIndex; BranchPointIndex < PointIndices.Num(); ++BranchPointIndex)
			{
				if (Body(BranchIndex, BranchPointIndex, PointIndices[BranchPointIndex]) == EForEachResult::Break)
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
		PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
		PV::FBranchNumberAttributeConstView BranchNumberAttribute,
		int32 PlantNumber,
		const TFunction<EForEachResult(int32 BranchIndex, int32 PointIndex)>& Body
	)
	{
		if (!ValidateAttributeCollection(BranchPlantNumberAttribute, BranchPointsAttribute, BranchParentNumberAttribute, BranchNumberAttribute))
		{
			return;
		}

		const bool bFusedPoints = HasFusedPoints(BranchPointsAttribute, BranchParentNumberAttribute, BranchNumberAttribute);

		const TArray<int32> BranchIndices = GetPlantBranchIndices(BranchPlantNumberAttribute, PlantNumber);
		for (int32 BranchIndex : BranchIndices)
		{
			if (bFusedPoints)
			{
				const bool bIsTrunk = IsTrunk(BranchParentNumberAttribute, BranchIndex);
				for (int32 i = bIsTrunk ? 0 : 1; i < BranchPointsAttribute[BranchIndex].Num(); ++i)
				{
					if (Body(BranchIndex, BranchPointsAttribute[BranchIndex][i]) == EForEachResult::Break)
					{
						return;
					}
				}
			}
			else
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
	}

	inline void ForEachPlantPoint(
		const FManagedArrayCollection& Collection,
		int32 PlantNumber,
		const TFunction<EForEachResult(int32 BranchIndex, int32 PointIndex)>& Body
	)
	{
		const PV::FBranchPlantNumberAttributeConstView BranchPlantNumberAttribute = FBranchPlantNumberAttribute::FindAttribute(Collection);
		const PV::FBranchPointsAttributeConstView BranchPointsAttribute = FBranchPointsAttribute::FindAttribute(Collection);
		const PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute = FBranchParentNumberAttribute::FindAttribute(Collection);
		const PV::FBranchNumberAttributeConstView BranchNumberAttribute = FBranchNumberAttribute::FindAttribute(Collection);
		ForEachPlantPoint(BranchPlantNumberAttribute, BranchPointsAttribute, BranchParentNumberAttribute, BranchNumberAttribute, PlantNumber, Body);
	}
}