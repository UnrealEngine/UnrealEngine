// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/SparseArray.h"
#include "GenericPlatform/GenericPlatformMath.h"
#include "Mass/EntityHandle.h"
#include "Mass/Element.h"
#include "Mass/EntityMacros.h"
#include "StructUtils/StructView.h"
#include "MassCoreConcepts.h"
#include "UObject/ObjectKey.h"
#include "StructUtils/StructArrayView.h"

#define UE_API MASSCORE_API

/**
 * Known limitations:
 * - doesn't support reloading ScriptStruct types
 */

struct FMassEntityManager;

namespace UE::Mass
{

struct FSparseElementIterator;

/**
 * Storage type for hosting instances of sparse elements.
 *
 * Sparse elements are optional tags and fragments that can be added to an entity without causing it to
 * change archetypes. Sparse elements are not part of Archetype's composition - instead, data on which
 * entity has which elements is stored per archetype chunk. Sparse tags live there (since they don't contain
 * any data per instance). Sparse fragment instances live in FSparseElementsStorage.
 *
 * FSparseElementsStorage provides a way iterate through all instances of a given sparse element type,
 * using UE::Mass::FSparseElementIterator. To create one call FMassEntityManager::CreateSparseElementsIterator
 *
 * Sparse fragment instances are stored in per-type pools (FSparseElementsStorage::FTypePool) which store data in
 * chunks (FSparseElementsStorage::FPackedStructDataChunk), and each chunk contains uniform array of instances
 * of the hosted struct type, along with a bitset indicating which elements are valid (i.e. "set").
 *
 * A sparse fragment's destructor must not add or remove sparse elements, in this storage or any other.
 * Outside Shipping and Test builds the storage reports such a call through an ensure.
 *
 * Do not use directly. The storage is to be accessed via FMassEntityManager and other means that forward their
 * calls to the entity manager.
 */
struct FSparseElementsStorage
{
private:
	friend FSparseElementIterator;
	struct FTypePool;

public:
	struct FTypeConfig
	{
		FTypeConfig(TNotNull<const UScriptStruct*> InElementType)
			: AllocSizePerElement(InElementType->GetStructureSize())
			, ElementAlignment(InElementType->GetMinAlignment())
			, ElementType(InElementType)
		{
		}
		FTypeConfig(const FTypeConfig&) = default;

		SIZE_T GetElementSize() const
		{
			return AllocSizePerElement;
		}

		/** @return the element type's required alignment, as passed to FMemory::Malloc when allocating a chunk. */
		int32 GetElementAlignment() const
		{
			return ElementAlignment;
		}

		const UScriptStruct* GetType() const
		{
			return ElementType;
		}

		/**
		 * Converts down to a power of 2 and sets ElementsPerChunk and ChunkIndexShift
		 * @return actual value used for ElementsPerChunk
		 */
		uint32 SetElementsPerChunk(uint32 InElementsPerChunk)
		{
			constexpr uint32 MinElementsPerChunk = 1u << 5;
			constexpr uint32 MaxChunkShift = 32 - 5;
			InElementsPerChunk = FMath::Max(InElementsPerChunk, MinElementsPerChunk);
			ChunkIndexShift = FMath::FloorLog2(InElementsPerChunk);
			check(ChunkIndexShift < MaxChunkShift);
			ElementsPerChunk = (1u << ChunkIndexShift);
			ElementIndexMask = ElementsPerChunk - 1;
			return ElementsPerChunk;
		}

		uint32 GetChunkIndexShift() const
		{
			return ChunkIndexShift;
		}

		uint32 GetElementsPerChunk() const
		{
			return ElementsPerChunk;
		}

	private:
		friend FTypePool;
		FTypeConfig();
		static constexpr int32 DefaultChunkIndexShift = 7;
		uint32 ChunkIndexShift = DefaultChunkIndexShift;
		uint32 ElementsPerChunk = 1 << DefaultChunkIndexShift;
		uint32 ElementIndexMask = (1 << DefaultChunkIndexShift) - 1;
		const SIZE_T AllocSizePerElement = 0;
		const int32 ElementAlignment = DEFAULT_ALIGNMENT;
		TNotNull<const UScriptStruct*> ElementType;
	};

private:
	struct FPackedStructDataChunk
	{
		uint8* RawMemory = nullptr;
		TBitArray<> OccupationMask;
		uint32 NumElements = 0;

		FPackedStructDataChunk() = default;

		FPackedStructDataChunk(const FPackedStructDataChunk&) = delete;
		FPackedStructDataChunk& operator=(const FPackedStructDataChunk&) = delete;

		/** Move constructor required since the array holding FPackedStructDataChunk instances will get reallocated */
		FPackedStructDataChunk(FPackedStructDataChunk&& Other)
			: RawMemory(Other.RawMemory)
			, OccupationMask(MoveTemp(Other.OccupationMask))
			, NumElements(Other.NumElements)
#if WITH_MASSENTITY_DEBUG
			, DebugMallocAlignment(Other.DebugMallocAlignment)
#endif // WITH_MASSENTITY_DEBUG
		{
			Other.RawMemory = nullptr;
			Other.NumElements = 0;
		}

		FPackedStructDataChunk& operator=(FPackedStructDataChunk&& Other)
		{
			if (this != &Other)
			{
				if (RawMemory)
				{
					FMemory::Free(RawMemory);
				}

				RawMemory = Other.RawMemory;
				OccupationMask = MoveTemp(Other.OccupationMask);
				NumElements = Other.NumElements;
#if WITH_MASSENTITY_DEBUG
				DebugMallocAlignment = Other.DebugMallocAlignment;
#endif // WITH_MASSENTITY_DEBUG

				Other.RawMemory = nullptr;
				Other.NumElements = 0;
			}
			return *this;
		}

		~FPackedStructDataChunk()
		{
			if (RawMemory != nullptr)
			{
				FMemory::Free(RawMemory);
				RawMemory = nullptr;
			}
		}

		void Init(const int32 MaxElements, const SIZE_T ElementSize, const int32 ElementAlignment)
		{
			OccupationMask.Init(false, MaxElements);
#if WITH_MASSENTITY_DEBUG
			DebugMallocAlignment = ElementAlignment;
#endif // WITH_MASSENTITY_DEBUG
			// the chunk hosts a uniform array of the element type, so the base pointer needs the type's own alignment
			RawMemory = static_cast<uint8*>(FMemory::Malloc(MaxElements * ElementSize, static_cast<uint32>(ElementAlignment)));
		}

		bool IsInitialized() const
		{
			return RawMemory != nullptr;
		}

		bool HasElement(const uint32 ElementIndex) const
		{
			return OccupationMask.IsValidIndex(ElementIndex) && OccupationMask[ElementIndex];
		}

		/** @return the element's memory, or null when this chunk holds no element at ElementIndex */
		uint8* GetElement(const uint32 ElementIndex, const SIZE_T ElementSize)
		{
			return HasElement(ElementIndex) ? &RawMemory[ElementSize * ElementIndex] : nullptr;
		}

		const uint8* GetElement(const uint32 ElementIndex, const SIZE_T ElementSize) const
		{
			return HasElement(ElementIndex) ? &RawMemory[ElementSize * ElementIndex] : nullptr;
		}

		/** returns uninitialized memory, to be initialized by the caller */
		uint8* Add(const uint32 ElementIndex, const SIZE_T ElementSize)
		{
			checkSlow(HasElement(ElementIndex) == false);
			OccupationMask[ElementIndex] = true;
			++NumElements;
			return &RawMemory[ElementSize * ElementIndex];
		}

		uint8* Remove(const uint32 ElementIndex, const SIZE_T ElementSize)
		{
			if (HasElement(ElementIndex))
			{
				OccupationMask[ElementIndex] = false;
				--NumElements;
				return &RawMemory[ElementSize * ElementIndex];
			}
			return nullptr;
		}

#if WITH_MASSENTITY_DEBUG
		/**
		 * The alignment Init passed to FMemory::Malloc for RawMemory, so tests can check the request independently of the allocator.
		 * INDEX_NONE until recorded, since DEFAULT_ALIGNMENT is 0.
		 */
		int32 DebugMallocAlignment = INDEX_NONE;
#endif // WITH_MASSENTITY_DEBUG

	private:
		friend FTypePool;
		uint8* GetElementUnsafe(const uint32 ElementIndex, const SIZE_T ElementSize) const
		{
			return &RawMemory[ElementSize * ElementIndex];
		}
	};

	struct FTypePool
	{
		FTypePool() = default;
		FTypePool(const FTypeConfig& InConfig)
			: Config(InConfig)
		{
		}
		UE_API ~FTypePool();

		TNotNull<uint8*> Add(uint32 EntityIndex);
		TNotNull<uint8*> Add(uint32 EntityIndex, TNotNull<const uint8*> SourceData);
		TNotNull<uint8*> AddMove(uint32 EntityIndex, TNotNull<uint8*> SourceData);
		FStructView Add_GetView(uint32 EntityIndex);
		bool Remove(uint32 EntityIndex);
		FConstStructView Get(uint32 EntityIndex) const;
		FStructView GetMutable(uint32 EntityIndex);
		FStructView GetOrCreateMutable(uint32 EntityIndex);

		uint32 GetNumElements() const
		{
			return NumElements;
		}

		UE_API static FTypePool& GetDummyPool();

	private:
		friend FSparseElementIterator;
		friend FSparseElementsStorage;

		uint32 GetChunkIndex(const uint32 EntityIndex) const
		{
			return EntityIndex >> Config.ChunkIndexShift;
		}

		uint32 GetElementIndex(const uint32 EntityIndex) const
		{
			return EntityIndex & Config.ElementIndexMask;
		}

		FPackedStructDataChunk* GetPackedData(uint32 ChunkIndex);
		const FPackedStructDataChunk* GetPackedData(uint32 ChunkIndex) const;
		FPackedStructDataChunk& GetOrCreatePackedData(uint32 ChunkIndex);

		void GetChunkAndElementIndex(const uint32 EntityIndex, uint32& OutChunkIndex, uint32& OutElementIndex) const
		{
			OutChunkIndex = GetChunkIndex(EntityIndex);
			OutElementIndex = GetElementIndex(EntityIndex);
		}

		TArray<FPackedStructDataChunk> Chunks;
		/** stores total number of instances of the given sparse element type */
		uint32 NumElements = 0;
		const FTypeConfig Config;
	};

public:
	UE_API void Deinitialize();

	/**
	 * Destroys every stored instance of the given element types and drops their pools, part of the module-unload InstanceData sweep.
	 * Must run while the types are still valid - the pool destructor runs the elements' struct destructors.
	 * Indices come from the bitset rather than type lookups, so the call stays correct for types the tracker has already quarantined.
	 */
	UE_API void DropTypePools(const FMassElementBitSet& ElementTypes);

	/**
	 * Creates and instance of FSparseElementIterator that can be used to iterate over all available
	 * instances of sparse fragment of type ElementType
	 */
	FSparseElementIterator CreateElementIterator(TNotNull<const UScriptStruct*> ElementType);

	/**
	 * The runtime-typed add path.
	 * The returned view is invalid when ElementType has no element type index, which GetOrCreateTypePool reports through an ensure.
	 * @return a view over the added element, or an invalid view if ElementType cannot host sparse elements
	 */
	UE_API FStructView AddElementToEntity(FMassEntityHandle EntityHandle, TNotNull<const UScriptStruct*> ElementType);

	/**
	 * Reference-returning overload of the above.
	 * A missing pool is fatal where checks are compiled in.
	 */
	template<CSparse T>
	requires CFragment<T>
	T& AddElementToEntity(FMassEntityHandle EntityHandle)
	{
		const FStructView ElementInstance = AddElementToEntity(EntityHandle, T::StaticStruct());
		checkf(ElementInstance.IsValid(), TEXT("%hs: no sparse element pool for %s"), __FUNCTION__, *T::StaticStruct()->GetName());
		return ElementInstance.template Get<T>();
	}

	/** @return a view over the added element, or an invalid view if Instance's type cannot host sparse elements */
	FStructView AddElementInstanceToEntity(FMassEntityHandle EntityHandle, const FConstStructView Instance)
	{
		const UScriptStruct* FragmentType = Instance.GetScriptStruct();
		checkfSlow(IsA<FMassFragment>(FragmentType) && IsSparse(FragmentType), TEXT("%s is not a sparse fragment type"), *GetNameSafe(FragmentType));
		FStructView ElementInstance = AddElementToEntity(EntityHandle, Instance.GetScriptStruct());
		if (ElementInstance.IsValid())
		{
			FragmentType->CopyScriptStruct(ElementInstance.GetMemory(), Instance.GetMemory());
		}
		return ElementInstance;
	}

	UE_API bool RemoveElementFromEntity(FMassEntityHandle EntityHandle, TNotNull<const UScriptStruct*> ElementType);

	template<CSparse T>
	requires CFragment<T>
	bool RemoveElementFromEntity(FMassEntityHandle EntityHandle)
	{
		return RemoveElementFromEntity(EntityHandle, T::StaticStruct());
	}

	/**
	 * @param InOutEntityHandles may get modified by the function - sorted and invalid handles removed
	 */
	void BatchAddElementToEntities(TArray<FMassEntityHandle>& InOutEntityHandles, TNotNull<const UScriptStruct*> ElementType, TArray<FStructView>* OutAddedElements = nullptr);
	void BatchAddElementToEntities(TArrayView<const FMassEntityHandle> InEntityHandles, TNotNull<const UScriptStruct*> ElementType, TArray<FStructView>* OutAddedElements = nullptr);

	template<CSparse T>
	requires CFragment<T>
	void BatchAddElementToEntities(TArray<FMassEntityHandle>& InOutEntityHandles, TArray<FStructView>* OutAddedElements = nullptr)
	{
		BatchAddElementToEntities(InOutEntityHandles, T::StaticStruct(), OutAddedElements);
	}

	/**
	 * Copy-adds the i-th element of FragmentPayload to InEntityHandles[i]. FragmentPayload.Num() must
	 * equal InEntityHandles.Num() and the payload's script struct determines the element type added.
	 */
	UE_API void BatchAddElementInstancesToEntities(TArrayView<const FMassEntityHandle> InEntityHandles, const FStructArrayView& FragmentPayload);
	/**
	 * Move-adds the i-th element of FragmentPayload to InEntityHandles[i] - prefer this overload when
	 * the caller owns the payload and won't reuse it. FragmentPayload's elements are left in a
	 * moved-from state. Same Num() and type rules as the const& overload.
	 */
	UE_API void BatchAddElementInstancesToEntities(TArrayView<const FMassEntityHandle> InEntityHandles, FStructArrayView&& FragmentPayload);
	/**
	 * Adds FragmentInstance (type and values) to each entity indicated by InEntityHandles
	 */
	UE_API void BatchAddElementInstancesToEntities(TArrayView<const FMassEntityHandle> InEntityHandles, FConstStructView FragmentInstance);

	/**
	 * @param InOutEntityHandles may get modified by the function - sorted and invalid handles removed
	 * @return num element instances actually removed
	 */
	int32 BatchRemoveElementFromEntities(TArray<FMassEntityHandle>& InOutEntityHandles, TNotNull<const UScriptStruct*> ElementType);
	int32 BatchRemoveElementFromEntities(TArrayView<const FMassEntityHandle> InEntityHandles, TNotNull<const UScriptStruct*> ElementType);

	/** @return num element instances actually removed */
	template<CSparse T>
	requires CFragment<T>
	int32 BatchRemoveElementFromEntities(TArray<FMassEntityHandle>& InOutEntityHandles)
	{
		return BatchRemoveElementFromEntities(InOutEntityHandles, T::StaticStruct());
	}

	/** Clears sparse elements instances belonging to entities indicated by EntityHandles */
	UE_API void RemoveEntity(FMassEntityHandle EntityHandle, const FMassElementBitSet& Elements);

	/**
	 * Returns the total number of instances of the given sparse element type
	 */
	uint32 GetNumElementsOfType(TNotNull<const UScriptStruct*> ElementType) const
	{
		const FTypePool* TypePool = GetTypePool(ElementType);
		return TypePool ? TypePool->GetNumElements() : 0;
	}

	template<CSparse T>
	requires CFragment<T>
	uint32 GetNumElementsOfType() const
	{
		return GetNumElementsOfType(T::StaticStruct());
	}

	/**
	 * Checks whether there are any instances of the given sparse element type
	 */
	bool HasAnyElementsOfType(TNotNull<const UScriptStruct*> ElementType) const
	{
		const FTypePool* TypePool = GetTypePool(ElementType);
		return TypePool && (TypePool->GetNumElements() > 0);
	}

	template<CSparse T>
	requires CFragment<T>
	bool HasAnyElementsOfType() const
	{
		return HasAnyElementsOfType(T::StaticStruct());
	}

	UE_API FStructView GetMutableElementDataForEntity(const FMassEntityHandle EntityHandle, TNotNull<const UScriptStruct*> ElementType);
	UE_API FConstStructView GetElementDataForEntity(const FMassEntityHandle EntityHandle, TNotNull<const UScriptStruct*> ElementType) const;

	UE_API void ConfigureType(TNotNull<const UScriptStruct*> ElementType, FTypeConfig& Config);

#if WITH_MASSENTITY_DEBUG
	/** Snapshot of one type pool's chunk bookkeeping, for tests asserting on chunk allocation and alignment. */
	struct FDebugPoolLayout
	{
		/** Entries of the pool's chunk array, uninitialized ones included: one past the highest chunk index the pool has hosted. */
		int32 NumChunks = 0;
		/** Chunks of the pool that hold an allocation. */
		int32 NumAllocatedChunks = 0;
		/**
		 * The alignment passed to FMemory::Malloc for every allocated chunk of the pool.
		 * INDEX_NONE when none is allocated or when chunks disagree.
		 */
		int32 ChunkMallocAlignment = INDEX_NONE;
	};

	/** @return ElementType's pool layout, the FDebugPoolLayout defaults when this storage has no pool for it */
	UE_API FDebugPoolLayout DebugGetPoolLayout(TNotNull<const UScriptStruct*> ElementType) const;
#endif // WITH_MASSENTITY_DEBUG

private:
	template<typename TContainer>
	void BatchAddElementToEntities(TContainer InEntityHandles, TNotNull<const UScriptStruct*> ElementType, TArray<FStructView>* OutAddedElements);

	TSparseArray<FTypePool> TypePools;

	/**
	 * @param InTypeIndex if INDEX_NONE then the index will be calculated based on ElementType
	 * @return the pool hosting ElementType instances, or null when FStructTracker has no element type index for the type
	 */
	FTypePool* GetOrCreateTypePool(TNotNull<const UScriptStruct*> ElementType, const int32 InTypeIndex = INDEX_NONE);
	UE_API const FTypePool* GetTypePool(TNotNull<const UScriptStruct*> ElementType) const;
	UE_API FTypePool* GetTypePool(TNotNull<const UScriptStruct*> ElementType);
};

/**
 * Iterates the continuous list of sparse elements of one type.
 *
 * Removing the element an iterator is on leaves the iterator valid, on a position that holds no element.
 * GetElementView tests occupancy before handing out a view, and incrementing moves the iterator to the next element.
 * Elements are visited in ascending entity index order.
 * An element added during iteration is visited if its entity index is past the iterator's position and the iterator is not exhausted.
 * Some storage calls invalidate the iterator outright, since it holds a reference to the pool itself.
 * Creating a pool, by the first add or ConfigureType of a type this storage has no pool for, can relocate every pool.
 * ConfigureType on a type with an existing pool reconstructs that pool in place.
 * DropTypePools and Deinitialize destroy pools.
 */
struct FSparseElementIterator
{
	FSparseElementIterator()
		: Pool(FSparseElementsStorage::FTypePool::GetDummyPool())
	{
	}
private:
	friend FSparseElementsStorage;
	// instances to be created only via FSparseElementsStorage
	FSparseElementIterator(const FSparseElementsStorage::FTypePool& InPool)
		: Pool(InPool)
	{
		++(*this);
	}
public:
	bool IsValid() const
	{
		// an exhausted or default-constructed iterator has no element index
		return ElementIndex < Pool.Config.GetElementsPerChunk() && Pool.Chunks.IsValidIndex(ChunkIndex);
	}

	explicit operator bool() const
	{
		return IsValid();
	}

	void operator++()
	{
		// stays exhausted when chunks are added past the end it reached
		if (bExhausted)
		{
			return;
		}
		constexpr uint32 WordMask = NumBitsPerDWORD - 1;
		const uint32 ElementsPerChunk = Pool.Config.GetElementsPerChunk();
		while (ChunkIndex < Pool.Chunks.Num())
		{
			const FSparseElementsStorage::FPackedStructDataChunk& Chunk = Pool.Chunks[ChunkIndex];
			// a chunk that was never initialized has an empty OccupationMask
			if (Chunk.IsInitialized())
			{
				checkfSlow(static_cast<uint32>(Chunk.OccupationMask.Num()) >= ElementsPerChunk
					, TEXT("OccupationMask holds fewer bits than the pool's elements per chunk."));
				// ElementsPerChunk is a power of two no smaller than a word, so the mask is whole words
				const uint32* Words = Chunk.OccupationMask.GetData();
				for (uint32 NextIndex = ElementIndex + 1; NextIndex < ElementsPerChunk; NextIndex = (NextIndex | WordMask) + 1)
				{
					const uint32 Word = Words[NextIndex >> NumBitsPerDWORDLogTwo] & (~0u << (NextIndex & WordMask));
					if (Word != 0)
					{
						ElementIndex = (NextIndex & ~WordMask) + FMath::CountTrailingZeros(Word);
						return;
					}
				}
			}
			// Move to next chunk
			++ChunkIndex;
			ElementIndex = INDEX_NONE;
		}
		// the loop does not run when ChunkIndex is at or past the chunk array's end, which leaves ElementIndex as it was
		ElementIndex = INDEX_NONE;
		bExhausted = true;
	}

	FStructView GetElementView() const
	{
		if (LIKELY(Pool.Chunks.IsValidIndex(ChunkIndex)))
		{
			const FSparseElementsStorage::FPackedStructDataChunk& Chunk = Pool.Chunks.GetData()[ChunkIndex];
			// one unsigned compare rejects INDEX_NONE and a never-initialized chunk, whose OccupationMask is empty
			if (LIKELY(ElementIndex < static_cast<uint32>(Chunk.OccupationMask.Num())
				&& (Chunk.OccupationMask.GetData()[ElementIndex >> NumBitsPerDWORDLogTwo] & (1u << (ElementIndex & (NumBitsPerDWORD - 1)))) != 0))
			{
				return FStructView(Pool.Config.GetType(), &Chunk.RawMemory[ElementIndex * Pool.Config.GetElementSize()]);
			}
		}
		// a set ElementIndex means the position held an element at the last increment: it was removed since, or the pool was reconfigured
		ReportStalePosition(/*bOnElementPosition=*/ElementIndex != static_cast<uint32>(INDEX_NONE));
		return FStructView();
	}

	FStructView operator*() const
	{
		return GetElementView();
	}

	int32 GetEntityIndex() const
	{
		return ChunkIndex * Pool.Config.GetElementsPerChunk() + ElementIndex;
	}

	UE_API FMassEntityHandle GetEntityHandle(const FMassEntityManager& EntityManager) const;

private:
	/**
	 * Reports a GetElementView call on a position that holds no element.
	 * Static and out of line, so that reporting does not take the iterator's address in GetElementView's callers.
	 * @param bOnElementPosition whether the iterator is on an element position, which an exhausted or default-constructed one is not
	 */
	UE_API static void ReportStalePosition(bool bOnElementPosition);

	const FSparseElementsStorage::FTypePool& Pool;
	int32 ChunkIndex = 0;
	uint32 ElementIndex = INDEX_NONE;
	bool bExhausted = false;
};

//-----------------------------------------------------------------------------
// INLINES
//-----------------------------------------------------------------------------
inline FSparseElementIterator FSparseElementsStorage::CreateElementIterator(TNotNull<const UScriptStruct*> ElementType)
{
	FTypePool* TypePool = GetTypePool(ElementType);
	return TypePool ? FSparseElementIterator(*TypePool) : FSparseElementIterator();
}

} // namespace UE::Mass

#undef UE_API
