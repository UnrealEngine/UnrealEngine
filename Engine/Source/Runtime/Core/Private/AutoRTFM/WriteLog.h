// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM/AutoRTFM.h"
#include "HAL/Platform.h"
#include "Utils.h"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdint.h>

namespace AutoRTFM
{
	struct FWriteLogEntry final
	{
		// Number of bits used by the FWriteLog to represent a write's size.
		static constexpr size_t SizeBits = 15;

		// The maximum size for a single write log entry.
		// Split into multiple entries if the write is too large.
		static constexpr size_t MaxSize = (1u << SizeBits) - 1;

		// The address of the write.
		std::byte* LogicalAddress = nullptr;
		
		// A pointer to the original data before the write occurred.
		std::byte* Data = nullptr;
		
		// The size of the write in bytes. Must be smaller than MaxSize.
		// If the write exceeds MaxSize, then the write must be split into
		// multiple entries.
		size_t Size = 0;
		
		// If true, then this write will not be considered by the AutoRTFM
		// memory validator.
		bool bNoMemoryValidation = false;
	};

	// FWriteLog holds an ordered list of write records which can be iterated
	// forwards and backwards.
	class FWriteLog final
	{
		struct TRecord
		{
			uintptr_t Address             : 48;
			uintptr_t bNoMemoryValidation : 1;
			uintptr_t Size                : 15;
		};
		static_assert(sizeof(uintptr_t) == 8, "assumption: a pointer is 8 bytes");
		static_assert(sizeof(TRecord) == 8);

		struct FBlock final
		{
			// ┌────────┬────┬────┬────┬────┬────────────────┬────┬────┬────┬────┐
			// │ FBlock │ R₀ │ R₁ │ R₂ │ R₃ │->            <-│ D₃ │ D₂ │ D₁ │ D₀ │
			// └────────┴────┴────┴────┴────┴────────────────┴────┴────┴────┴────┘
			//          ^                   ^                ^                   ^
			//    Head().Record       Tail().Record    Tail().Data         Head().Data
			// Where:
			//   Rₙ = Record n, Dₙ = Data n

			// Size of a heap-allocated block, excluding the FBlock struct header.
			static constexpr size_t DefaultRecordsAndDataSize = 2048;

			// Pointers to a write log record and its corresponding data.
			struct FEntryPtrs
			{
				TRecord* Record = nullptr;
				std::byte* Data = nullptr;
			};

			// Constructor
			// RecordsAndDataSize is the total size of the block, excluding the FBlock struct header
			// (the memory size for the write records and data)
			FBlock(size_t RecordsAndDataSize) 
				: RecordsAndDataSize(RecordsAndDataSize)
			{ 
				TailPtrs = Head();
			}

			// Allocate performs a heap allocation of a new block.
			// RecordsAndDataSize is the total size of the block, excluding the FBlock struct header
			// (the memory size for the write records and data)
			static FBlock* Allocate(size_t RecordsAndDataSize)
			{
				std::byte* Memory = new std::byte[sizeof(FBlock) + RecordsAndDataSize];
				return new (Memory) FBlock(RecordsAndDataSize);
			}

			// Free releases the heap-allocated memory for this block.
			// Note: This block must have been allocated with a call to Allocate().
			void Free()
			{
				delete [] reinterpret_cast<std::byte*>(this);
			}

			// Returns the address of the first record.
			UE_AUTORTFM_FORCEINLINE TRecord* FirstRecord() { return reinterpret_cast<TRecord*>(reinterpret_cast<std::byte*>(this) + sizeof(FBlock)); }
			// Returns the address of the first record.
			UE_AUTORTFM_FORCEINLINE TRecord const * FirstRecord() const { return reinterpret_cast<const TRecord*>(reinterpret_cast<std::byte const *>(this) + sizeof(FBlock)); }

			// Returns true if the block has no entries.
			UE_AUTORTFM_FORCEINLINE bool IsEmpty()
			{
				return FirstRecord() == TailPtrs.Record;
			}

			// Attempts to add the entry into this block by copying the entry's data and creating a
			// new record.
			// Returns true if the entry was added, or false if the block does not have the capacity
			// for the entry.
			UE_AUTORTFM_FORCEINLINE bool Push(FWriteLogEntry Entry)
			{
				AssertIsValid(TailPtrs);

				if (reinterpret_cast<std::byte*>(TailPtrs.Record + 1) > TailPtrs.Data - Entry.Size)
				{
					return false;
				}

				TailPtrs.Record->Address = reinterpret_cast<uintptr_t>(Entry.LogicalAddress);
				TailPtrs.Record->Size = Entry.Size;
				TailPtrs.Record->bNoMemoryValidation = Entry.bNoMemoryValidation;
				TailPtrs.Record++;

				TailPtrs.Data -= Entry.Size;
				memcpy(TailPtrs.Data, Entry.Data, Entry.Size);
				AssertIsValid(TailPtrs);
				return true;
			}

			// Returns the record and data pointers to the first entry in the block.
			UE_AUTORTFM_FORCEINLINE FEntryPtrs Head()
			{
				FEntryPtrs Ptrs;
				Ptrs.Record = FirstRecord();
				Ptrs.Data = reinterpret_cast<std::byte*>(FirstRecord()) + RecordsAndDataSize;
				return Ptrs;
			}

			// Returns the record and data pointers to the last entry in the block.
			UE_AUTORTFM_FORCEINLINE FEntryPtrs Tail()
			{
				return TailPtrs;
			}

			// Asserts tha the pointers in Ptrs are within bounds for this block.
			UE_AUTORTFM_FORCEINLINE void AssertIsValid(FEntryPtrs Ptrs) const
			{
#if UE_BUILD_DEBUG
				ASSERT(FirstRecord() <= Ptrs.Record);
				ASSERT(reinterpret_cast<const std::byte*>(Ptrs.Record) <= Ptrs.Data);
				ASSERT(Ptrs.Data <= reinterpret_cast<const std::byte*>(FirstRecord()) + RecordsAndDataSize);
#endif
			}

			// The size in bytes of the block's records and data (total size - sizeof(FBlock)).
			size_t const RecordsAndDataSize;
			// The next block in the linked list.
			FBlock* NextBlock = nullptr;
			// The previous block in the linked list.
			FBlock* PrevBlock = nullptr;
			// The pointers to one-past the last entry in the block.
			FEntryPtrs TailPtrs;

		private:
			~FBlock() = delete;
		};

	public:
		// Constructor
		FWriteLog()
		{
			new(HeadBlockMemory) FBlock(HeadBlockSize - sizeof(FBlock));
		}

		// Destructor
		~FWriteLog()
		{
			Reset();
		}

		// Adds the write log entry to the log.
		// The log will make a copy of the FWriteLogEntry's data.
		void Push(FWriteLogEntry Entry)
		{
			ASSERT(Entry.Size <= FWriteLogEntry::MaxSize);
			ASSERT((reinterpret_cast<uintptr_t>(Entry.LogicalAddress) & 0xffff0000'00000000) == 0);

			if (UNLIKELY(!TailBlock->Push(Entry)))
			{
				const size_t RecordsAndDataSize = std::max(Entry.Size + sizeof(TRecord), FBlock::DefaultRecordsAndDataSize);
				FBlock* NewBlock = FBlock::Allocate(RecordsAndDataSize);
				NewBlock->PrevBlock = TailBlock;
				TailBlock->NextBlock = NewBlock;
				TailBlock = NewBlock;

				const bool bAdded = NewBlock->Push(Entry);
				ASSERT(bAdded);
			}

			NumEntries++;
			TotalSizeBytes += Entry.Size;
		}

		// Iterator for enumerating the writes of the log.
		template<bool IS_FORWARD>
		struct TIterator final
		{
			TIterator() = default;

			TIterator(FBlock* Block) : Block(Block)
			{
				Ptrs = IS_FORWARD ? Block->Head() : Block->Tail();
				Progress();
			}

			// Returns the entry at the current iterator's position.
			FWriteLogEntry operator*() const
			{
				return Current;
			}

			// Progresses the iterator to the next entry
			void operator++()
			{
				Progress();
			}

			// Inequality operator
			bool operator!=(const TIterator& Other) const
			{
				return (Other.Block != Block) || (Other.Ptrs.Record != Ptrs.Record);
			}

		private:
			// Assigns the current write log entry to Current and progresses the iterator to the
			// next entry in the log. If the iterator progresses beyond the start or end of the log
			// then the iterator is reset.
			void Progress()
			{
				Block->AssertIsValid(Ptrs);

				if constexpr (IS_FORWARD)
				{
					if (Ptrs.Record == Block->TailPtrs.Record)
					{
						Block = Block->NextBlock;
						if (!Block)
						{
							// Progressed beyond the end of the log.
							Reset();
							return;
						}

						Ptrs = Block->Head();
					}

					Ptrs.Data -= Ptrs.Record->Size;
					SetCurrent();
					Ptrs.Record++;
				}
				else
				{
					if (Ptrs.Record == Block->FirstRecord())
					{
						Block = Block->PrevBlock;
						// Note: Only the head block is fixed size, and may not contain any entries.
						if (!Block || Block->IsEmpty())
						{
							// Progressed beyond the start of the log.
							Reset();
							return;
						}
						Ptrs = Block->Tail();
					}

					Ptrs.Record--;
					SetCurrent();
					Ptrs.Data += Current.Size;
				}
				
				Block->AssertIsValid(Ptrs);
			}

			// Assigns to Current the entry this iterator currently points to.
			UE_AUTORTFM_FORCEINLINE void SetCurrent()
			{
				Current.LogicalAddress = reinterpret_cast<std::byte*>(Ptrs.Record->Address);
				Current.Data = Ptrs.Data;
				Current.Size = Ptrs.Record->Size;
				Current.bNoMemoryValidation = Ptrs.Record->bNoMemoryValidation;
			}

			// Resets the iterator (compares equal to the write log's end())
			UE_AUTORTFM_FORCEINLINE void Reset()
			{
				Block = nullptr;
				Ptrs = {};
				Current = {};
			}

			FBlock* Block = nullptr;
			FBlock::FEntryPtrs Ptrs;
			FWriteLogEntry Current;
		};

		using Iterator = TIterator</* IS_FORWARD */ true>;
		using ReverseIterator = TIterator</* IS_FORWARD */ false>;

		Iterator begin() const { return Iterator(HeadBlock); }
		ReverseIterator rbegin() const { return ReverseIterator(TailBlock); }
		Iterator end() const { return Iterator(); }
		ReverseIterator rend() const { return ReverseIterator(); }

		// Resets the write log to its initial state, freeing any allocated memory.
		void Reset()
		{
			// Skip HeadBlock, which is held as part of this structure.
			FBlock* Block = HeadBlock->NextBlock; 
			while (nullptr != Block)
			{
				FBlock* const Next = Block->NextBlock;
				Block->Free();
				Block = Next;
			}
			new(HeadBlockMemory) FBlock(HeadBlockSize - sizeof(FBlock));
			HeadBlock = reinterpret_cast<FBlock*>(HeadBlockMemory);
			TailBlock = reinterpret_cast<FBlock*>(HeadBlockMemory);
			NumEntries = 0;
			TotalSizeBytes = 0;
		}

		// Returns true if the log holds no entries.
		UE_AUTORTFM_FORCEINLINE bool IsEmpty() const { return 0 == NumEntries; }

		// Return the number of entries in the log.
		UE_AUTORTFM_FORCEINLINE size_t Num() const { return NumEntries; }

		// Return the total size in bytes for all entries in the log.
		UE_AUTORTFM_FORCEINLINE size_t TotalSize() const { return TotalSizeBytes; }

	private:
		static constexpr size_t HeadBlockSize = 256;
		FBlock* HeadBlock = reinterpret_cast<FBlock*>(HeadBlockMemory);
		FBlock* TailBlock = reinterpret_cast<FBlock*>(HeadBlockMemory);
		size_t NumEntries = 0;
		size_t TotalSizeBytes = 0;
		alignas(alignof(FBlock)) std::byte HeadBlockMemory[HeadBlockSize];
	};
}
