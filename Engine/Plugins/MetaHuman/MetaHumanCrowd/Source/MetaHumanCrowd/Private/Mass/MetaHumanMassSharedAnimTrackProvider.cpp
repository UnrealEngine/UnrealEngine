// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanMassSharedAnimTrackProvider.h"

#include "Animation/AnimSequenceTransformProviderData.h"

void FSharedAnimTrackProvider::SetConfig(int32 InSteadyStateTracksPerSequence, int32 InMaxBlendTracks)
{
	SteadyStateTracksPerSequence = InSteadyStateTracksPerSequence;
	MaxBlendTracks = InMaxBlendTracks;
}

void FSharedAnimTrackProvider::EnsureInitialized(UAnimSequenceTransformProviderDataInstance* ASTPDI, double WorldTime)
{
	if (!Pool.bInitialized)
	{
		Pool.SteadyStateTracksPerSequence = SteadyStateTracksPerSequence;
		Pool.MaxBlendTracks = MaxBlendTracks;
	}
	Pool.Initialize(ASTPDI, WorldTime);
}

int32 FSharedAnimTrackProvider::ResolveAnimTrack(
	UAnimSequenceTransformProviderDataInstance* ASTPDI,
	const FMassEntityHandle& EntityHandle,
	const FAnimSequenceTrackAutoPlayData& AnimData,
	double WorldTime)
{
	if (!ASTPDI)
	{
		return INDEX_NONE;
	}

	EnsureInitialized(ASTPDI, WorldTime);
	return Pool.UpdateEntityTrack(ASTPDI, EntityHandle, AnimData, WorldTime);
}

void FSharedAnimTrackProvider::OnEntityRemoved(
	UAnimSequenceTransformProviderDataInstance* ASTPDI,
	const FMassEntityHandle& EntityHandle)
{
	if (!ASTPDI)
	{
		return;
	}

	Pool.RemoveEntity(ASTPDI, EntityHandle);
}

void FSharedAnimTrackProvider::PostProcessEntities(
	UAnimSequenceTransformProviderDataInstance* ASTPDI,
	double WorldTime,
	TFunctionRef<void(const FMassEntityHandle& EntityHandle, int32 NewTrackIndex)> OnTrackChanged)
{
	if (!Pool.bInitialized || !ASTPDI)
	{
		return;
	}

	Pool.ProcessCompletedBlends(ASTPDI, WorldTime, OnTrackChanged);
}

FMassSkinnedMeshResolvedAnimState FSharedAnimTrackProvider::GetResolvedAnimState(
	UAnimSequenceTransformProviderDataInstance* ASTPDI,
	int32 TrackIndex) const
{
	FMassSkinnedMeshResolvedAnimState State;
	if (ASTPDI && TrackIndex != INDEX_NONE)
	{
		const int32 LayerIndex = 0;
		const TArray<FAnimSequenceTransformProviderSequence>& Sequences = ASTPDI->GetSequences();
		State.SequenceIndex = ASTPDI->GetSequenceIndex(TrackIndex, LayerIndex);
		State.Position = ASTPDI->GetPosition(TrackIndex, LayerIndex).TargetPosition;
		State.PlayRate = ASTPDI->GetPlayRate(TrackIndex, LayerIndex);
		State.AnimSequence = Sequences.IsValidIndex(State.SequenceIndex)
			? Sequences[State.SequenceIndex].Sequence.Get()
			: nullptr;
	}
	return State;
}
