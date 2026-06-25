// Copyright Epic Games, Inc. All Rights Reserved.

#include "RelativeConstraintTypes.h"

#include "Containers/Array.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RelativeConstraintTypes)

// --- FRelativeNodeTargetContainer Implementation ---

void FRelativeNodeTargetContainer::Reset(int NumNodes)
{
	Targets.Reset(NumNodes);
	TargetEdgeNodeEffectIndices.Reset(NumNodes);
}

int32 FRelativeNodeTargetContainer::NumTargets() const
{
	return Targets.Num();
}

void FRelativeNodeTargetContainer::AddTarget(int32 NodeIdx, FName BoneName, int32 GoalIdx)
{
	// Can enforce or check sorted to do binsearch (test w/ profiling)
	// bool bValidNodeOrder = TargetNodeIndices.IsEmpty() || NodeIdx > TargetNodeIndices.Last(); 
	// ensure(NodeIdx >= 0 && bValidNodeOrder);
	TargetEdgeNodeEffectIndices.Add({});
	Targets.Add({NodeIdx, BoneName, GoalIdx});
}

void FRelativeNodeTargetContainer::AddTargetEffectEdgeNode(int32 TargetIdx, int32 EdgeNodeIdx)
{
	// TODO: Dedup checks?
	ensure(TargetEdgeNodeEffectIndices.IsValidIndex(TargetIdx));
	TargetEdgeNodeEffectIndices[TargetIdx].Add(EdgeNodeIdx);
}

int32 FRelativeNodeTargetContainer::FindTargetIndex(int32 NodeIdx) const
{
	// TODO: Use sorted or to pull out w/ binsearch/heapsearch (profile)
	return Targets.IndexOfByPredicate([NodeIdx](const FConstraintTargetData& Elem){return Elem.NodeIdx == NodeIdx;});
}

int32 FRelativeNodeTargetContainer::FindTargetByBone(FName BoneName) const
{
	return Targets.IndexOfByPredicate([BoneName](const FConstraintTargetData& Elem){return Elem.BoneName == BoneName;});
}

int32 FRelativeNodeTargetContainer::GetNodeIndex(int32 TargetIdx) const
{
	ensure(Targets.IsValidIndex(TargetIdx));
	return Targets[TargetIdx].NodeIdx;
}

FName FRelativeNodeTargetContainer::GetBoneName(int32 TargetIdx) const
{
	ensure(Targets.IsValidIndex(TargetIdx));
	return Targets[TargetIdx].BoneName;
}

int32 FRelativeNodeTargetContainer::GetGoalIndex(int32 TargetIdx) const
{
	ensure(Targets.IsValidIndex(TargetIdx));
	return Targets[TargetIdx].GoalIdx;
}

TArrayView<const int32> FRelativeNodeTargetContainer::GetEffectIndices(int32 TargetIdx) const
{
	ensure(TargetEdgeNodeEffectIndices.IsValidIndex(TargetIdx));
	int32 Count = TargetEdgeNodeEffectIndices[TargetIdx].Num();
	const int32* StartPtr = TargetEdgeNodeEffectIndices[TargetIdx].GetData();
	return TArrayView{StartPtr, Count};
}
