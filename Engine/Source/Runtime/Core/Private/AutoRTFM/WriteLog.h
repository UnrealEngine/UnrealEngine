// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MemoryLocation.h"
#include "Utils.h"
#include <stdint.h>
#include <type_traits>

namespace AutoRTFM
{
	class FWriteLogEntry final
	{
		FMemoryLocation OriginalAndFlags;
		uintptr_t Copy;

	public:
		UE_AUTORTFM_FORCEINLINE FWriteLogEntry() = default;
		UE_AUTORTFM_FORCEINLINE FWriteLogEntry(const FWriteLogEntry&) = default;
		UE_AUTORTFM_FORCEINLINE FWriteLogEntry& operator=(const FWriteLogEntry&) = default;

		UE_AUTORTFM_FORCEINLINE FWriteLogEntry(void* Original, size_t Size, void* Copy) :
			OriginalAndFlags(Original), Copy(reinterpret_cast<uintptr_t>(Copy))
		{
			OriginalAndFlags.TopTag().Size = static_cast<uint16_t>(Size);
		}

		UE_AUTORTFM_FORCEINLINE FWriteLogEntry(FMemoryLocation OriginalAndFlags, void* Copy) :
			OriginalAndFlags(OriginalAndFlags), Copy(reinterpret_cast<uintptr_t>(Copy))
		{
		}
		
		template<unsigned int SIZE> UE_AUTORTFM_FORCEINLINE static FWriteLogEntry CreateSmall(void* Original)
		{
			static_assert(SIZE <= 8);

			FWriteLogEntry Entry;

			Entry.OriginalAndFlags = Original;

			// We store the 8-byte or less write log entry in the write log itself since it is small.
			uintptr_t Temp = 0;
			memcpy(&Temp, Original, SIZE);
			Entry.Copy = Temp;

			FMemoryLocationTag& Tag = Entry.OriginalAndFlags.TopTag();
			Tag.Size = SIZE;
			Tag.bIsSmall = 1;

			ASSERT(Tag.Size <= FMemoryLocationTag::MaxSize);

			return Entry;
		}

		UE_AUTORTFM_FORCEINLINE void* GetOriginal() const
		{
			return OriginalAndFlags.Get();
		}

		UE_AUTORTFM_FORCEINLINE void* GetCopy()
		{
			if (IsSmall())
			{
				return reinterpret_cast<void*>(&Copy);
			}
			else
			{
				return reinterpret_cast<void*>(Copy);
			}
		}

		UE_AUTORTFM_FORCEINLINE const void* GetCopy() const
		{
			if (IsSmall())
			{
				return reinterpret_cast<const void*>(&Copy);
			}
			else
			{
				return reinterpret_cast<const void*>(Copy);
			}
		}

		UE_AUTORTFM_FORCEINLINE size_t GetSize() const
		{
			return OriginalAndFlags.TopTag().Size;
		}

		UE_AUTORTFM_FORCEINLINE bool IsSmall() const
		{
			return OriginalAndFlags.TopTag().bIsSmall;
		}

		UE_AUTORTFM_FORCEINLINE bool IgnoreForValidation() const
		{
			return OriginalAndFlags.TopTag().bNoMemoryValidation;
		}
	};

    class FWriteLog final
    {
        struct FWriteLogEntryBucket final
        {
            static constexpr uint32_t BucketSize = 128;

			// Specify a constructor so that `Entries` below will be left uninitialized.
			explicit FWriteLogEntryBucket() {}

            FWriteLogEntry Entries[BucketSize];
            size_t Size = 0;
            FWriteLogEntryBucket* Next = nullptr;
            FWriteLogEntryBucket* Prev = nullptr;
        };

    public:
        void Push(FWriteLogEntry Entry)
        {
            if (nullptr == Start)
            {
                Start = new FWriteLogEntryBucket();
                Current = Start;
            }

            if (FWriteLogEntryBucket::BucketSize == Current->Size)
            {
                Current->Next = new FWriteLogEntryBucket();
				Current->Next->Prev = Current;
                Current = Current->Next;
            }

            Current->Entries[Current->Size++] = Entry;

            TotalSize++;
            return;
        }

        ~FWriteLog()
        {
            Reset();
        }

		template<bool IS_FORWARD, bool IS_CONST>
		struct TIterator final
		{
			using BucketType = std::conditional_t<IS_CONST, const FWriteLogEntryBucket, FWriteLogEntryBucket>;
			using EntryType = std::conditional_t<IS_CONST, const FWriteLogEntry, FWriteLogEntry>;

			explicit TIterator(BucketType* Bucket) : Bucket(Bucket) {}

			EntryType& operator*() const
			{
				return IS_FORWARD ? Bucket->Entries[Offset] : Bucket->Entries[Bucket->Size - Offset - 1];
			}

			void operator++()
			{
				Offset++;

				if (Offset == Bucket->Size)
				{
					Bucket = IS_FORWARD ? Bucket->Next : Bucket->Prev;
					Offset = 0;
				}
			}

			bool operator!=(const TIterator& Other) const
			{
				return (Other.Bucket != Bucket) || (Other.Offset != Offset);
			}

		private:
			BucketType* Bucket;
			size_t Offset = 0;
		};

		using Iterator = TIterator</* IS_FORWARD */ true, /* IS_CONST */ false>;
		using ReverseIterator = TIterator</* IS_FORWARD */ false, /* IS_CONST */ false>;
		using ConstIterator = TIterator</* IS_FORWARD */ true, /* IS_CONST */ true>;
		using ConstReverseIterator = TIterator</* IS_FORWARD */ false, /* IS_CONST */ true>;

		Iterator begin()
		{
			return Iterator(Start);
		}

		ConstIterator begin() const
		{
			return ConstIterator(Start);
		}

		ReverseIterator rbegin()
		{
			return ReverseIterator(Current);
		}

		ConstReverseIterator rbegin() const
		{
			return ConstReverseIterator(Current);
		}

		Iterator end()
		{
			return Iterator(nullptr);
		}

		ConstIterator end() const
		{
			return ConstIterator(nullptr);
		}

		ReverseIterator rend()
		{
			return ReverseIterator(nullptr);
		}

		ConstReverseIterator rend() const
		{
			return ConstReverseIterator(nullptr);
		}

        void Reset()
        {
            while (nullptr != Start)
            {
                FWriteLogEntryBucket* const Old = Start;
                Start = Start->Next;
                delete Old;
            }

            Current = nullptr;
            TotalSize = 0;
        }

        UE_AUTORTFM_FORCEINLINE bool IsEmpty() const { return 0 == TotalSize; }
		UE_AUTORTFM_FORCEINLINE size_t Num() const { return TotalSize; }
    private:

        FWriteLogEntryBucket* Start = nullptr;
        FWriteLogEntryBucket* Current = nullptr;
        size_t TotalSize = 0;
    };
}
