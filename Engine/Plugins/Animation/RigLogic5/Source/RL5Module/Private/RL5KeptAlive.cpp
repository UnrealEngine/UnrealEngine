// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RL5KeptAlive.h"

#include "Components/SkeletalMeshComponent.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "RL5Module.h"
#include "Stats/Stats.h"

DECLARE_CYCLE_STAT(TEXT("Residency Join Evaluations Time"), STAT_RigLogic5_ResidencyJoinEvaluationsTime, STATGROUP_RigLogic5);
DECLARE_DWORD_COUNTER_STAT(TEXT("Residency Num Components Joined"), STAT_RigLogic5_ResidencyNumComponentsJoined, STATGROUP_RigLogic5);

FRL5RigLOD ToRigLOD(FRL5MeshLOD MeshLOD, const FDNA3LODLimit& LODLimit)
{
	return FRL5RigLOD{LODLimit.EvaluatedLODOf(static_cast<uint32>(FMath::Max(MeshLOD.Value, 0)))};
}

TOptional<FRL5MeshStreamingState> ToMeshStreamingState(const FStreamableRenderResourceState& State)
{
	if (!State.IsValid())
	{
		return TOptional<FRL5MeshStreamingState>();
	}
	return FRL5MeshStreamingState{FRL5MeshLOD{State.LODCountToAssetFirstLODIdx(State.NumRequestedLODs)}, FRL5MeshLOD{State.LODCountToAssetFirstLODIdx(State.NumResidentLODs)}};
}

FRL5MeshLOD LODToTellOf(FRL5MeshLOD MeshLOD, TOptional<FRL5MeshStreamingState> State)
{
	if (!State.IsSet() || State->RequestedFirstLOD.Value >= State->ResidentFirstLOD.Value)
	{
		return MeshLOD;
	}
	return FRL5MeshLOD{FMath::Min(MeshLOD.Value, State->RequestedFirstLOD.Value)};
}

bool FRL5KeptAlive::Tell(TOptional<FRL5MeshLOD> MeshLOD, USkeletalMeshComponent* Component)
{
	check(IsInGameThread());
	if (Component != nullptr)
	{
		Components.Add(Component);
	}
	if (!MeshLOD.IsSet())
	{
		return false;
	}
	const FRL5MeshLOD Told{FMath::Max(MeshLOD->Value, 0)};
	FEntry* Found = Entries.FindByPredicate([Told](const FEntry& Each) { return Each.MeshLOD.Value == Told.Value; });
	if (Found != nullptr && Found->bSinceLastFrameEnd)
	{
		return false;
	}
	if (Found != nullptr)
	{
		Found->bSinceLastFrameEnd = true;
	}
	else
	{
		Entries.Add(FEntry{Told, 0.0, true});
	}
	return true;
}

void FRL5KeptAlive::Sample(double NowSeconds, double EvictionDelay)
{
	check(IsInGameThread());
	// Inclusive, so the Advances at the frame end's NowSeconds that stamped an entry find it in use.
	const double Delay = FMath::Max(EvictionDelay, 0.0);
	Finest.Reset();
	for (int32 Index = Entries.Num(); Index-- > 0;)
	{
		const FEntry& Each = Entries[Index];
		if (!Each.bSinceLastFrameEnd && NowSeconds - Each.Seconds > Delay)
		{
			Entries.RemoveAtSwap(Index);
			continue;
		}
		if (!Finest.IsSet() || Each.MeshLOD.Value < Finest->Value)
		{
			Finest = Each.MeshLOD;
		}
	}
}

TOptional<FRL5MeshLOD> FRL5KeptAlive::GetFinest() const
{
	return Finest;
}

bool FRL5KeptAlive::IsEmpty() const
{
	return Entries.IsEmpty();
}

void FRL5KeptAlive::OnEndFrame(double NowSeconds)
{
	check(IsInGameThread());
	for (FEntry& Each : Entries)
	{
		if (Each.bSinceLastFrameEnd)
		{
			Each.Seconds = NowSeconds;
			Each.bSinceLastFrameEnd = false;
		}
	}
}

bool FRL5KeptAlive::JoinEvaluations(TFunctionRef<void(uint32 NumJoined)> OnJoined)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FRL5KeptAlive::JoinEvaluations);
	SCOPE_CYCLE_COUNTER(STAT_RigLogic5_ResidencyJoinEvaluationsTime);
	check(IsInGameThread());
	// A copy: the post-evaluation of a join is game code, which may bind a component of this residency.
	TArray<TWeakObjectPtr<USkeletalMeshComponent>, TInlineAllocator<16>> Joined;
	Joined.Reserve(Components.Num());
	for (const TWeakObjectPtr<USkeletalMeshComponent>& Each : Components)
	{
		Joined.Add(Each);
	}
	bool bHadTask = false;
	uint32 NumJoined = 0;
	for (const TWeakObjectPtr<USkeletalMeshComponent>& Each : Joined)
	{
		if (USkeletalMeshComponent* Component = Each.Get())
		{
			++NumJoined;
			// Waits for the component's task and completes it; false at once where none stands.
			bHadTask = Component->HandleExistingParallelEvaluationTask(true, true) || bHadTask;
		}
	}
	INC_DWORD_STAT_BY(STAT_RigLogic5_ResidencyNumComponentsJoined, NumJoined);
	OnJoined(NumJoined);
	return bHadTask;
}

bool FRL5KeptAlive::HasLiveComponent() const
{
	for (const TWeakObjectPtr<USkeletalMeshComponent>& Each : Components)
	{
		// A destroyed component's weak pointer answers null at once.
		if (Each.IsValid())
		{
			return true;
		}
	}
	return false;
}

void FRL5KeptAlive::PruneComponents()
{
	for (auto It = Components.CreateIterator(); It; ++It)
	{
		if (!It->IsValid())
		{
			It.RemoveCurrent();
		}
	}
}

void FRL5KeptAlive::EmptyComponents()
{
	Components.Empty();
}
