// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	ScenePrivate.h: Private scene manager definitions.
=============================================================================*/

#pragma once

#include "CoreMinimal.h"
#include "SceneRenderingAllocator.h"
#include "ScenePrimitiveId.h"
#include "SceneData.h"
#include "LightSceneDataEngine.h"

typedef TBitArray<SceneRenderingBitArrayAllocator> FSceneBitArray;
typedef TConstSetBitIterator<SceneRenderingBitArrayAllocator> FSceneSetBitIterator;
typedef TConstDualSetBitIterator<SceneRenderingBitArrayAllocator,SceneRenderingBitArrayAllocator> FSceneDualSetBitIterator;


// Forward declarations.
class FScene;

template<typename IndexType, typename Allocator = FDefaultBitArrayAllocator>
class TIdBasedSetBitIterator;

template<typename IndexType, typename Allocator = FDefaultBitArrayAllocator>
class TIdBasedBitArray : protected TBitArray<Allocator>
{
public:
	using FIndex = IndexType;
	using Super = TBitArray<Allocator>;
	friend TIdBasedSetBitIterator<IndexType,Allocator>;
	using FIterator = TIdBasedSetBitIterator<IndexType,Allocator>;

	using TBitArray<Allocator>::TBitArray;

	using Super::SetNum;
	using Super::PadToNum;
	using Super::Num;
	using Super::IsEmpty;
	using Super::GetData;
	using Super::Init;
	using Super::AccessCorrespondingBit;
	using Super::Empty;

	void PadToId(FIndex Index, bool bPadValue = false)
	{
		Super::PadToNum(Index.GetIndex() + 1, bPadValue);
	}

	[[nodiscard]] UE_FORCEINLINE_HINT FBitReference operator[](FIndex Index)
	{
		return Super::operator[](Index.GetIndex());
	}
	[[nodiscard]] UE_FORCEINLINE_HINT const FConstBitReference operator[](FIndex Index) const
	{
		return Super::operator[](Index.GetIndex());
	}

	bool IsValidIndex(FIndex Index) const { return Super::IsValidIndex(Index.GetIndex()); }

	[[nodiscard]] int32 CountSetBits(FIndex FromIndex = FIndex { 0 }, FIndex ToIndex = FIndex { INDEX_NONE } ) const
	{
		return Super::CountSetBits(FromIndex.GetIndex(), ToIndex.GetIndex());
	}

};

/**
 * Set-bit iterator for TIdBasedBitArray, typed to the array's index type.
 */
template<typename IndexType, typename Allocator>
class TIdBasedSetBitIterator : public FRelativeBitReference
{
public:
	using FIndex = IndexType;

	FIndex GetIndex() const { return FIndex{ CurrentBitIndex }; }

	/** Iterates set bits in [StartIndex, InEndIndex). The scan never advances past InEndIndex. */
	[[nodiscard]] explicit TIdBasedSetBitIterator(
		const TIdBasedBitArray<IndexType, Allocator>& InArray UE_LIFETIMEBOUND,
		FIndex StartIndex,
		int32 InEndIndex = MAX_int32)
		: FRelativeBitReference(StartIndex.GetIndex())
		, Array(InArray)
		, EndIndex(FMath::Min(InEndIndex, InArray.Num()))
	{
		check(StartIndex.GetIndex() >= 0 && StartIndex.GetIndex() <= InArray.Num());
		AdvanceTo(StartIndex.GetIndex());
	}

	/** Iterates all set bits from the beginning of the array. */
	[[nodiscard]] explicit TIdBasedSetBitIterator(const TIdBasedBitArray<IndexType, Allocator>& InArray UE_LIFETIMEBOUND)
		: TIdBasedSetBitIterator(InArray, FIndex{ 0 })
	{
	}

	/** Advances to the next set bit within range. */
	UE_FORCEINLINE_HINT TIdBasedSetBitIterator& operator++()
	{
		AdvanceTo(CurrentBitIndex + 1);
		return *this;
	}

	/** True while the iterator points to a valid set bit within [StartIndex, EndIndex). */
	[[nodiscard]] UE_FORCEINLINE_HINT explicit operator bool() const
	{
		return CurrentBitIndex < EndIndex;
	}

private:
	const TIdBasedBitArray<IndexType, Allocator>& Array;
	int32 CurrentBitIndex;
	int32 EndIndex;

	/** Positions the iterator at the first set bit in [FromIndex, EndIndex), or at EndIndex if none. */
	void AdvanceTo(int32 FromIndex)
	{
		const int32 FoundIndex = FromIndex < EndIndex ? Array.FindFrom(true, FromIndex, EndIndex) : INDEX_NONE;
		CurrentBitIndex = FoundIndex != INDEX_NONE ? FoundIndex : EndIndex;
		// Refresh the base so AccessCorrespondingBit resolves the current bit in other same-size arrays.
		static_cast<FRelativeBitReference&>(*this) = FRelativeBitReference(CurrentBitIndex);
	}
};

/**
 * Stand-alone dirty-flag array indexed by a typed id, wrapping SceneData::THierarchicalDirtyMask. 
 * Key difference to a general bit vector is that it only supports setting bits (not clearing).
 */
template<typename IndexType, typename AllocatorType = FDefaultAllocator>
class TIdBasedDirtyArray : protected SceneData::THierarchicalDirtyMask<AllocatorType>
{
public:
	using FIndex = IndexType;
	using Super = SceneData::THierarchicalDirtyMask<AllocatorType>;

	/** The summary-accelerated THierarchicalDirtyMask set-bit scan, typed to the array's index type. Intended use is ranged-for. */
	class FSetBitIterator : public Super::FSetBitIterator
	{
	public:
		using FIndex = IndexType;
		using Super = typename TIdBasedDirtyArray::Super::FSetBitIterator;

		using Super::Super;

		[[nodiscard]] FIndex GetIndex() const { return FIndex{ Super::GetIndex() }; }
		[[nodiscard]] FIndex operator*() const { return FIndex{ Super::GetIndex() }; }
	};
	using FIterator = FSetBitIterator;

	using Super::IsEmpty;
	using Super::GetCount;
	using Super::Reset;
	using Super::GetAllocatedSize;

	using Super::PadToNum;

	/** Grows to hold the id. */
	void PadToId(FIndex Id)
	{
		Super::PadToNum(Id.GetIndex() + 1);
	}

	/** Marks the id dirty. */
	void Set(FIndex Id)
	{
		Super::SetBit(Id.GetIndex());
	}

	/** Lazy size+mark dirty, useful when many paths may lead to a set and we don't want to always presize. */
	void SetAndPad(FIndex Id, int32 NumBits)
	{
		PadToNum(FMath::Max(NumBits, Id.GetIndex() + 1));
		Super::SetBit(Id.GetIndex());
	}

	[[nodiscard]] bool operator[](FIndex Id) const { return Super::operator[](Id.GetIndex()); }

	[[nodiscard]] bool IsValidIndex(FIndex Id) const { return Super::IsValidIndex(Id.GetIndex()); }

	/** Range-checked test, for ids that may sit past the marked range. */
	[[nodiscard]] bool IsSet(FIndex Id) const { return IsValidIndex(Id) && Super::operator[](Id.GetIndex()); }

	[[nodiscard]] int32 Num() const { return Super::GetBits().Num(); }

	[[nodiscard]] FIterator begin() const { return FIterator(GetTrackedBits()); }
	[[nodiscard]] FIterator end() const { return FIterator(GetTrackedBits(), /*bIsEnd*/ true); }

	/** The marked ids as a mask, for composing SceneData filter terms (FFilter::Any). */
	[[nodiscard]] const Super& GetDirtyMask() const UE_LIFETIMEBOUND { return *this; }

protected:
	/** The underlying tracked bits; the base is protected to keep the untyped accessors out of reach. */
	[[nodiscard]] const Super& GetTrackedBits() const UE_LIFETIMEBOUND { return *this; }
};

template<typename IndexType, typename ItemType, typename Allocator = FDefaultAllocator>
class TIdBasedArray : public TArray<ItemType, Allocator>
{
public:
	using FIndex = IndexType;

	/**
	 */
	UE_NODEBUG [[nodiscard]] UE_FORCEINLINE_HINT ItemType& operator[](FIndex Index) UE_LIFETIMEBOUND
	{
		check(Index.IsValid());
		return TArray<ItemType, Allocator>::operator[](Index.GetIndex());
	}

	/**
	 */
	[[nodiscard]] UE_REWRITE const ItemType& operator[](FIndex Index) const UE_LIFETIMEBOUND
	{
		return (*const_cast<TIdBasedArray*>(this))[Index];
	}

	bool IsValidIndex(FIndex Index) const
	{
		return Index.IsValid() && TArray<ItemType, Allocator>::IsValidIndex(Index.GetIndex());
	}
};

template<typename IndexType, typename ItemType, typename Allocator = FDefaultSparseArrayAllocator>
class TIdBasedSparseArray : protected TSparseArray<ItemType, Allocator>
{
public:
	using Super = TSparseArray<ItemType, Allocator>;
	using FIndex = IndexType;

	// Explicitly hoist functions that we want since the base is protected to avoid accidental use of raw index.
	using Super::GetAllocatedSize;
	using Super::begin;
	using Super::end;
	using Super::GetMaxIndex;
	using Super::Num;

	/**
	 */
	UE_NODEBUG [[nodiscard]] UE_FORCEINLINE_HINT ItemType& operator[](FIndex Index) UE_LIFETIMEBOUND
	{
		check(IsValidIndex(Index));
		return Super::operator[](Index.GetIndex());
	}

	/**
	 */
	[[nodiscard]] UE_REWRITE const ItemType& operator[](FIndex Index) const UE_LIFETIMEBOUND
	{
		return (*const_cast<TIdBasedSparseArray*>(this))[Index];
	}

	bool IsValidIndex(FIndex Index) const
	{
		return Index.IsValid() && Super::IsValidIndex(Index.GetIndex());
	}

	void RemoveAt(FIndex Index)
	{
		check(IsValidIndex(Index));
		Super::RemoveAt(Index.GetIndex());
	}

	FIndex Add(const ItemType& Item)
	{
		return FIndex { Super::Add(Item) };
	}

	void EmplaceAt(FIndex Index, ItemType&& Item)
	{
		check(Index.IsValid());
		check(!Super::IsValidIndex(Index.GetIndex()));
		Super::EmplaceAt(Index.GetIndex(), MoveTemp(Item));
	}

	struct FConstIterator : public Super::TConstIterator
	{
		using Super::TConstIterator::TConstIterator;

		FIndex GetIndex() const 
		{
			return FIndex { Super::TConstIterator::GetIndex() };
		}
	};

	[[nodiscard]] FConstIterator CreateConstIterator() const
	{
		return FConstIterator(*this);
	}

};


/**
 * BitArray indexed by SceneData::FPrimitiveId for use in the Scene - uses persistent allocation via FDefaultBitArrayAllocator.
 */
using FScenePrimitiveBitArray = TIdBasedBitArray<SceneData::FPrimitiveId, FDefaultBitArrayAllocator>;
using FSceneRendererPrimitiveBitArray = TIdBasedBitArray<SceneData::FPrimitiveId, SceneRenderingAllocator>;

template<typename ItemType, typename Allocator = FDefaultAllocator>
using TPrimitiveIdBasedArray = TIdBasedArray<SceneData::FPrimitiveId, ItemType, Allocator>;

/** Array indexed by SceneData::FPrimitiveId for per-frame renderer data, using the scene rendering allocator. */
template<typename ItemType>
using TSceneRendererPrimitiveArray = TPrimitiveIdBasedArray<ItemType, SceneRenderingAllocator>;

// Specializations for Scene / Renderer data arrays using SceneData::FLightId

template<typename ItemType, typename Allocator = FDefaultAllocator>
using TScenePeristentLightArray = TIdBasedArray<SceneData::FLightId, ItemType, Allocator>;

template<typename ItemType, typename Allocator = FDefaultSparseArrayAllocator>
using TLightSparseArray = TIdBasedSparseArray<SceneData::FLightId, ItemType, Allocator>;

/**
 * Template Array type for data indexed by SceneData::FLightId for use in the SceneRenderer - note uses SceneRenderingAllocator.
 */
template<typename ItemType>
using TSceneRendererLightArray = TIdBasedArray<SceneData::FLightId, ItemType, SceneRenderingAllocator>;

/**
 * BitArray indexed by SceneData::FLightId for use in the SceneRenderer - note uses SceneRenderingAllocator.
 */
using FSceneRendererLightBitArray = TIdBasedBitArray<SceneData::FLightId, SceneRenderingAllocator>;

/**
 * BitArray indexed by SceneData::FLightId for use in the Scene - uses persistent allocation FDefaultBitArrayAllocator.
 */
using FSceneLightBitArray = TIdBasedBitArray<SceneData::FLightId, FDefaultBitArrayAllocator>;

/**
 * Stand-alone dirty-flag arrays with summary-accelerated iteration over the marked ids.
 */
using FScenePrimitiveDirtyArray = TIdBasedDirtyArray<SceneData::FPrimitiveId>;
using FSceneLightDirtyArray = TIdBasedDirtyArray<SceneData::FLightId>;

class FVisibleLightInfo;
/**
 * Array type for FVisibleLightInfo for use in the SceneRenderer - note, TSceneRendererLightArray uses SceneRenderingAllocator.
 */
using FVisibleLightInfoArray = TSceneRendererLightArray<FVisibleLightInfo>;
