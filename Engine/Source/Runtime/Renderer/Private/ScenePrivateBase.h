// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	ScenePrivate.h: Private scene manager definitions.
=============================================================================*/

#pragma once

#include "CoreMinimal.h"
#include "SceneRenderingAllocator.h"

#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_8
#include "SceneViewOcclusionHistory.h"
#include "RendererInterface.h"
#endif //UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_8

typedef TBitArray<SceneRenderingBitArrayAllocator> FSceneBitArray;
typedef TConstSetBitIterator<SceneRenderingBitArrayAllocator> FSceneSetBitIterator;
typedef TConstDualSetBitIterator<SceneRenderingBitArrayAllocator,SceneRenderingBitArrayAllocator> FSceneDualSetBitIterator;

// Forward declarations.
class FScene;

/** A simple chunked array representation for scene primitives data arrays. */
template <typename T>
class TScenePrimitiveArray
{
	static const int32 NumElementsPerChunk = 1024;
public:
	TScenePrimitiveArray() = default;

	T& Add(const T& Element)
	{
		return *(new (&AddUninitialized()) T(Element));
	}

	T& AddUninitialized()
	{
		if (NumElements % NumElementsPerChunk == 0)
		{
			ChunkType* Chunk = new ChunkType;
			Chunk->Reserve(NumElementsPerChunk);
			Chunks.Emplace(Chunk);
		}

		NumElements++;
		ChunkType& Chunk = *Chunks.Last();
		Chunk.AddUninitialized();
		return Chunk.Last();
	}

	void Remove(uint32 Count, EAllowShrinking AllowShrinking)
	{
		check(Count <= NumElements);
		const uint32 NumElementsNew = NumElements - Count;
		while (NumElements != NumElementsNew)
		{
			--NumElements;

			ChunkType& Chunk = *Chunks.Last();
			Chunk.Pop(EAllowShrinking::No);

			if (Chunk.IsEmpty())
			{
				Chunks.Pop(EAllowShrinking::No);
			}
		}
	}

	void Reserve(int32 Count)
	{
		Chunks.Reserve(NumChunks(Count));
	}

	T& Get(int32 ElementIndex)
	{
		const uint32 ChunkIndex        = ElementIndex / NumElementsPerChunk;
		const uint32 ChunkElementIndex = ElementIndex % NumElementsPerChunk;
		return (*Chunks[ChunkIndex])[ChunkElementIndex];
	}

	const T& Get(int32 ElementIndex) const
	{
		const uint32 ChunkIndex        = ElementIndex / NumElementsPerChunk;
		const uint32 ChunkElementIndex = ElementIndex % NumElementsPerChunk;
		return (*Chunks[ChunkIndex])[ChunkElementIndex];
	}

	FORCEINLINE T& operator[] (int32 Index) { return Get(Index); }
	FORCEINLINE const T& operator[] (int32 Index) const { return Get(Index); }

	bool IsValidIndex(int32 Index) const { return static_cast<uint32>(Index) < NumElements; }

	int32 Num() const { return NumElements; }

private:
	static constexpr uint32 NumChunks(uint32 NumElements)
	{
		return (NumElements + NumElementsPerChunk - 1u) / NumElementsPerChunk;
	}

	using ChunkType = TArray<T>;
	TArray<TUniquePtr<ChunkType>> Chunks;
	uint32 NumElements = 0;
};