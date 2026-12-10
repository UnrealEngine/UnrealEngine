// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "HAL/Platform.h"
#include "Containers/Array.h"

#include <atomic>

namespace HarmonixMetasound::Analysis
{
	// A slot's position in an FSpmcAnalysisResultQueue: ring index plus the serial number that was stamped on the entry at capture time.
	// We can then detect when the ring wraps and a stored value has been overwritten.
	struct FBufferPosition
	{
		int32 Index{ -1 };
		uint32 Serial{ 0 };

		bool IsValid() const { return Index >= 0; }

		// True when the slot holds a different serial than this position expects, meaning the writer has lapped it.
		bool IsDiscontinuity(uint32 FoundSerial) const
		{
			return FoundSerial != Serial;
		}
	};

	template <typename T>
	class FSpmcAnalysisResultQueue
	{
	private:
		struct FEntry
		{
			uint32 SerialNumber{ 0 };
			mutable std::atomic_flag Locked = ATOMIC_FLAG_INIT;
			T Item;
		};

	public:
		using ItemType = T;

		class FReadCursor;
		class FScopedItemConsumeRef;
		class FScopedItemPeekRef;
		class FScopedItemWriteRef;

		class FReadCursor
		{
		public:
			FReadCursor()
				: Queue(nullptr)
			{
			}

			FReadCursor(FSpmcAnalysisResultQueue& InQueue)
				: Queue(&InQueue)
			{
				// The writer advances the serial before the index, so a cursor built mid write can
				// start one serial off.
				NextRead.Serial = InQueue.NextItemSerialNumber.load(std::memory_order_relaxed);
				NextRead.Index = InQueue.NextWritePos.load(std::memory_order_relaxed);
			}

			// The slot NumberAhead past the next read. Serials are handed out in strictly
			// increasing order, so the expected serial advances with the index.
			FBufferPosition PositionAhead(int32 NumberAhead) const
			{
				FBufferPosition Position = NextRead;
				Queue->IncrementIndex(Position.Index, NumberAhead);
				Position.Serial += static_cast<uint32>(NumberAhead);
				return Position;
			}

			FScopedItemConsumeRef ConsumeNext()
			{
				if (DataAvailable())
				{
					return FScopedItemConsumeRef(Queue->GetEntry(NextRead.Index), this);
				}
				return {};
			}

			FScopedItemPeekRef PeekNext() const
			{
				const FEntry* TheEntry = nullptr;
				if (DataAvailable())
				{
					TheEntry = Queue->GetEntry(NextRead.Index);
				}
				return FScopedItemPeekRef(TheEntry);
			}

			FScopedItemPeekRef PeekAhead(int32 NumberAhead) const
			{
				const FEntry* TheEntry = nullptr;
				if (NumDataAvailable() >= (1 + NumberAhead))
				{
					TheEntry = Queue->GetEntry(PositionAhead(NumberAhead).Index);
				}
				return FScopedItemPeekRef(TheEntry);
			}

			bool DataAvailable() const 
			{
				return Queue && NextRead.Index != Queue->NextWritePos.load(std::memory_order_relaxed);
			}

			int32 NumDataAvailable() const
			{
				if (!Queue)
				{
					return 0;
				}

				const int32 WritePos = Queue->NextWritePos.load(std::memory_order_relaxed);
				if (NextRead.Index == WritePos)
				{
					return 0;
				}

				if (NextRead.Index > WritePos)
				{
					return WritePos + (Queue->Items.Num() - NextRead.Index);
				}

				return WritePos - NextRead.Index;
			}

			const FSpmcAnalysisResultQueue* Queue;
			FBufferPosition NextRead;
		};

		class FScopedItemConsumeRef
		{
		public:
			FScopedItemConsumeRef()
				: Entry(nullptr)
				, ReadCursor(nullptr)
			{
			}

			FScopedItemConsumeRef(const FEntry* InEntry, FReadCursor* InReadCursor)
				: Entry(InEntry)
				, ReadCursor(InReadCursor)
			{
				if (!Entry)
				{
					return;
				}

				while (Entry->Locked.test_and_set())
				{}

				InReadCursor->NextRead.Serial = Entry->SerialNumber + 1;
				InReadCursor->Queue->IncrementIndex(InReadCursor->NextRead.Index);
			}

			FScopedItemConsumeRef(const FScopedItemConsumeRef& Other) = delete;
			FScopedItemConsumeRef(FScopedItemConsumeRef&& Other)
				: Entry(Other.Entry)
				, ReadCursor(Other.ReadCursor)
			{
				Other.Entry = nullptr;
			}
			FScopedItemConsumeRef& operator=(const FScopedItemConsumeRef& Other) = delete;

			~FScopedItemConsumeRef()
			{
				if (Entry)
				{
					check(Entry->Locked.test_and_set());
					Entry->Locked.clear();
				}
			}

			const T* operator->()
			{
				return Entry ? &Entry->Item : nullptr;
			}

			const T& operator*()
			{
				check(Entry);
				return (Entry->Item);
			}

			operator bool() const
			{
				return Entry != nullptr;
			}

			const FEntry* Entry;
			FReadCursor* ReadCursor;
		};

		class FScopedItemPeekRef
		{
		public:
			FScopedItemPeekRef()
				: Entry(nullptr)
			{
			}
			explicit FScopedItemPeekRef(const FEntry* InEntry)
				: Entry(InEntry)
			{
				if (!Entry)
				{
					return;
				}

				while (Entry->Locked.test_and_set())
				{
				}
			}
			FScopedItemPeekRef(const FScopedItemPeekRef& Other) = delete;
			FScopedItemPeekRef(FScopedItemPeekRef&& Other)
				: Entry(Other.Entry)
			{
				Other.Entry = nullptr;
			}
			FScopedItemPeekRef& operator=(const FScopedItemPeekRef& Other) = delete;
			// The right hand ref locks its slot before this releases ours, so never reassign to
			// the slot already held.
			FScopedItemPeekRef& operator=(FScopedItemPeekRef&& Other)
			{
				if (this != &Other)
				{
					Release();
					Entry = Other.Entry;
					Other.Entry = nullptr;
				}
				return *this;
			}

			void Release()
			{
				if (!Entry)
				{
					return;
				}
				check(Entry->Locked.test_and_set());
				Entry->Locked.clear();
				Entry = nullptr;
			}

			~FScopedItemPeekRef()
			{
				if (Entry)
				{
					check(Entry->Locked.test_and_set());
					Entry->Locked.clear();
				}
			}

			const T* operator->()
			{
				return Entry ? &Entry->Item : nullptr;
			}

			const T& operator*()
			{
				check(Entry);
				return (Entry->Item);
			}

			operator bool() const
			{
				return Entry != nullptr;
			}

			bool operator==(const FEntry& Other)
			{
				return &Other == Entry;
			}

			bool operator!=(const FEntry& Other)
			{
				return &Other != Entry;
			}

			const FEntry* Entry;
		};

		class FScopedItemWriteRef
		{
		public:
			FScopedItemWriteRef() = delete;
			FScopedItemWriteRef(FEntry& InEntry, FSpmcAnalysisResultQueue& InQueue)
				: Entry(InEntry)
				, Queue(InQueue)
			{
				while (Entry.Locked.test_and_set())
				{}
			}

			~FScopedItemWriteRef()
			{
				check(Entry.Locked.test_and_set());
				Entry.SerialNumber = Queue.NextItemSerialNumber.fetch_add(1, std::memory_order_relaxed);
				int32 NewWritePos = Queue.NextWritePos.load(std::memory_order_relaxed);
				Queue.IncrementIndex(NewWritePos);
				Queue.NextWritePos.store(NewWritePos, std::memory_order_relaxed);
				Entry.Locked.clear();
			}

			T* operator->()
			{
				return &Entry.Item;
			}

			T& operator*()
			{
				return Entry.Item;
			}

		private:
			FEntry& Entry;
			FSpmcAnalysisResultQueue& Queue;
		};

		// An unsized ring has no valid slot index, so a capacity is required.
		FSpmcAnalysisResultQueue() = delete;

		// One slot more than the capacity, so a full ring stays distinguishable from an empty one.
		FSpmcAnalysisResultQueue(int32 InitialItemCount)
		{
			check(InitialItemCount >= 0);
			Items.SetNum(InitialItemCount + 1);
		}

		int32 NumItems() const { return Items.Num() - 1; }

		// The index and serial the next write lands on.
		FBufferPosition GetNextWritePosition() const
		{
			return { NextWritePos.load(std::memory_order_relaxed), NextItemSerialNumber.load(std::memory_order_relaxed) };
		}

		// Slots holding a real entry, up to the ring capacity.
		// Counts on the serial not wrapping, good for about 133 days at 2.7ms an entry; make it 64 bit if that matters.
		int32 NumWrittenSlots() const
		{
			const uint32 Written = NextItemSerialNumber.load(std::memory_order_relaxed);
			if (Written >= static_cast<uint32>(NumItems()))
			{
				return NumItems();
			}
			// The writer bumps the serial before it publishes the index, so until the ring fills, trust the index too.
			const int32 Published = NextWritePos.load(std::memory_order_relaxed);
			return static_cast<int32>(Written) < Published ? static_cast<int32>(Written) : Published;
		}

		// A slot read without taking its lock. The item can be overwritten while it is read;
		// compare Serial against the position it was captured with to detect that.
		struct FUnlockedEntry
		{
			const T* Item{ nullptr };
			uint32 Serial{ 0 };
		};

		// Producer only: it is the only writer, so it reads its own slots without the lock.
		// It may already hold a slot's lock while it reads another, so a locked read here could deadlock.
		FUnlockedEntry GetEntryUnlocked(int32 Index) const
		{
			const FEntry* TheEntry = GetEntry(Index);
			return { &TheEntry->Item, TheEntry->SerialNumber };
		}

		// Copies a slot under its lock, so the copy is never torn, and returns its serial.
		// The producer holds that lock only while it writes, so this waits at most for one write.
		uint32 CopyLocked(int32 Index, T& OutItem) const
		{
			const FEntry* TheEntry = GetEntry(Index);
			while (TheEntry->Locked.test_and_set(std::memory_order_acquire))
			{}
			OutItem = TheEntry->Item;
			const uint32 Serial = TheEntry->SerialNumber;
			TheEntry->Locked.clear(std::memory_order_release);
			return Serial;
		}

		// Runs Fn on a slot's item under its lock, if the slot still holds the entry Pos was captured from.
		// For the producer amending something it already published, so no reader sees it half written.
		template <typename FuncType>
		bool ModifyIfValid(FBufferPosition Pos, FuncType&& Fn)
		{
			if (!Pos.IsValid())
			{
				return false;
			}
			FEntry* TheEntry = GetEntry(Pos.Index);
			while (TheEntry->Locked.test_and_set(std::memory_order_acquire))
			{}
			const bool bStillThere = TheEntry->SerialNumber == Pos.Serial;
			if (bStillThere)
			{
				Fn(TheEntry->Item);
			}
			TheEntry->Locked.clear(std::memory_order_release);
			return bStillThere;
		}

		int32 GetLastWriteIndex() const
		{
			int32 LastWritePos = NextWritePos.load(std::memory_order_relaxed) - 1;
			if (LastWritePos < 0)
			{
				LastWritePos = Items.Num() - 1;
			}
			return LastWritePos;
		;}

		// Locks and returns the newest entry. Carries no serial expectation: the newest entry
		// has nothing to be discontinuous with, and the serial cannot be read atomically with
		// the index anyway.
		FScopedItemPeekRef PeekLastWritten() const
		{
			return FScopedItemPeekRef(GetEntry(GetLastWriteIndex()));
		}

		SIZE_T GetAllocatedSize() const 
		{
			return sizeof(FSpmcAnalysisResultQueue<T>) + Items.GetAllocatedSize();
		}
		
		FScopedItemWriteRef GetNextAtomicWriteSlot()
		{
			return FScopedItemWriteRef(Items[NextWritePos.load(std::memory_order_relaxed)], *this);
		}

		void IncrementIndex(int32& Index, int32 NumberAhead = 1) const
		{
			int32 NewIndex = Index + NumberAhead;
			while (NewIndex >= Items.Num())
			{
				NewIndex -= Items.Num();
			}

			Index = NewIndex;
		}

		void DecrementIndex(int32& Index) const
		{
			if (Index == 0)
			{
				Index = Items.Num();
			}
			Index--;
		}

	private:
		// Unlocked. Callers must hold the slot lock, which is why this is not public.
		const FEntry* GetEntry(int32 Index) const
		{
			check(Index < Items.Num() && Index >= 0);
			return &Items[Index];
		}

		FEntry* GetEntry(int32 Index)
		{
			check(Index < Items.Num() && Index >= 0);
			return &Items[Index];
		}

		// Stamped onto each entry by the producer, read unlocked by a new cursor seeding its
		// expectation. Relaxed for the same reason as NextWritePos.
		std::atomic<uint32> NextItemSerialNumber{ 0 };
		// Written by the producer, read unlocked by consumers. Relaxed is enough: the entry
		// lock still provides the data visibility edge, so this only has to be a real load, once.
		std::atomic<int32> NextWritePos{ 0 };
		TArray<FEntry> Items;
	};
}