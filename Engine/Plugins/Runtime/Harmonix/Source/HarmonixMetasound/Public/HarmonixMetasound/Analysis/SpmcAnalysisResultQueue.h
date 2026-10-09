// Copyright Epic Games, Inc. All Rights Reserved.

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
		int32 Serial{ -1 };

		bool IsValid() const { return Index >= 0; }
		void Invalidate() { Index = -1; Serial = -1; }

		// True once a read has established which serial to expect at this slot.
		bool HasSerial() const { return Serial != -1; }

		// True when the slot holds a different serial than this position expects, meaning the writer has lapped it.
		bool IsDiscontinuity(int32 FoundSerial) const
		{
			return HasSerial() && FoundSerial != Serial;
		}
	};

	template <typename T>
	class FSpmcAnalysisResultQueue
	{
	private:
		struct FEntry
		{
			int32 SerialNumber{ -1 };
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
				NextRead.Index = InQueue.GetNextWriteIndex();
			}

			// The slot NumberAhead past the next read. Serials are handed out in strictly
			// increasing order, so the expected serial advances with the index.
			FBufferPosition PositionAhead(int32 NumberAhead) const
			{
				FBufferPosition Position = NextRead;
				Queue->IncrementIndex(Position.Index, NumberAhead);
				if (Position.HasSerial())
				{
					Position.Serial += NumberAhead;
				}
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

			FScopedItemPeekRef PeekNext()
			{
				const FEntry* TheEntry = nullptr;
				if (DataAvailable())
				{
					TheEntry = Queue->GetEntry(NextRead.Index);
				}
				return FScopedItemPeekRef(TheEntry, NextRead);
			}

			FScopedItemPeekRef PeekAhead(int32 NumberAhead)
			{
				const FEntry* TheEntry = nullptr;
				FBufferPosition Position;
				if (NumDataAvailable() >= (1 + NumberAhead))
				{
					Position = PositionAhead(NumberAhead);
					TheEntry = Queue->GetEntry(Position.Index);
				}
				return FScopedItemPeekRef(TheEntry, Position);
			}

			void PeekAhead(int32 NumberAhead, FScopedItemPeekRef& Target)
			{
				Target.Release();
				if (NumDataAvailable() < (1 + NumberAhead))
				{
					return;
				}

				const FBufferPosition Position = PositionAhead(NumberAhead);
				Target.ConnectTo(Queue->GetEntry(Position.Index), Position);
			}

			bool DataAvailable() const 
			{
				return Queue && NextRead.Index != Queue->NextWritePos;
			}

			int32 NumDataAvailable() const
			{
				if (!Queue)
				{
					return 0;
				}

				const int32 WritePos = Queue->NextWritePos;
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

				DiscontinuityDetectedInLastRead = InReadCursor->NextRead.IsDiscontinuity(Entry->SerialNumber);

				// The < 0 guards counter overflow, not the sentinel: a wrapped serial goes negative.
				InReadCursor->NextRead.Serial = Entry->SerialNumber + 1;
				if (InReadCursor->NextRead.Serial < 0)
				{
					InReadCursor->NextRead.Serial = 0;
				}
				InReadCursor->Queue->IncrementIndex(InReadCursor->NextRead.Index);
			}

			FScopedItemConsumeRef(const FScopedItemConsumeRef& Other) = delete;
			FScopedItemConsumeRef(FScopedItemConsumeRef&& Other)
				: DiscontinuityDetectedInLastRead(Other.DiscontinuityDetectedInLastRead)
				, Entry(Other.Entry)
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

			bool DiscontinuityDetectedInLastRead{ false };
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
			FScopedItemPeekRef(const FEntry* InEntry, FBufferPosition Expected)
				: Entry(InEntry)
			{
				if (!Entry)
				{
					return;
				}

				while (Entry->Locked.test_and_set())
				{
				}

				DiscontinuityDetectedInLastRead = Expected.IsDiscontinuity(Entry->SerialNumber);
			}
			FScopedItemPeekRef(const FScopedItemPeekRef& Other) = delete;
			FScopedItemPeekRef(FScopedItemPeekRef&& Other)
				: DiscontinuityDetectedInLastRead(Other.DiscontinuityDetectedInLastRead)
				, Entry(Other.Entry)
			{
				Other.Entry = nullptr;
			}
			FScopedItemPeekRef& operator=(const FScopedItemPeekRef& Other) = delete;

			void Release()
			{
				if (!Entry)
				{
					return;
				}
				check(Entry->Locked.test_and_set());
				Entry->Locked.clear();
				Entry = nullptr;
				DiscontinuityDetectedInLastRead = false;
			}

			void ConnectTo(const FEntry* InEntry, FBufferPosition Expected)
			{
				Release();
				Entry = InEntry;

				while (Entry->Locked.test_and_set())
				{
				}

				DiscontinuityDetectedInLastRead = Expected.IsDiscontinuity(Entry->SerialNumber);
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

			bool DiscontinuityDetectedInLastRead{ false };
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
				Entry.SerialNumber = Queue.NextItemSerialNumber++;
				Queue.IncrementIndex(Queue.NextWritePos);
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

		FSpmcAnalysisResultQueue()
		{}
		FSpmcAnalysisResultQueue(int32 InitialItemCount)
		{
			Items.SetNum(InitialItemCount + 1);
		}
			
		void SetNumItems(int32 NumItems)
		{
			Items.SetNum(NumItems + 1);
		}
		int32 NumItems() const { return Items.Num() - 1; }

		int32 GetNextWriteIndex() const { return NextWritePos; }
		int32 GetLastWriteIndex() const
		{
			int32 LastWritePos = NextWritePos - 1;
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
			FBufferPosition Position;
			Position.Index = GetLastWriteIndex();
			return PeekAt(Position);
		}

		SIZE_T GetAllocatedSize() const 
		{
			return sizeof(FSpmcAnalysisResultQueue<T>) + Items.GetAllocatedSize();
		}
		
		FScopedItemWriteRef GetNextAtomicWriteSlot()
		{
			return FScopedItemWriteRef(Items[NextWritePos], *this);
		}

		void IncrementIndex(int32& Index, int32 NumberAhead = 1) const
		{
			int32 NewIndex = Index + NumberAhead;
			while (NewIndex >= Items.Num())
			{
				NewIndex -= Items.Num();
			}

			// Single store: NextWritePos is read unlocked by consumers, so it must never be
			// observable above the last valid index.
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
		// Locks the slot at Position and reports a discontinuity when it no longer holds the
		// serial Position was captured with.
		FScopedItemPeekRef PeekAt(FBufferPosition Position) const
		{
			if (!Position.IsValid())
			{
				return {};
			}
			return FScopedItemPeekRef(GetEntry(Position.Index), Position);
		}

		// Unlocked. Callers must hold the slot lock, which is why this is not public.
		const FEntry* GetEntry(int32 Index) const
		{
			check(Index < Items.Num() && Index >= 0);
			return &Items[Index];
		}

		int32 NextItemSerialNumber{ 0 };
		int32 NextWritePos{ 0 };
		TArray<FEntry> Items;
	};
}