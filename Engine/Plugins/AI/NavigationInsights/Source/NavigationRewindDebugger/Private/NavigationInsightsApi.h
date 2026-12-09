// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "NavigationInsightsTypes.h"

class FNavigationEventReadModel;
class IRewindDebugger;
class SNavigationViewportOverlay;
struct FNavigationPathfindingTarget;
struct FNavigationTilePolygons;

/** Memory the retained recording uses, and how the recording was read. Internal: it measures the debugger, not navigation. */
struct FNavigationInsightsMemoryStats
{
	int64 EventCount = 0;
	int64 EventStructBytes = 0;
	/** Bytes of the strings, maps and arrays the events own; an estimate from container capacities. */
	int64 EventHeapBytes = 0;
	int64 MessageBytes = 0;
	int64 PolygonPayloadCount = 0;
	int64 PolygonPayloadBytes = 0;
	int64 PathfindRecordCount = 0;
	int64 PathfindRecordBytes = 0;
	int64 KeyframeCount = 0;
	int64 KeyframeTileCount = 0;
	int64 KeyframeBytes = 0;
	/** Physical memory the editor process uses, in MB. */
	double ProcessMemoryMB = 0.;
	/** Polygon tiles and bytes the recording received, and the bandwidth at the cursor; -1 when folded history overlaps. */
	int64 PolygonTilesReceived = 0;
	int64 PolygonBytesReceived = 0;
	double PolygonKBPerSecond = 0.;
	/** Rows the read model dropped because they could not be decoded. */
	int64 DroppedRows = 0;
	/** Replay counters: how much work reading the state at a time cost. */
	int64 OutOfOrderAppends = 0;
	int64 Sorts = 0;
	int64 ReadCalls = 0;
	int64 ReadEventsReplayed = 0;
	int64 ReadsFromBase = 0;
	int64 LongReads = 0;
	int64 DirtyReplayRebuilds = 0;
	int64 DirtyReplayEvents = 0;
	/** Path tile capture totals of the recording runtime: pathfind requests and the tile columns they carried. */
	int64 PathTileRequests = 0;
	int64 PathTileRequestTiles = 0;
	int64 PathTilesMerged = 0;
	int64 PathTileRequestsDroppedQueue = 0;
	int64 PathTilesDroppedRebuilt = 0;
	int64 PathTilesDroppedPending = 0;
	/** Tile columns dropped unbuilt after waiting longer than ai.debug.nav.Tiles.PathTileMaxWaitSeconds. */
	int64 PathTilesDroppedWaiting = 0;
	int64 PathTilePendingPeak = 0;
	int64 PathTileBuilds = 0;
	int64 PathTileBuildsWithBytes = 0;
	int64 PathTileBuildBytes = 0;
	int64 PathTileMaxBuildBytes = 0;
	int64 PathTileBlockedByBudget = 0;
	int64 PathTileBlockedByRate = 0;
	int64 PathTileBlockedByWindow = 0;
};

/** Game-thread time of one debugger code path in the current NavigationRewind.PerfLog window. */
struct FNavigationInsightsPerfSlot
{
	FString Name;
	int64 Calls = 0;
	double AverageMilliseconds = 0.;
	double MaxMilliseconds = 0.;
	double TotalMilliseconds = 0.;
};

/** Trace volume, process memory and debugger timing, as NavigationRewind.PerfLog reports them. Internal, like the memory stats. */
struct FNavigationInsightsPerfStats
{
	/** True while the NavigationRewind.PerfLog variable is above zero. Slots hold data only then. */
	bool bPerfLogEnabled = false;
	/** Seconds since the current timing window started; 0 while PerfLog is off. */
	double WindowSeconds = 0.;
	/** Frames since the current timing window started. */
	int64 WindowFrames = 0;
	/** Trace bytes sent and emitted since the process started. */
	int64 TraceBytesSent = 0;
	int64 TraceBytesEmitted = 0;
	/** Memory the trace system uses, in MB. */
	double TraceMemoryMB = 0.;
	double ProcessMemoryMB = 0.;
	/** Slots that were called in the current window. */
	TArray<FNavigationInsightsPerfSlot> Slots;
};

/**
 * Readers and actions behind UNavigationInsightsLibrary. The readers take the read model only, so tests can run them on
 * a model they fill by hand; the library adds the session check and refreshes the model first.
 */
namespace UE::Navigation::Rewind::Api
{
	/** The pieces of the running debugger the library drives; FNavigationRewindDebuggerModule implements it. */
	class INavigationInsightsHost
	{
	public:
		virtual ~INavigationInsightsHost() = default;
		virtual FNavigationEventReadModel& GetModel() = 0;
		/** Reads the providers of the current analysis session into the model. */
		virtual void RefreshModel(IRewindDebugger* Debugger) = 0;
		/** Opens the Rewind Debugger and Details tabs, and lets the viewport draw again. */
		virtual void OpenViews() = 0;
		/** Removes the navigation drawing and controls from the viewport until OpenViews. */
		virtual void CloseViews() = 0;
		/**
		 * Asks for the viewport card and updates the extension once, so the overlay exists afterwards when the viewport
		 * can show it. Returns null when it cannot yet.
		 */
		virtual SNavigationViewportOverlay* PrepareOverlay(IRewindDebugger* Debugger) = 0;
		/** Shows a pathfind item in the viewport card; CardTab is an SNavigationViewportOverlay::ECardTab value. */
		virtual bool InspectPathfindItem(const FNavigationPathfindingTarget& Target, int32 CardTab) = 0;
		virtual void RequestViewportInspection(bool bRequested) = 0;
	};

	/** The host of the loaded NavigationRewindDebugger module; null before it starts and after it shuts down. */
	INavigationInsightsHost* GetHost();
	void SetHost(INavigationInsightsHost* Host);

	/** Largest MaxCount the lists accept, and the clamp the readers apply. */
	int32 ClampCount(int32 MaxCount);

	/** Resolves 0 to the selected navmesh, or to the only navmesh; fails with an error when it names no recorded navmesh. */
	bool ResolveNavmeshId(const FNavigationEventReadModel& Model, int64 NavmeshId, uint64& OutId, FString& OutError);

	// Navigation state. Every reader takes a resolved, non-negative Time.
	void BuildNavmeshes(FNavigationEventReadModel& Model, double Time, int32 MaxCount, TArray<FNavigationInsightsNavmesh>& OutNavmeshes);
	bool BuildBuildProgress(FNavigationEventReadModel& Model, double Time, int64 NavmeshId, FNavigationInsightsBuildProgress& OutProgress,
		FString& OutError);
	bool BuildTiles(FNavigationEventReadModel& Model, double Time, int64 NavmeshId, ENavigationInsightsTileFilter Filter,
		bool bFilterByBounds, const FBox& Bounds, int32 MaxCount, FNavigationInsightsTileList& OutTiles, FString& OutError);
	bool BuildTilePolygons(FNavigationEventReadModel& Model, double Time, int64 NavmeshId, int32 TileX, int32 TileY, int32 TileLayer,
		int32 MaxPolygons, FNavigationInsightsTilePolygons& OutPolygons, FString& OutError);
	bool BuildPolygonAt(FNavigationEventReadModel& Model, double Time, int64 NavmeshId, const FVector& Location,
		FNavigationInsightsPolygon& OutPolygon, FString& OutError);
	bool BuildDirtyRequests(FNavigationEventReadModel& Model, double Time, int64 NavmeshId, bool bUnfinishedOnly, int32 MaxCount,
		FNavigationInsightsDirtyRequestList& OutRequests, FString& OutError);
	bool BuildIssues(FNavigationEventReadModel& Model, double Time, int64 NavmeshId, int32 MaxCount, FNavigationInsightsIssueList& OutIssues,
		FString& OutError);

	// Pathfinding.
	bool BuildPathfinds(FNavigationEventReadModel& Model, int64 NavmeshId, int64 WorldId, double BeginTime, double EndTime,
		ENavigationInsightsPathfindFilter Filter, int32 StartIndex, int32 MaxCount, FNavigationInsightsPathfindList& OutPathfinds,
		FString& OutError);
	bool BuildPathfindDetails(FNavigationEventReadModel& Model, int64 PathfindId, int32 MaxPoints, int32 MaxCorridor,
		FNavigationInsightsPathfindDetails& OutDetails, FString& OutError);
	bool BuildItemExplanation(FNavigationEventReadModel& Model, int64 PathfindId, int64 ItemId, bool bIsLink,
		FNavigationInsightsItemExplanation& OutExplanation, FString& OutError);
	void BuildPathTileCoverage(FNavigationEventReadModel& Model, int32 MaxPathfinds, TArray<FNavigationInsightsPathTileCoverage>& OutCoverage);

	// Statistics and selection.
	void BuildMemoryStats(FNavigationEventReadModel& Model, double Time, FNavigationInsightsMemoryStats& OutStats);
	void BuildPerfStats(FNavigationInsightsPerfStats& OutStats);
	void BuildSelection(const FNavigationEventReadModel& Model, FNavigationInsightsSelection& OutSelection);
	void BuildRecordingCounts(const FNavigationEventReadModel& Model, FNavigationInsightsRecordingStatus& OutStatus);

	/**
	 * The corner loop of every polygon of a tile, in polygon order, from the recorded outline or, when the outline does not
	 * match the polygons, the distinct vertices of the polygon's detail triangles.
	 */
	void GetPolygonCorners(const FNavigationTilePolygons& Polygons, TArray<TArray<FVector>>& OutCorners);
}
