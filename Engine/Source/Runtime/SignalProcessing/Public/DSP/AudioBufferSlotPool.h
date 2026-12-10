// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/AllowShrinking.h"
#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CoreMiscDefines.h"

namespace Audio
{
	/**
	 * Fixed-size row slots carved from large pages, so steady-state rows cost no allocation. Slots aren't returned to the OS
	 * one by one: their pages go together, on Trim or destruction. Not thread safe; the shared pool that owns one locks
	 * around it, and allocates pages with AllocatePage outside that lock.
	 */
	class FAudioBufferSlotPages
	{
	public:
		UE_NONCOPYABLE(FAudioBufferSlotPages);

		/** InSlotBytes is rounded up to a cache line, so slots handed to different threads don't share one. */
		SIGNALPROCESSING_API FAudioBufferSlotPages(const SIZE_T InSlotBytes, const SIZE_T InPageBytes);
		SIGNALPROCESSING_API ~FAudioBufferSlotPages();

		/** Memory for one page, to hand to AddPage. Mallocs, so callers holding a lock should call it before taking it. */
		[[nodiscard]] SIGNALPROCESSING_API uint8* AllocatePage() const;

		/** Takes ownership of a page from AllocatePage. Only once Carve has used up the current one. */
		SIGNALPROCESSING_API void AddPage(uint8* InPage);

		/** Appends up to InNumSlots uncarved slots from pages already added, and returns how many it found. */
		SIGNALPROCESSING_API int32 Carve(const int32 InNumSlots, TArray<void*>& OutSlots);

		/** Frees every page, but only once all InNumSlotsReturned of the carved slots are back; otherwise it keeps them and fails. */
		SIGNALPROCESSING_API bool Trim(const int32 InNumSlotsReturned);

		[[nodiscard]] SIZE_T GetSlotBytes() const { return SlotBytes; }
		[[nodiscard]] int32 GetSlotsPerPage() const { return SlotsPerPage; }
		[[nodiscard]] int32 GetNumPages() const { return Pages.Num(); }
		[[nodiscard]] int32 GetNumCarved() const { return NumCarved; }

	private:
		void FreePages();

		SIZE_T SlotBytes = 0;
		int32 SlotsPerPage = 0;
		int32 NextSlotInPage = 0;
		int32 NumCarved = 0;
		TArray<uint8*> Pages;
	};

	/**
	 * A table's own stack of free slots, so a row write and free take no lock. Used only by the thread rendering the table,
	 * sweep included. Slots above a cap go back to the shared pool at each sweep, so a table doesn't hold on to its peak.
	 */
	class FAudioBufferSlotCache
	{
	public:
		UE_NONCOPYABLE(FAudioBufferSlotCache);
		FAudioBufferSlotCache() = default;

		~FAudioBufferSlotCache()
		{
			// Slots still here would be lost to the pool for good.
			ensure(Slots.IsEmpty());
		}

		/** A free slot, or null when the cache is empty and the caller has to refill it. */
		[[nodiscard]] void* Pop()
		{
			return Slots.IsEmpty() ? nullptr : Slots.Pop(EAllowShrinking::No);
		}

		void Push(void* InSlot)
		{
			Slots.Add(InSlot);
		}

		/** Adds slots handed over in bulk, for a refill. */
		void Append(const TArray<void*>& InSlots)
		{
			Slots.Append(InSlots);
		}

		/** Moves every slot above InCap into OutExcess, for the shared pool to take back. */
		SIGNALPROCESSING_API void TakeExcess(const int32 InCap, TArray<void*>& OutExcess);

		/** Moves every slot into OutSlots, when the table goes back to its pool. */
		void TakeAll(TArray<void*>& OutSlots)
		{
			OutSlots.Append(Slots);
			Slots.Reset();
		}

		[[nodiscard]] int32 Num() const { return Slots.Num(); }

	private:
		TArray<void*> Slots;
	};
}
