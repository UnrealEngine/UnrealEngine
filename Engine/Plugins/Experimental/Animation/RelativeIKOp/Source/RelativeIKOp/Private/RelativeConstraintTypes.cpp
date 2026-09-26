// Copyright Epic Games, Inc. All Rights Reserved.

#include "RelativeConstraintTypes.h"

#include "Containers/Array.h"
#include "Retargeter/RetargetOps/RetargetOpUtils.h"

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

void FRelativeNodeTargetContainer::DisableEdge(int32 EdgeIdx)
{
	if (ensure(ActiveEdges.IsValidIndex(EdgeIdx)))
	{
		ActiveEdges[EdgeIdx] = false;
	}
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
