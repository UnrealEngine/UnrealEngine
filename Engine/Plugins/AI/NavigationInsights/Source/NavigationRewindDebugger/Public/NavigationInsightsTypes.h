// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AI/Navigation/NavigationTypes.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreMinimal.h"
#include "Math/Box.h"
#include "Math/Vector.h"
#include "UObject/ObjectMacros.h"

#include "NavigationInsightsTypes.generated.h"

/**
 * Data shapes returned by UNavigationInsightsLibrary.
 *
 * Ids are int64 because Blueprint and Python have no uint64. An id is the recorded uint64 reinterpreted as int64; pass the
 * value back unchanged and it names the same object. Times are seconds since the recording started. Distances are cm.
 */

namespace NavigationInsightsLimits
{
	/** Ceiling on the MaxCount argument of every list function; a larger value is clamped to it. */
	inline constexpr int32 MaxListCount = 4096;
}

/** Network role of the world a navmesh was recorded in. */
UENUM(BlueprintType)
enum class ENavigationInsightsWorldRole : uint8
{
	Unknown,
	Standalone,
	DedicatedServer,
	ListenServer,
	Client,
	NonGame
};

/** Build state of one recorded tile, in the order the Navigation Insights timeline uses. */
UENUM(BlueprintType)
enum class ENavigationInsightsTileState : uint8
{
	Dirty,
	Queued,
	Running,
	Rebuilt,
	Removed,
	Idle
};

/** Which tiles GetTiles returns. */
UENUM(BlueprintType)
enum class ENavigationInsightsTileFilter : uint8
{
	/** Every recorded tile. */
	All,
	/** Tiles that are dirty, queued or running. */
	Waiting,
	Dirty,
	Queued,
	Running,
	/** Tiles rebuilt within the "keep rebuilt tiles red for" time before the requested time. */
	RecentlyRebuilt,
	/** Tiles that hold recorded polygons. */
	WithPolygons
};

/** Which pathfinds GetPathfinds returns, by outcome. */
UENUM(BlueprintType)
enum class ENavigationInsightsPathfindFilter : uint8
{
	All,
	/** Succeeded and not partial. */
	Complete,
	Partial,
	/** The recorded result is not a success. */
	Failed
};

/** How far a pathfind got, as the engine recorded it. */
UENUM(BlueprintType)
enum class ENavigationInsightsPathfindStage : uint8
{
	Unknown,
	NoNavigationData,
	Backend,
	Filter,
	StartProjection,
	EndProjection,
	Search,
	Complete
};

/** State of the polygon recording control, as the Details toggle reads it. */
UENUM(BlueprintType)
enum class ENavigationInsightsPolygonRecordingState : uint8
{
	Unknown,
	Pending,
	On,
	Off,
	Armed,
	Unsupported,
	Failed,
	TimedOut
};

/** What a viewport selection points at. */
UENUM(BlueprintType)
enum class ENavigationInsightsSelectionKind : uint8
{
	None,
	Tile,
	Polygon,
	Link
};

/** Item of a pathfind that the viewport card can inspect. */
UENUM(BlueprintType)
enum class ENavigationInsightsPathfindItemKind : uint8
{
	Query,
	/** ItemIdOrIndex is the index in the returned path points. */
	Point,
	/** ItemIdOrIndex is the index of the path segment. */
	Segment,
	/** ItemIdOrIndex is the polygon id. */
	Polygon,
	/** ItemIdOrIndex is the link id. */
	Link,
	RequestedStart,
	RequestedEnd,
	ProjectedStart,
	ProjectedEnd,
	StartExtent,
	EndExtent,
	DestinationGap
};

/** The polygon recording control and what the navigation recording holds. */
USTRUCT(BlueprintType)
struct FNavigationInsightsRecordingStatus
{
	GENERATED_BODY()

	/** True when an analysis session exists; the counts below stay 0 without one. URewindDebuggerToolset::GetSessionInfo has the rest of the session state. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bHasSession = false;

	/** History may be incomplete before this recording time in seconds, or -1 when the whole recording is reachable. The recording keeps every event, so this stays -1. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	double HistoryFoldedBefore = -1.;

	/** Recording time in seconds of the earliest navigation event, which scrubbing and queries can still reach; -1 before any event. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	double EarliestEventTime = -1.;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	ENavigationInsightsPolygonRecordingState PolygonRecordingState = ENavigationInsightsPolygonRecordingState::Unknown;

	/** The latest preference: true after polygon recording was requested on. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bPolygonRecordingRequested = false;

	/** True once the recording runtime confirmed that polygons are recorded. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bPolygonRecordingConfirmedOn = false;

	/** True while a polygon recording request waits for the runtime. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bPolygonRecordingPending = false;

	/** Number of recorded navmeshes. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 NavmeshCount = 0;

	/** Number of recorded pathfinds. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 PathfindCount = 0;

	/** Number of navigation state events the state model holds for the whole recording. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 EventCount = 0;

	/** Number of navigation events the provider stores, of every kind, including pathfinds and polygon snapshots. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 ProviderEventCount = 0;

	/** Estimated bytes for the read model's rows, lookup maps and state keyframes. Events and payloads it shares with the provider count in ProviderMemoryBytes only. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 ReadModelMemoryBytes = 0;

	/** Estimated bytes for the provider's whole-session events, indexes and payloads, including the events the read model shares. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 ProviderMemoryBytes = 0;
};

/** One area class of a navmesh. */
USTRUCT(BlueprintType)
struct FNavigationInsightsArea
{
	GENERATED_BODY()

	/** The area id polygons refer to. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 AreaId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString Name;
};

/** One recorded navmesh and its state at the requested time. */
USTRUCT(BlueprintType)
struct FNavigationInsightsNavmesh
{
	GENERATED_BODY()

	/** Pass this id to every function that takes a NavmeshId. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 Id = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString Name;

	/** The recorded world, which also tells a server navmesh from a client one. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 WorldId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString WorldName;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	ENavigationInsightsWorldRole WorldRole = ENavigationInsightsWorldRole::Unknown;

	/** " (Server)" or " (Client 2)", or empty when the world has no network role; the dropdown appends it to Name. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString NetLabel;

	/** Pathfinds the recording attributes to this navmesh. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 PathfindCount = 0;

	/** Tile rebuilds the recording holds for this navmesh. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 TilesRebuiltCount = 0;

	/** History for this navmesh may be incomplete before this recording time in seconds, or -1 when its whole recording is reachable. The recording keeps every event, so this stays -1. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	double HistoryFoldedBefore = -1.;

	/**
	 * True when the navmesh is in the selected world and the viewport can draw it.
	 * Named bIs... because Python drops a leading "In" from property names; this keeps is_in_selected_world.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bIsInSelectedWorld = false;

	/** True when this is the navmesh the viewport and the details panel show. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bIsSelected = false;

	/** False when the recording holds no state for this navmesh at the requested time; the fields below are then empty. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bExistsAtTime = false;

	/** True when the navmesh was removed at the requested time. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bRemoved = false;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString NavDataClass;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString AgentName;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	float AgentRadius = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	float AgentHeight = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	float AgentStepHeight = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	float CellSize = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	float CellHeight = 0.f;

	/** Edge length of one tile in cm; 0 when the recording has no tile grid. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	float TileSize = 0.f;

	/** Tiles the recording knows at the requested time. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 TileCount = 0;

	/** Tiles that hold recorded polygons at the requested time. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 PolygonTileCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	TArray<FNavigationInsightsArea> Areas;
};

/** Tile counts and queue state of one navmesh at the requested time. Counts are by tile column, as the engine counts build tasks. */
USTRUCT(BlueprintType)
struct FNavigationInsightsBuildProgress
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 NavmeshId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	double Time = 0.;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 DirtyTiles = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 QueuedTiles = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 RunningTiles = 0;

	/** Tiles rebuilt within the "keep rebuilt tiles red for" time before Time. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 RecentlyRebuiltTiles = 0;

	/** Tile columns that hold recorded polygons. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 PolygonTiles = 0;

	/** Issues raised up to Time. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 IssueCount = 0;

	/** Dirty requests the recording retains up to Time. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 DirtyRequestCount = 0;

	/** Dirty requests that still have tiles waiting at Time. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 UnfinishedDirtyRequestCount = 0;

	/** Rebuilds slower than the recorded slow tile build threshold. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 SlowBuilds = 0;

	/** The recorded slow tile build threshold in milliseconds; -1 when the recording has none. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	double SlowBuildThresholdMilliseconds = -1.;
};

/** One recorded tile and its build state at the requested time. */
USTRUCT(BlueprintType)
struct FNavigationInsightsTile
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 NavmeshId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 X = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 Y = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 Layer = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	ENavigationInsightsTileState State = ENavigationInsightsTileState::Rebuilt;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bDirty = false;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bQueued = false;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bRunning = false;

	/** True when navigation invoker coverage queued the tile, so no dirty request marked it. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bQueuedByInvoker = false;

	/** World bounds of the tile as recorded. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FBox Bounds = FBox(ForceInit);

	/** When the tile last rebuilt; -1 when the recording holds no rebuild. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	double LastRebuiltTime = -1.;

	/** When the tile became dirty, until it rebuilds; -1 while clean. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	double DirtySinceTime = -1.;

	/** Time from becoming dirty to the latest rebuild; -1 when unknown. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	double LastWaitSeconds = -1.;

	/** The latest measured build time in milliseconds; 0 when none was measured. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	double LastBuildMilliseconds = 0.;

	/** Rebuilds with a measured build time. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 RebuildCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	double MaxBuildMilliseconds = 0.;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	double TotalBuildMilliseconds = 0.;

	/** True when the tile holds recorded polygons that are valid at the requested time. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bHasPolygons = false;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 PolygonCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 LinkCount = 0;
};

/** Result of GetTiles. */
USTRUCT(BlueprintType)
struct FNavigationInsightsTileList
{
	GENERATED_BODY()

	/** Tiles that match the filters, up to MaxCount, ordered by X, then Y, then layer. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	TArray<FNavigationInsightsTile> Tiles;

	/** Number of tiles that match the filters, including those cut by MaxCount. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 TotalCount = 0;

	/** True when MaxCount cut the list. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bTruncated = false;
};

/** One recorded navmesh link. */
USTRUCT(BlueprintType)
struct FNavigationInsightsLink
{
	GENERATED_BODY()

	/** The link id of the owning link component or proxy; several link ends can share it. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 Id = 0;

	/** Index in the links of its tile; pass it to SelectLink. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 LinkIndex = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 TileX = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 TileY = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 TileLayer = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FVector Start = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FVector End = FVector::ZeroVector;

	/** True for a segment link, which also has the second pair of ends below. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bSegment = false;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FVector SecondaryStart = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FVector SecondaryEnd = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 AreaId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString AreaName;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bBidirectional = false;

	/** True when navlink generation created the link instead of a link component. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bGenerated = false;

	/** Whether the start connects to a ground polygon. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bValidStart = false;

	/** Whether the end connects to a ground polygon. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bValidEnd = false;

	/** Path of the object that owns the link. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString OwnerPath;
};

/** One recorded navmesh polygon. */
USTRUCT(BlueprintType)
struct FNavigationInsightsPolygon
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 NavmeshId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 TileX = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 TileY = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 TileLayer = 0;

	/** Index in the polygons of its tile; pass it to SelectPolygon. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 PolygonIndex = INDEX_NONE;

	/** The polygon id that pathfinds record in their corridor. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 PolygonId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 AreaId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString AreaName;

	/** Raw polygon flags. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 Flags = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FVector Center = FVector::ZeroVector;

	/** The corners of the polygon outline in winding order, world space. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	TArray<FVector> Vertices;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FBox Bounds = FBox(ForceInit);
};

/** Polygons and links of one recorded tile, from GetTilePolygons. */
USTRUCT(BlueprintType)
struct FNavigationInsightsTilePolygons
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 NavmeshId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 TileX = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 TileY = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 TileLayer = 0;

	/** Polygon id of polygon 0; polygon N has id PolygonIdBase + N. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 PolygonIdBase = 0;

	/** Polygons of the tile, up to MaxPolygons. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	TArray<FNavigationInsightsPolygon> Polygons;

	/** Number of polygons the tile holds, including those cut by MaxPolygons. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 TotalPolygons = 0;

	/** True when MaxPolygons cut the polygon list. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bTruncated = false;

	/** Every link of the tile. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	TArray<FNavigationInsightsLink> Links;
};

/** One dirty request: a source that asked the navmesh to rebuild an area. */
USTRUCT(BlueprintType)
struct FNavigationInsightsDirtyRequest
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 Sequence = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	double Time = 0.;

	/** When the last marked tile rebuilt; -1 while tiles still wait. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	double CompletedTime = -1.;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bCompleted = false;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString Source;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString SourcePath;

	/** Bounds requested by the dirty area source. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FBox Bounds = FBox(ForceInit);

	/** The ENavigationDirtyFlag bits of the request. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 DirtyFlags = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bSpawnedAtRuntime = false;

	/** Tile columns the request marked. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 MarkedTileCount = 0;

	/** Tile columns the request needs rebuilt to complete. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 ExpectedRebuiltTiles = 0;

	/** Tile columns that rebuilt for the request so far. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 RebuiltTiles = 0;

	/** Tile columns of the request that are queued or running at the requested time. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 WaitingTiles = 0;
};

/** Result of GetDirtyRequests. */
USTRUCT(BlueprintType)
struct FNavigationInsightsDirtyRequestList
{
	GENERATED_BODY()

	/** Requests that match, oldest first, up to MaxCount. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	TArray<FNavigationInsightsDirtyRequest> Requests;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 TotalCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bTruncated = false;
};

/** One navigation issue raised on a navmesh. */
USTRUCT(BlueprintType)
struct FNavigationInsightsIssue
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString Key;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	double Time = 0.;

	/** The recorded rule name. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString Rule;

	/** Plain title of the rule. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString Title;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString Message;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString Fix;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString Source;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString SourcePath;

	/** True when the issue names a tile column. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bHasTile = false;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 TileX = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 TileY = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bSpawnedAtRuntime = false;
};

/** Result of GetIssues. */
USTRUCT(BlueprintType)
struct FNavigationInsightsIssueList
{
	GENERATED_BODY()

	/** Issues raised up to the requested time, oldest first, up to MaxCount. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	TArray<FNavigationInsightsIssue> Issues;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 TotalCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bTruncated = false;
};

/** One recorded pathfind in a list: who asked, how it ended and how big the answer is. */
USTRUCT(BlueprintType)
struct FNavigationInsightsPathfindSummary
{
	GENERATED_BODY()

	/** Pass this id to GetPathfindDetails, SelectPathfind and the other pathfind functions. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 Id = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	double Time = 0.;

	/** The requesting object; 0 when the recording has no owner for the pathfind. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 OwnerId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString OwnerName;

	/** The navmesh the pathfind ran on; 0 when the recording cannot attribute it. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 NavmeshId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 WorldId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	TEnumAsByte<ENavigationQueryResult::Type> Result = ENavigationQueryResult::Invalid;

	/** The result in words, one of "Complete", "Partial", "Failed", "Rejected" or "Partial [Engine failed]". */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString ResultText;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bPartial = false;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FVector Start = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FVector End = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	double Cost = 0.;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	double Length = 0.;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	double DurationMilliseconds = 0.;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 PointCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 CorridorPolygonCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	ENavigationInsightsPathfindStage Stage = ENavigationInsightsPathfindStage::Unknown;
};

/** Result of GetPathfinds. */
USTRUCT(BlueprintType)
struct FNavigationInsightsPathfindList
{
	GENERATED_BODY()

	/** Pathfinds that match, oldest first, from StartIndex, up to MaxCount. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	TArray<FNavigationInsightsPathfindSummary> Pathfinds;

	/** Number of pathfinds that match the filters. Page through them with StartIndex. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 TotalCount = 0;

	/** True when MaxCount cut the list. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bTruncated = false;
};

/** The query filter a pathfind used. */
USTRUCT(BlueprintType)
struct FNavigationInsightsQueryFilter
{
	GENERATED_BODY()

	/** False when the recording holds no filter snapshot for the pathfind; the other fields are then empty. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bRecorded = false;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 FilterId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 IncludeFlags = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 ExcludeFlags = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 MaxSearchNodes = 0;

	/** True when a custom filter implementation made the query, so these values cannot explain every cost. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bIsVirtualFilter = false;

	/** Travel cost multiplier per area id; 64 entries. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	TArray<float> AreaCosts;

	/** Fixed cost of entering each area; 64 entries. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	TArray<float> EnteringCosts;
};

/** One returned path point. */
USTRUCT(BlueprintType)
struct FNavigationInsightsPathPoint
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FVector Location = FVector::ZeroVector;

	/** The polygon the point lies on; 0 when unknown. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 PolygonId = 0;

	/** The link the point traverses; 0 when none. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 LinkId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 Flags = 0;
};

/** One polygon of the corridor a pathfind crossed. */
USTRUCT(BlueprintType)
struct FNavigationInsightsCorridorPolygon
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 Index = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 PolygonId = 0;

	/** The area id; -1 when the recording has no area for the polygon. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 AreaId = -1;

	/** Polygon flags captured when the query solved; -1 when the recording did not capture flags. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 Flags = -1;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString AreaName;

	/** Cost of entering the polygon as the search recorded it; -1 when not recorded. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	double Cost = -1.;
};

/** One pathfind in full: request, result, path, corridor and diagnostics. */
USTRUCT(BlueprintType)
struct FNavigationInsightsPathfindDetails
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FNavigationInsightsPathfindSummary Summary;

	/** Request: the requested start and end are in Summary. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	float AgentRadius = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	float AgentHeight = 0.f;

	/** Upper bound on the path cost; a huge value means no limit. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	double CostLimit = 0.;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bAllowPartial = false;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bRequireNavigableEnd = false;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bStartNotNavigable = false;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bEndNotNavigable = false;

	/** The ENavigationPathfindingPurpose value. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 Purpose = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FNavigationInsightsQueryFilter Filter;

	/** Path of the pathfind: path id, revision and the reason for a repath (255 when none). */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 PathId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 Revision = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 RepathReason = 255;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 AsyncId = 0;

	/** Why the request never reached the engine; 0 when it did. The ENavigationPathfindingRejectionReason value. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 RejectionReason = 0;

	/** The label the caller gave the result when the request was rejected. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString CallerResultLabel;

	/** Why the pathfind failed, in words; empty for a success. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString FailureText;

	/** Returned path points. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	TArray<FNavigationInsightsPathPoint> Points;

	/** Polygons the search crossed, start to end, with their costs. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	TArray<FNavigationInsightsCorridorPolygon> Corridor;

	/** True when MaxPoints or MaxCorridor cut the points or the corridor. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bTruncated = false;

	/** Diagnostics: the stage the search reached. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	ENavigationInsightsPathfindStage Stage = ENavigationInsightsPathfindStage::Unknown;

	/** Raw status of the backend query. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 BackendStatus = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 NodePoolCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 QueryNodes = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bOutOfNodes = false;

	/** Half extent used to project the endpoints onto the navmesh. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FVector QueryExtent = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bHasStartProjection = false;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FVector ProjectedStart = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 StartPolygonId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bHasEndProjection = false;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FVector ProjectedEnd = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 EndPolygonId = 0;

	/** Issues the recording analysis detected about this pathfind, newest first. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	TArray<FString> Issues;
};

/** What the recording says about one polygon or link of a pathfind. */
USTRUCT(BlueprintType)
struct FNavigationInsightsItemExplanation
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bPathfindFound = false;

	/** True when the pathfind corridor crossed the item. Python name: is_in_corridor. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bIsInCorridor = false;

	/**
	 * False when the recording cannot tell whether the corridor crossed the item, such as a link without recorded geometry; bIsInCorridor
	 * is then false. Python name: is_corridor_membership_known.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	bool bIsCorridorMembershipKnown = false;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 CorridorIndex = INDEX_NONE;

	/** The area id; -1 when unknown. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 AreaId = -1;

	/** Travel cost multiplier of the area under the query filter; -1 when unknown. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	float AreaCost = -1.f;

	/** Fixed cost of entering the area; -1 when unknown. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	float EnteringCost = -1.f;

	/** 1 when the filter excluded the item, 0 when it did not, -1 when unknown. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 ExcludedByFilter = -1;

	/** 1 when the path entered through a link, 0 when not, -1 when unknown. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 EnteredThroughLink = -1;

	/** Plain explanation of the above. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString Reason;
};

/** How much of a pathfind's corridor has recorded tile geometry. */
USTRUCT(BlueprintType)
struct FNavigationInsightsPathTileCoverage
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 PathfindId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	double Time = 0.;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 CorridorPolygons = 0;

	/** Corridor polygons that have recorded geometry at the pathfind time. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 CoveredPolygons = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 CoveredTiles = 0;

	/** Uncovered corridor polygons whose tiles waited longer than MaxWaitSeconds for a build and were dropped. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 DroppedPolygons = 0;

	/** The ai.debug.nav.Tiles.PathTileMaxWaitSeconds value of those drops; zero without drops. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	double MaxWaitSeconds = 0.;

	/** The Path card text, such as "14 of 41 corridor polygons recorded"; empty when every corridor polygon is recorded. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	FString Summary;
};

/** What is selected in the Navigation Insights viewport card and details panel. */
USTRUCT(BlueprintType)
struct FNavigationInsightsSelection
{
	GENERATED_BODY()

	/** The selected navmesh; 0 when none. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 NavmeshId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 WorldId = 0;

	/** The selected pathfind; 0 when none. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 PathfindId = 0;

	/** What the viewport card holds: a tile, a polygon or a link; None when nothing is pinned. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	ENavigationInsightsSelectionKind ItemKind = ENavigationInsightsSelectionKind::None;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int64 ItemNavmeshId = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 TileX = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 TileY = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 TileLayer = 0;

	/** Index of the selected polygon in its tile; -1 unless ItemKind is Polygon. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 PolygonIndex = INDEX_NONE;

	/** Index of the selected link in its tile; -1 unless ItemKind is Link. */
	UPROPERTY(BlueprintReadOnly, Category = "Navigation Insights")
	int32 LinkIndex = INDEX_NONE;
};
