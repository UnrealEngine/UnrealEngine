// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	static constexpr uint32 NoSource = ~0u;

	// Null for a placeholder: no GPU write, the value is borrowed from the query at Index.
	MTL4::CounterHeap* Heap = nullptr;
	// Heap slot of a real query, or the source query index of a placeholder (NoSource if none).
	uint32 Index = NoSource;
	// Null for an anchor: a real query that only exists to be borrowed from.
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
	// Placeholders take their source query's value; anything unwritten borrows a neighbour in the command
	// buffer, or the latest time on the queue when the command buffer has none.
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

	// Guarded by Mutex. Command buffers resolve in completion order, so this is the latest timestamp handed out.
	uint64 LastResolvedTimestamp = 0;
};
