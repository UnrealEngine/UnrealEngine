// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanMassAnimSequenceTrackProvider.h"
#include "MetaHumanMassSharedAnimTrackPool.h"

/**
 * Shared animation track provider — reduces GPU animation evaluations by pooling
 * tracks across entities instead of allocating one track per entity.
 *
 * Uses a two-tier system:
 *   - Steady-state tracks: N persistent, phase-offset tracks per sequence (shared by all entities)
 *   - Blend tracks: Temporary per-entity tracks for sequence transitions
 *
 * @see FSharedAnimTrackPool for the underlying pool implementation.
 */
class FSharedAnimTrackProvider : public IAnimSequenceTrackProvider
{
public:
	FSharedAnimTrackProvider() = default;

	explicit FSharedAnimTrackProvider(int32 InSteadyStateTracksPerSequence, int32 InMaxBlendTracks)
		: SteadyStateTracksPerSequence(InSteadyStateTracksPerSequence)
		, MaxBlendTracks(InMaxBlendTracks)
	{
	}

	//~ IAnimSequenceTrackProvider interface
	virtual int32 ResolveAnimTrack(
		UAnimSequenceTransformProviderDataInstance* ASTPDI,
		const FMassEntityHandle& EntityHandle,
		const FAnimSequenceTrackAutoPlayData& AnimData,
		double WorldTime) override;

	virtual void OnEntityRemoved(
		UAnimSequenceTransformProviderDataInstance* ASTPDI,
		const FMassEntityHandle& EntityHandle) override;

	virtual void PostProcessEntities(
		UAnimSequenceTransformProviderDataInstance* ASTPDI,
		double WorldTime,
		TFunctionRef<void(const FMassEntityHandle& EntityHandle, int32 NewTrackIndex)> OnTrackChanged) override;

	virtual FMassSkinnedMeshResolvedAnimState GetResolvedAnimState(
		UAnimSequenceTransformProviderDataInstance* ASTPDI,
		int32 TrackIndex) const override;
	//~ End IAnimSequenceTrackProvider interface

	/** Set scalability configuration. Must be called before the first ResolveAnimTrack call. */
	void SetConfig(int32 InSteadyStateTracksPerSequence, int32 InMaxBlendTracks);

	/** Access the underlying pool for stats/debugging. */
	const FSharedAnimTrackPool& GetPool() const { return Pool; }

private:
	/** Ensure the pool is initialized for the given ASTPDI. */
	void EnsureInitialized(UAnimSequenceTransformProviderDataInstance* ASTPDI, double WorldTime);

	FSharedAnimTrackPool Pool;
	int32 SteadyStateTracksPerSequence = FSharedAnimTrackPool::DefaultSteadyStateTracksPerSequence;
	int32 MaxBlendTracks = FSharedAnimTrackPool::DefaultMaxBlendTracks;
};
