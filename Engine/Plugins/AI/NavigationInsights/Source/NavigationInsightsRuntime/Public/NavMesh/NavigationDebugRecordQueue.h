// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NavMesh/NavMeshDirtyStats.h"


#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Logging/LogVerbosity.h"
#include "NavMesh/NavigationHistogram.h"
#include "NavMesh/NavigationTileDebug.h"
#include "UObject/WeakObjectPtrTemplates.h"

class ANavigationData;

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::Navigation
{
	struct FNavigationInsightsTestAccess;
	struct FNavigationRecordingTestAccess;
}
#endif

enum class ENavigationDebugRecordKind : uint8
{
	Text,
	Histogram,
	Polygon
};

/** Copied records keep their event time while awaiting the shared recording budget. */
struct FNavigationDebugRecord
{
	TWeakObjectPtr<const ANavigationData> Owner;
	/** World recording time written as the trace event's RecordingTime. */
	double TimeStamp = 0.;
	double QueuedAt = 0.;
	FString Text;
	UE::Navigation::FHistogramValues Histogram = {};
	FNavigationTileDebugRecord Polygon;
	ENavigationDebugRecordKind Kind = ENavigationDebugRecordKind::Text;

	NAVIGATIONINSIGHTSRUNTIME_API uint64 GetSizeBytes() const;
};

/** Game-thread FIFO; postponement preserves records while overflow and explicit truncation count as drops. */
class FNavigationDebugRecordQueue
{
public:
	static constexpr double MaximumAge = 60.;
	static constexpr int32 MaximumRecords = 65536;
	static constexpr uint64 MaximumBytes = 64 * 1024 * 1024;

	NAVIGATIONINSIGHTSRUNTIME_API void SetLimits(double InMaxAge, int32 InMaxRecords, uint64 InMaxBytes);
	/** Moves the record only on acceptance; rejected producers can retain retry state. */
	NAVIGATIONINSIGHTSRUNTIME_API bool Enqueue(FNavigationDebugRecord&& Record, double Now,
		TArray<FNavigationDebugRecord>* OutEvictedPolygons = nullptr);
	/** Checks an entire producer batch without changing drop counters or FIFO order. */
	NAVIGATIONINSIGHTSRUNTIME_API bool CanEnqueueRecords(int32 Count, uint64 SizeBytes) const;
	/** Whether one record fits while ReserveFraction of the record and byte limits stays free for other producers. */
	NAVIGATIONINSIGHTSRUNTIME_API bool CanEnqueueWithReserve(uint64 SizeBytes, double ReserveFraction) const;
	/** Raw FIFO operations leave expiration to the caller's shared disposal allowance. */
	NAVIGATIONINSIGHTSRUNTIME_API bool Dequeue(FNavigationDebugRecord& OutRecord);
	NAVIGATIONINSIGHTSRUNTIME_API const FNavigationDebugRecord* Peek() const;
	NAVIGATIONINSIGHTSRUNTIME_API bool IsHeadExpired(double Now) const;
	/** Expires at most one head and can return no eligible record before the FIFO is empty. */
	NAVIGATIONINSIGHTSRUNTIME_API bool Dequeue(FNavigationDebugRecord& OutRecord, double Now);
	NAVIGATIONINSIGHTSRUNTIME_API const FNavigationDebugRecord* Peek(double Now);
	NAVIGATIONINSIGHTSRUNTIME_API uint64 GetDroppedRecords(const ANavigationData* Owner) const;
	NAVIGATIONINSIGHTSRUNTIME_API void RecordOverflow(const ANavigationData* Owner, uint64 Count);
	NAVIGATIONINSIGHTSRUNTIME_API void Reset();
	/** Removes disabled polygon payloads without changing retained sink order or overflow counters. */
	NAVIGATIONINSIGHTSRUNTIME_API void DiscardPolygons();
	/** Removes the oldest queued polygon record, if any, to free space; returns false when none is queued. */
	NAVIGATIONINSIGHTSRUNTIME_API bool EvictOldestPolygon(FNavigationDebugRecord& OutRecord);
	/** Removes the oldest queued polygon record older than MaxAge, if any; returns false when none is expired. */
	NAVIGATIONINSIGHTSRUNTIME_API bool ExpireOldestPolygon(double Now, FNavigationDebugRecord& OutRecord);
	NAVIGATIONINSIGHTSRUNTIME_API int32 Num() const;

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend struct UE::Navigation::FNavigationInsightsTestAccess;
	friend struct UE::Navigation::FNavigationRecordingTestAccess;
#endif
	void ExpireHead(double Now);
	void RemoveHead(bool bOverflow);
	void SkipTombstones();
	void CompactHead();
	void RemoveAtRecordIndex(int32 Index, FNavigationDebugRecord* OutRecord);

	TArray<FNavigationDebugRecord> Records;
	TMap<TWeakObjectPtr<const ANavigationData>, uint64> Dropped;
	double MaxAge = MaximumAge;
	uint64 MaxBytes = MaximumBytes;
	uint64 Bytes = 0;
	int32 MaxRecords = MaximumRecords;
	int32 Head = 0;
	int32 LiveCount = 0;
	int32 EvictablePolygonCount = 0;
	int32 NextEvictablePolygonIndex = 0;
	uint64 TotalDropped = 0;
};
