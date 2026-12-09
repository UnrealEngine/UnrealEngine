// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "NavMesh/NavigationHistogram.h"
#include "NavigationMeshActivity.h"
#include "NavigationPathfindingAnalysis.h"
#include "NavigationStateModel.h"
#include "NavigationWorldSelection.h"
#include "RewindDebuggerTypes.h"
#include "Templates/SharedPointer.h"
#include "Templates/Tuple.h"

class SNavigationDetails;
class FNavigationPathfindingViewModel;
struct FNavigationPathfindingAsyncTiming;
struct FNavigationPathfindingDirtyRelationship;

namespace RewindDebugger
{
	class FRewindDebuggerTrack;
}

namespace TraceServices
{
	class IAnalysisSession;
}

struct FNavigationRecordedMesh
{
	RewindDebugger::FObjectId ObjectId;
	uint64 WorldId = 0;
	FString Name;
};

/** One entry of the event list. It indexes the provider's shared event instead of copying its text, tile, or bounds. */
struct FNavigationEventRow
{
	uint64 SessionGeneration = 0;
	uint64 PathfindingNavDataId = 0;
	uint64 WorldId = 0;
	RewindDebugger::FObjectId ObjectId;
	double RecordingTime = 0.;
	/** The provider event the row lists; unset for rows a view adds itself, such as dividers. */
	TSharedPtr<const FNavigationStateEvent, ESPMode::ThreadSafe> Event;
	/** Text of a row without an event. GetMessage builds the text of the other rows. */
	FString Message;
	uint64 ProviderEventIndex = MAX_uint64;
	ENavigationRecordKind Kind = ENavigationRecordKind::Unknown;

	/** The recorded row text, a summary of a pathfinding or polygon event, or Message for a row without an event. */
	FString GetMessage() const;
	/** Source of a decoded state row; empty for other rows. */
	const FString& GetSource() const;
	const FString& GetSourcePath() const;
	bool IsSpawnedAtRuntime() const;
	/** Tile key from the shared provider event, or default when the row has no event. */
	FNavigationTileKey GetTile() const;
	/** Bounds from the shared provider event, or invalid when the row has no event. */
	const FBox& GetBounds() const;
	/** The decoded state row, or null when the row has no event or its row did not decode. */
	const FNavigationStateEvent* GetDecodedRow() const;
};

/** A request to pin a tile in the viewport card; each overlay applies a given Id once. */
struct FNavigationPinRequest
{
	uint64 Id = 0;
	uint64 SessionGeneration = 0;
	uint64 NavDataId = 0;
	FNavigationTileKey Tile;
};

struct FNavigationMetricSample
{
	RewindDebugger::FObjectId ObjectId;
	ENavigationHistogramMetric Metric = ENavigationHistogramMetric::DroppedRecords;
	double RecordingTime = 0.;
	double Value = 0.;
};

/** Keeps one query-time state and its lookup indexes alive while building item details. */
struct FNavigationPathfindingItemContext
{
	FNavigationCursorState State;
	TMap<uint64, int32> CorridorIndices;
	TMap<uint64, const FNavigationTilePolygons*> PolygonTiles;
	TSet<uint64> LinkPreviousPolygons;
};

/**
 * Indexes the provider's events under a read scope. It shares the provider's immutable events and payloads instead of
 * copying them, and keeps the whole session; widgets never retain provider or UObject references.
 */
class FNavigationEventReadModel
{
public:
	/** Tracks register for their lifetime; the extension reads visibility only while the timeline tab is open. */
	void RegisterNavigationTrack(const RewindDebugger::FRewindDebuggerTrack* Track);
	void UnregisterNavigationTrack(const RewindDebugger::FRewindDebuggerTrack* Track);
	bool HasVisibleNavigationTrack() const;
	void Reset();
	bool SetSession(const TSharedPtr<const TraceServices::IAnalysisSession>& Session);
	bool IsSessionCurrent(const TSharedPtr<const TraceServices::IAnalysisSession>& Session,
		uint64 ExpectedGeneration) const;
	bool Refresh(const TSharedPtr<const TraceServices::IAnalysisSession>& Session, uint64 ExpectedGeneration);
	/** True while the bound analysis session still receives a recording. */
	bool IsAnalysisLive() const;
	void SetWorldMetadata(const FNavigationWorldCandidate& World);
	/**
	 * Consumes provider append order: state rows feed the event list and state model, metrics become samples.
	 * NavDataId is the navmesh object a pathfinding event's identity resolves to; other events pass their own NavDataId.
	 */
	void AppendNavigationEvent(const FNavigationStateEventRef& Event, uint64 NavDataId);
	void AppendNavigationEvent(const FNavigationStateEventRef& Event);
	/** Decodes the event as the provider does, then appends it. */
	void AppendNavigationEvent(const FNavigationStateEvent& Event);
	/** Commits only current-generation requests and keeps same-world mesh changes out of the decision cache. */
	bool CommitWorldSelection(uint64 ExpectedGeneration, const FNavigationNativeWorldObservation& Native);
	bool IsMeshEligible(uint64 NavDataId) const;
	const TArray<uint64>& GetEligibleMeshIds() const;
	const TMap<uint64, FNavigationWorldCandidate>& GetWorldMetadata() const;
	const TArray<FNavigationWorldCandidate>& GetWorldCandidates() const;
	const FNavigationWorldSelectionResult& GetWorldSelection() const;
	uint64 GetSessionGeneration() const;
	void AddMesh(const FNavigationRecordedMesh& Mesh);
	/**
	 * Materializes all pending event rows into Events on first access and returns them sorted by RecordingTime.
	 * Headless recording skips building FNavigationEventRow objects until Details or another reader queries them.
	 */
	const TArray<TSharedPtr<FNavigationEventRow>>& GetEvents() const;
	/** True while at least one appended event has not yet been materialized into Events. */
	bool HasPendingEventRows() const
	{
		return !PendingEventRows.IsEmpty() || (!bEventRowsMaterialized && PendingProviderEventEnd > 0);
	}
	void FilterEvents(uint64 WorldId, const RewindDebugger::FObjectId& ObjectId,
		FName Category, const FString& Text, TArray<TSharedPtr<FNavigationEventRow>>& OutRows,
		double Begin = -DBL_MAX, double End = DBL_MAX) const;
	const FNavigationRecordedMesh* FindMesh(const RewindDebugger::FObjectId& ObjectId) const;
	bool HasMesh(const RewindDebugger::FObjectId& ObjectId) const;
	/** True when the selected track belongs to a recorded navmesh, or no track is selected and the dropdown selects one. */
	bool IsNavigationTrackSelected(const RewindDebugger::FRewindDebuggerTrack* Track) const;
	double GetDroppedRecordsAt(uint64 WorldId, const RewindDebugger::FObjectId& ObjectId,
		double RecordingTime) const;
	/**
	 * Estimates the read model's own storage: the index rows, samples, lookup maps and keyframes. Events and payloads it
	 * shares with the provider count in GetProviderAllocatedSize only.
	 */
	int64 GetAllocatedSize() const;
	/** Estimates storage held by the bound session's navigation provider. */
	int64 GetProviderAllocatedSize() const;
	/** Reads the bound session provider's event count and earliest event time; both stay unchanged without a provider. */
	void ReadProviderEventStats(uint64& OutEventCount, TOptional<double>& OutEarliestTime) const;
	/** Recording time of the earliest event the read model holds; unset before any event. */
	TOptional<double> GetEarliestEventTime() const;
	/**
	 * Selects a navmesh the user chose. Within the recording it comes back after a world or eligibility change while it is
	 * still recorded, and after the recording stops; an empty ID or a new recording clears it.
	 */
	void SelectMesh(const RewindDebugger::FObjectId& ObjectId);
	void PreferMesh(const RewindDebugger::FObjectId& ObjectId);

	TArray<FNavigationRecordedMesh> Meshes;
	/** Materialized event rows; call GetEvents() to ensure lazy rows are built before reading. */
	mutable TArray<TSharedPtr<FNavigationEventRow>> Events;
	TArray<FNavigationMetricSample> Samples;
	TMap<uint64, TSharedPtr<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>> PathfindingQueries;
	/**
	 * Pathfinds in arrival order since PathfindingStructureRevision last changed, so an index that is current for that
	 * revision can add just what arrived after the entries it has consumed. Count them with GetPathfindingArrivalCount.
	 */
	TArray<TSharedPtr<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>> PathfindingArrivals;
	uint64 PathfindingArrivalsRevision = MAX_uint64;
	int32 GetPathfindingArrivalCount() const
	{
		return PathfindingArrivalsRevision == PathfindingStructureRevision ? PathfindingArrivals.Num() : 0;
	}
	TMap<uint64, TArray<uint64>> PathfindingQueriesByOwner;
	TMap<uint64, UE::Navigation::FPathfindingIdentity> PathfindingIdentities;
	TMap<uint64, TSharedPtr<const UE::Navigation::FPathfindingFilterSnapshot, ESPMode::ThreadSafe>> PathfindingFilters;
	TArray<TSharedPtr<const UE::Navigation::FPathfindingInvalidation, ESPMode::ThreadSafe>> PathfindingInvalidations;
	TMap<uint32, TArray<TSharedPtr<const UE::Navigation::FPathfindingAsyncEvent, ESPMode::ThreadSafe>>> PathfindingAsyncEvents;
	/** Path tiles the runtime dropped unbuilt, in arrival order; they explain corridor polygons without geometry. */
	TArray<TSharedPtr<const FNavigationPathTileDrop>> PathTileDrops;
	/** Zero selects the unowned index; other values match recorded objects and their aliases. */
	void ReadPathfindingQueriesForObject(uint64 ObjectId,
		TFunctionRef<void(const UE::Navigation::FPathfindingRecord&)> Callback) const;
	/** Issues become visible through Time; OutCandidateVisits counts endpoint comparisons when supplied. */
	void GetPathfindingIssues(TArray<FNavigationPathfindingIssue>& OutIssues, double Time = DBL_MAX,
		uint64 WorldId = 0, uint64 NavmeshObjectId = 0, uint64* OutCandidateVisits = nullptr) const;
	/**
	 * Brings the analysis up to date and returns all its issues in detection order, equal to GetPathfindingIssues with
	 * unlimited time. Pathfinds appended after the last analyzed one are the only ones analyzed; any other change to
	 * the pathfinds or their metadata analyzes everything again. Use one analysis per world and navmesh.
	 */
	const TArray<FNavigationPathfindingIssue>& UpdatePathfindingIssues(FNavigationPathfindingIssueAnalysis& Analysis,
		uint64 WorldId = 0, uint64 NavmeshObjectId = 0, uint64* OutCandidateVisits = nullptr) const;
	/** Empty owner sets include every owner; zero explicitly selects unowned queries. */
	void GetPathfindingQueriesAtOrBefore(const TSet<uint64>& OwnerIds, double Time,
		TArray<TSharedPtr<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>>& OutQueries) const;
	/** Latest retained query at or before Time; the pointer is valid until this model changes. */
	const UE::Navigation::FPathfindingRecord* FindCurrentPathfindingQuery(uint64 OwnerId, double Time) const;
	/** Returns this path's revisions through the selected query, oldest first. */
	void GetPathfindingRepathChain(uint64 QueryId,
		TArray<TSharedPtr<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>>& OutQueries) const;
	/** Returns one compatible invalidated path, without claiming recorded replacement lineage. */
	TSharedPtr<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe> FindInferredPathfindingPreviousQuery(
		uint64 QueryId, uint64* OutCandidateVisits = nullptr) const;
	/** Zero clears selection; an unknown ID returns false and preserves the current selection. */
	bool SelectPathfindingQuery(uint64 QueryId);
	/** The selected pathfind at any cursor time, filtered by optional recorded world; zero accepts any world. */
	const UE::Navigation::FPathfindingRecord* GetSelectedPathfindingQuery(uint64 WorldId = 0) const;
	/** Returns captured corridor spans and search-cost increments; omitted detail leaves costs unset. */
	void BuildPathfindingSegments(uint64 QueryId, TArray<FNavigationPathfindingSegment>& OutSegments) const;
	/** Uses query-time history and filter facts; missing geometry and custom predicates remain unknown. */
	void BuildPathfindingItemContext(uint64 QueryId, FNavigationPathfindingItemContext& OutContext);
	/** How much of a pathfind's corridor has recorded tile geometry visible at the pathfind's time. */
	struct FPathTileCoverage
	{
		uint64 QueryId = 0;
		double RecordingTime = 0.;
		int32 CorridorPolygons = 0;
		int32 CoveredPolygons = 0;
		int32 CoveredTiles = 0;
		/** Uncovered corridor polygons on tiles that the runtime dropped unbuilt after the wait limit. */
		int32 DroppedPolygons = 0;
		/** Wait limit of the drops behind DroppedPolygons; zero without drops. */
		double MaxWaitSeconds = 0.;
	};
	/** Coverage of the newest MaxQueries pathfinds, newest first. */
	TArray<FPathTileCoverage> GetPathTileCoverage(int32 MaxQueries);
	/** Coverage of one retained pathfind; an unknown query returns zero counts. */
	FPathTileCoverage GetPathTileCoverage(uint64 QueryId, const FNavigationPathfindingItemContext& Context) const;
	FNavigationPathfindingItemExplanation ExplainPathfindingItem(uint64 QueryId, uint64 ItemId,
		ENavigationPathfindingItemKind Kind = ENavigationPathfindingItemKind::Polygon, int32 LinkIndex = INDEX_NONE,
		const FNavigationPathfindingItemContext* Context = nullptr, const FNavigationPathfindingTarget* Target = nullptr);
	/** Copies provider joins on demand; no provider reference escapes the read scope. */
	void FindPathfindingDirtyRelationships(uint64 QueryId,
		TArray<FNavigationPathfindingDirtyRelationship>& OutRelationships) const;
	/** Reverse lookup of the same provider joins, copied while holding its read scope. */
	void FindDirtyPathfindingRelationships(uint64 DirtyEventIndex,
		TArray<FNavigationPathfindingDirtyRelationship>& OutRelationships) const;
	void CollectPathfindingDump(double Time, TArray<FString>& OutLines) const;
	/** Shared editor selection and copied display data for pathfind widgets; refreshes indexes on access. */
	FNavigationPathfindingViewModel& GetPathfindingViewModel();
	/** Returns the existing pathfinding view model without triggering an index refresh, or nullptr if not yet created. */
	FNavigationPathfindingViewModel* PeekPathfindingViewModel() const
	{
		return PathfindingViewModel.Get();
	}
	FNavigationPathfindingAsyncTiming ReadPathfindingAsyncTiming(
		const UE::Navigation::FPathfindingRecord& Query, double Time) const;
	/**
	 * True when both owner ids name one object in one world. Queued and delivery events carry the game-thread owner id,
	 * while a query solved on a worker carries the worker owner id of the same object.
	 */
	bool IsSamePathfindingOwner(uint64 FirstOwnerId, uint64 SecondOwnerId) const;
	FNavigationPathfindingCounts PathfindingTotals;
	TMap<uint64, FNavigationPathfindingCounts> PathfindingCountsByOwner;
	/** Pathfinds and rebuilt tiles per navmesh, counted as events arrive; history folding does not lower them. */
	TMap<uint64, FNavigationMeshActivity> MeshActivityByNavData;
	/**
	 * Pathfinds per pathfinding identity id. A query names its navmesh by identity id, which maps to the navmesh object
	 * id only once the identity arrives, so GetMeshActivity resolves the ids when it is read.
	 */
	TMap<uint64, int32> PathfindsByIdentity;
	/** The last active_tiles of each navmesh's Info rows, in arrival order. */
	TMap<uint64, int32> LastActiveTilesByNavData;
	/** Shared by the dropdown, the toolbar and the selected Rewind Debugger track. */
	FNavigationMeshSyncGuard MeshSync;
	FNavigationMeshActivity GetMeshActivity(uint64 NavDataId) const;
	/**
	 * The one attribution of a pathfind to a navmesh, shared by the activity counts, the pathfind browser and the tracks:
	 * the navmesh object id the pathfind's identity id resolves to, or zero when the identity is absent or names no navmesh.
	 * A pathfind with zero belongs to no navmesh and is only part of the all-navmeshes view.
	 */
	uint64 ResolvePathfindNavmesh(uint64 IdentityId) const;
	/** The newest active_tiles an Info row reported for a navmesh, or INDEX_NONE when none did. */
	int32 GetLastActiveTiles(uint64 NavDataId) const;
	/** True when at least one recorded navmesh is in use; recomputed only after activity, identities or navmeshes change. */
	bool HasUsedMesh() const;
	/** Counts a tile state row that says a tile was rebuilt and notes that the navmesh has tiles; called as each event is appended. */
	void CountRebuiltTile(const FNavigationStateEvent& Event);
	/** Selects a navmesh the user chose in a dropdown, with the same follow-up as the details dropdown. */
	void SelectMeshFromPick(const RewindDebugger::FObjectId& ObjectId);
	uint64 SelectedPathfindingQueryId = 0;
	uint64 PathfindingRevision = 0;
	/**
	 * Like PathfindingRevision, but appended pathfind events do not advance it. A retained query's record never changes,
	 * so what is derived from only that record and the metadata stays valid across it.
	 */
	uint64 PathfindingStructureRevision = 0;
	uint64 DirtyRelationshipRevision = 0;
	uint64 Revision = 0;
	uint64 RegistryRevision = 0;
	uint64 WorldCandidateRevision = 0;
	uint64 WorldSelectionRevision = 0;
	uint64 EligibleMeshesRevision = 0;
	TWeakPtr<SNavigationDetails> DetailsWidget;
	uint64 DroppedRows = 0;
	bool bHasGameplayProvider = false;
	FNavigationStateModel StateModel;
	uint64 PolygonTilesReceived = 0;
	uint64 PolygonBytesReceived = 0;
	double PolygonKBPerSecond = 0.;
	RewindDebugger::FObjectId SelectedObjectId;
	uint64 SelectedWorldId = 0;
	FString SelectedSource;
	/** Link under the mouse in the viewport overlay, which the renderer highlights. */
	FNavigationLinkKey HoveredLink;
	FNavigationPolygonKey HoveredPolygon;
	/** The free cursor can highlight another item while the card keeps its pin. */
	FNavigationLinkKey PointerLink;
	FNavigationPolygonKey PointerPolygon;
	bool bHoverPinned = false;
	const void* ViewportHighlightOwner = nullptr;
	/** Asks every viewport overlay to pin the tile, as a click on it would. */
	void RequestPin(uint64 NavDataId, const FNavigationTileKey& Tile)
	{
		PinRequest = FNavigationPinRequest{PinRequest.Id + 1, SessionGeneration, NavDataId, Tile};
	}
	FNavigationPinRequest PinRequest;
	/** OutKBPerSecond is -1 when folded history overlaps the one-second bandwidth window. */
	void GetPolygonStatsAt(double Time, uint64 NavDataId, uint64& OutSnapshots, double& OutKBPerSecond) const;

private:
	TSet<const RewindDebugger::FRewindDebuggerTrack*> NavigationTracks;
	TSharedPtr<FNavigationPathfindingViewModel> PathfindingViewModel;
	void RefreshWorldCandidates();
	void AddRecordedData(uint64 NavDataId);
	void AddEventRow(TSharedRef<FNavigationEventRow> Row) const;
	void BuildAndAddEventRow(const FNavigationStateEventRef& EventRef, uint64 NavDataId, ENavigationRecordKind Kind) const;
	struct FPendingEventRow
	{
		FNavigationStateEventRef Event;
		uint64 NavDataId = 0;
		ENavigationRecordKind Kind = ENavigationRecordKind::Unknown;
	};
	void EnqueueEventRow(const FNavigationStateEventRef& EventRef, uint64 NavDataId, ENavigationRecordKind Kind);
	void MaterializeEventRows() const;
	/** The navmesh the user chose last; SelectedObjectId falls back to it. */
	RewindDebugger::FObjectId PreferredObjectId;
	/** The recording PreferredObjectId belongs to; Stop resets the model but keeps the same analysis session. */
	TWeakPtr<const TraceServices::IAnalysisSession> PreferredSession;
	mutable TMap<uint64, TArray<TWeakPtr<FNavigationEventRow>>> PathfindingEventRows;
	/**
	 * Compact pending list built during headless recording when no provider session is bound (e.g. direct AppendNavigationEvent
	 * calls in tests), or when bound to a session. Materialized on first GetEvents()/FilterEvents() call.
	 */
	mutable TArray<FPendingEventRow> PendingEventRows;
	mutable uint64 PendingProviderEventEnd = 0;
	mutable bool bEventRowsMaterialized = false;
	double EarliestEventTime = DBL_MAX;
	TWeakPtr<const TraceServices::IAnalysisSession> AnalysisSession;
	bool bSessionBound = false;
	uint64 SessionGeneration = 0;
	TSet<uint64> RecordedNavDataIds;
	TSet<uint64> ResolvedMeshNavDataIds;
	uint64 LastGameplayWorldRefreshCount = 0;
	TMap<uint64, FNavigationWorldCandidate> WorldMetadata;
	TArray<FNavigationWorldCandidate> WorldCandidates;
	TArray<uint64> EligibleMeshIds;
	FNavigationWorldSelectionResult WorldSelection;
	uint64 SelectedCandidateRevision = MAX_uint64;
	bool bCandidatesDirty = false;
	bool bUnresolvedWorlds = false;
	uint64 ProviderCursor = 0;
	uint64 PathfindingMetadataRevision = 0;
	/** Advances when MeshActivityByNavData or PathfindsByIdentity change. */
	uint64 MeshActivityRevision = 0;
	struct FPolygonSnapshotIndexEntry
	{
		double Time = 0.;
		uint64 PayloadBytes = 0;
	};
	struct FDroppedRecordSample
	{
		double RecordingTime = 0.;
		double Value = 0.;
	};
	/** Per-mesh polygon snapshots sorted by Time for O(log N) lookup in GetPolygonStatsAt. */
	TMap<uint64, TArray<FPolygonSnapshotIndexEntry>> PolygonSnapshotsByMesh;
	/** Per-mesh DroppedRecords samples sorted by RecordingTime for O(log N) lookup in GetDroppedRecordsAt. */
	TMap<uint64, TArray<FDroppedRecordSample>> DroppedSamplesByMesh;
	/** What the cached HasUsedMesh answer was computed from: activity revision, metadata revision and navmesh count. */
	mutable TTuple<uint64, uint64, int32> UsedMeshCacheKey = MakeTuple(MAX_uint64, MAX_uint64, -1);
	mutable bool bUsedMeshCache = false;
	mutable uint64 OwnerLookupMetadataRevision = MAX_uint64;
	mutable uint64 OwnerLookupSessionGeneration = MAX_uint64;
	mutable int32 OwnerLookupIdentityCount = INDEX_NONE;
	mutable TMap<uint64, TArray<uint64>> PathfindingOwnersByObject;
};

