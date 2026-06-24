// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SpanAllocator.h"

#if SPAN_ALLOCATOR_STATS

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"

/**
 * Registry of FSpanAllocators that opted in via RegisterForStats(). They live on the render thread, so
 * CaptureStats() snapshots them there and GetSnapshot() hands back a copy for the game-thread overlay.
 * One critical section guards everything. Compiled out of Shipping.
 */
class FSpanAllocatorStatsRegistry
{
public:
	struct FEntry
	{
		const FSpanAllocator* Allocator = nullptr;
		FName Name;
		FName Context;				// owning world ("Editor"/"PIE"/"Game"/"Preview"); None for globals
		uint32 BytesPerElement = 0;
		bool bIsPrimary = true;		// false for preview/thumbnail scenes
		FSpanAllocatorStats Stats;	// last CaptureStats() result
	};

	static FSpanAllocatorStatsRegistry& Get();

	void Register(const FSpanAllocator* Allocator, FName Name, uint32 BytesPerElement, FName Context, bool bIsPrimary);
	void Unregister(const FSpanAllocator* Allocator);

	// Snapshot every registered allocator. Call on the render thread, where they aren't being mutated.
	void CaptureStats();

	// Copy snapshots matching NameFilter (case-insensitive; empty = all); bPrimaryOnly drops preview scenes.
	void GetSnapshot(const FString& NameFilter, bool bPrimaryOnly, TArray<FEntry>& OutEntries) const;

	int32 Num() const;

private:
	mutable FCriticalSection CriticalSection;
	TArray<FEntry> Entries;
};

#endif // SPAN_ALLOCATOR_STATS
