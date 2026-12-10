// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SceneData.h"
#include "Async/ParallelFor.h"
#include "CoreGlobals.h"

namespace SceneData
{
	namespace Detail
	{
		template<typename FilteredIdViewType>
		inline TArray<int32, SceneRenderingAllocator> GatherChunkIndices(const FilteredIdViewType& IdView)
		{
			TArray<int32, SceneRenderingAllocator> ChunkIndices;
			ChunkIndices.Reserve(IdView.IterChunkMask.CountSetBits());
			for (TChunkBitMask<SceneRenderingAllocator>::FSetBitIterator ChunkIt(IdView.IterChunkMask); ChunkIt; ++ChunkIt)
			{
				ChunkIndices.Add(ChunkIt.GetIndex());
			}
			return ChunkIndices;
		}
	}
/**
 * Parallel iteration over a filtered id view.
 *
 * Work is distributed in whole id-allocator chunks (FIdAllocator::ChunkSize ids): the candidate chunks (the
 * set bits of the view's chunk summary) are gathered serially up front, so the parallel index space is compact -
 * batches stay balanced and no tasks are launched for chunks the filter already ruled out. Workers still skip
 * chunks whose sampled word comes up empty (the summary can have false positives). A body that is costly per id
 * wants MinChunksPerBatch 1, a cheap one wants more; values below 1 are clamped to 1.
 *
 * All workers share the launching thread's access declaration, so the rights they enter are marked parallel
 * (IsParallelAccess). A body may write elements (and thereby mark dirty) through a write view created with
 * EWriteViewFlags::ParallelAccess - chunk exclusivity makes the element and dirty-bit writes safe, and the
 * mask summary is rebuilt serially when the view closes. Anything else shared by the declaration as a
 * whole - chunk allocation, valid/copy-on-write masks - remains off-limits from a body.
 *
 * The bodies sample the view's filter terms while running, so the underlying masks must not change during the
 * loop - the same requirement serial view iteration already has.
 */
namespace ParallelFor
{
	/** Body(int32 ChunkIndex, uint64 ChunkMask) runs once per chunk with at least one passing id. */
	template <typename FilteredIdViewType, typename FunctionType>
	inline void ForEachChunk(const TCHAR* DebugName, const FilteredIdViewType& IdView, int32 MinChunksPerBatch, EParallelForFlags Flags, FunctionType&& Body)
	{
		if (IdView.bIsEmptySet)
		{
			return;
		}

		TArray<int32, SceneRenderingAllocator> ChunkIndices = Detail::GatherChunkIndices(IdView);

		ParallelForTemplate(DebugName, ChunkIndices.Num(), FMath::Max(1, MinChunksPerBatch),
			[&IdView, &ChunkIndices, &Body, AccessHandle = CaptureParallelTaskAccess()](int32 Index)
			{
				// IterChunkMask only proves each filter term is non-empty somewhere in the chunk;
				// false-positive chunks fall out here.
				const int32 ChunkIndex = ChunkIndices[Index];
				const uint64 ChunkMask = IdView.GetChunkWord(ChunkIndex);
				if (ChunkMask == 0ULL)
				{
					return;
				}
				FTaskTagScope TaskTagScope(ETaskTag::EParallelRenderingThread);
				FTaskAccessScope AccessScope(AccessHandle);
				Body(ChunkIndex, ChunkMask);
			},
			Flags);
	}

	template <typename FilteredIdViewType, typename FunctionType>
	inline void ForEachChunk(const TCHAR* DebugName, const FilteredIdViewType& IdView, FunctionType&& Body)
	{
		ForEachChunk(DebugName, IdView, 1, EParallelForFlags::None, Forward<FunctionType>(Body));
	}

	/** ForEachChunk with the bit loop written out: Body(FIdType) runs once per id, ids of a chunk stay on one worker. */
	template <typename FilteredIdViewType, typename FunctionType>
	inline void ForEachId(const TCHAR* DebugName, const FilteredIdViewType& IdView, int32 MinChunksPerBatch, EParallelForFlags Flags, FunctionType&& Body)
	{
		ForEachChunk(DebugName, IdView, MinChunksPerBatch, Flags, [&Body](int32 ChunkIndex, uint64 ChunkMask)
		{
			ForEachIdInChunk<typename FilteredIdViewType::FIdType>(ChunkIndex, ChunkMask, Body);
		});
	}

	template <typename FilteredIdViewType, typename FunctionType>
	inline void ForEachId(const TCHAR* DebugName, const FilteredIdViewType& IdView, FunctionType&& Body)
	{
		ForEachId(DebugName, IdView, 1, EParallelForFlags::None, Forward<FunctionType>(Body));
	}

	/**
	 * As ForEachChunk, with a task-local context per worker (see ParallelForWithTaskContext):
	 * Body(ContextType&, int32 ChunkIndex, uint64 ChunkMask). ContextConstructor(ContextIndex, NumContexts)
	 * builds each context; OutContexts holds them afterwards for the caller to merge.
	 */
	template <typename FilteredIdViewType, typename ContextType, typename ContextAllocatorType, typename ContextConstructorType, typename FunctionType>
	inline void ForEachChunkWithContext(const TCHAR* DebugName, TArray<ContextType, ContextAllocatorType>& OutContexts, const FilteredIdViewType& IdView, int32 MinChunksPerBatch, const ContextConstructorType& ContextConstructor, FunctionType&& Body, EParallelForFlags Flags = EParallelForFlags::None)
	{
		if (IdView.bIsEmptySet)
		{
			OutContexts.Reset();
			return;
		}

		TArray<int32, SceneRenderingAllocator> ChunkIndices = Detail::GatherChunkIndices(IdView);

		ParallelForWithTaskContext(DebugName, OutContexts, ChunkIndices.Num(), FMath::Max(1, MinChunksPerBatch), ContextConstructor,
			[&IdView, &ChunkIndices, &Body, AccessHandle = CaptureParallelTaskAccess()](ContextType& Context, int32 Index)
			{
				const int32 ChunkIndex = ChunkIndices[Index];
				const uint64 ChunkMask = IdView.GetChunkWord(ChunkIndex);
				if (ChunkMask == 0ULL)
				{
					return;
				}
				FTaskTagScope TaskTagScope(ETaskTag::EParallelRenderingThread);
				FTaskAccessScope AccessScope(AccessHandle);
				Body(Context, ChunkIndex, ChunkMask);
			},
			Flags);
	}

	/** As ForEachId, with a task-local context per worker: Body(ContextType&, FIdType). */
	template <typename FilteredIdViewType, typename ContextType, typename ContextAllocatorType, typename ContextConstructorType, typename FunctionType>
	inline void ForEachIdWithContext(const TCHAR* DebugName, TArray<ContextType, ContextAllocatorType>& OutContexts, const FilteredIdViewType& IdView, int32 MinChunksPerBatch, const ContextConstructorType& ContextConstructor, FunctionType&& Body, EParallelForFlags Flags = EParallelForFlags::None)
	{
		ForEachChunkWithContext(DebugName, OutContexts, IdView, MinChunksPerBatch, ContextConstructor,
			[&Body](ContextType& Context, int32 ChunkIndex, uint64 ChunkMask)
			{
				ForEachIdInChunk<typename FilteredIdViewType::FIdType>(ChunkIndex, ChunkMask, [&Body, &Context](typename FilteredIdViewType::FIdType Id)
				{
					Body(Context, Id);
				});
			},
			Flags);
	}
}

} // namespace SceneData
