// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM/Utils.h"
#include "HAL/Platform.h"
#include "HAL/UnrealMemory.h"
#include <cstddef>

namespace AutoRTFM
{

// A single-threaded memory allocator that allocates out of fixed size blocks of
// memory. All allocated memory is freed when the TBlockAllocator is destructed.
// There is no way to free individual allocations.
//
// Template parameters:
//   BlockDataSize - The size of the data section of each block, which is also
//                   the maximum size that can be allocated using Allocate().
//   DataAlignment - The maximum supported alignment of data from this allocator.
template<size_t BlockDataSize, size_t DataAlignment = 16>
class TBlockAllocator
{
public:
	// Constructor
	TBlockAllocator() = default;

	// Destructor - frees all the memory allocated by the allocator.
	~TBlockAllocator()
	{
		FreeAll();
	}

	// Frees all allocations made by the allocator.
	void FreeAll()
	{
		while (Tail)
		{
			FBlockHeader* Prev = Tail->Prev;
			FMemory::Free(Tail);
			Tail = Prev;
		}
	}

	// Allocates memory from the block allocator.
	// Size must be no larger than BlockSize.
	// Alignment must be a power of two and no larger than DataAlignment.
	inline void* Allocate(size_t Size, size_t Alignment)
	{
		ASSERT(Size <= BlockDataSize);
		ASSERT(Alignment <= DataAlignment);

		void* Allocation = Tail ? Tail->TryAllocate(Size, Alignment) : nullptr;
		if (LIKELY(Allocation))
		{
			return Allocation;
		}

		FBlockHeader* NewBlock = FBlockHeader::New();
		NewBlock->Prev = Tail;
		Tail = NewBlock;

		Allocation = NewBlock->TryAllocate(Size, Alignment);
		ASSERT(Allocation);
		return Allocation;
	}

	// Constructs and returns a new T into the memory returned by calling
	// Allocate(sizeof(T), alignof(T)).
	template<typename T, typename... ArgTypes> T* New(ArgTypes&&... Args)
	{
		return new (Allocate(sizeof(T), alignof(T))) T(Forward<ArgTypes>(Args)...);
	}

private:
	UE_NONCOPYABLE(TBlockAllocator);

	static inline size_t AlignDown(size_t Value, size_t Alignment)
	{
		return Value & ~(Alignment-1);
	}

	struct alignas(std::max<size_t>(DataAlignment, 8)) FBlockHeader
	{
		// The previous FBlock in the singly linked-list
		FBlockHeader* Prev = nullptr;
		// The number of unallocated bytes remaining in the block
		size_t Remaining = BlockDataSize;
		// <padding>
		// <data>

		// Allocates, constructs and returns a new block from FMemory::Malloc.
		static FBlockHeader* New()
		{
			void* Memory = FMemory::Malloc(sizeof(FBlockHeader) + BlockDataSize);
			return new (Memory) FBlockHeader;
		}

		// Attempts to sub-allocate with out of this block. Returns a pointer to
		// the sub-allocated memory on success, or nullptr on failure.
		inline void* TryAllocate(size_t Size, size_t Alignment)
		{
			size_t RemainingAligned = AlignDown(Remaining, Alignment);
			if (RemainingAligned < Size)
			{
				return nullptr;
			}
			void* Ptr = reinterpret_cast<std::byte*>(this) + sizeof(FBlockHeader) + BlockDataSize - RemainingAligned;
			Remaining = RemainingAligned - Size;
			return Ptr;
		}
	};

	static_assert(sizeof(FBlockHeader) % DataAlignment == 0);

	FBlockHeader* Tail = nullptr;
};

}
