// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Facades/PVPlantFacade.h"
#include "Facades/PVBranchFacade.h"
#include "Facades/PVPointFacade.h"

namespace PV::Facades
{
	class FFoliageFacade;
}

namespace PV::FacadeHelper
{
	enum class EForEachResult
	{
		Break    = 0,
		Continue = 1
	};

	template <typename StateType>
	void WalkBranches(
		const PV::Facades::FPlantFacade& PlantFacade, 
		const PV::Facades::FBranchFacade& BranchFacade, 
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

			const TArray<int32>& BranchChildren = BranchFacade.GetChildren(BranchIndex);
			for (int32 BranchChild : BranchChildren)
			{
				const int32 ChildBranchIndex = BranchFacade.GetBranchNumbers().Find(BranchChild);
				check(ChildBranchIndex != INDEX_NONE);

				if (WalkBranches_Recursive(ChildBranchIndex, BranchState) == EForEachResult::Break)
				{
					return EForEachResult::Break;
				}
			}

			return EForEachResult::Continue;
		};

		for (const int32 TrunkIndex : PlantFacade.GetTrunkIndices())
		{
			if (WalkBranches_Recursive(TrunkIndex, RootBranchState) == EForEachResult::Break)
			{
				return;
			}
		}
	}

	inline void WalkBranches(
		const PV::Facades::FPlantFacade& PlantFacade, 
		const PV::Facades::FBranchFacade& BranchFacade, 
		const TFunction<EForEachResult(int32 BranchIndex, int32 Depth)>& Body
	)
	{
		int32 Depth = 0;
		WalkBranches<int32>(PlantFacade, BranchFacade, Depth, [&Body](int32 BranchIndex, int32& Depth) -> EForEachResult
		{
			if (Body(BranchIndex, Depth) == EForEachResult::Break)
			{
				return EForEachResult::Break;
			}
			Depth += 1;
			return EForEachResult::Continue;
		});
	}

	inline void WalkBranches(
		const PV::Facades::FPlantFacade& PlantFacade, 
		const PV::Facades::FBranchFacade& BranchFacade, 
		const TFunction<EForEachResult(int32 BranchIndex)>& Body
	)
	{
		WalkBranches<int32>(PlantFacade, BranchFacade, INDEX_NONE, [&](int32 BranchIndex, int32&) -> EForEachResult
		{
			if (Body(BranchIndex) == EForEachResult::Break)
			{
				return EForEachResult::Break;
			}
			return EForEachResult::Continue;
		});
	}

	PROCEDURALVEGETATION_API extern TArray<int32> GetBranchPointFoliageEntryIds(
		const PV::Facades::FFoliageFacade& FoliageFacade,
		const PV::Facades::FBranchFacade& BranchFacade,
		const PV::Facades::FPointFacade& PointFacade,
		int32 BranchIndex,
		int32 PointIndex);
	
	enum EWalkBranchMode
	{
		FusedPoints,
		SplitPoints
	};

	template<EWalkBranchMode WalkBranchMode = EWalkBranchMode::SplitPoints>
	TArray<int32> GetBranchPointChildPoints(const PV::Facades::FBranchFacade& BranchFacade, const PV::Facades::FPointFacade& PointFacade, int32 BranchIndex, int32 PointIndex);

	template<>
	PROCEDURALVEGETATION_API TArray<int32> GetBranchPointChildPoints<EWalkBranchMode::FusedPoints>(
		const PV::Facades::FBranchFacade& BranchFacade, 
		const PV::Facades::FPointFacade& PointFacade, 
		int32 BranchIndex,
		int32 PointIndex
	);

	template<>
	PROCEDURALVEGETATION_API TArray<int32> GetBranchPointChildPoints<EWalkBranchMode::SplitPoints>(
		const PV::Facades::FBranchFacade& BranchFacade, 
		const PV::Facades::FPointFacade& PointFacade, 
		int32 BranchIndex, 
		int32 PointIndex
	);

	template <typename StateType, EWalkBranchMode WalkBranchMode = EWalkBranchMode::SplitPoints>
	EForEachResult WalkBranchPoints(
		const PV::Facades::FBranchFacade& BranchFacade,
		const PV::Facades::FPointFacade& PointFacade,
		int32 BranchIndex,
		const StateType& RootPointState,
		const TFunction<EForEachResult(int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildPointIndices, StateType& PointState)>& Body
	)
	{
		const TFunction<EForEachResult(int32, bool, const StateType&)> WalkPoints = [&](int32 BranchIndex, bool bSkipFirstBranchPoint, const StateType& ParentState) -> EForEachResult
		{
			StateType PointState = ParentState;
			const TArray<int32>& CurrentBranchPoints = BranchFacade.GetPoints(BranchIndex);

			const int32 StartIndex = bSkipFirstBranchPoint ? 1 : 0;
			for (int32 Index = StartIndex; Index < CurrentBranchPoints.Num(); ++Index)
			{
				const int32 PointIndex = CurrentBranchPoints[Index];
				const TArray<int32> BranchPointChildren = GetBranchPointChildPoints<WalkBranchMode>(BranchFacade, PointFacade, BranchIndex, PointIndex);

				if (Body(BranchIndex, Index, PointIndex, BranchPointChildren, PointState) == EForEachResult::Break)
				{
					return EForEachResult::Break;
				}

				for (const int32 ChildPointIndex : BranchPointChildren)
				{
					if (WalkPoints(ChildPointIndex, WalkBranchMode == EWalkBranchMode::FusedPoints, PointState) == EForEachResult::Break)
					{
						return EForEachResult::Break;
					}
				}
			}

			return EForEachResult::Continue;
		};

		return WalkPoints(BranchIndex, false, RootPointState);
	}

	template <EWalkBranchMode WalkBranchMode = EWalkBranchMode::SplitPoints>
	EForEachResult WalkBranchPoints(
		const PV::Facades::FBranchFacade& BranchFacade,
		const PV::Facades::FPointFacade& PointFacade,
		int32 BranchIndex,
		const TFunction<EForEachResult(int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildPointIndices)>& Body
	)
	{
		return WalkBranchPoints<int32, WalkBranchMode>(
			BranchFacade,
			PointFacade,
			BranchIndex,
			0,
			[&](int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildPointIndices, int32&) -> EForEachResult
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
		const TFunction<EForEachResult(int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildPointIndices, StateType& PointState)>& Body
	)
	{
		for (const int32 TrunkIndex : PlantFacade.GetTrunkIndices())
		{
			if (WalkBranchPoints<StateType, WalkBranchMode>(BranchFacade, PointFacade, TrunkIndex, RootPointState, Body) == EForEachResult::Break)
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
		const TFunction<EForEachResult(int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildPointIndices)>& Body
	)
	{
		WalkPlantPoints<int32, WalkBranchMode>(PlantFacade, BranchFacade, PointFacade, INDEX_NONE, [&](int32 BranchIndex, int32 BranchPointIndex, int32 PointIndex, const TArray<int32>& ChildPointIndices, int32&)
		{
			return Body(BranchIndex, BranchPointIndex, PointIndex, ChildPointIndices);
		});
	}

	inline void ForEachPlant(
		const PV::Facades::FPlantFacade& PlantFacade,
		const TFunction<EForEachResult(int32 PlantNumber)>& Body
	)
	{
		for (int32 PlantNumber : PlantFacade.GetPlantNumbers())
		{
			if (Body(PlantNumber) == EForEachResult::Break)
			{
				return;
			}
		}
	}

	inline void ForEachPlantPoint(
		int32 PlantNumber,
		const PV::Facades::FPlantFacade& PlantFacade,
		const PV::Facades::FBranchFacade& BranchFacade,
		const TFunction<EForEachResult(int32 BranchIndex, int32 PointIndex)>& Body
	)
	{
		const TArray<int32> BranchIndices = PlantFacade.GetBranchIndices(PlantNumber);
		for (int32 BranchIndex : BranchIndices)
		{
			for (int32 PointIndex : BranchFacade.GetPoints(BranchIndex))
			{
				if (Body(BranchIndex, PointIndex) == EForEachResult::Break)
				{
					return;
				}
			}
		}
	}

	inline void ForEachPoint(
		const PV::Facades::FPlantFacade& PlantFacade,
		const PV::Facades::FBranchFacade& BranchFacade,
		const TFunction<EForEachResult(int32 PlantNumber, int32 BranchIndex, int32 PointIndex)>& Body
	)
	{
		ForEachPlant(PlantFacade, [&](int32 PlantNumber)->EForEachResult
		{
			const TArray<int32> BranchIndices = PlantFacade.GetBranchIndices(PlantNumber);
			for (int32 BranchIndex : BranchIndices)
			{
				for (int32 PointIndex : BranchFacade.GetPoints(BranchIndex))
				{
					if (Body(PlantNumber, BranchIndex, PointIndex) == EForEachResult::Break)
					{
						return EForEachResult::Break;
					}
				}
			}

			return EForEachResult::Continue;
		});
	}
}
