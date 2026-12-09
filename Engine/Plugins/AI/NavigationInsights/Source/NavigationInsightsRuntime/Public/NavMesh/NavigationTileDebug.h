// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Deque.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Math/IntPoint.h"
#include "Math/IntVector.h"
#include "Misc/EnumClassFlags.h"
#include "Templates/SharedPointer.h"
#include "Templates/SharedPointerInternals.h"
#include "UObject/WeakObjectPtr.h"

class ARecastNavMesh;
class UObject;
struct FNavMeshDirtyDebugBox;

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::Navigation
{
	struct FNavigationInsightsTestAccess;
}
#endif

enum class ENavigationTileDebugRecordKind : uint8
{
	TileSnapshot,
	TileRemoved,
	ChannelSettings,
	ViewerWindow,
	/** A path tile that waited longer than its limit for a build and was never captured. */
	PathTileDropped
};

/** Origin of a recorded viewer window. Values are serialized in ViewerMetadata. */
enum class ENavigationViewerKind : uint8
{
	Player = 0,
	EditorCamera = 1,
	RenderedView = 2
};

/** Copied at capture; replay never needs a live player or editor camera. */
struct FNavigationViewerSource
{
	FString DisplayName;
	ENavigationViewerKind Kind = ENavigationViewerKind::Player;

	bool operator==(const FNavigationViewerSource& Other) const = default;
};

/** Copied viewer-window data carried by a ViewerWindow recording backlog entry. */
struct FNavigationViewerWindowDebugData
{
	uint64 ViewerId;
	FIntPoint Minimum;
	FIntPoint Maximum;
	bool bActive;
};

/** Shared only by game-thread copies of one captured viewer-window update. */
struct FNavigationViewerWindowDeliveryToken
{
	bool bDelivered = false;
};

/** Game-thread capture identity; only the trace writer commits its deduplication hash. */
struct FNavigationTileSnapshotDeliveryToken
{
	uint64 CapturedHash = 0;
	uint64 CommittedHash = 0;
	double TimeStamp = 0.;
	double RemovalTimeStamp = -1.;
	bool bDelivered = false;
};

/** Owns copied tile and viewer data until the shared navigation recording backlog writes it. */
struct FNavigationTileDebugRecord
{
	FIntVector Tile = FIntVector::ZeroValue;
	double TimeStamp = 0.;
	uint64 ContentHash = 0;
	TArray<uint8> Data;
	ENavigationTileDebugRecordKind Kind = ENavigationTileDebugRecordKind::TileSnapshot;
	/** The snapshot was captured for a recorded pathfind outside every viewer window; the trace marks it as path pinned. */
	bool bPathTile = false;
	TSharedPtr<FNavigationViewerWindowDeliveryToken, ESPMode::NotThreadSafe> ViewerWindowDelivery;
	/** Delivery and rollback identities are excluded from the binary tile payload. */
	TSharedPtr<FNavigationTileSnapshotDeliveryToken, ESPMode::NotThreadSafe> SnapshotDelivery;
	TSharedPtr<FNavigationTileSnapshotDeliveryToken, ESPMode::NotThreadSafe> PreviousSnapshotDelivery;
	FNavigationViewerSource ViewerSource;

	/** Conservative budget estimate, including trace framing and shared delivery storage. */
	uint64 GetSizeBytes() const
	{
		using FDeliveryAllocation = SharedPointerInternals::TIntrusiveReferenceController<
			FNavigationViewerWindowDeliveryToken, ESPMode::NotThreadSafe>;
		using FSnapshotDeliveryAllocation = SharedPointerInternals::TIntrusiveReferenceController<
			FNavigationTileSnapshotDeliveryToken, ESPMode::NotThreadSafe>;
		const uint64 DeliveryBytes = (ViewerWindowDelivery ? sizeof(FDeliveryAllocation) : 0)
			+ (SnapshotDelivery ? sizeof(FSnapshotDeliveryAllocation) : 0)
			+ (PreviousSnapshotDelivery ? sizeof(FSnapshotDeliveryAllocation) : 0);

		return sizeof(FNavigationTileDebugRecord) + static_cast<uint64>(Data.GetAllocatedSize())
			+ ViewerSource.DisplayName.GetAllocatedSize() + 32 + DeliveryBytes
			+ (Kind == ENavigationTileDebugRecordKind::ViewerWindow ? 39 + 4 * ViewerSource.DisplayName.Len() : 0);
	}
};

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::Navigation
{
	/** Drains copied polygon records from the production FIFO for isolated removal regressions. */
	struct FNavigationTileRemovalTestAccess
	{
		NAVIGATIONINSIGHTSRUNTIME_API static TArray<FNavigationTileDebugRecord> DrainQueuedPolygons();
	};
}
#endif

/**
 * Tiles crossed by one recorded pathfind, handed from a query thread to the game thread through a guarded queue.
 * The queue merges requests by navmesh, tile coordinate and tile reference, so a burst of pathfinds over the same
 * corridor costs one entry per tile instead of one per pathfind.
 */
struct FNavigationPathTileRequest
{
	struct FTile
	{
		FIntPoint Coordinate = FIntPoint::ZeroValue;
		/**
		 * Sorted, unique salt and tile index of every layer of the coordinate that the pathfind crossed. A ref that is no
		 * longer live means a later rebuild.
		 */
		TArray<uint64> TileRefs;
	};

	TWeakObjectPtr<const UObject> NavData;
	/** World recording time of the pathfind. */
	double RecordingTime = 0.;
	TArray<FTile> Tiles;
};

/** A tile outside every viewer window that stays recorded for the pathfinding readers until it expires. */
struct FNavigationPinnedPathTile
{
	double ExpiresAt = 0.;
	double LastUsed = 0.;
	/** Last time the tile content was compared with the live tile; in-place edits keep the tile refs unchanged. */
	double LastVerified = 0.;
	/** Sorted tile refs of the captured layers; only the layers that recorded pathfinds crossed are captured. */
	TArray<uint64> TileRefs;
};

/** A path tile waiting for a build slot; one per tile coordinate and set of tile references. */
struct FNavigationPendingPathTile
{
	FIntPoint Coordinate = FIntPoint::ZeroValue;
	TArray<uint64> TileRefs;
	/** Earliest pathfind that crossed the tile, used to build the oldest request first. */
	double RecordingTime = 0.;
	/** Newest pathfind that crossed the tile. */
	double NewestTime = 0.;
	/** Queue arrival order of the first request; orders tiles whose pathfinds share one time. */
	uint64 Sequence = 0;
};

/** Game-thread state for one navmesh; collection appends values and never writes trace events. */
class FNavigationTileDebugRecorder
{
public:
	FNavigationTileDebugRecorder() = default;
	FNavigationTileDebugRecorder(const FNavigationTileDebugRecorder&) = delete;
	FNavigationTileDebugRecorder& operator=(const FNavigationTileDebugRecorder&) = delete;
	NAVIGATIONINSIGHTSRUNTIME_API FNavigationTileDebugRecorder(FNavigationTileDebugRecorder&& Other) noexcept;
	NAVIGATIONINSIGHTSRUNTIME_API FNavigationTileDebugRecorder& operator=(FNavigationTileDebugRecorder&& Other) noexcept;
	NAVIGATIONINSIGHTSRUNTIME_API ~FNavigationTileDebugRecorder();

	/** Call each collection tick, including while disabled, and append results to the shared FIFO. */
	NAVIGATIONINSIGHTSRUNTIME_API void Collect(const ARecastNavMesh& NavMesh,
		TConstArrayView<FNavMeshDirtyDebugBox> Events, double TimeStamp,
		TArray<FNavigationTileDebugRecord>& OutRecords);

	/** Discards tile baselines; a same-recording resend can retain viewer windows for closure. */
	NAVIGATIONINSIGHTSRUNTIME_API void Reset(bool bKeepViewerWindows = false);
	/** Retains a visible coordinate for retry after the shared FIFO rejects its copied record. */
	NAVIGATIONINSIGHTSRUNTIME_API void RejectRecord(const FNavigationTileDebugRecord& Record);
	/** Forgets a known concrete baseline and copies its removal; the caller supplies capture time. */
	NAVIGATIONINSIGHTSRUNTIME_API bool CaptureTileRemoval(
		const FIntPoint& Tile, int32 Layer, FNavigationTileDebugRecord& OutRecord);
	/** Appends an inactive record for every open or still undelivered closing viewer window, then forgets them. */
	NAVIGATIONINSIGHTSRUNTIME_API void CloseViewerWindows(double TimeStamp, TArray<FNavigationTileDebugRecord>& OutRecords);

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend struct UE::Navigation::FNavigationInsightsTestAccess;
	int32 LastCoordinateVisits = 0;
	int32 TotalPathTileBuilds = 0;
	uint64 TotalPathTileBytes = 0;
	int32 TotalPathTilesDropped = 0;
#endif
	/** Takes the queued tile entries of this navmesh, then pins the ones already captured and schedules the others. */
	void ConsumePathTileRequests(const ARecastNavMesh& NavMesh, const TSet<FIntPoint>& CurrentCoordinates, double TimeStamp,
		TArray<FNavigationTileDebugRecord>& OutRecords);
	/** Builds the pending path tiles within the per-collect, per-second and byte limits. */
	void CollectPathTiles(const ARecastNavMesh& NavMesh, const TSet<FIntPoint>& CurrentCoordinates, int32 BytesPerSecond,
		uint64 WindowBytes, double TimeStamp, TArray<FNavigationTileDebugRecord>& OutRecords);
	/** Forgets a pin; emits the removal of its layers unless a viewer window now owns the coordinate. */
	void ReleasePinnedPathTile(const FIntPoint& Coordinate, bool bEmitRemoval, double TimeStamp,
		TArray<FNavigationTileDebugRecord>& OutRecords);
	TMap<FIntPoint, FNavigationPinnedPathTile> PinnedPathTiles;
	TArray<FNavigationPendingPathTile> PendingPathTiles;
	TArray<double> PathTileBuildTimes;
	double PathTileByteTokens = 0.;
	double LastPathTileBudgetTime = -1.;
	TMap<FIntPoint, TMap<int32, TSharedPtr<FNavigationTileSnapshotDeliveryToken, ESPMode::NotThreadSafe>>> TileHashes;
	TMap<FIntPoint, double> RetryCoordinates;
	TDeque<FIntPoint> CoordinateQueue;
	void ScheduleCoordinate(const FIntPoint& Coordinate, double TimeStamp);
	TMap<FIntPoint, double> RetryAfterTimes;
	TMap<FIntPoint, double> PeriodicCaptureAfterTimes;
	TSet<FIntPoint> PendingRebuiltCoordinates;
	TSet<FIntPoint> VisibleCoordinates;
	TMap<FIntPoint, TArray<uint64>> VisibleTileRefs;
	TArray<FIntPoint> CoordinateScan;
	int32 NextCoordinateToScan = 0;
	TMap<uint64, FIntPoint> ViewerCenters;
	TMap<uint64, FNavigationTileDebugRecord> ViewerWindows;
	// Reusable per-Collect scratch containers to avoid per-frame allocations at high viewer counts (e.g. 100 players/bots).
	TMap<uint64, FIntPoint> ScratchViewerCenters;
	TMap<uint64, FNavigationViewerSource> ScratchViewerSources;
	TSet<FIntPoint> ScratchUniqueViewerCenters;
	TSet<FIntPoint> ScratchVisibleCoordinates;
	TArray<uint64> ScratchBlockedReturningViewers;
	uint64 LastSequence = 0;
	uint64 LastQueueStatsGeneration = 0;
	int32 LastWindow = 0;
	int32 LastBytesPerSecond = 0;
	int32 LastReportedQueueLength = 0;
	bool bLastDedupe = false;
	bool bChannelEnabled = false;
	void ReportQueueLength(int32 NewQueueLength);
};

namespace UE::Navigation
{
	inline constexpr uint8 NavigationTileDebugPayloadVersion = 1;

	/** Limits of the tile capture along recorded pathfinds; read from the console variables on the game thread. */
	struct FNavigationPathTileSettings
	{
		bool bEnabled = true;
		int32 TilesPerSecond = 24;
		/** Percent of the tile bytes per second that path tiles may use on top of the viewer-window budget. */
		int32 BudgetPercent = 25;
		double PinSeconds = 60.;
		/** Seconds after its first request that a pending path tile is dropped unbuilt. */
		double MaxWaitSeconds = 300.;
	};

	/** Builds of path tiles in one Collect at normal frame rates; a longer gap since the last Collect raises it up to the per-second limit. */
	inline constexpr int32 NavigationPathTilesPerCollect = 2;
	/** A pinned path tile whose refs are unchanged is compared with the live tile again after this many seconds, to catch in-place edits. */
	inline constexpr double NavigationPathTileRecheckSeconds = 1.;
	/** Path tiles pinned per navmesh at most; the pin of an evicted tile ends at the eviction, not at the pathfind times. */
	inline constexpr int32 NavigationPinnedPathTileLimit = 512;
	/**
	 * Pending path tiles per navmesh at most. Entries are one per tile and tile reference that is still live, so this
	 * is only reached on navmeshes with more tiles than the limit; then the tile of the oldest pathfind is dropped first.
	 */
	inline constexpr int32 NavigationPendingPathTileLimit = 16384;
	/** Entries the guarded queue holds across all navmeshes before the tile of the oldest pathfind is dropped. */
	inline constexpr int32 NavigationPathTileRequestCapacity = 16384;

	/** Payload of a PathTileDropped record; the sorted tile refs of the dropped layers follow it. */
	struct FNavigationPathTileDropPayload
	{
		double FirstRequestTime = 0.;
		double LastRequestTime = 0.;
		double MaxWaitSeconds = 0.;
		/** Low bits of a polygon ref that select the polygon inside its tile; a tile ref has them clear. */
		uint64 PolyRefMask = 0;
	};

	NAVIGATIONINSIGHTSRUNTIME_API FNavigationPathTileSettings GetNavigationPathTileSettings();

	/** Whether pathfinding callbacks on any thread should queue polygon capture requests. */
	NAVIGATIONINSIGHTSRUNTIME_API bool IsNavigationPathTileCaptureEnabled();

	/** Totals of the path tile capture since the last reset, summed over all navmeshes, for perf logs. */
	struct FNavigationPathTileStats
	{
		/** Pathfind requests queued, and the tile columns they carried. */
		int64 Requests = 0;
		int64 RequestTiles = 0;
		/** Tile columns that matched a queued entry of the same tile and tile reference, so they cost no extra build. */
		int64 TilesMerged = 0;
		/** Entries pushed out of a full queue. */
		int64 RequestsDroppedQueue = 0;
		/** Tile columns rebuilt since the pathfind, so their shape at that time is gone, or refused by a full pending list. */
		int64 TilesDroppedRebuilt = 0;
		int64 TilesDroppedPending = 0;
		/** Tile columns dropped unbuilt because their first request was older than the wait limit. */
		int64 TilesDroppedWaiting = 0;
		/** Most entries pending at once on any navmesh since the last reset. */
		int64 PendingPeak = 0;
		/** Builds started, the ones that wrote bytes, and the bytes and largest build in them. */
		int64 Builds = 0;
		int64 BuildsWithBytes = 0;
		int64 BuildBytes = 0;
		int64 MaxBuildBytes = 0;
		/** Collect calls that had pending tiles but built none for lack of byte tokens, build slots, or window bytes. */
		int64 BlockedByBudget = 0;
		int64 BlockedByRate = 0;
		int64 BlockedByWindow = 0;
	};

	NAVIGATIONINSIGHTSRUNTIME_API FNavigationPathTileStats GetNavigationPathTileStats();
	NAVIGATIONINSIGHTSRUNTIME_API void ResetNavigationPathTileStats();

	/** Totals of player-window tile capture and shared backlog polygon drops since the last reset, for perf logs. */
	struct FNavigationWindowTileStats
	{
		/** Window tiles captured (snapshot records emitted) and their payload bytes. */
		int64 TilesCaptured = 0;
		int64 BytesCaptured = 0;
		/** Current and peak coordinate queue length across window capture passes. */
		int64 QueueLength = 0;
		int64 QueuePeak = 0;
		/** Staging passes stopped by the 64-coordinate limit or the byte limit. */
		int64 StoppedByCoordinateLimit = 0;
		int64 StoppedByByteLimit = 0;
		/** Queued coordinates removed before capture because they left every viewer window. */
		int64 RemovedOutsideWindow = 0;
		/** Shared record queue polygon drops by overflow (record or byte limit) and by age. */
		int64 QueuePolygonsDroppedOverflow = 0;
		int64 QueuePolygonsDroppedAge = 0;
	};

	NAVIGATIONINSIGHTSRUNTIME_API FNavigationWindowTileStats GetNavigationWindowTileStats();
	NAVIGATIONINSIGHTSRUNTIME_API void ResetNavigationWindowTileStats();
	NAVIGATIONINSIGHTSRUNTIME_API void RecordNavigationQueuePolygonDroppedOverflow(int64 Count = 1);
	NAVIGATIONINSIGHTSRUNTIME_API void RecordNavigationQueuePolygonDroppedAge(int64 Count = 1);

	/** Any thread; merges the request into the queue by tile and tile reference, and ignores it when the tile channel is off. */
	NAVIGATIONINSIGHTSRUNTIME_API void EnqueueNavigationPathTileRequest(FNavigationPathTileRequest&& Request);
	/** Any thread; drops every queued request of every navmesh. Called when a recording epoch ends. */
	NAVIGATIONINSIGHTSRUNTIME_API void ClearNavigationPathTileRequests();

	/** Bits of the tile snapshot's LinkFlags array; the valid ends match FRecastDebugGeometry::OMLE_Left and OMLE_Right. */
	enum class ENavigationTileLinkFlags : uint8
	{
		None = 0,
		Bidirectional = 1 << 0,
		Generated = 1 << 1,
		ValidStart = 1 << 2,
		ValidEnd = 1 << 3,
		Segment = 1 << 4
	};
	ENUM_CLASS_FLAGS(ENavigationTileLinkFlags);

	/**
	 * Class of one detail triangle edge, two bits per edge in the fourth DetailTriangles byte; edge K runs from corner K
	 * to corner K + 1. Classified at capture with the engine's GetTilePolyEdges rules, since quantized vertices cannot
	 * reproduce its alignment test.
	 */
	enum class ENavigationTileEdgeKind : uint8
	{
		/** Inside the polygon; the engine does not draw it. */
		Interior = 0,
		/** On a polygon edge shared with another polygon or linked to another tile. */
		Connected = 1,
		/** On a polygon edge at the navmesh boundary. */
		Boundary = 2
	};
	/** Version of the Row and Metrics events, which share the NavigationTiles logger on their own channel. */
	inline constexpr uint8 NavigationEventsPayloadVersion = 1;

	/** Whether the standard NavigationTiles trace channel can currently record object identities. */
	NAVIGATIONINSIGHTSRUNTIME_API bool IsNavigationTileDebugEnabled();

	/** Game-thread effective side length of each viewpoint's tile window. */
	NAVIGATIONINSIGHTSRUNTIME_API int32 GetNavigationTileDebugWindow();

	/** Overrides local polygon limits until the recording controller releases them; thread safe. */
	NAVIGATIONINSIGHTSRUNTIME_API void SetNavigationTileRecordingLimits(int32 WindowTiles, int32 BytesPerSecond);

	/** Restores the runtime's local polygon limits; thread safe. */
	NAVIGATIONINSIGHTSRUNTIME_API void ClearNavigationTileRecordingLimits();

	/** Reads the active controller limits, or zero for both values when local limits apply; thread safe. */
	NAVIGATIONINSIGHTSRUNTIME_API void GetNavigationTileRecordingLimits(int32& OutWindowTiles, int32& OutBytesPerSecond);

	/** Game-thread setting for suppressing unchanged delivered baselines outside rebuild refreshes. */
	NAVIGATIONINSIGHTSRUNTIME_API bool GetNavigationTileDebugDedupe();

	/** Game-thread byte allowance consumed by the shared navigation recording backlog. */
	NAVIGATIONINSIGHTSRUNTIME_API int32 GetNavigationTileDebugBytesPerSecond();

	/** Game thread only; writes one budgeted record with its original world timestamp. */
	NAVIGATIONINSIGHTSRUNTIME_API void WriteNavigationTileDebugRecord(
		const ARecastNavMesh& NavMesh, const FNavigationTileDebugRecord& Record);
}
