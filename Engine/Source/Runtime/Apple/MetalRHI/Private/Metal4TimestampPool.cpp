// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	Metal4TimestampPool.cpp: MetalRHI implementation for FMetal4TimestampPool.
=============================================================================*/

#include "Metal4TimestampPool.h"
#include "MetalDevice.h"
#include "MetalRHIPrivate.h"

#include <objc/message.h>
#include <objc/runtime.h>

FMetal4TimestampPool::FMetal4TimestampPool(FMetalDevice& InDevice)
	: Device(InDevice)
{
	const uint64 Frequency = Device.GetDevice()->queryTimestampFrequency();
	if (Frequency > 0)
	{
		TicksToCycles = (1.0 / static_cast<double>(Frequency)) / FPlatformTime::GetSecondsPerCycle64();
	}
	else
	{
		static bool bLoggedWarning = false;
		if (!bLoggedWarning)
		{
			UE_LOGF(LogMetal, Warning, "MTL4 queryTimestampFrequency() returned 0; GPU timings will be unavailable (timestamps fall back to CPU time).");
			bLoggedWarning = true;
		}
	}
}

FMetal4TimestampPool::~FMetal4TimestampPool()
{
}

FMetal4TimestampPool::FHeapPage* FMetal4TimestampPool::AllocatePage()
{
	MTL_SCOPED_AUTORELEASE_POOL;

	NS::SharedPtr<MTL4::CounterHeapDescriptor> Desc = NS::TransferPtr(MTL4::CounterHeapDescriptor::alloc()->init());
	Desc->setType(MTL4::CounterHeapTypeTimestamp);
	Desc->setCount(EntriesPerHeap);

	NS::Error* Error = nullptr;
	MTL4::CounterHeap* Heap = Device.GetDevice()->newCounterHeap(Desc.get(), &Error);
	if (!Heap)
	{
		static bool bLoggedWarning = false;
		if (!bLoggedWarning)
		{
			UE_LOG(LogMetal, Warning, TEXT("Failed to allocate MTL4 timestamp counter heap; GPU timings will be missing. Error: %s"),
				Error ? *NSStringToFString(Error->localizedDescription()) : TEXT("unknown"));
			bLoggedWarning = true;
		}
		return nullptr;
	}

	TUniquePtr<FHeapPage>& Page = Pages.Add_GetRef(MakeUnique<FHeapPage>());
	Page->Heap = NS::TransferPtr(Heap);
	PageLookup.Add(Heap, Page.Get());
	return Page.Get();
}

// Caller holds Mutex.
void FMetal4TimestampPool::RecyclePage(FHeapPage* Page)
{
	Page->Heap->invalidateCounterRange(NS::Range::Make(0, EntriesPerHeap));
	Page->NextIndex = 0;
	Page->bRetired = false;
	FreePages.Add(Page);
}

bool FMetal4TimestampPool::ReserveTimestamp(MTL4::CounterHeap*& OutHeap, uint32& OutIndex)
{
	FScopeLock Lock(&Mutex);

	if (!CurrentPage || CurrentPage->NextIndex == EntriesPerHeap)
	{
		if (CurrentPage)
		{
			if (CurrentPage->Outstanding == 0)
			{
				RecyclePage(CurrentPage);
			}
			else
			{
				CurrentPage->bRetired = true;
			}
		}

		if (FreePages.Num() > 0)
		{
			CurrentPage = FreePages.Pop();
		}
		else
		{
			CurrentPage = AllocatePage();
			if (!CurrentPage)
			{
				return false;
			}
		}
	}

	OutHeap = CurrentPage->Heap.get();
	OutIndex = CurrentPage->NextIndex++;
	CurrentPage->Outstanding++;
	return true;
}

void FMetal4TimestampPool::ResolveQueries(TArray<FMetal4TimestampQuery>& Queries)
{
	MTL_SCOPED_AUTORELEASE_POOL;
	FScopeLock Lock(&Mutex);

	TArray<uint64, TInlineAllocator<64>> Values;
	Values.SetNumZeroed(Queries.Num());

	// Resolve contiguous runs in one resolveCounterRange call each. Queries append in
	// reservation order, so same-heap consecutive indices are the common case.
	int32 RunStart = 0;
	while (RunStart < Queries.Num())
	{
		MTL4::CounterHeap* Heap = Queries[RunStart].Heap;
		if (!Heap)
		{
			++RunStart;
			continue;
		}

		int32 RunEnd = RunStart + 1;
		while (RunEnd < Queries.Num()
			&& Queries[RunEnd].Heap == Heap
			&& Queries[RunEnd].Index == Queries[RunEnd - 1].Index + 1)
		{
			++RunEnd;
		}
		const int32 RunLength = RunEnd - RunStart;

		NS::Data* Data = Heap->resolveCounterRange(NS::Range::Make(Queries[RunStart].Index, RunLength));
		if (Data)
		{
			check(Data->length() >= RunLength * sizeof(MTL4::TimestampHeapEntry));
			// resolveCounterRange returns immutable NSData (often _NSInlineData) with no mutableBytes selector.
			static const SEL BytesSelector = sel_registerName("bytes");
			const void* RawBytes = reinterpret_cast<const void* (*)(const void*, SEL)>(objc_msgSend)(Data, BytesSelector);
			const MTL4::TimestampHeapEntry* Entries = reinterpret_cast<const MTL4::TimestampHeapEntry*>(RawBytes);
			for (int32 QueryIdx = RunStart; QueryIdx < RunEnd; ++QueryIdx)
			{
				Values[QueryIdx] = FMath::TruncToInt64(static_cast<double>(Entries[QueryIdx - RunStart].timestamp) * TicksToCycles);
			}
		}

		// The run's values are copied out, so its page can be recycled once all of its queries have resolved.
		FHeapPage* Page = PageLookup.FindChecked(Heap);
		check(Page->Outstanding >= uint32(RunLength));
		Page->Outstanding -= RunLength;
		if (Page->Outstanding == 0 && Page->bRetired)
		{
			RecyclePage(Page);
		}

		RunStart = RunEnd;
	}

	// Values holds raw reads. Placeholders take their source's value. Relaxed timestamps grouped with a neighbour
	// can read back 0, as can a failed write; those borrow the nearest earlier value in this command buffer.
	uint64 LastWritten = 0;
	uint64 FirstWritten = 0;
	int32 NumLeadingUnwritten = 0;
	for (int32 QueryIdx = 0; QueryIdx < Queries.Num(); ++QueryIdx)
	{
		const FMetal4TimestampQuery& Query = Queries[QueryIdx];
		uint64 Value = Values[QueryIdx];
		if (!Query.Heap && Query.Index < uint32(Queries.Num()))
		{
			Value = Values[Query.Index];
		}

		if (Value != 0)
		{
			FirstWritten = FirstWritten != 0 ? FirstWritten : Value;
			LastWritten = Value;
			LastResolvedTimestamp = FMath::Max(LastResolvedTimestamp, Value);
		}
		else if (LastWritten != 0)
		{
			Value = LastWritten;
		}
		else
		{
			++NumLeadingUnwritten;
			continue;
		}

		if (Query.Target)
		{
			*Query.Target = Value;
		}
	}

	// The GPU profiler drops a 0 timestamp, which leaves the matching breadcrumb scope open forever. Leading
	// unwritten queries take the first written value; with nothing written, the latest time on the queue.
	// Timestamps are in CPU cycles, so before anything has resolved the current time stands in, and is kept so
	// later command buffers stay in order.
	if (NumLeadingUnwritten > 0)
	{
		if (FirstWritten == 0 && LastResolvedTimestamp == 0)
		{
			LastResolvedTimestamp = FPlatformTime::Cycles64();
		}
		const uint64 LeadingValue = FirstWritten != 0 ? FirstWritten : LastResolvedTimestamp;
		for (int32 QueryIdx = 0; QueryIdx < NumLeadingUnwritten; ++QueryIdx)
		{
			if (uint64* Target = Queries[QueryIdx].Target)
			{
				*Target = LeadingValue;
			}
		}
	}

	Queries.Reset();
}
