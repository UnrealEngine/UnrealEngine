// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AI/Navigation/NavigationElement.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Math/Box.h"
#include "Math/IntPoint.h"
#include "Templates/TypeHash.h"
#include "UObject/NameTypes.h"

class ANavigationData;
struct FNavigationDirtyArea;
struct FNavMeshDirtyDebugSnapshot;
struct FNavMeshDirtyStatsSnapshot;

namespace UE::Navigation
{
#if WITH_DEV_AUTOMATION_TESTS
	struct FNavigationInsightsTestAccess;
#endif
	/** Returns the state published by the game-thread gate poll; safe on any thread. */
	NAVIGATIONINSIGHTSRUNTIME_API bool IsNavMeshDirtyStatsEnabled();

	/** Game thread only; returns empty values while collection is inactive. */
	NAVIGATIONINSIGHTSRUNTIME_API FNavMeshDirtyStatsSnapshot GetNavMeshDirtyStatsSnapshot(
		const ANavigationData& NavData, double Now, int32 MaxRows = 5);
	/** Game thread only; copies bounded history and current task coordinates. */
	NAVIGATIONINSIGHTSRUNTIME_API FNavMeshDirtyDebugSnapshot GetNavMeshDirtyDebugSnapshot(
		const ANavigationData& NavData, double Now, int32 MaxBoxes = 128);
	/** Game thread only; copies all bounded diagnostic history independently of the tile queue. */
	NAVIGATIONINSIGHTSRUNTIME_API FNavMeshDirtyDebugSnapshot GetNavMeshDirtyIssuesSnapshot(const ANavigationData& NavData, double Now);
	/** Effective runtime hold interval; does not alter the engine console variable. */
	NAVIGATIONINSIGHTSRUNTIME_API float GetNavMeshDirtyDebugRecentTileDuration();
	/**
	 * Names a dirty area that has no source element from its dirty flags (ENavigationDirtyFlag bits).
	 * A navigation bounds change dirties the navmesh without a source; any other area is an unknown source.
	 */
	NAVIGATIONINSIGHTSRUNTIME_API const TCHAR* GetSourcelessDirtyAreaName(int32 DirtyFlags);
}

enum class ENavMeshDirtyDebugBoxKind : uint8
{
	DirtyArea,
	QueuedTile,
	RunningTile,
	RebuiltTile,
	IdleTile
};

/** Copied geometry and attribution; no generator or source object survives in the snapshot. */
struct FNavMeshDirtyDebugBox
{
	FBox Bounds = FBox(ForceInit);
	FString SourceName;
	FString SourcePath;
	FIntPoint Tile = FIntPoint::ZeroValue;
	/** Unique marked tiles; fewer than FNavMeshDirtyStats::MaxMarkedTilesPerEvent means the list is complete. */
	TArray<FIntPoint> MarkedTiles;
	/** Complete marks retained for recording baselines; the preview keeps its bounded MarkedTiles list. */
	TArray<FIntPoint> RecordingMarkedTiles;
	double Time = 0.;
	/** Original recording clock for completed tiles; negative when no recording clock was observed. */
	double WorldTimeStamp = -1.;
	double BuildMilliseconds = -1.;
	double WaitMilliseconds = -1.;
	uint64 Sequence = 0;
	uint32 TileMarks = 0;
	int32 Flags = 0;
	bool bHasFittedBounds = false;
	/** Dirty areas: the source element is neither placed in the level nor in a base navigation data layer. */
	bool bSpawnedAtRuntime = false;
	/** Queued tiles: no dirty request marked the tile, so navigation invoker coverage queued it. */
	bool bQueuedByInvoker = false;
	/** The tile still has pending work after its running build was cancelled. */
	bool bRunningBuildCancelled = false;
	ENavMeshDirtyDebugBoxKind Kind = ENavMeshDirtyDebugBoxKind::DirtyArea;
};

/** Source activity and tile marks retained for attribution and row sorting. */
struct FNavMeshDirtyStatsCounts
{
	uint64 DirtyEvents = 0;
	uint64 TileMarks = 0;

	NAVIGATIONINSIGHTSRUNTIME_API void Accumulate(const FNavMeshDirtyStatsCounts& Other);
};

/** Value-only attribution row, safe to display after the source has been destroyed. */
struct FNavMeshDirtyStatsSource
{
	bool bSpawnedAtRuntime = false;
	FString Name;
	/** Server recording attribution, like LastBounds; excluded from the bounded preview payload. */
	FString SourcePath;
	/** Collection-stable source identity; excluded from the bounded preview payload. */
	uint32 SourceId = 0;
	FNavMeshDirtyStatsCounts Counts;
	int32 ActiveBuckets60Seconds = 0;
	FBox LastBounds = FBox(ForceInit);
};

struct FNavMeshDirtyStatsWindow
{
	TArray<FNavMeshDirtyStatsSource> Sources;
};

/** Source attribution and current queue counts used by debugger details and Issues. */
struct FNavMeshDirtyStatsSnapshot
{
	FNavMeshDirtyStatsWindow Last60Seconds;
	int32 PendingTiles = 0;
	int32 RunningTiles = 0;
};

/** Bounded spatial history for previews and event recording. */
struct FNavMeshDirtyDebugSnapshot
{
	FNavMeshDirtyStatsSnapshot Stats;
	TArray<FNavMeshDirtyDebugBox> Boxes;
	int32 QueueGrowingBuckets = 0;
	int32 OmittedBoxes = 0;
	uint64 CompletedFrame = 0;
	double BuildMillisecondsFrame = 0.;
};

/**
 * Game-thread collector. The 5 s source buckets retain bounded activity and tile-mark counts.
 */
class FNavMeshDirtyStats
{
public:
	static constexpr int32 MaxSources = 256;
	static constexpr int32 MaxDirtyEvents = 256;
	/** Older events are evicted above this coordinate budget; one complete oversized newest event remains retained. */
	static constexpr int32 MaxRetainedDirtyCoordinates = 262144;
	static constexpr int32 MaxCompletedTiles = 512;
	static constexpr int32 MaxMarkedTilesPerEvent = 64;
	static constexpr double RecentSeconds = 10.;

	/** Records one area with at least one tile mark. Names are resolved only when a source first enters the cache. */
	NAVIGATIONINSIGHTSRUNTIME_API void RecordDirtyArea(
		const FNavigationDirtyArea& Area, const FNavMeshDirtyStatsCounts& Counts, double Now);
	/** Records a completion and its nonnegative duration in the current frame. */
	NAVIGATIONINSIGHTSRUNTIME_API void RecordTileCompleted(double RegenMilliseconds);
	/**
	 * Spatial feeds are game-thread only; marks are capped independently of their exact total.
	 * Area holds the requested bounds.
	 */
	NAVIGATIONINSIGHTSRUNTIME_API const FNavMeshDirtyDebugBox& RecordDirtyGeometry(
		const FNavigationDirtyArea& Area,
		double Now,
		TConstArrayView<FIntPoint> MarkedTiles,
		uint32 TileMarks);
	NAVIGATIONINSIGHTSRUNTIME_API const FNavMeshDirtyDebugBox& RecordCompletedGeometry(const FNavMeshDirtyDebugBox& Tile);
	NAVIGATIONINSIGHTSRUNTIME_API void RecordQueueSample(double Now, int32 QueueLength);
	/** Clears spatial history after a generator reset, preserving source activity. */
	NAVIGATIONINSIGHTSRUNTIME_API void ResetTransientGeometry();
	/** Returns newest retained events; expiry uses event time rather than sampling buckets. */
	NAVIGATIONINSIGHTSRUNTIME_API FNavMeshDirtyDebugSnapshot GetDebugSnapshot(double Now, int32 MaxBoxes = 128) const;
	/** Returns bounded source rows sorted by retained tile marks. */
	NAVIGATIONINSIGHTSRUNTIME_API FNavMeshDirtyStatsSnapshot GetSnapshot(
		double Now, int32 MaxRows = 5) const;

private:
	void PruneRecentDirtyGeometry(double Now);
#if WITH_DEV_AUTOMATION_TESTS
	friend struct UE::Navigation::FNavigationInsightsTestAccess;
#endif
	struct FSourceKey
	{
		FNavigationElementHandle Handle;
		FName Reason;

		bool operator==(const FSourceKey& Other) const
		{
			return Handle == Other.Handle && Reason == Other.Reason;
		}

		friend uint32 GetTypeHash(const FSourceKey& Key)
		{
			return HashCombineFast(GetTypeHash(Key.Handle), GetTypeHash(Key.Reason));
		}
	};

	struct FSourceBucket
	{
		int64 Epoch = -1;
		FNavMeshDirtyStatsCounts Counts;
	};

	struct FSourceHistory
	{
		uint32 SourceId = 0;
		FString Name;
		FString SourcePath;
		bool bSpawnedAtRuntime = false;
		FSourceBucket Buckets[13];
		FBox LastBounds = FBox(ForceInit);
		double LastSeen = 0.;
	};

	void AddSourceRows(FNavMeshDirtyStatsWindow& Window, int64 Epoch, int32 Buckets, int32 MaxRows) const;

	TMap<FSourceKey, FSourceHistory> Sources;
	TSet<uint32> SourceIds;
	uint32 NextSourceId = 1;
	TArray<FNavMeshDirtyDebugBox> RecentDirtyEvents;
	int64 RetainedDirtyCoordinates = 0;
	TArray<FNavMeshDirtyDebugBox> RecentCompletedTiles;
	struct FQueueBucket
	{
		int64 Epoch = -1;
		int32 Length = 0;
		int32 GrowingBuckets = 0;
	};
	FQueueBucket QueueBuckets[4];
	uint64 CompletionFrame = MAX_uint64;
	uint64 CompletedFrame = 0;
	double BuildMillisecondsFrame = 0.;
};
