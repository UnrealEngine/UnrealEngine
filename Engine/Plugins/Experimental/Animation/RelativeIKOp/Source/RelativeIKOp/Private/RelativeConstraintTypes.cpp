// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RelativeConstraintTypes.h"

#include "Containers/Array.h"
#include "Retargeter/RetargetOps/RetargetOpUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RelativeConstraintTypes)

// --- FRelativeNodeTargetContainer Implementation ---

void FRelativeNodeTargetContainer::Reset(int32 NumNodes)
{
	Targets.Reset(NumNodes);
	ActiveEdges.Reset();
	bEnabledActiveEdges.Reset();

	TargetEffectOffsets.Reset();
	TargetEffectActiveEdgeNodeCSR.Reset();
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
	// Prepare to init CSR
	TargetEffectOffsets.Init(0, Targets.Num()+1);
	TargetEffectActiveEdgeNodeCSR.Init(INDEX_NONE, EffectPairs.Num());

	// For each target get count, and mark edges with an effect (it's on some target if it's in the pairs)
	TBitArray<TInlineAllocator<8>> EdgeNodeEffects;
	TArray<int32,TInlineAllocator<8>> TargetEffectCounts;
	
	EdgeNodeEffects.Init(false, NumEdgeNodes);
	TargetEffectCounts.Init(0, Targets.Num());
	for (const FTargetEffectPair& EffectPair : EffectPairs)
	{
		const int32 TargetIdx = EffectPair.TargetIdx;
		const int32 EdgeNodeIdx = EffectPair.EdgeNodeIdx;
		
		TargetEffectCounts[TargetIdx] += 1;
		EdgeNodeEffects[EdgeNodeIdx] = true;
		EdgeNodeEffects[EdgeNodeIdx^1] = true;
	}
	
	const int32 NumActive = EdgeNodeEffects.CountSetBits() / 2;
	ActiveEdges.Reset(NumActive);
	for (int32 EdgeIdx = 0; EdgeIdx < EdgeNodeEffects.Num() / 2; ++EdgeIdx)
	{
		if (!EdgeNodeEffects[2*EdgeIdx])
		{
			continue;
		}
		ActiveEdges.Add(EdgeIdx);
	}

	for (int32 TargetIdx = 0; TargetIdx < Targets.Num(); ++TargetIdx)
	{
		TargetEffectOffsets[TargetIdx+1] = TargetEffectOffsets[TargetIdx] + TargetEffectCounts[TargetIdx];
	}
	
	bEnabledActiveEdges.Init(true, NumActive);
	TargetEffectCounts.Init(0, Targets.Num());
	for (const FTargetEffectPair& EffectPair : EffectPairs)
	{
		const int32 TargetIdx = EffectPair.TargetIdx;
		int32 InsertIdx = TargetEffectOffsets[TargetIdx] + TargetEffectCounts[TargetIdx];
		
		const int32 ActiveEdgeNodeIdx = EdgeNodeEffects.CountSetBits(0, EffectPair.EdgeNodeIdx);
		// Effect node for target is the ActiveEdgeNodeIdx of its OWN side of the edge
		TargetEffectActiveEdgeNodeCSR[InsertIdx] = ActiveEdgeNodeIdx;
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

int32 FRelativeNodeTargetContainer::NumActiveEdges() const
{
	// NOTE: This returns the num active effect edges, and doesn't account for disabled edges to keep index stable
	return ActiveEdges.Num();
}

void FRelativeNodeTargetContainer::DisableEdge(int32 ActiveEdgeIdx)
{
	if (ensure(bEnabledActiveEdges.IsValidIndex(ActiveEdgeIdx)))
	{
		bEnabledActiveEdges[ActiveEdgeIdx] = false;
	}
}

int32 FRelativeNodeTargetContainer::GetEdgeIdx(int32 ActiveEdgeIdx) const
{
	ensure(ActiveEdges.IsValidIndex(ActiveEdgeIdx));
	return ActiveEdges[ActiveEdgeIdx];
}

int32 FRelativeNodeTargetContainer::GetOtherActiveEdgeNodeIdx(int32 ActiveEdgeNodeIdx) const
{
	// Built 
	return (ActiveEdgeNodeIdx ^ 0x01);
}

int32 FRelativeNodeTargetContainer::GetEdgeNodeIdx(int32 ActiveEdgeNodeIdx) const
{
	const int32 EdgeIdx = GetEdgeIdx(ActiveEdgeNodeIdx / 2);
	return 2 * EdgeIdx + (ActiveEdgeNodeIdx & 0x01);
}

TArrayView<const int32> FRelativeNodeTargetContainer::GetEffectActiveEdgeNodes(int32 TargetIdx) const
{
	if (!ensure(TargetEffectOffsets.IsValidIndex(TargetIdx) && TargetEffectOffsets.IsValidIndex(TargetIdx+1)))
	{
		return TArrayView{TargetEffectActiveEdgeNodeCSR.GetData(), 0};
	}

	const int32 Offset = TargetEffectOffsets[TargetIdx];
	const int32 Count = TargetEffectOffsets[TargetIdx+1] - Offset;
	const int32* StartPtr = TargetEffectActiveEdgeNodeCSR.GetData() + Offset;

	return TArrayView{StartPtr, Count};
}

FVector FOneEuroDirectVelocityFilter::Update(const FVector& InValue, const FVector& InVelocity, const double InDeltaTime, const FOneEuroFilterSettings& InSettings)
{
	auto LowPass = [](const FVector& InPrev, const FVector& InCurrent, const FVector& InAlpha) -> FVector
		{
			return FMath::Lerp(InPrev, InCurrent, InAlpha);
		};
		
	if (bIsFirstRun)
	{
		PrevValue = InValue;
		PrevVelocity = FVector::ZeroVector;
		bIsFirstRun = false;
	}

	const double ClampedDeltaTime = ClampDeltaTime(InDeltaTime);

	// TODO: Probably going to use smoothed value for velocity delta (externally, may need to think about that)
	const FVector VelCutoffFreq = FVector(ClampFreqToFramerate(InSettings.VelocityCutoffFrequency, ClampedDeltaTime));
	const FVector LowPassVelocity = LowPass(PrevVelocity, InVelocity, AlphaFromHz(ClampedDeltaTime, VelCutoffFreq));
	PrevVelocity = LowPassVelocity;

	// compute the cutoff frequency based on signal speed
	const FVector CutoffFreq = FVector(ClampFreqToFramerate(InSettings.CutoffFrequency, ClampedDeltaTime));
	const FVector Cutoff = CutoffFreq + InSettings.Responsiveness * LowPassVelocity.GetAbs();

	// filter the signal
	const FVector Result = LowPass(PrevValue, InValue, AlphaFromHz(ClampedDeltaTime, Cutoff));
	PrevValue = Result;

	return Result;
}

FVector FOneEuroDirectVelocityFilter::AlphaFromHz(const double InDeltaTime, const FVector& InFreqCutoffHz)
{
	const FVector OmegaDt = 2.0 * PI * InFreqCutoffHz * InDeltaTime;
	return OmegaDt / (FVector::OneVector + OmegaDt);
}

double FOneEuroDirectVelocityFilter::ClampDeltaTime(const double InDeltaTime)
{
	constexpr double MAX_DELTATIME = 1.0 / 15.0;
	constexpr double MIN_DELTATIME = 1.0 / 240.0;
	return FMath::Clamp(InDeltaTime, MIN_DELTATIME, MAX_DELTATIME);
}

double FOneEuroDirectVelocityFilter::ClampFreqToFramerate(const double InHz, const double InDeltaTime)
{
	// calculate the theoretical maximum frequency we can sample (Speed Limit)
	// Nyquist = SampleRate / 2 = (1 / DeltaTime) / 2
	const double NyquistFreq = 0.5 / InDeltaTime;
    
	// clamp to AT MOST the Nyquist frequency
	return (InHz > NyquistFreq) ? NyquistFreq : InHz;
}
