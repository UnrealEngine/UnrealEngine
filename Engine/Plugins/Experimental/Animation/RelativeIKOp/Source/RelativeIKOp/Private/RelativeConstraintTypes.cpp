// Copyright Epic Games, Inc. All Rights Reserved.

#include "RelativeConstraintTypes.h"

#include "Containers/Array.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RelativeConstraintTypes)

// --- FRelativeNodeTargetContainer Implementation ---

void FRelativeNodeTargetContainer::Reset(int32 NumNodes)
{
	Targets.Reset(NumNodes);
	ActiveEdges.Reset();
	
	TargetEffectOffsets.Reset();
	TargetEdgeNodeEffectIdxCSR.Reset();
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
	Targets.Add({NodeIdx, BoneName, GoalIdx});
}

void FRelativeNodeTargetContainer::AddTargetEffects(int32 NumEdgeNodes, const TArray<FTargetEffectPair>& EffectPairs)
{
	// NOTE: this is an assumption about the graph structure (always true but this is a coupling issue)
	ActiveEdges.Init(false, NumEdgeNodes/2);
	
	// Prepare to init CSR
	TargetEffectOffsets.Init(0, Targets.Num()+1);
	TargetEdgeNodeEffectIdxCSR.Init(INDEX_NONE, EffectPairs.Num());
	
	// For each target get count/add to csr list
	TArray<int32> TargetEffectCounts;
	TargetEffectCounts.Init(0, Targets.Num());
	for (const FTargetEffectPair& EffectPair : EffectPairs)
	{
		const int32 TargetIdx = EffectPair.TargetIdx;
		TargetEffectCounts[TargetIdx] += 1;
		
		// Mark edge active (it's on some target if it's in the pairs)
		const int32 EdgeIdx = EffectPair.EdgeNodeIdx / 2;
		ActiveEdges[EdgeIdx] = true;
	}
	
	for (int32 TargetIdx = 0; TargetIdx < Targets.Num(); ++TargetIdx)
	{
		TargetEffectOffsets[TargetIdx+1] = TargetEffectOffsets[TargetIdx] + TargetEffectCounts[TargetIdx];
	}
	
	TargetEffectCounts.Init(0, Targets.Num());
	for (const FTargetEffectPair& EffectPair : EffectPairs)
	{
		const int32 TargetIdx = EffectPair.TargetIdx;
		int32 InsertIdx = TargetEffectOffsets[TargetIdx] + TargetEffectCounts[TargetIdx];
		TargetEdgeNodeEffectIdxCSR[InsertIdx] = EffectPair.EdgeNodeIdx;
		TargetEffectCounts[TargetIdx] += 1;
	}
}

int32 FRelativeNodeTargetContainer::FindTargetIndex(int32 NodeIdx) const
{
	if (NodeIdx == INDEX_NONE)
	{
		return INDEX_NONE;
	}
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

bool FRelativeNodeTargetContainer::IsEdgeActive(int32 EdgeIdx) const
{
	return ActiveEdges.IsValidIndex(EdgeIdx) && ActiveEdges[EdgeIdx];
}

TArrayView<const int32> FRelativeNodeTargetContainer::GetEffectIndices(int32 TargetIdx) const
{
	if (!ensure(TargetEffectOffsets.IsValidIndex(TargetIdx) && TargetEffectOffsets.IsValidIndex(TargetIdx+1)))
	{
		return TArrayView{TargetEdgeNodeEffectIdxCSR.GetData(), 0};
	}
	
	const int32 Offset = TargetEffectOffsets[TargetIdx];
	const int32 Count = TargetEffectOffsets[TargetIdx+1] - Offset;
	const int32* StartPtr = TargetEdgeNodeEffectIdxCSR.GetData() + Offset;
	
	return TArrayView{StartPtr, Count};
}
