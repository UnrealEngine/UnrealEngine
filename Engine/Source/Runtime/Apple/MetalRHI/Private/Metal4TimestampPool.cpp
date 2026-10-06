// Copyright Epic Games, Inc. All Rights Reserved.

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
			UE_LOGF(LogMetal, Warning, "MTL4 queryTimestampFrequency() returned 0; all GPU timestamps will resolve to 0.");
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
			UE_LOGF(LogMetal, Warning, "Failed to allocate MTL4 timestamp counter heap; GPU timings will be missing. Error: %ls",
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

	// Resolve contiguous runs in one resolveCounterRange call each. Queries append in
	// reservation order, so same-heap consecutive indices are the common case.
	int32 RunStart = 0;
	while (RunStart < Queries.Num())
	{
		if (!Queries[RunStart].Heap)
		{
			*Queries[RunStart].Target = 0;
			++RunStart;
			continue;
		}

		int32 RunEnd = RunStart + 1;
		while (RunEnd < Queries.Num()
			&& Queries[RunEnd].Heap == Queries[RunStart].Heap
			&& Queries[RunEnd].Index == Queries[RunEnd - 1].Index + 1)
		{
			++RunEnd;
		}

		NS::Data* Data = Queries[RunStart].Heap->resolveCounterRange(NS::Range::Make(Queries[RunStart].Index, RunEnd - RunStart));
		if (Data)
		{
			check(Data->length() >= (RunEnd - RunStart) * sizeof(MTL4::TimestampHeapEntry));
			// resolveCounterRange returns immutable NSData (often _NSInlineData) with no mutableBytes selector.
			static const SEL BytesSelector = sel_registerName("bytes");
			const void* RawBytes = reinterpret_cast<const void* (*)(const void*, SEL)>(objc_msgSend)(Data, BytesSelector);
			const MTL4::TimestampHeapEntry* Entries = reinterpret_cast<const MTL4::TimestampHeapEntry*>(RawBytes);
			for (int32 QueryIdx = RunStart; QueryIdx < RunEnd; ++QueryIdx)
			{
				*Queries[QueryIdx].Target = FMath::TruncToInt64(static_cast<double>(Entries[QueryIdx - RunStart].timestamp) * TicksToCycles);
			}
		}

		RunStart = RunEnd;
	}

	// The GPU profiler drops a 0 timestamp, which leaves the matching breadcrumb scope open forever.
	// Borrow the nearest written timestamp in this command buffer for skipped or unwritten slots.
	uint64 LastWritten = 0;
	int32 NumLeadingUnwritten = 0;
	for (const FMetal4TimestampQuery& Query : Queries)
	{
		if (*Query.Target != 0)
		{
			LastWritten = *Query.Target;
		}
		else if (LastWritten != 0)
		{
			*Query.Target = LastWritten;
		}
		else
		{
			++NumLeadingUnwritten;
		}
	}
	if (NumLeadingUnwritten > 0 && NumLeadingUnwritten < Queries.Num())
	{
		const uint64 FirstWritten = *Queries[NumLeadingUnwritten].Target;
		for (int32 QueryIdx = 0; QueryIdx < NumLeadingUnwritten; ++QueryIdx)
		{
			*Queries[QueryIdx].Target = FirstWritten;
		}
	}

	// Recycle pages whose queries have all resolved.
	for (const FMetal4TimestampQuery& Query : Queries)
	{
		if (!Query.Heap)
		{
			continue;
		}

		FHeapPage** PagePtr = PageLookup.Find(Query.Heap);
		check(PagePtr);
		FHeapPage* Page = *PagePtr;
		check(Page->Outstanding > 0);
		Page->Outstanding--;

		if (Page->bRetired && Page->Outstanding == 0)
		{
			RecyclePage(Page);
		}
	}

	Queries.Reset();
}
