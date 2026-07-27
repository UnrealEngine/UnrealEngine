// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	Metal4TimestampPool.h: MetalRHI Definition for FMetal4TimestampPool.
=============================================================================*/

#pragma once

#include "MetalThirdParty.h"
#include "Containers/Array.h"
#include "Containers/Map.h"

class FMetalDevice;

struct FMetal4TimestampQuery
{
	MTL4::CounterHeap* Heap = nullptr;
	uint32 Index = 0;
	uint64* Target = nullptr;
};

class FMetal4TimestampPool
{
public:
	static constexpr uint32 EntriesPerHeap = 1024;

	FMetal4TimestampPool(FMetalDevice& InDevice);
	~FMetal4TimestampPool();

	bool ReserveTimestamp(MTL4::CounterHeap*& OutHeap, uint32& OutIndex);

	// Resolve all queries of a completed command buffer and write converted values
	// into their targets. Must only be called after GPU completion (interrupt thread).
	void ResolveQueries(TArray<FMetal4TimestampQuery>& Queries);

private:
	struct FHeapPage
	{
		NS::SharedPtr<MTL4::CounterHeap> Heap;
		uint32 NextIndex = 0;
		uint32 Outstanding = 0;
		bool bRetired = false;
	};

	FHeapPage* AllocatePage();
	void RecyclePage(FHeapPage* Page);

	FMetalDevice& Device;
	FCriticalSection Mutex;

	TArray<TUniquePtr<FHeapPage>> Pages;
	TMap<MTL4::CounterHeap*, FHeapPage*> PageLookup;
	FHeapPage* CurrentPage = nullptr;
	TArray<FHeapPage*> FreePages;

	double TicksToCycles = 0.0;
};
