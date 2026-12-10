// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioBufferRowPool.h"

#include <atomic>

#include "Async/Fundamental/Scheduler.h"
#include "Containers/AllowShrinking.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/LockFreeList.h"
#include "DSP/AlignedBuffer.h"
#include "HAL/CriticalSection.h"
#include "HAL/IConsoleManager.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/PlatformMath.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "Misc/Timespan.h"
#include "SignalProcessingModule.h"
#include "Tasks/Task.h"
#include "Templates/AlignmentTemplates.h"
#include "Templates/Greater.h"

// Pages are charged here rather than to whichever generator's row happened to trigger a refill.
LLM_DEFINE_TAG(Audio_BufferPool, NAME_None, TEXT("Audio"));

namespace Audio::AudioBufferRowPool
{
	namespace Private
	{
		// Small enough that a row size nobody uses again strands little.
		static constexpr SIZE_T PageBytes = 32 * 1024;

		static std::atomic<int64> GPageBytesHeld { 0 };

#if !UE_BUILD_SHIPPING
		// Its own line, since every render thread bumps it.
		alignas(PLATFORM_CACHE_LINE_SIZE) static std::atomic<uint64> GSharedOps { 0 };
		alignas(PLATFORM_CACHE_LINE_SIZE) static std::atomic<uint64> GHeapFallbacks { 0 };
		static std::atomic<uint64> GLockWaits { 0 };
		static void NoteSharedOp()
		{
			GSharedOps.fetch_add(1, std::memory_order_relaxed);
		}
		static void NoteHeapFallback()
		{
			GHeapFallbacks.fetch_add(1, std::memory_order_relaxed);
		}
		static void NoteLockWait()
		{
			GLockWaits.fetch_add(1, std::memory_order_relaxed);
		}
#else // UE_BUILD_SHIPPING
		static void NoteSharedOp()
		{
		}
		static void NoteHeapFallback()
		{
		}
		static void NoteLockWait()
		{
		}
#endif // !UE_BUILD_SHIPPING

		// CPU pauses a take spends on another thread's carve before it falls back to the heap.
		static constexpr int32 MaxCarveWaitSpins = 64;

		static SIZE_T GetSlotBytes(const SIZE_T InNumBytes)
		{
			return Align(FMath::Max<SIZE_T>(InNumBytes, 1), PLATFORM_CACHE_LINE_SIZE);
		}

		static constexpr SIZE_T ListReserveBytes = static_cast<SIZE_T>(UE_AUDIO_BUFFER_ROW_RESERVE_MB_PER_SIZE) * 1024 * 1024;

		// Every list's range is a slice of this, so Free finds a row's list from its address with one divide.
		struct FReservation
		{
			FPlatformMemory::FPlatformVirtualMemoryBlock Block;
			uint8* Base = nullptr;
			SIZE_T Bytes = 0;
		};

		// Read by Free without the function-local static's guard.
		static std::atomic<FReservation*> GReservation { nullptr };

		static FReservation& GetReservation()
		{
			static FReservation* Reservation = []()
			{
				FReservation* New = new FReservation();
				// One page short of a multiple of 2 MB: some platforms back such a reservation with 2 MB pages, then fail any
				// commit smaller than that, whatever GetCommitAlignment says. Short rather than over, since others round a
				// reservation up to a power of two.
				New->Bytes = MaxRowSizes * ListReserveBytes - FPlatformMemory::FPlatformVirtualMemoryBlock::GetVirtualSizeAlignment();
				New->Block = FPlatformMemory::FPlatformVirtualMemoryBlock::AllocateVirtual(New->Bytes);
				New->Base = static_cast<uint8*>(New->Block.GetVirtualPointer());
				GReservation.store(New, std::memory_order_release);
				return New;
			}();
			return *Reservation;
		}

		/**
		 * Slot memory committed a page at a time from one reserved range, so Free can tell a pooled row by its address alone.
		 * Rows past the reservation come from the heap. No slot straddles a page, so a page whose slots are all free can be
		 * decommitted on its own.
		 */
		class FSlotStorage
		{
		public:
			FSlotStorage(const SIZE_T InSlotBytes, const int32 InListIndex)
				: SlotBytes(InSlotBytes)
				, CommitBytes(ChooseCommitBytes(InSlotBytes))
				, SlotsPerPage(static_cast<int32>(CommitBytes / InSlotBytes))
				, Block(GetReservation().Block)
				, Base(GetReservation().Base + static_cast<SIZE_T>(InListIndex) * ListReserveBytes)
				// The last list's slice is the reservation's short end.
				, MaxPages(static_cast<int32>(
					FMath::Min(ListReserveBytes, GetReservation().Bytes - static_cast<SIZE_T>(InListIndex) * ListReserveBytes) / CommitBytes))
				, Size(static_cast<SIZE_T>(MaxPages) * CommitBytes)
			{
			}

			/** Appends the slots of one more committed page, the lowest decommitted one first, or none once the reservation is used up. */
			void CarvePage(TArray<void*>& OutSlots)
			{
				int32 Page = INDEX_NONE;
				if (!DecommittedPages.IsEmpty())
				{
					Page = DecommittedPages.Pop(EAllowShrinking::No);
				}
				else if (NumPages < MaxPages)
				{
					Page = NumPages++;
					Committed.Add(false);
				}
				else
				{
					return;
				}

				uint8* const PageBase = Base + static_cast<SIZE_T>(Page) * CommitBytes;
				Block.Commit(PageBase - GetReservation().Base, CommitBytes);
				{
					// LLM doesn't track virtual memory commits, so each one is reported here. The reservation costs no memory.
					LLM_SCOPE_BYTAG(Audio_BufferPool);
					LLM_IF_ENABLED(FLowLevelMemTracker::Get().OnLowLevelAlloc(ELLMTracker::Default, PageBase, CommitBytes));
				}
				GPageBytesHeld.fetch_add(static_cast<int64>(CommitBytes), std::memory_order_relaxed);
				Committed[Page] = true;
				++NumCommitted;

				for (int32 Slot = 0; Slot < SlotsPerPage; ++Slot)
				{
					OutSlots.Add(PageBase + Slot * SlotBytes);
				}
			}

			[[nodiscard]] bool Contains(const void* InPtr) const
			{
				return reinterpret_cast<UPTRINT>(InPtr) - reinterpret_cast<UPTRINT>(Base) < Size;
			}

			[[nodiscard]] int32 GetNumCarved() const { return NumCommitted * SlotsPerPage; }
			[[nodiscard]] SIZE_T GetSlotBytes() const { return SlotBytes; }
			[[nodiscard]] int32 GetSlotsPerPage() const { return SlotsPerPage; }

			/** Pages ever carved, committed or not. Every slot's page index is below it. */
			[[nodiscard]] int32 GetNumPages() const { return NumPages; }

			[[nodiscard]] bool IsCommitted(const int32 InPage) const { return Committed[InPage]; }

			[[nodiscard]] int32 GetPageIndex(const uint8* InSlot) const
			{
				return static_cast<int32>(static_cast<SIZE_T>(InSlot - Base) / CommitBytes);
			}

			/** Takes a page whose every slot the caller holds out of service, so it can be decommitted outside the carve lock. */
			void Retire(const int32 InPage)
			{
				Committed[InPage] = false;
				--NumCommitted;
			}

			/** Decommits a retired page. Needs no lock: nobody else can reach its slots, or its bookkeeping until Release. */
			int64 Decommit(const int32 InPage)
			{
				uint8* const PageBase = Base + static_cast<SIZE_T>(InPage) * CommitBytes;
				LLM_IF_ENABLED(FLowLevelMemTracker::Get().OnLowLevelFree(ELLMTracker::Default, PageBase));
				Block.Decommit(PageBase - GetReservation().Base, CommitBytes);
				return static_cast<int64>(CommitBytes);
			}

			/** Makes a decommitted page available to carve again. */
			void Release(TConstArrayView<int32> InPages)
			{
				// Highest first, so the next carve pops the lowest and live rows stay packed at the bottom of the range.
				DecommittedPages.Append(InPages.GetData(), InPages.Num());
				DecommittedPages.Sort(TGreater<int32>());
			}

			/** Decommits every page, keeping the reservation. Only once every carved slot is back. */
			int64 FreeAll()
			{
				int64 Bytes = 0;
				for (int32 Page = 0; Page < NumPages; ++Page)
				{
					if (Committed[Page])
					{
						Bytes += Decommit(Page);
					}
				}
				NumPages = 0;
				NumCommitted = 0;
				Committed.Reset();
				DecommittedPages.Reset();
				return Bytes;
			}

		private:
			// The commit size that leaves the least behind after whole slots, as a share of the page, from the smallest that
			// holds a slot up to twice that.
			static SIZE_T ChooseCommitBytes(const SIZE_T InSlotBytes)
			{
				const SIZE_T Alignment = FPlatformMemory::FPlatformVirtualMemoryBlock::GetCommitAlignment();
				const SIZE_T Smallest = Align(FMath::Max(PageBytes, InSlotBytes), Alignment);
				SIZE_T Best = Smallest;
				for (SIZE_T Candidate = Smallest + Alignment; Candidate <= 2 * Smallest; Candidate += Alignment)
				{
					if ((Candidate % InSlotBytes) * Best < (Best % InSlotBytes) * Candidate)
					{
						Best = Candidate;
					}
				}
				return Best;
			}

			const SIZE_T SlotBytes;
			const SIZE_T CommitBytes;
			const int32 SlotsPerPage;
			FPlatformMemory::FPlatformVirtualMemoryBlock& Block;
			uint8* const Base;
			const int32 MaxPages;
			const SIZE_T Size;
			int32 NumPages = 0;
			int32 NumCommitted = 0;
			TArray<bool> Committed;
			TArray<int32> DecommittedPages;
		};

		// Pages the shared lists hold no row of are decommitted this often, so a spike's pages go back once it is over.
		static float ReclaimSecondsCVar = 1.0f;
		static FAutoConsoleVariableRef CVarReclaimSeconds(
			TEXT("au.AudioBuffer.RowPool.ReclaimSeconds"),
			ReclaimSecondsCVar,
			TEXT("How often the audio buffer row pool decommits pages with no row in use, off the render threads. 0 never does."),
			ECVF_Default);

		class FRowFreeList;

		struct FRegistry
		{
			// Lists[0, NumLists) are published by the release store of NumLists, so lookups need no lock.
			FRowFreeList* Lists[MaxRowSizes] = {};
			std::atomic<int32> NumLists { 0 };
			FCriticalSection AddLock;
			// Guarded by AddLock.
			bool bWarnedFull = false;
		};

		// Leaked, like the lists, so a row freed during static destruction still finds its list.
		// Read by the per-row paths without the function-local static's guard. Set before any list exists.
		static std::atomic<FRegistry*> GRegistry { nullptr };

		static FRegistry& GetRegistry()
		{
			static FRegistry* Registry = []()
			{
				FRegistry* New = new FRegistry();
				GRegistry.store(New, std::memory_order_release);
				return New;
			}();
			return *Registry;
		}

		// Null until the pool is first used, so with au.AudioBuffer.UseRowPool 0 from the start it's never built.
		static const FRegistry* FindRegistry()
		{
			return GRegistry.load(std::memory_order_acquire);
		}

		/**
		 * Free slots of one size. Pop and Push take no lock; only carving a page and trimming do. Never destroyed, so a row
		 * knows where to go back however late it is freed.
		 */
		class FRowFreeList
		{
		public:
			UE_NONCOPYABLE(FRowFreeList);

			FRowFreeList(const SIZE_T InSlotBytes, const int32 InIndex)
				: Storage(InSlotBytes, InIndex)
				, Index(InIndex)
			{
			}

			/** A free slot, or null when the storage is exhausted. */
			[[nodiscard]] uint8* Pop()
			{
				NoteSharedOp();
				uint8* Slot = FreeSlots.Pop();
				if (Slot == nullptr)
				{
					Slot = Refill();
				}
				if (Slot != nullptr)
				{
					NoteTaken(1);
				}
				return Slot;
			}

			void Push(uint8* InSlot)
			{
				NoteSharedOp();
				FreeSlots.Push(InSlot);
				NoteGiven(1);
			}

			/** Frees every page if no slot is out. A slot taken or given back while this drains just makes it fail. */
			bool Trim(int64& OutBytesFreed)
			{
				FScopeLock ReclaimScopeLock(&ReclaimLock);
				bReclaiming.store(true, std::memory_order_relaxed);
				ON_SCOPE_EXIT { bReclaiming.store(false, std::memory_order_relaxed); };
				FScopeLock ScopeLock(&CarveLock);
				OutBytesFreed = 0;

				const int32 NumCarved = Storage.GetNumCarved();
				if (NumCarved == 0)
				{
					return true;
				}

				DrainShared();
				if (Drained.Num() != NumCarved)
				{
					for (uint8* Slot : Drained)
					{
						FreeSlots.Push(Slot);
					}
					return false;
				}

				Drained.Empty();
				OutBytesFreed = Storage.FreeAll();
				GPageBytesHeld.fetch_sub(OutBytesFreed, std::memory_order_relaxed);
				NumOut.store(0, std::memory_order_relaxed);
				PeakOut.store(0, std::memory_order_relaxed);
				PreviousPeakOut = 0;
				return true;
			}

			/**
			 * Decommits the pages whose every slot is free in the shared lists, keeping free as many as were out at the peak of
			 * this interval or the last, over what is out now, so a load that comes back within a second or two doesn't carve.
			 */
			int64 Reclaim()
			{
				FScopeLock ReclaimScopeLock(&ReclaimLock);
				// Raised before CarveLock and held to the end, so a take that finds the lock held never waits behind this.
				bReclaiming.store(true, std::memory_order_relaxed);
				ON_SCOPE_EXIT { bReclaiming.store(false, std::memory_order_relaxed); };
				const int32 OutNow = NumOut.load(std::memory_order_relaxed);
				const int32 IntervalPeak = PeakOut.exchange(OutNow, std::memory_order_relaxed);
				const int32 ReserveSlots = FMath::Max(0, FMath::Max(IntervalPeak, PreviousPeakOut) - OutNow);
				PreviousPeakOut = IntervalPeak;
				Retired.Reset();
				{
					// Held while the lists are drained, so a take that finds them empty doesn't carve a page it doesn't need.
					FScopeLock ScopeLock(&CarveLock);
					DrainShared();
					const int32 NumPages = Storage.GetNumPages();
					const int32 SlotsPerPage = Storage.GetSlotsPerPage();
					PageSlots.Reset();
					PageSlots.SetNumZeroed(NumPages + 1);
					for (const uint8* Slot : Drained)
					{
						++PageSlots[Storage.GetPageIndex(Slot)];
					}

					// From the top of the range, since carving refills from the bottom.
					int32 Spare = Drained.Num() - ReserveSlots;
					for (int32 Page = NumPages - 1; Page >= 0 && Spare >= SlotsPerPage; --Page)
					{
						if (PageSlots[Page] == SlotsPerPage)
						{
							Storage.Retire(Page);
							Retired.Add(Page);
							PageSlots[Page] = 0;
							Spare -= SlotsPerPage;
						}
					}

					// Grouped by page, top page first, so the bottom pages' slots are handed out first and the top ones drain.
					int32 Offset = 0;
					for (int32 Page = NumPages; Page >= 0; --Page)
					{
						const int32 Count = PageSlots[Page];
						PageSlots[Page] = Offset;
						Offset += Count;
					}
					Kept.SetNumUninitialized(Offset, EAllowShrinking::No);
					for (uint8* Slot : Drained)
					{
						const int32 Page = Storage.GetPageIndex(Slot);
						if (Storage.IsCommitted(Page))
						{
							Kept[PageSlots[Page]++] = Slot;
						}
					}
					PushShared(Kept);
				}

				int64 BytesFreed = 0;
				for (const int32 Page : Retired)
				{
					BytesFreed += Storage.Decommit(Page);
				}
				if (!Retired.IsEmpty())
				{
					FScopeLock ScopeLock(&CarveLock);
					Storage.Release(Retired);
				}
				GPageBytesHeld.fetch_sub(BytesFreed, std::memory_order_relaxed);
				return BytesFreed;
			}

			[[nodiscard]] SIZE_T GetSlotBytes() const
			{
				return Storage.GetSlotBytes();
			}

			[[nodiscard]] int64 GetBytesOut() const
			{
				return static_cast<int64>(NumOut.load(std::memory_order_relaxed)) * static_cast<int64>(Storage.GetSlotBytes());
			}

			[[nodiscard]] int32 GetIndex() const
			{
				return Index;
			}

			[[nodiscard]] bool Contains(const void* InPtr) const
			{
				return Storage.Contains(InPtr);
			}

#if !UE_BUILD_SHIPPING
			void HoldAsReclaimForTest(const bool bInHold)
			{
				if (bInHold)
				{
					bReclaiming.store(true, std::memory_order_relaxed);
					CarveLock.Lock();
					DrainShared();
				}
				else
				{
					PushShared(Drained);
					Drained.Reset();
					bReclaiming.store(false, std::memory_order_relaxed);
					CarveLock.Unlock();
				}
			}
#endif // !UE_BUILD_SHIPPING

		private:
			/** Moves every slot in the shared lists to Drained. Call with CarveLock held. */
			void DrainShared()
			{
				Drained.Reset();
				FreeSlots.PopAll(Drained);
			}

			/** Gives slots back to the shared lists. The last one pushed is the first popped. */
			void PushShared(const TArray<uint8*>& InSlots)
			{
				for (uint8* Slot : InSlots)
				{
					FreeSlots.Push(Slot);
				}
			}

			uint8* Refill()
			{
				// A take never waits on the lock: it gets a heap row, which Free tells apart. A reclaim holds the lock while it
				// sorts every free slot of this size, at background priority. Anything else holding it is a carve, given a brief
				// spin, since where threads of equal priority aren't time-sliced, a longer one can keep the carver off its core.
				if (!CarveLock.TryLock())
				{
					int32 Spins = 0;
					do
					{
						if (bReclaiming.load(std::memory_order_relaxed) || Spins == MaxCarveWaitSpins)
						{
							NoteHeapFallback();
							return nullptr;
						}
						if (Spins++ == 0)
						{
							NoteLockWait();
						}
						FPlatformProcess::Yield();
					}
					while (!CarveLock.TryLock());
				}
				ON_SCOPE_EXIT { CarveLock.Unlock(); };

				// Another thread may have carved, or a reclaim given slots back, while this one waited.
				if (uint8* Slot = FreeSlots.Pop())
				{
					return Slot;
				}

				Carved.Reset();
				Storage.CarvePage(Carved);
				if (Carved.IsEmpty())
				{
					UE_CLOGF(!bWarnedExhausted, LogSignalProcessing, Warning,
						"Audio buffer row pool has used its %d MB of address space for rows of %llu slot bytes; the rest come from the heap.",
						UE_AUDIO_BUFFER_ROW_RESERVE_MB_PER_SIZE, static_cast<uint64>(Storage.GetSlotBytes()));
					bWarnedExhausted = true;
					return nullptr;
				}

				// Pushed back to front, so the next pops walk the page forwards.
				for (int32 SlotIndex = Carved.Num() - 1; SlotIndex > 0; --SlotIndex)
				{
					FreeSlots.Push(static_cast<uint8*>(Carved[SlotIndex]));
				}
				return static_cast<uint8*>(Carved[0]);
			}

			TLockFreePointerListUnordered<uint8, PLATFORM_CACHE_LINE_SIZE> FreeSlots;

			/** Slots leaving the shared lists. */
			void NoteTaken(const int32 InNumSlots)
			{
				const int32 Out = NumOut.fetch_add(InNumSlots, std::memory_order_relaxed) + InNumSlots;
				int32 Peak = PeakOut.load(std::memory_order_relaxed);
				while (Out > Peak && !PeakOut.compare_exchange_weak(Peak, Out, std::memory_order_relaxed))
				{
				}
			}

			void NoteGiven(const int32 InNumSlots)
			{
				NumOut.fetch_sub(InNumSlots, std::memory_order_relaxed);
			}

			// Slots out of the shared lists, and the most since the last reclaim. They size the reclaim's reserve from demand.
			std::atomic<int32> NumOut { 0 };
			std::atomic<int32> PeakOut { 0 };

			// Taken before CarveLock by Trim and Reclaim, so one can't run while the other has pages out of the storage's books.
			// Also guards Retired, Kept, PageSlots and PreviousPeakOut.
			FCriticalSection ReclaimLock;
			TArray<int32> Retired;
			TArray<uint8*> Kept;
			TArray<int32> PageSlots;
			int32 PreviousPeakOut = 0;

			// Guards everything below.
			FCriticalSection CarveLock;
			// Set while Reclaim or Trim holds CarveLock, so Refill can tell a long hold from a carve. A stale read only waits.
			std::atomic<bool> bReclaiming { false };
			FSlotStorage Storage;
			TArray<void*> Carved;
			TArray<uint8*> Drained;
			bool bWarnedExhausted = false;
			const int32 Index;
		};

		static FRowFreeList* Find(const FRegistry& InRegistry, const int32 InNumLists, const SIZE_T InSlotBytes)
		{
			for (int32 Index = 0; Index < InNumLists; ++Index)
			{
				if (InRegistry.Lists[Index]->GetSlotBytes() == InSlotBytes)
				{
					return InRegistry.Lists[Index];
				}
			}
			return nullptr;
		}

		static FRowFreeList* FindOrAddList(const SIZE_T InSlotBytes)
		{
			FRegistry& Registry = GetRegistry();
			if (FRowFreeList* List = Find(Registry, Registry.NumLists.load(std::memory_order_acquire), InSlotBytes))
			{
				return List;
			}

			FScopeLock ScopeLock(&Registry.AddLock);
			const int32 NumLists = Registry.NumLists.load(std::memory_order_relaxed);
			if (FRowFreeList* List = Find(Registry, NumLists, InSlotBytes))
			{
				return List;
			}
			if (NumLists >= MaxRowSizes)
			{
				UE_CLOGF(!Registry.bWarnedFull, LogSignalProcessing, Warning,
					"Audio buffer row pool serves %d row sizes; rows of %llu slot bytes come from the heap.", MaxRowSizes, static_cast<uint64>(InSlotBytes));
				Registry.bWarnedFull = true;
				return nullptr;
			}

			Registry.Lists[NumLists] = new FRowFreeList(InSlotBytes, NumLists);
			Registry.NumLists.store(NumLists + 1, std::memory_order_release);
			return Registry.Lists[NumLists];
		}

		static FAutoConsoleCommand TrimCommand(
			TEXT("au.AudioBuffer.RowPool.Trim"),
			TEXT("Frees the audio buffer row pool's pages, for every row size with no row in use."),
			FConsoleCommandDelegate::CreateLambda([]()
			{
				const int64 Freed = TrimAll();
				UE_LOGF(LogSignalProcessing, Display, "Audio buffer row pool: trimmed %lld KB, %lld KB still held.",
					Freed / 1024, GPageBytesHeld.load(std::memory_order_relaxed) / 1024);
			}));

		static FAutoConsoleCommand ReclaimCommand(
			TEXT("au.AudioBuffer.RowPool.Reclaim"),
			TEXT("Decommits the audio buffer row pool's pages that have no row in use, as its periodic reclaim does."),
			FConsoleCommandDelegate::CreateLambda([]()
			{
				const int64 Freed = Reclaim();
				UE_LOGF(LogSignalProcessing, Display, "Audio buffer row pool: reclaimed %lld KB, %lld KB still held.",
					Freed / 1024, GPageBytesHeld.load(std::memory_order_relaxed) / 1024);
			}));

		static std::atomic<bool> bReclaimInFlight { false };
#if !UE_BUILD_SHIPPING
		static std::atomic<uint64> GReclaimLaunches { 0 };
#endif // !UE_BUILD_SHIPPING
		static std::atomic<double> NextReclaimSeconds { 0.0 };
		// Held across claiming bReclaimInFlight and storing the task, so a second claimant can't race the store and
		// WaitForReclaim never misses a claimed reclaim.
		static FCriticalSection ReclaimTaskLock;
		static UE::Tasks::FTask ReclaimTask;
	}

	void* Allocate(const SIZE_T InNumBytes, const ERowSource InSource)
	{
		using namespace Private;

		FRowFreeList* List = InSource == ERowSource::Pool ? FindOrAddList(GetSlotBytes(InNumBytes)) : nullptr;
		if (uint8* Slot = List != nullptr ? List->Pop() : nullptr)
		{
			return Slot;
		}
		// Binned allocators put blocks of 8 bytes or less in an 8-aligned bin whatever alignment is asked for.
		return FMemory::Malloc(FMath::Max<SIZE_T>(InNumBytes, AUDIO_BUFFER_ALIGNMENT), AUDIO_BUFFER_ALIGNMENT);
	}

	void Free(void* InSamples)
	{
		using namespace Private;

		if (InSamples == nullptr)
		{
			return;
		}

		uint8* Row = static_cast<uint8*>(InSamples);
		// No registry means no pooled row yet, and no reservation to look in.
		if (const FRegistry* Registry = GRegistry.load(std::memory_order_acquire))
		{
			if (const FReservation* Reservation = GReservation.load(std::memory_order_acquire))
			{
				// A row below the reservation wraps to a huge index and fails the bound.
				const UPTRINT ListIndex = (reinterpret_cast<UPTRINT>(Row) - reinterpret_cast<UPTRINT>(Reservation->Base)) / ListReserveBytes;
				if (ListIndex < static_cast<UPTRINT>(Registry->NumLists.load(std::memory_order_acquire)))
				{
					FRowFreeList* List = Registry->Lists[ListIndex];
					if (List->Contains(Row))
					{
						List->Push(Row);
						return;
					}
				}
			}
		}
		FMemory::Free(InSamples);
	}

	int64 TrimAll()
	{
		using namespace Private;

		const FRegistry* Registry = FindRegistry();
		const int32 NumLists = Registry != nullptr ? Registry->NumLists.load(std::memory_order_acquire) : 0;
		int64 TotalFreed = 0;
		for (int32 Index = 0; Index < NumLists; ++Index)
		{
			int64 Freed = 0;
			Registry->Lists[Index]->Trim(Freed);
			TotalFreed += Freed;
		}
		return TotalFreed;
	}

	int64 Reclaim()
	{
		using namespace Private;

		const FRegistry* Registry = FindRegistry();
		const int32 NumLists = Registry != nullptr ? Registry->NumLists.load(std::memory_order_acquire) : 0;
		int64 TotalFreed = 0;
		for (int32 Index = 0; Index < NumLists; ++Index)
		{
			TotalFreed += Registry->Lists[Index]->Reclaim();
		}
		return TotalFreed;
	}

	void ReclaimIfDue()
	{
		using namespace Private;

		// Nothing to give back until the pool holds a page, which with au.AudioBuffer.UseRowPool 0 from the start is never.
		if (GPageBytesHeld.load(std::memory_order_relaxed) == 0)
		{
			return;
		}
		// Called every render block by every device, so the not-due path is a clock read and one relaxed load.
		const double Now = FPlatformTime::Seconds();
		double Next = NextReclaimSeconds.load(std::memory_order_relaxed);
		if (Now < Next)
		{
			return;
		}
		// Disabled still waits a second between looks at the cvar. One caller per interval wins, however many devices render.
		const float Interval = ReclaimSecondsCVar;
		if (!NextReclaimSeconds.compare_exchange_strong(Next, Now + (Interval > 0.f ? Interval : 1.0), std::memory_order_relaxed))
		{
			return;
		}
		// With no active workers the scheduler runs a launch inline, which would put the reclaim on the audio callback. Any
		// running scheduler has a background worker, and a reclaim queued behind other background work only runs late.
		if (Interval <= 0.f || LowLevelTasks::FScheduler::Get().GetNumWorkers() == 0)
		{
			return;
		}
		FScopeLock ScopeLock(&ReclaimTaskLock);
		if (bReclaimInFlight.exchange(true))
		{
			return;
		}
#if !UE_BUILD_SHIPPING
		GReclaimLaunches.fetch_add(1, std::memory_order_relaxed);
#endif // !UE_BUILD_SHIPPING
		ReclaimTask = UE::Tasks::Launch(UE_SOURCE_LOCATION, []()
		{
			(void)Reclaim();
			bReclaimInFlight.store(false);
		}, UE::Tasks::ETaskPriority::BackgroundLow);
	}

	bool WaitForReclaim(const FTimespan InTimeout)
	{
		UE::Tasks::FTask Task;
		{
			// Held elsewhere only across a launch.
			FScopeLock ScopeLock(&Private::ReclaimTaskLock);
			Task = Private::ReclaimTask;
		}
		// A reclaim no worker has started yet is retracted and run here, so only one stuck mid-run can time out.
		return Task.Wait(InTimeout);
	}

	namespace Private
	{
		static constexpr double ExitWaitSeconds = 5.0;

		// Audio devices are gone by OnExit, and modules and the task scheduler aren't yet, so a reclaim in flight can finish.
		static FDelayedAutoRegisterHelper GExitHook(EDelayedRegisterRunPhase::StartOfEnginePreInit, []()
		{
			FCoreDelegates::OnExit.AddLambda([]()
			{
				if (!WaitForReclaim(FTimespan::FromSeconds(ExitWaitSeconds)))
				{
					// Trim would wait on the same list locks. The pages go back with the process.
					UE_LOGF(LogSignalProcessing, Warning, "Audio buffer row pool: a reclaim was still running after %.0f s at exit; not trimming.",
						ExitWaitSeconds);
					return;
				}
				// Pools with a slot still out keep their pages; the pools themselves outlive this, for late returns.
				TrimAll();
			});
		});
	}

	int64 GetPageBytesHeld()
	{
		return Private::GPageBytesHeld.load(std::memory_order_relaxed);
	}

	int32 FindSource(const SIZE_T InNumBytes)
	{
		using namespace Private;
		FRowFreeList* List = FindOrAddList(GetSlotBytes(InNumBytes));
		return List != nullptr ? List->GetIndex() : INDEX_NONE;
	}

	void* AllocateFromSource(const int32 InSource, const SIZE_T InNumBytes)
	{
		using namespace Private;

		FRowFreeList* Owner = InSource != INDEX_NONE ? GRegistry.load(std::memory_order_relaxed)->Lists[InSource] : nullptr;
		checkSlow(Owner == nullptr || GetSlotBytes(InNumBytes) <= Owner->GetSlotBytes());
		uint8* Slot = Owner != nullptr ? Owner->Pop() : nullptr;
		if (UNLIKELY(Slot == nullptr))
		{
			return Allocate(InNumBytes, ERowSource::Heap);
		}
		return Slot;
	}

	int64 GetBytesOut()
	{
		using namespace Private;
		const FRegistry* Registry = FindRegistry();
		const int32 NumLists = Registry != nullptr ? Registry->NumLists.load(std::memory_order_acquire) : 0;
		int64 Bytes = 0;
		for (int32 Index = 0; Index < NumLists; ++Index)
		{
			Bytes += Registry->Lists[Index]->GetBytesOut();
		}
		return Bytes;
	}

	uint64 ConsumeSharedOps()
	{
#if !UE_BUILD_SHIPPING
		return Private::GSharedOps.exchange(0, std::memory_order_relaxed);
#else // UE_BUILD_SHIPPING
		return 0;
#endif // !UE_BUILD_SHIPPING
	}

	uint64 ConsumeHeapFallbacks()
	{
#if !UE_BUILD_SHIPPING
		return Private::GHeapFallbacks.exchange(0, std::memory_order_relaxed);
#else // UE_BUILD_SHIPPING
		return 0;
#endif // !UE_BUILD_SHIPPING
	}

	uint64 ConsumeLockWaits()
	{
#if !UE_BUILD_SHIPPING
		return Private::GLockWaits.exchange(0, std::memory_order_relaxed);
#else // UE_BUILD_SHIPPING
		return 0;
#endif // !UE_BUILD_SHIPPING
	}

#if !UE_BUILD_SHIPPING
	uint64 GetReclaimLaunchesForTest()
	{
		return Private::GReclaimLaunches.load(std::memory_order_relaxed);
	}

	void HoldAsReclaimForTest(const SIZE_T InNumBytes, const bool bInHold)
	{
		if (Private::FRowFreeList* List = Private::FindOrAddList(Private::GetSlotBytes(InNumBytes)))
		{
			List->HoldAsReclaimForTest(bInHold);
		}
	}
#endif // !UE_BUILD_SHIPPING
}
