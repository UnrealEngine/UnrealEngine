// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Entity/EntityStreamConstants.h"
#include "Misc/CoreMiscDefines.h"
#include "Templates/MemoryOps.h"
#include "Templates/TypeCompatibleBytes.h"
#include "Templates/UniquePtr.h"
#include <type_traits>

namespace UE::StateStream::Private
{

/** Places taken a few at a time, one after the other, in fixed chunks of ChunkPlaces elements: a place never moves until every
 *  place is given back at once. The chunks' memory is kept from one use to the next; an element is constructed as its place is
 *  taken and destroyed as it is given back, or, for a type keeping its values (CKeepsValueMemory), constructed with its chunk
 *  and destroyed with it, its references released as it is given back (CReleasesKeptValues). */
template<typename ElementType, int32 ChunkPlaces>
class TChunkedDataArray
{
	/** Whether a place is constructed as it is taken: a type left unset needs neither a constructor nor a destructor */
	static constexpr bool bConstructsPlaces = !CKeepsValueMemory<ElementType>
		&& !(std::is_trivially_default_constructible_v<ElementType> && std::is_trivially_destructible_v<ElementType>);

public:
	TChunkedDataArray() = default;
	UE_NONCOPYABLE(TChunkedDataArray);

	~TChunkedDataArray()
	{
		EmptyArrayPlaces();
	}

	/** NumPlaces places one after the other, in the next chunk when the current one has no room left: default-constructed, a
	 *  trivial type's left unset, a kept type's holding what they last held */
	ElementType* TakeArrayPlaces(const int32 NumPlaces)
	{
		checkSlow(NumPlaces <= ChunkPlaces);
		if (NumFullChunks >= PlaceChunks.Num() || UsedPlaces + NumPlaces > ChunkPlaces)
		{
			if (NumFullChunks < PlaceChunks.Num())
			{
				// The places left at the end of the chunk are destroyed with it (see DestroyTakenPlaces)
				if constexpr (bConstructsPlaces)
				{
					if (UsedPlaces < ChunkPlaces)
					{
						DefaultConstructItems<ElementType>(PlaceChunks[NumFullChunks][UsedPlaces].GetTypedPtr(), ChunkPlaces - UsedPlaces);
					}
				}
				++NumFullChunks;
				UsedPlaces = 0;
			}
			if (NumFullChunks >= PlaceChunks.Num())
			{
				FElementBytes* const NewChunk = PlaceChunks.Add_GetRef(TUniquePtr<FElementBytes[]>(new FElementBytes[ChunkPlaces])).Get();
				if constexpr (CKeepsValueMemory<ElementType>)
				{
					DefaultConstructItems<ElementType>(NewChunk[0].GetTypedPtr(), ChunkPlaces);
				}
			}
		}
		ElementType* const Places = PlaceChunks[NumFullChunks][UsedPlaces].GetTypedPtr();
		UsedPlaces += NumPlaces;
		if constexpr (bConstructsPlaces)
		{
			DefaultConstructItems<ElementType>(Places, NumPlaces);
		}
		return Places;
	}

	/** Every place given back, the chunks kept but those far beyond this use: all of them when it took none */
	void ResetArrayPlaces()
	{
		const int32 NumUsedChunks = UsedPlaces ? NumFullChunks + 1 : NumFullChunks;
		DestroyTakenPlaces();
		if (PlaceChunks.Num() > MaxTrimmedSlack * NumUsedChunks + (NumUsedChunks ? 1 : 0))
		{
			DestroyKeptChunks(NumUsedChunks);
			PlaceChunks.SetNum(NumUsedChunks);
		}
		NumFullChunks = 0;
		UsedPlaces = 0;
	}

	/** Every place given back, and the chunks let go */
	void EmptyArrayPlaces()
	{
		DestroyTakenPlaces();
		DestroyKeptChunks(0);
		PlaceChunks.Empty();
		NumFullChunks = 0;
		UsedPlaces = 0;
	}

	uint64 GetAllocatedSize() const
	{
		return uint64(PlaceChunks.Num()) * ChunkPlaces * sizeof(ElementType) + PlaceChunks.GetAllocatedSize();
	}

private:
	/** Uninitialized room for an element */
	using FElementBytes = TTypeCompatibleBytes<ElementType>;

	/** A kept type's elements of the chunks from FirstChunk destroyed, before the chunks are freed */
	void DestroyKeptChunks(const int32 FirstChunk)
	{
		if constexpr (CKeepsValueMemory<ElementType>)
		{
			for (int32 ChunkIndex = FirstChunk; ChunkIndex < PlaceChunks.Num(); ++ChunkIndex)
			{
				DestructItems(PlaceChunks[ChunkIndex][0].GetTypedPtr(), ChunkPlaces);
			}
		}
	}

	/** The elements of the places taken since the last reset destroyed (a kept type's stay, released, see DestroyKeptChunks) */
	void DestroyTakenPlaces()
	{
		if constexpr (CReleasesKeptValues<ElementType> || (!std::is_trivially_destructible_v<ElementType> && !CKeepsValueMemory<ElementType>))
		{
			for (int32 ChunkIndex = 0; ChunkIndex <= NumFullChunks && ChunkIndex < PlaceChunks.Num(); ++ChunkIndex)
			{
				ElementType* const Places = PlaceChunks[ChunkIndex][0].GetTypedPtr();
				const int32 NumPlaces = ChunkIndex < NumFullChunks ? ChunkPlaces : UsedPlaces;
				if constexpr (CKeepsValueMemory<ElementType>)
				{
					ReleaseKeptValues(Places, NumPlaces);
				}
				else
				{
					DestructItems(Places, NumPlaces);
				}
			}
		}
	}

	/** NumFullChunks used, then UsedPlaces of the next */
	TArray<TUniquePtr<FElementBytes[]>> PlaceChunks;
	int32 NumFullChunks = 0;
	int32 UsedPlaces = 0;
};

} // namespace UE::StateStream::Private
