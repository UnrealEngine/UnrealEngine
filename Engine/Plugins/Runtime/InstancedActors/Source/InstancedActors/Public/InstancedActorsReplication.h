// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InstancedActorsIndex.h"
#include "Iris/ReplicationState/IrisFastArraySerializer.h"
#include "Engine/NetSerialization.h"
#include "Math/Transform.h"
#include "Misc/Optional.h"
#include "Net/Serialization/FastArraySerializer.h"
#include "InstancedActorsReplication.generated.h"

#define UE_API INSTANCEDACTORS_API


struct FInstancedActorsDeltaList;
class UInstancedActorsData;

/** Instance state changes replicated to clients and persisted for cooked data */
USTRUCT() 
struct FInstancedActorsDelta : public FFastArraySerializerItem
{
	GENERATED_BODY()

	FInstancedActorsDelta(FInstancedActorsInstanceIndex InInstanceIndex)
		: InstanceIndex(InInstanceIndex)
	{}

	FInstancedActorsDelta() = default;

	/**
	 * Returns true if this delta actually contains any non-default 
	 * deltas / overrides to apply.
     */
	inline bool HasAnyDeltas() const
	{
		return IsDestroyed() 
			|| HasCurrentLifecyclePhase()
#if WITH_SERVER_CODE
			|| HasCurrentLifecyclePhaseTimeElapsed()
#endif
			;
	}

	FInstancedActorsInstanceIndex GetInstanceIndex() const { return InstanceIndex;  }

	bool IsDestroyed() const { return bDestroyed; }

	const bool HasCurrentLifecyclePhase() const { return CurrentLifecyclePhaseIndex != (uint8)INDEX_NONE; }
	uint8 GetCurrentLifecyclePhaseIndex() const { return CurrentLifecyclePhaseIndex; }

#if WITH_SERVER_CODE

	// mz@todo IA: move this section back
	const bool HasCurrentLifecyclePhaseTimeElapsed() const { return CurrentLifecyclePhaseTimeElapsed > 0.0f; }
	FFloat16 GetCurrentLifecyclePhaseTimeElapsed() const { return CurrentLifecyclePhaseTimeElapsed; }

#endif // WITH_SERVER_CODE

private:

	friend FInstancedActorsDeltaList;

	bool SetDestroyed(bool bInDestroyed) { return bDestroyed = bInDestroyed; }
	void SetCurrentLifecyclePhaseIndex(uint8 InCurrentLifecyclePhaseIndex) { CurrentLifecyclePhaseIndex = InCurrentLifecyclePhaseIndex; }
	void ResetLifecyclePhaseIndex() { CurrentLifecyclePhaseIndex = (uint8)INDEX_NONE; }

	UPROPERTY()
	FInstancedActorsInstanceIndex InstanceIndex;

	UPROPERTY()
	uint8 bDestroyed : 1 = false;

	UPROPERTY()
	uint8 CurrentLifecyclePhaseIndex = (uint8)INDEX_NONE;

#if WITH_SERVER_CODE
	void SetCurrentLifecyclePhaseTimeElapsed(FFloat16 InCurrentLifecyclePhaseTimeElapsed) { CurrentLifecyclePhaseTimeElapsed = InCurrentLifecyclePhaseTimeElapsed; }
	void ResetLifecyclePhaseTimeElapsed() { CurrentLifecyclePhaseTimeElapsed = -1.0f; }

	// Server-only (not replicated) time elapsed in current phase, saved & restored via persistence.
	// Unrequired by client code which only needs to know about discrete phase changes for visual updates.
	FFloat16 CurrentLifecyclePhaseTimeElapsed = -1.0f;
#endif // WITH_SERVER_CODE
};

USTRUCT()
struct FInstancedActorsDeltaList : public FIrisFastArraySerializer
{
	GENERATED_BODY()

	UE_API void Initialize(UInstancedActorsData& InOwnerInstancedActorData);

	const TArray<FInstancedActorsDelta>& GetInstanceDeltas() const { return InstanceDeltas; }

	// Clear the InstanceDeltas list and resets InstancedActorData 
	// @param bMarkDirty If true, marks InstanceDeltas dirty for fast array replication
	UE_API void Reset(bool bMarkDirty = true);

	// Cooked data only, marks destruction dirty and returns false if already destroyed or rejected
	// Injected callers must use UInstancedActorsData::RuntimeRemoveInstances instead
	// The plugin persists these deltas only for cooked data, this call does not request a persistence save
	// @see AInstancedActorsManager::SerializeInstancePersistenceData
	UE_API bool SetInstanceDestroyed(FInstancedActorsInstanceIndex InstanceIndex);

	UE_API void RemoveDestroyedInstanceDelta(FInstancedActorsInstanceIndex InstanceIndex);

	// Authority only, discard deltas for an instance already removed from the injected live set
	// Marks removal for replication without destroying the instance, no effect if no delta exists
	// @see UInstancedActorsData::RuntimeRemoveInstances
	UE_API void RemoveInstanceDeltas(FInstancedActorsInstanceIndex InstanceIndex);

	// Adds or modifies a FInstancedActorsDelta for InstanceIndex, specifying a new lifecycle phase to switch the instance
	// to, and marks the delta as dirty for replication and application on clients
	// Note: This does not request a persistence re-save
	// Injected authority ignores writes for records no longer in the accepted live set
	UE_API void SetCurrentLifecyclePhaseIndex(FInstancedActorsInstanceIndex InstanceIndex, uint8 InCurrentLifecyclePhaseIndex);

	UE_API void RemoveLifecyclePhaseDelta(FInstancedActorsInstanceIndex InstanceIndex);

#if WITH_SERVER_CODE
	// Adds or modifies a FInstancedActorsDelta for InstanceIndex, specifying a new elapse time for the current lifecycle phase.
	// Note: This is a server-only delta and is NOT replicated to clients. It's simply stored in the delta list alongside the lifecycle 
	//		 phase index so they can be restored together from persistence and applied on the server in OnPersistentDataRestored -> ApplyInstanceDeltas
	// Injected authority ignores writes for records no longer in the accepted live set
	UE_API void SetCurrentLifecyclePhaseTimeElapsed(FInstancedActorsInstanceIndex InstanceIndex, FFloat16 InCurrentLifecyclePhaseTimeElapsed);

	UE_API void RemoveLifecyclePhaseTimeElapsedDelta(FInstancedActorsInstanceIndex InstanceIndex);
#endif // WITH_SERVER_CODE

	const uint16 GetNumDestroyedInstanceDeltas() const { return NumDestroyedInstanceDeltas; }
	const uint16 GetNumLifecyclePhaseDeltas() const { return NumLifecyclePhaseDeltas; }
	const uint16 GetNumLifecyclePhaseTimeElapsedDeltas() const { return NumLifecyclePhaseTimeElapsedDeltas; }

	// UStruct overrides
	UE_API bool NetDeltaSerialize(FNetDeltaSerializeInfo& DeltaParams);

	// FFastArraySerializer overrides
	UE_API void PostReplicatedAdd(const TArrayView<int32>& AddedIndices, int32 FinalSize);
	UE_API void PostReplicatedChange(const TArrayView<int32>& ChangedIndices, int32 FinalSize);
	UE_API void PreReplicatedRemove(const TArrayView<int32>& RemovedIndices, int32 FinalSize);

private:

	UE_API FInstancedActorsDelta& FindOrAddInstanceDelta(FInstancedActorsInstanceIndex InstanceIndex);
	UE_API void RemoveInstanceDelta(uint16 DeltaIndex);

	// Lookup the InstanceDeltas index from a FInstancedActorsInstanceIndex. 
	// Note: This is server only data, initialized in Initialize
	TMap<FInstancedActorsInstanceIndex, uint16> InstanceIndexToDeltaIndex;

	// Cached counts for persistence serialization
	uint16 NumDestroyedInstanceDeltas = 0;
	uint16 NumLifecyclePhaseDeltas = 0;
	uint16 NumLifecyclePhaseTimeElapsedDeltas = 0;

	UPROPERTY(Transient)
	TArray<FInstancedActorsDelta> InstanceDeltas; // FastArray of Instance replication data.

	// Raw pointer to the UInstancedActorsData this FInstancedActorsDeltaList instance is a member of
	UInstancedActorsData* InstancedActorData = nullptr;
};

template<>
struct TStructOpsTypeTraits< FInstancedActorsDeltaList > : public TStructOpsTypeTraitsBase2< FInstancedActorsDeltaList >
{
	enum
	{
		WithNetDeltaSerializer = true,
	};
};

/** Initial transform sent to clients, the server retains the original transform */
USTRUCT()
struct FInstancedActorsCompactInjectedTransform
{
	GENERATED_BODY()

	FInstancedActorsCompactInjectedTransform() = default;

	explicit FInstancedActorsCompactInjectedTransform(const FTransform& Transform)
		: Location(Transform.GetLocation()), Rotation(Transform.Rotator())
	{
		if (Transform.GetScale3D() != FVector::OneVector)
		{
			Scale = Transform.GetScale3D();
		}
	}

	FTransform ToTransform() const
	{
		return FTransform(Rotation, Location, Scale.Get(FVector::OneVector));
	}

	// Manager local position, normally quantized to 1/8 cm with Iris or 1/10 cm with legacy replication
	UPROPERTY()
	FVector_NetQuantize10 Location = FVector::ZeroVector;

	// Rotation uses 16 bits per axis
	UPROPERTY()
	FRotator Rotation = FRotator::ZeroRotator;

	// Unset means unit scale, otherwise all three components are sent without quantization
	UPROPERTY()
	TOptional<FVector> Scale;
};

/** Live transforms packed in increasing bit order within a fixed range of stable instance indices */
USTRUCT()
struct FInstancedActorsInjectedTransformChunk : public FFastArraySerializerItem
{
	GENERATED_BODY()

	FInstancedActorsInjectedTransformChunk() = default;
	explicit FInstancedActorsInjectedTransformChunk(FInstancedActorsInstanceIndex InFirstInstanceIndex) : FirstInstanceIndex(InFirstInstanceIndex) {}

	UPROPERTY()
	FInstancedActorsInstanceIndex FirstInstanceIndex;

	// Bit N identifies FirstInstanceIndex + N, cleared bits carry no transform
	UPROPERTY()
	uint32 LiveMask = 0;

	UPROPERTY()
	TArray<FInstancedActorsCompactInjectedTransform> LocalTransforms;
};

/** Replicates the current injected live set without retaining empty chunks or destroyed transforms */
USTRUCT()
struct FInstancedActorsInjectedTransformList : public FIrisFastArraySerializer
{
	GENERATED_BODY()

	// Group transforms to reduce fast array item count, not total transport payload
	// A membership change dirties the chunk and may resend its surviving transforms
	static constexpr int32 MaxTransformsPerChunk = 32;
	static_assert(MaxTransformsPerChunk > 0 && MaxTransformsPerChunk <= sizeof(uint32) * 8);

	/** Append validated transforms at the caller's next lifetime index and dirty the changed chunks
	 * Caller must be authority, this method does not check network role or invoke UObject callbacks
	 */
	UE_API void Append(int32 FirstInstanceIndex, TConstArrayView<FTransform> LocalTransforms);

	// Authority only, removing entries never changes the caller's lifetime index allocation
	UE_API void Remove(TConstArrayView<FInstancedActorsInstanceIndex> InstanceIndices);
	UE_API void RemoveAll();

	/** Chunks may arrive out of order, use FirstInstanceIndex and LiveMask to locate their records */
	TConstArrayView<FInstancedActorsInjectedTransformChunk> GetChunks() const { return Chunks; }

	UE_API bool NetDeltaSerialize(FNetDeltaSerializeInfo& DeltaParams);

private:
	void RemoveSingle(FInstancedActorsInstanceIndex InstanceIndex);

	// Authority cache, only the newest logical range can receive appends
	int32 AppendChunkIndex = INDEX_NONE;

	UPROPERTY(Transient)
	TArray<FInstancedActorsInjectedTransformChunk> Chunks;
};

template<>
struct TStructOpsTypeTraits<FInstancedActorsInjectedTransformList> : public TStructOpsTypeTraitsBase2<FInstancedActorsInjectedTransformList>
{
	enum { WithNetDeltaSerializer = true };
};

#undef UE_API
