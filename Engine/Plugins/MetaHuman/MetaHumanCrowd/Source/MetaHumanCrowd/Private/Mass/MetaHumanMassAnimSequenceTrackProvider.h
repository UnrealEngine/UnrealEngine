// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassSkinnedMeshRepresentationTypes.h"
#include "Animation/AnimSequenceTransformProviderData.h"

class UAnimSequenceTransformProviderDataInstance;
struct FAnimSequenceTrackAutoPlayData;

/**
 * Interface for pluggable animation track allocation strategies.
 *
 * The default engine behavior allocates one ASTPD track per entity
 * (AllocateAutoPlayTrack / UpdateAutoPlayTrack). Implementations of
 * this interface can replace that with alternative strategies such as
 * shared track pooling.
 *
 * NOTE: The engine's UMassVisualizationComponent::EndVisualChanges() currently
 * does not support pluggable track providers. This interface defines the
 * contract for when hooks are negotiated with the engine team.
 *
 * Integration points (when hooked into EndVisualChanges):
 *   1. ResolveAnimTrack()    — per-entity, replaces Allocate/UpdateAutoPlayTrack
 *   2. OnEntityRemoved()     — per-entity removal, replaces DeallocateTrack
 *   3. PostProcessEntities() — once per frame after all entities processed
 *   4. GetResolvedAnimState()— per-entity, reads back animation state for UAF
 */
struct IAnimSequenceTrackProvider
{
	virtual ~IAnimSequenceTrackProvider() = default;

	/**
	 * Called per-entity to resolve which animation track index to use.
	 * Replaces the default AllocateAutoPlayTrack / UpdateAutoPlayTrack path.
	 *
	 * @param ASTPDI           The transform provider data instance for this ISKM
	 * @param EntityHandle     The Mass entity being updated
	 * @param AnimData         The desired animation state (sequence index, blend time, etc.)
	 * @param WorldTime        Current world time in seconds
	 * @return                 The track index to assign to this entity's ISKM instance
	 */
	virtual int32 ResolveAnimTrack(
		UAnimSequenceTransformProviderDataInstance* ASTPDI,
		const FMassEntityHandle& EntityHandle,
		const FAnimSequenceTrackAutoPlayData& AnimData,
		double WorldTime) = 0;

	/**
	 * Called per-entity when it is removed from the visualization system.
	 * Replaces the default ASTPDI->DeallocateTrack path.
	 *
	 * @param ASTPDI           The transform provider data instance for this ISKM
	 * @param EntityHandle     The entity being removed
	 */
	virtual void OnEntityRemoved(
		UAnimSequenceTransformProviderDataInstance* ASTPDI,
		const FMassEntityHandle& EntityHandle) = 0;

	/**
	 * Called once per frame after all entities have been processed in EndVisualChanges.
	 * Used for deferred operations such as completing blend transitions.
	 *
	 * @param ASTPDI           The transform provider data instance
	 * @param WorldTime        Current world time in seconds
	 * @param OnTrackChanged   Callback to notify when an entity's track index changes
	 *                         (e.g. blend completed, entity switches to steady-state track)
	 */
	virtual void PostProcessEntities(
		UAnimSequenceTransformProviderDataInstance* ASTPDI,
		double WorldTime,
		TFunctionRef<void(const FMassEntityHandle& EntityHandle, int32 NewTrackIndex)> OnTrackChanged) = 0;

	/**
	 * Returns the resolved animation state for a given entity after track assignment.
	 *
	 * @param ASTPDI           The transform provider data instance
	 * @param TrackIndex       The track index assigned to this entity
	 * @return                 The resolved animation state (sequence, position, play rate)
	 */
	virtual FMassSkinnedMeshResolvedAnimState GetResolvedAnimState(
		UAnimSequenceTransformProviderDataInstance* ASTPDI,
		int32 TrackIndex) const = 0;
};
