// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InstancedActorsReplication.h"
#include "InstancedActorsData.h"
#include "InstancedActorsManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InstancedActorsReplication)


void FInstancedActorsDeltaList::Initialize(UInstancedActorsData& InOwnerInstancedActorData)
{
	const uintptr_t ThisStart = (uintptr_t)this;
	const uintptr_t ThisEnd = ThisStart + sizeof(FInstancedActorsDeltaList);
	const uintptr_t OwnerStart = (uintptr_t)&InOwnerInstancedActorData;
	const uintptr_t OwnerEnd = OwnerStart + InOwnerInstancedActorData.GetClass()->GetStructureSize();

	if (OwnerStart <= ThisStart && ThisEnd <= OwnerEnd)
	{
		InstancedActorData = &InOwnerInstancedActorData;
	}
	else
	{
		static constexpr TCHAR MessageFormat[] = TEXT("InOwnerInstancedActorData is required to be the instance containing `this` as a member. Ignoring.");
		checkf(false, MessageFormat);
		UE_LOGF(LogInstancedActors, Error, "%ls", MessageFormat);
	}
}

FInstancedActorsDelta& FInstancedActorsDeltaList::FindOrAddInstanceDelta(FInstancedActorsInstanceIndex InstanceIndex)
{
	uint16& DeltaIndex = InstanceIndexToDeltaIndex.FindOrAdd(InstanceIndex, (uint16)INDEX_NONE);
	if (DeltaIndex == (uint16)INDEX_NONE)
	{
		const int32 NewDeltaIndex = InstanceDeltas.Emplace(InstanceIndex);
		checkf(NewDeltaIndex < std::numeric_limits<uint16>::max(), TEXT("Reach limit of supported deltas"));
		DeltaIndex = NewDeltaIndex;
	}

	check(InstanceDeltas.IsValidIndex(DeltaIndex));
	return InstanceDeltas[DeltaIndex];
}

void FInstancedActorsDeltaList::RemoveInstanceDelta(uint16 DeltaIndex)
{
	check(InstanceDeltas.IsValidIndex(DeltaIndex));
	FInstancedActorsDelta& InstanceDelta = InstanceDeltas[DeltaIndex];

	uint16* DeltaIndexPtr = InstanceIndexToDeltaIndex.Find(InstanceDelta.GetInstanceIndex());
	if (ensureMsgf(DeltaIndexPtr && *DeltaIndexPtr == DeltaIndex, TEXT("Expecting the instance to exist and match the delta index")))
	{
		InstanceIndexToDeltaIndex.Remove(InstanceDelta.GetInstanceIndex());

		InstanceDeltas.RemoveAtSwap(DeltaIndex);
		MarkArrayDirty();

		// Fix up swapped-in delta's index lookup
		if (InstanceDeltas.IsValidIndex(DeltaIndex))
		{
			FInstancedActorsDelta& SwappedInInstanceDelta = InstanceDeltas[DeltaIndex];
			uint16* SwappedInInstanceDeltaIndex = InstanceIndexToDeltaIndex.Find(SwappedInInstanceDelta.GetInstanceIndex());
			if (ensureMsgf(SwappedInInstanceDeltaIndex, TEXT("InstanceIndexToDeltaIndex and InstanceDeltas have gotten out of sync! Couldn't find delta index for swapped in instance delta %s (RemoveAtSwap'd index: %u)"), *SwappedInInstanceDelta.GetInstanceIndex().GetDebugName(), DeltaIndex))
			{
				*SwappedInInstanceDeltaIndex = DeltaIndex;
			}
		}
	}
}

bool FInstancedActorsDeltaList::NetDeltaSerialize(FNetDeltaSerializeInfo& NetDeltaParams)
{
	return FFastArraySerializer::FastArrayDeltaSerialize<FInstancedActorsDelta, FInstancedActorsDeltaList>(InstanceDeltas, NetDeltaParams, *this);
}

// @todo consider merging the data in these two call backs (also PostReplicatedChange()) see CallPostReplicatedReceiveOrNot()
void FInstancedActorsDeltaList::PostReplicatedAdd(const TArrayView<int32>& AddedIndices, int32 FinalSize)
{
	if (ensure(InstancedActorData) && AddedIndices.Num() > 0)
	{
		InstancedActorData->OnRep_InstanceDeltas(TConstArrayView<int32>(AddedIndices));
	}
}

void FInstancedActorsDeltaList::PostReplicatedChange(const TArrayView<int32>& ChangedIndices, int32 FinalSize)
{
	if (ensure(InstancedActorData) && ChangedIndices.Num() > 0)
	{
		InstancedActorData->OnRep_InstanceDeltas(TConstArrayView<int32>(ChangedIndices));
	}
}

void FInstancedActorsDeltaList::PreReplicatedRemove(const TArrayView<int32>& RemovedIndices, int32 FinalSize)
{
	if (ensure(InstancedActorData) && RemovedIndices.Num() > 0)
	{
		InstancedActorData->OnRep_PreRemoveInstanceDeltas(TConstArrayView<int32>(RemovedIndices));
	}
}

bool FInstancedActorsDeltaList::SetInstanceDestroyed(FInstancedActorsInstanceIndex InstanceIndex)
{
	if (!ensureMsgf(!InstancedActorData || !InstancedActorData->IsInjectedInstanceData(), TEXT("Use RuntimeRemoveInstances for injected instances")))
	{
		return false;
	}

	FInstancedActorsDelta& InstanceDelta = FindOrAddInstanceDelta(InstanceIndex);
	if (InstanceDelta.IsDestroyed())
	{
		return false;
	}

	InstanceDelta.SetDestroyed(true);
	++NumDestroyedInstanceDeltas;
	MarkItemDirty(InstanceDelta);
	return true;
}

void FInstancedActorsDeltaList::RemoveInstanceDeltas(FInstancedActorsInstanceIndex InstanceIndex)
{
	if (const uint16* DeltaIndex = InstanceIndexToDeltaIndex.Find(InstanceIndex))
	{
		const FInstancedActorsDelta& Delta = InstanceDeltas[*DeltaIndex];
		NumDestroyedInstanceDeltas -= Delta.IsDestroyed();
		NumLifecyclePhaseDeltas -= Delta.HasCurrentLifecyclePhase();
#if WITH_SERVER_CODE
		NumLifecyclePhaseTimeElapsedDeltas -= Delta.HasCurrentLifecyclePhaseTimeElapsed();
#endif
		RemoveInstanceDelta(*DeltaIndex);
	}
}

void FInstancedActorsDeltaList::RemoveDestroyedInstanceDelta(FInstancedActorsInstanceIndex InstanceIndex)
{
	uint16* DeltaIndexPtr = InstanceIndexToDeltaIndex.Find(InstanceIndex);
	if (DeltaIndexPtr != nullptr)
	{
		uint16 DeltaIndex = *DeltaIndexPtr;

		if (ensureMsgf(InstanceDeltas.IsValidIndex(DeltaIndex), TEXT("Expecting a valid delta index")))
		{
			FInstancedActorsDelta& InstanceDelta = InstanceDeltas[DeltaIndex];
			if (ensureMsgf(InstanceDelta.GetInstanceIndex() == InstanceIndex, TEXT("Expecting instance index to match")))
			{
				if (InstanceDelta.IsDestroyed())
				{
					InstanceDelta.SetDestroyed(false);

					if (!InstanceDelta.HasAnyDeltas())
					{
						RemoveInstanceDelta(DeltaIndex);
					}

					--NumDestroyedInstanceDeltas;
				}
			}
		}
	}
}

void FInstancedActorsDeltaList::SetCurrentLifecyclePhaseIndex(FInstancedActorsInstanceIndex InstanceIndex, uint8 InCurrentLifecyclePhaseIndex)
{
	// Late callbacks must not recreate state for an authoritatively removed injected instance
	if (InstancedActorData && InstancedActorData->IsInjectedInstanceData() && InstancedActorData->GetManagerChecked().HasAuthority() && !InstancedActorData->IsInjectedInstanceLive(InstanceIndex))
	{
		return;
	}

	FInstancedActorsDelta& InstanceDelta = FindOrAddInstanceDelta(InstanceIndex);
	if (InstanceDelta.GetCurrentLifecyclePhaseIndex() != InCurrentLifecyclePhaseIndex)
	{
		if (!InstanceDelta.HasCurrentLifecyclePhase())
		{
			++NumLifecyclePhaseDeltas;
		}
		InstanceDelta.SetCurrentLifecyclePhaseIndex(InCurrentLifecyclePhaseIndex);
		MarkItemDirty(InstanceDelta);
	}
}	

void FInstancedActorsDeltaList::RemoveLifecyclePhaseDelta(FInstancedActorsInstanceIndex InstanceIndex)
{
	uint16* DeltaIndexPtr = InstanceIndexToDeltaIndex.Find(InstanceIndex);
	if (DeltaIndexPtr != nullptr)
	{
		uint16 DeltaIndex = *DeltaIndexPtr;

		if (ensureMsgf(InstanceDeltas.IsValidIndex(DeltaIndex), TEXT("Expecting a valid delta index")))
		{
			FInstancedActorsDelta& InstanceDelta = InstanceDeltas[DeltaIndex];
			if (ensureMsgf(InstanceDelta.GetInstanceIndex() == InstanceIndex, TEXT("Expecting instance index to match")))
			{
				if (InstanceDelta.HasCurrentLifecyclePhase())
				{
					InstanceDelta.ResetLifecyclePhaseIndex();

					if (!InstanceDelta.HasAnyDeltas())
					{
						RemoveInstanceDelta(DeltaIndex);
					}
					else
					{
						MarkItemDirty(InstanceDelta);
					}

					--NumLifecyclePhaseDeltas;
				}
			}
		}
	}
}

#if WITH_SERVER_CODE
void FInstancedActorsDeltaList::SetCurrentLifecyclePhaseTimeElapsed(FInstancedActorsInstanceIndex InstanceIndex, FFloat16 InCurrentLifecyclePhaseTimeElapsed)
{
	// Late callbacks must not recreate state for an authoritatively removed injected instance
	if (InstancedActorData && InstancedActorData->IsInjectedInstanceData() && InstancedActorData->GetManagerChecked().HasAuthority() && !InstancedActorData->IsInjectedInstanceLive(InstanceIndex))
	{
		return;
	}

	FInstancedActorsDelta& InstanceDelta = FindOrAddInstanceDelta(InstanceIndex);
	if (InstanceDelta.GetCurrentLifecyclePhaseTimeElapsed() != InCurrentLifecyclePhaseTimeElapsed)
	{
		if (!InstanceDelta.HasCurrentLifecyclePhaseTimeElapsed())
		{
			++NumLifecyclePhaseTimeElapsedDeltas;
		}
		InstanceDelta.SetCurrentLifecyclePhaseTimeElapsed(InCurrentLifecyclePhaseTimeElapsed);
		// No need to MarkItemDirty(InstanceDelta) as this is not a replicated field
	}
}

void FInstancedActorsDeltaList::RemoveLifecyclePhaseTimeElapsedDelta(FInstancedActorsInstanceIndex InstanceIndex)
{
	uint16* DeltaIndexPtr = InstanceIndexToDeltaIndex.Find(InstanceIndex);
	if (DeltaIndexPtr != nullptr)
	{
		uint16 DeltaIndex = *DeltaIndexPtr;

		if (ensureMsgf(InstanceDeltas.IsValidIndex(DeltaIndex), TEXT("Expecting a valid delta index")))
		{
			FInstancedActorsDelta& InstanceDelta = InstanceDeltas[DeltaIndex];
			if (ensureMsgf(InstanceDelta.GetInstanceIndex() == InstanceIndex, TEXT("Expecting instance index to match")))
			{
				if (InstanceDelta.HasCurrentLifecyclePhaseTimeElapsed())
				{
					InstanceDelta.ResetLifecyclePhaseTimeElapsed();

					if (!InstanceDelta.HasAnyDeltas())
					{
						RemoveInstanceDelta(DeltaIndex);
					}

					--NumLifecyclePhaseTimeElapsedDeltas;
				}
			}
		}
	}
}
#endif // WITH_SERVER_CODE

void FInstancedActorsDeltaList::Reset(bool bMarkDirty)
{
	InstanceDeltas.Reset();
	InstanceIndexToDeltaIndex.Reset();

	NumDestroyedInstanceDeltas = 0;
	NumLifecyclePhaseDeltas = 0;
	NumLifecyclePhaseTimeElapsedDeltas = 0;

	if (bMarkDirty)
	{
		MarkArrayDirty();
	}
}

void FInstancedActorsInjectedTransformList::Append(int32 FirstInstanceIndex, TConstArrayView<FTransform> LocalTransforms)
{
	check(FirstInstanceIndex >= 0);
	check(LocalTransforms.Num() <= int32(FInstancedActorsInstanceIndex::INSTANCED_INDEX_MAX) + 1 - FirstInstanceIndex);

	int32 Offset = 0;
	while (Offset < LocalTransforms.Num())
	{
		const int32 Index = FirstInstanceIndex + Offset;
		const int32 ChunkFirstIndex = Index - Index % MaxTransformsPerChunk;
		if (AppendChunkIndex == INDEX_NONE || Chunks[AppendChunkIndex].FirstInstanceIndex.GetIndex() != ChunkFirstIndex)
		{
			AppendChunkIndex = Chunks.Emplace(FInstancedActorsInstanceIndex(ChunkFirstIndex));
		}
		FInstancedActorsInjectedTransformChunk& Chunk = Chunks[AppendChunkIndex];
		const int32 FirstBit = Index % MaxTransformsPerChunk;
		const int32 NumToAppend = FMath::Min(LocalTransforms.Num() - Offset, MaxTransformsPerChunk - FirstBit);
		for (int32 TransformIndex = 0; TransformIndex < NumToAppend; ++TransformIndex)
		{
			const uint32 Bit = uint32(1) << (FirstBit + TransformIndex);
			check((Chunk.LiveMask & Bit) == 0);
			Chunk.LiveMask |= Bit;
			Chunk.LocalTransforms.Emplace(LocalTransforms[Offset + TransformIndex]);
		}
		MarkItemDirty(Chunk);
		Offset += NumToAppend;
	}
}

// Keep the singleton specialization out of the batch loop
FORCENOINLINE void FInstancedActorsInjectedTransformList::RemoveSingle(FInstancedActorsInstanceIndex InstanceIndex)
{
	if (!InstanceIndex.IsValid())
	{
		return;
	}
	const int32 Index = InstanceIndex.GetIndex();
	const int32 Range = Index / MaxTransformsPerChunk;
	const int32 FirstInstanceIndex = Range * MaxTransformsPerChunk;
	int32 ChunkIndex = Range;
	// A dense slot is only a hint because earlier removals may have swapped chunks
	if (!Chunks.IsValidIndex(ChunkIndex) || Chunks[ChunkIndex].FirstInstanceIndex.GetIndex() != FirstInstanceIndex)
	{
		for (ChunkIndex = Chunks.Num() - 1; ChunkIndex >= 0; --ChunkIndex)
		{
			if (Chunks[ChunkIndex].FirstInstanceIndex.GetIndex() == FirstInstanceIndex)
			{
				break;
			}
		}
	}
	if (ChunkIndex == INDEX_NONE)
	{
		return;
	}
	FInstancedActorsInjectedTransformChunk& Chunk = Chunks[ChunkIndex];
	const uint32 Bit = uint32(1) << (Index % MaxTransformsPerChunk);
	if ((Chunk.LiveMask & Bit) == 0)
	{
		return;
	}
	const int32 TransformIndex = FMath::CountBits(Chunk.LiveMask & (Bit - 1));
	Chunk.LocalTransforms.RemoveAt(TransformIndex, 1, EAllowShrinking::No);
	Chunk.LiveMask &= ~Bit;
	if (Chunk.LiveMask == 0)
	{
		if (AppendChunkIndex == ChunkIndex)
		{
			AppendChunkIndex = INDEX_NONE;
		}
		else if (AppendChunkIndex == Chunks.Num() - 1)
		{
			AppendChunkIndex = ChunkIndex;
		}
		Chunks.RemoveAtSwap(ChunkIndex, 1, EAllowShrinking::No);
		MarkArrayDirty();
	}
	else
	{
		MarkItemDirty(Chunk);
	}
}

void FInstancedActorsInjectedTransformList::Remove(TConstArrayView<FInstancedActorsInstanceIndex> InstanceIndices)
{
	if (InstanceIndices.Num() <= 1)
	{
		if (!InstanceIndices.IsEmpty())
		{
			RemoveSingle(InstanceIndices[0]);
		}
		return;
	}

	TArray<uint32> RemovalMasks;
	for (FInstancedActorsInstanceIndex InstanceIndex : InstanceIndices)
	{
		if (InstanceIndex.IsValid())
		{
			const int32 Range = InstanceIndex.GetIndex() / MaxTransformsPerChunk;
			if (Range >= RemovalMasks.Num())
			{
				RemovalMasks.SetNumZeroed(Range + 1);
			}
			RemovalMasks[Range] |= uint32(1) << (InstanceIndex.GetIndex() % MaxTransformsPerChunk);
		}
	}
	// Scan chunks once per batch rather than searching them separately for every instance
	for (int32 ChunkIndex = Chunks.Num() - 1; ChunkIndex >= 0; --ChunkIndex)
	{
		FInstancedActorsInjectedTransformChunk& Chunk = Chunks[ChunkIndex];
		const int32 Range = Chunk.FirstInstanceIndex.GetIndex() / MaxTransformsPerChunk;
		const uint32 Removed = RemovalMasks.IsValidIndex(Range) ? Chunk.LiveMask & RemovalMasks[Range] : 0;
		if (Removed == 0)
		{
			continue;
		}
		int32 TransformIndex = Chunk.LocalTransforms.Num();
		for (int32 BitIndex = MaxTransformsPerChunk - 1; BitIndex >= 0; --BitIndex)
		{
			const uint32 Bit = uint32(1) << BitIndex;
			if (Chunk.LiveMask & Bit)
			{
				--TransformIndex;
				if (Removed & Bit)
				{
					Chunk.LocalTransforms.RemoveAt(TransformIndex, 1, EAllowShrinking::No);
				}
			}
		}
		Chunk.LiveMask &= ~Removed;
		if (Chunk.LiveMask == 0)
		{
			if (AppendChunkIndex == ChunkIndex)
			{
				AppendChunkIndex = INDEX_NONE;
			}
			else if (AppendChunkIndex == Chunks.Num() - 1)
			{
				AppendChunkIndex = ChunkIndex;
			}
			Chunks.RemoveAtSwap(ChunkIndex, 1, EAllowShrinking::No);
			MarkArrayDirty();
		}
		else
		{
			MarkItemDirty(Chunk);
		}
	}
}

void FInstancedActorsInjectedTransformList::RemoveAll()
{
	if (!Chunks.IsEmpty())
	{
		Chunks.Reset();
		AppendChunkIndex = INDEX_NONE;
		MarkArrayDirty();
	}
}

bool FInstancedActorsInjectedTransformList::NetDeltaSerialize(FNetDeltaSerializeInfo& DeltaParams)
{
	return FFastArraySerializer::FastArrayDeltaSerialize<FInstancedActorsInjectedTransformChunk, FInstancedActorsInjectedTransformList>(Chunks, DeltaParams, *this);
}
