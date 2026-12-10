// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Algo/BinarySearch.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"
#include "RHIDescriptorAllocator.h"
#include "RHIPipeline.h"

#include <atomic>
#include <type_traits>

/**
 * Bindless descriptor updates that no queue has written to its heap yet, for RHIs that skip writing them until a heap reader needs them.
 * A payload that reads the heap takes every queued write of its pipeline and writes them on the GPU in front of its work.
 * Writes nobody takes are made by the CPU once the GPU passes the payload that queued them.
 * Freed slots are released only after GPU writes of their old descriptors have executed, so an old value can't land in a reused slot.
 * Completion values are per pipeline and increase monotonically; a value has passed once it is <= the completed value.
 * TSlot must identify a slot uniquely across the heaps of a pipeline and support Slot + uint32, and operator< unless it is a pointer.
 */
template <typename TSlot, typename TDescriptor>
class TRHIDeferredDescriptorWrites
{
public:
	struct FWrite
	{
		TSlot Slot;
		TDescriptor Descriptor;
	};

	struct FDelayedFree
	{
		FRHIDescriptorAllocation Allocation;
		ERHIDescriptorTypeMask TypeMask = ERHIDescriptorTypeMask::None;
		TRHIPipelineArray<uint64> CompletionValues{ InPlace, 0 };
	};

	bool HasWork() const
	{
		return bHasWork.load(std::memory_order_acquire);
	}

	/** Submission thread, in queue order. Queues NumWrites writes, given by GetWrite(Index), for the CPU to make once CompletionValue passes. */
	template <typename TGetWrite>
	void QueueCpuWrites(ERHIPipeline Pipeline, uint64 CompletionValue, int32 NumWrites, TGetWrite&& GetWrite)
	{
		if (NumWrites > 0)
		{
			FScopeLock ScopeLock(&Lock);

			FWriteMap& Writes = FindOrAddBatch(Pipeline, CompletionValue);
			for (int32 Index = 0; Index < NumWrites; Index++)
			{
				const FWrite Write = GetWrite(Index);
				Writes.Add(Write.Slot, Write.Descriptor);
			}

			UpdateHasWork();
		}
	}

	/**
	 * Submission thread, in queue order. Moves every queued write of the pipeline into OutWrites, sorted by slot, for the GPU to write in front of a heap reader.
	 * All are taken because a CPU write of an older value landing after the GPU write would clobber it.
	 * The slots aren't released until CompletionValue passes.
	 * Returns true if the CPU wrote descriptors since the last take, which the reader must invalidate the descriptor caches for.
	 */
	bool TakeGpuWrites(ERHIPipeline Pipeline, uint64 CompletionValue, TArray<FWrite>& OutWrites)
	{
		bool bInvalidateCpuWrites = false;

		OutWrites.Reset();

		if (HasWork())
		{
			FScopeLock ScopeLock(&Lock);

			bInvalidateCpuWrites = bCpuWritesNeedInvalidate[Pipeline];
			bCpuWritesNeedInvalidate[Pipeline] = false;

			// Merging oldest first keeps the newest value per slot.
			FWriteMap Merged;
			for (FBatch& Batch : Batches[Pipeline])
			{
				Merged.Append(MoveTemp(Batch.Writes));
			}
			Batches[Pipeline].Reset();

			OutWrites.Reserve(Merged.Num());
			for (const TPair<TSlot, TDescriptor>& Pair : Merged)
			{
				OutWrites.Add({ Pair.Key, Pair.Value });
				GpuWriteCompletionValues[Pipeline].Add(Pair.Key, CompletionValue);
			}

			UpdateHasWork();
		}

		OutWrites.Sort([](const FWrite& A, const FWrite& B)
		{
			return IsSlotLess(A.Slot, B.Slot);
		});

		return bInvalidateCpuWrites;
	}

	/**
	 * Called when slots are freed. Drops their queued writes.
	 * Returns true if the free has to wait for GPU writes of their old descriptors, in which case RetireWrites returns it later.
	 * GetFirstSlot(Pipeline) returns the pipeline's slot for Allocation.StartIndex.
	 */
	template <typename TGetFirstSlot>
	bool DelayFree(FRHIDescriptorAllocation Allocation, ERHIDescriptorTypeMask TypeMask, TGetFirstSlot&& GetFirstSlot)
	{
		bool bDelayed = false;

		if (HasWork())
		{
			FScopeLock ScopeLock(&Lock);

			FDelayedFree DelayedFree{ Allocation, TypeMask };

			for (ERHIPipeline Pipeline : MakeFlagsRange(ERHIPipeline::All))
			{
				if (HasPipelineState(Pipeline))
				{
					const TSlot FirstSlot = GetFirstSlot(Pipeline);
					EraseQueuedWrites(Pipeline, FirstSlot, Allocation.Count);

					for (uint32 Index = 0; Index < Allocation.Count; Index++)
					{
						if (const uint64* CompletionValue = GpuWriteCompletionValues[Pipeline].Find(FirstSlot + Index))
						{
							DelayedFree.CompletionValues[Pipeline] = FMath::Max(DelayedFree.CompletionValues[Pipeline], *CompletionValue);
						}
					}

					bDelayed |= DelayedFree.CompletionValues[Pipeline] > CompletedValues[Pipeline];
				}
			}

			if (bDelayed)
			{
				DelayedFrees.Add(DelayedFree);
			}

			UpdateHasWork();
		}

		return bDelayed;
	}

	/**
	 * Returns true if any of Count slots has a queued write or a GPU write still in flight.
	 * Direct CPU writes are only valid for slots without either, i.e. newly allocated ones.
	 */
	template <typename TGetFirstSlot>
	bool HasPendingWrites(uint32 Count, TGetFirstSlot&& GetFirstSlot)
	{
		bool bPending = false;

		if (Count > 0 && HasWork())
		{
			FScopeLock ScopeLock(&Lock);

			for (ERHIPipeline Pipeline : MakeFlagsRange(ERHIPipeline::All))
			{
				if (HasPipelineState(Pipeline))
				{
					const TSlot FirstSlot = GetFirstSlot(Pipeline);

					for (uint32 Index = 0; Index < Count; Index++)
					{
						const TSlot Slot = FirstSlot + Index;
						const uint64* CompletionValue = GpuWriteCompletionValues[Pipeline].Find(Slot);
						bPending |= CompletionValue && *CompletionValue > CompletedValues[Pipeline];

						for (const FBatch& Batch : Batches[Pipeline])
						{
							bPending |= Batch.Writes.Contains(Slot);
						}
					}
				}
			}
		}

		return bPending;
	}

	/**
	 * Calls WriteCpu(Slot, Descriptor) for every queued write of the pipeline whose completion value has passed, and moves frees whose GPU writes have executed to OutFrees.
	 * FlushCpuWrites() is called after the writes, still under the lock: a slot freed on another thread once the lock is released must not receive a write still in flight.
	 */
	template <typename TWriteCpu, typename TFlushCpuWrites>
	void RetireWrites(ERHIPipeline Pipeline, uint64 CompletedValue, TWriteCpu&& WriteCpu, TFlushCpuWrites&& FlushCpuWrites, TArray<FDelayedFree>& OutFrees)
	{
		bool bWroteAny = false;

		if (HasWork())
		{
			FScopeLock ScopeLock(&Lock);

			TArray<FBatch>& PipelineBatches = Batches[Pipeline];

			int32 NumRetiredBatches = 0;
			while (NumRetiredBatches < PipelineBatches.Num() && PipelineBatches[NumRetiredBatches].CompletionValue <= CompletedValue)
			{
				for (const TPair<TSlot, TDescriptor>& Pair : PipelineBatches[NumRetiredBatches].Writes)
				{
					WriteCpu(Pair.Key, Pair.Value);
					bWroteAny = true;
				}
				NumRetiredBatches++;
			}
			PipelineBatches.RemoveAt(0, NumRetiredBatches, EAllowShrinking::No);

			if (bWroteAny)
			{
				FlushCpuWrites();
			}

			// Readers before the completion value have finished, but the descriptor caches may still hold what they read.
			bCpuWritesNeedInvalidate[Pipeline] |= bWroteAny;

			CompletedValues[Pipeline] = CompletedValue;

			for (typename TMap<TSlot, uint64>::TIterator It = GpuWriteCompletionValues[Pipeline].CreateIterator(); It; ++It)
			{
				if (It.Value() <= CompletedValue)
				{
					It.RemoveCurrent();
				}
			}

			for (int32 Index = DelayedFrees.Num() - 1; Index >= 0; Index--)
			{
				bool bWritesComplete = true;
				for (ERHIPipeline OtherPipeline : MakeFlagsRange(ERHIPipeline::All))
				{
					bWritesComplete &= DelayedFrees[Index].CompletionValues[OtherPipeline] <= CompletedValues[OtherPipeline];
				}

				if (bWritesComplete)
				{
					OutFrees.Add(DelayedFrees[Index]);
					DelayedFrees.RemoveAtSwap(Index, EAllowShrinking::No);
				}
			}

			UpdateHasWork();
		}
	}

private:
	using FWriteMap = TMap<TSlot, TDescriptor>;

	// Pointer slots can address separate heap allocations, which operator< doesn't order.
	static bool IsSlotLess(TSlot A, TSlot B)
	{
		if constexpr (std::is_pointer_v<TSlot>)
		{
			return reinterpret_cast<UPTRINT>(A) < reinterpret_cast<UPTRINT>(B);
		}
		else
		{
			return A < B;
		}
	}

	struct FBatch
	{
		uint64 CompletionValue = 0;
		FWriteMap Writes;
	};

	// Requires Lock. Batches stay sorted by completion value.
	FWriteMap& FindOrAddBatch(ERHIPipeline Pipeline, uint64 CompletionValue)
	{
		TArray<FBatch>& PipelineBatches = Batches[Pipeline];

		const int32 BatchIndex = Algo::LowerBoundBy(PipelineBatches, CompletionValue, &FBatch::CompletionValue);
		if (BatchIndex == PipelineBatches.Num() || PipelineBatches[BatchIndex].CompletionValue != CompletionValue)
		{
			PipelineBatches.Insert({ CompletionValue }, BatchIndex);
		}

		return PipelineBatches[BatchIndex].Writes;
	}

	// Requires Lock.
	void EraseQueuedWrites(ERHIPipeline Pipeline, TSlot FirstSlot, uint32 Count)
	{
		for (FBatch& Batch : Batches[Pipeline])
		{
			if (Count > (uint32)Batch.Writes.Num())
			{
				const TSlot EndSlot = FirstSlot + Count;
				for (typename FWriteMap::TIterator It = Batch.Writes.CreateIterator(); It; ++It)
				{
					if (!IsSlotLess(It.Key(), FirstSlot) && IsSlotLess(It.Key(), EndSlot))
					{
						It.RemoveCurrent();
					}
				}
			}
			else
			{
				for (uint32 Index = 0; Index < Count; Index++)
				{
					Batch.Writes.Remove(FirstSlot + Index);
				}
			}
		}
	}

	// Requires Lock. Also keeps GetFirstSlot from being called for pipelines the RHI never set up.
	bool HasPipelineState(ERHIPipeline Pipeline) const
	{
		return Batches[Pipeline].Num() > 0 || GpuWriteCompletionValues[Pipeline].Num() > 0;
	}

	// Requires Lock. Call after changing the containers it checks.
	void UpdateHasWork()
	{
		bool bWork = DelayedFrees.Num() > 0;
		for (ERHIPipeline Pipeline : MakeFlagsRange(ERHIPipeline::All))
		{
			bWork |= HasPipelineState(Pipeline) || bCpuWritesNeedInvalidate[Pipeline];
		}
		bHasWork.store(bWork, std::memory_order_release);
	}

	// Writes are queued and retired on the submission thread, but frees and direct CPU writes come from any thread.
	FCriticalSection Lock;
	// Sorted by completion value, oldest first.
	TRHIPipelineArray<TArray<FBatch>> Batches;
	// Completion value of the payload that last wrote each slot on the GPU. Pruned once it passes.
	TRHIPipelineArray<TMap<TSlot, uint64>> GpuWriteCompletionValues;
	TRHIPipelineArray<uint64> CompletedValues{ InPlace, 0 };
	// Set by RetireWrites when the CPU wrote descriptors, returned and cleared by TakeGpuWrites.
	TRHIPipelineArray<bool> bCpuWritesNeedInvalidate{ InPlace, false };
	TArray<FDelayedFree> DelayedFrees;
	// Lets frees and direct CPU writes skip Lock while nothing is queued.
	std::atomic<bool> bHasWork{ false };
};
