// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DSP/AudioBufferSlotPool.h"

#include "HAL/PlatformMath.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/AlignmentTemplates.h"

namespace Audio
{
	namespace AudioBufferSlotPoolPrivate
	{
		// Far more than a page should ever hold, and small enough that the page size can't overflow.
		static constexpr int32 MaxSlotsPerPage = 1 << 16;
	}

	FAudioBufferSlotPages::FAudioBufferSlotPages(const SIZE_T InSlotBytes, const SIZE_T InPageBytes)
		: SlotBytes(Align(FMath::Max<SIZE_T>(InSlotBytes, 1), PLATFORM_CACHE_LINE_SIZE))
	{
		using namespace AudioBufferSlotPoolPrivate;

		checkf(InSlotBytes > 0, TEXT("A slot needs at least one byte."));
		SlotsPerPage = static_cast<int32>(FMath::Clamp<SIZE_T>(InPageBytes / SlotBytes, 1, MaxSlotsPerPage));

		// Starts "full", so the first Carve finds no slot until a page is added.
		NextSlotInPage = SlotsPerPage;
	}

	FAudioBufferSlotPages::~FAudioBufferSlotPages()
	{
		FreePages();
	}

	uint8* FAudioBufferSlotPages::AllocatePage() const
	{
		return static_cast<uint8*>(FMemory::Malloc(SlotBytes * SlotsPerPage, PLATFORM_CACHE_LINE_SIZE));
	}

	void FAudioBufferSlotPages::AddPage(uint8* InPage)
	{
		check(InPage != nullptr);
		// A new page replaces the current one as the carving target, so anything left in it would be stranded.
		check(Pages.IsEmpty() || NextSlotInPage == SlotsPerPage);
		Pages.Add(InPage);
		NextSlotInPage = 0;
	}

	int32 FAudioBufferSlotPages::Carve(const int32 InNumSlots, TArray<void*>& OutSlots)
	{
		check(InNumSlots >= 0);
		const int32 NumToCarve = Pages.IsEmpty() ? 0 : FMath::Min(InNumSlots, SlotsPerPage - NextSlotInPage);

		OutSlots.Reserve(OutSlots.Num() + NumToCarve);
		for (int32 Carved = 0; Carved < NumToCarve; ++Carved)
		{
			OutSlots.Add(Pages.Last() + SlotBytes * NextSlotInPage);
			++NextSlotInPage;
		}
		NumCarved += NumToCarve;
		return NumToCarve;
	}

	bool FAudioBufferSlotPages::Trim(const int32 InNumSlotsReturned)
	{
		// A slot still out would point into freed memory, so keep the pages rather than risk it.
		if (!ensureMsgf(InNumSlotsReturned == NumCarved, TEXT("Audio buffer slot pages can't trim: %d of %d carved slots are back."), InNumSlotsReturned, NumCarved))
		{
			return false;
		}

		FreePages();
		return true;
	}

	void FAudioBufferSlotPages::FreePages()
	{
		for (uint8* Page : Pages)
		{
			FMemory::Free(Page);
		}
		Pages.Reset();
		NextSlotInPage = SlotsPerPage;
		NumCarved = 0;
	}

	void FAudioBufferSlotCache::TakeExcess(const int32 InCap, TArray<void*>& OutExcess)
	{
		check(InCap >= 0);
		const int32 NumExcess = Slots.Num() - InCap;
		if (NumExcess <= 0)
		{
			return;
		}

		// The oldest go, so the slots freed most recently stay and are likeliest still in the CPU cache.
		OutExcess.Append(Slots.GetData(), NumExcess);
		Slots.RemoveAt(0, NumExcess, EAllowShrinking::No);
	}
}
