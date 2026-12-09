// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "CoreTypes.h"
#include "Internationalization/Text.h"
#include "Math/Box.h"
#include "Misc/Optional.h"
#include "NavigationPathfindingAnalysis.h"
#include "NavigationPathfindingTarget.h"
#include "NavigationPathfindingTrace.h"
#include "Templates/SharedPointer.h"
#include "Templates/Tuple.h"

class FNavigationEventReadModel;
struct FNavigationPathfindingDrawData;

enum class ENavigationPathfindingResultFilter : uint8
{
	All, Complete, Partial, Failed
};

struct FNavigationPathfindingScope
{
	uint64 WorldId = 0;
	uint64 NavmeshObjectId = 0;
	TSet<uint64> OwnerIds;
	double Begin = -DBL_MAX;
	double End = DBL_MAX;
	ENavigationPathfindingResultFilter Result = ENavigationPathfindingResultFilter::All;
};

struct FNavigationPathfindingOwnerRow
{
	uint64 OwnerId = 0;
	uint64 WorldId = 0;
	uint64 ObjectId = 0;
	int32 QueryCount = 0;
	FText Label;
	FText Kind;
};

enum class ENavigationPathfindingDetailSection : uint8
{
	Item, Request, Endpoints, Path, EngineRequest, EnginePath, EngineItem, Projections
};

/** One inspector fact, with recorded geometry for endpoint and segment actions. */
struct FNavigationPathfindingDetailRow
{
	ENavigationPathfindingDetailSection Section = ENavigationPathfindingDetailSection::Item;
	FText Label;
	FText Value;
	FText ToolTip;
	FNavigationPathfindingTarget Target;
	FBox Bounds = FBox(ForceInit);
	bool bSelect = false;
};

/** One crossed polygon, consumed by the inspector's compact table. */
struct FNavigationPathfindingPolygonRow
{
	FNavigationPathfindingTarget Target;
	FText Id;
	FText CorridorIndex;
	FText Area;
	FText AreaToolTip;
	FText TravelCost;
	FText EnteringCost;
	FText Flags;
	/** The same flags as separate sentences, such as "Entered via nav link". */
	TArray<FString> FlagNames;

	/** One readable line, such as "Default area, entered via nav link". */
	FText GetDescription() const;
};

struct FNavigationPathfindingItemDetails
{
	TArray<FNavigationPathfindingDetailRow> Rows;
	TArray<FNavigationPathfindingPolygonRow> Polygons;
};

enum class ENavigationPathfindingRepathRowKind : uint8
{
	PreviousQuery, Invalidation, RecordedReason, Dirty, InferredPreviousQuery
};

struct FNavigationPathfindingRepathRow
{
	ENavigationPathfindingRepathRowKind Kind = ENavigationPathfindingRepathRowKind::PreviousQuery;
	double Time = 0.;
	FText Text;
	FNavigationPathfindingQueryKey Query;
	uint64 DirtyEventIndex = MAX_uint64;
};

/** Matching async events visible through the cursor; missing timestamps remain absent. */
struct FNavigationPathfindingAsyncTiming
{
	TOptional<double> Queued;
	TOptional<double> Solve;
	TOptional<double> Delivery;
	TOptional<double> Cancelled;
};

/** Editor-only projection and controller shared by details, tracks and viewport inspection. */
class FNavigationPathfindingViewModel
{
public:
	using FQueryPtr = TSharedPtr<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>;

	explicit FNavigationPathfindingViewModel(FNavigationEventReadModel& InModel);
	/** Refreshes indexes only after the read model changes; while recording is live, at most once per interval. */
	void Refresh();
	/**
	 * True when an index rebuild can wait: bOnlyLiveAppends says the only change is pathfinds appended to a live recording,
	 * and the last rebuild is younger than RefreshSeconds. A zero RefreshSeconds never defers.
	 */
	static bool CanDeferLiveIndex(bool bOnlyLiveAppends, double Now, double LastBuildTime, double RefreshSeconds);
	FNavigationPathfindingQueryKey MakeKey(uint64 QueryId) const;
	/** Selects the pathfind; it stays drawn until another one is selected or the selection is cleared. */
	bool SelectQuery(FNavigationPathfindingQueryKey Key, bool bSeek = true);
	void ClearSelectedQuery();
	/** Seeks and frames recorded returned points, falling back to requested endpoints. */
	bool FocusQuery(FNavigationPathfindingQueryKey Key) const;
	static FBox GetFocusBounds(const UE::Navigation::FPathfindingRecord& Query);
	/** Transient preview never changes selection. Owner is an identity only and is never dereferenced. */
	bool PreviewItem(const FNavigationPathfindingTarget& Target, const void* Owner = nullptr);
	/** Publishes a pointer's final target, restoring focused preview when that pointer leaves. */
	void UpdatePreview(const FNavigationPathfindingTarget& Target, const void* Owner);
	/** Retains the focused row's preview while pointer hover temporarily replaces it. */
	void SetFocusedPreview(const FNavigationPathfindingTarget& Target, const void* Owner);
	/** Releases the focus fallback without clearing an active pointer preview. */
	void ClearFocusedPreview(const FNavigationPathfindingTarget& Target, const void* Owner);
	/** Only the source that published the current preview can clear it. */
	void ClearPreview(const FNavigationPathfindingTarget& Target, const void* Owner = nullptr);
	TSharedPtr<const FNavigationPathfindingDrawData> GetPreviewDrawData(uint64 WorldId, double DrawZOffset);
	/** Whether hover can reveal the query in the selected world's viewport without a selected track. */
	bool CanPreviewHoveredQuery(uint64 WorldId) const;
	bool FocusOwner(uint64 Generation, TOptional<uint64> OwnerId);
	/** Restricts the browser to every recorded owner associated with one object. */
	bool FocusOwners(uint64 Generation, TSet<uint64> OwnerIds);
	bool InspectItem(const FNavigationPathfindingTarget& Target);
	FNavigationPathfindingItemDetails ReadItemDetails(const FNavigationPathfindingTarget& Target);
	/** Formats recorded filter values without decimal grouping or unlimited numeric sentinels. */
	static FText GetCostLimitText(double CostLimit);
	static FText GetFlagsText(uint32 Flags);
	/** Treats a recording as reached across sub-millisecond cursor rounding. */
	static bool IsRecordingVisible(double RecordingTime, double CursorTime);
	FQueryPtr FindQuery(FNavigationPathfindingQueryKey Key) const;
	void ReadQueries(const FNavigationPathfindingScope& Scope, TArray<FQueryPtr>& OutQueries) const;
	/**
	 * Summarizes the queries in a browser scope in a single binary-searched pass without materializing intermediate arrays:
	 * populates owner counts, latest query per owner (plus MAX_uint64 for the overall latest), result-filter counts
	 * under OwnerFilter, and all matching queries (newest first) in the index slice [StartIndex, EndIndex).
	 * Passing InOutScannedEnd > StartIndex scans only the newly appended tail [InOutScannedEnd, EndIndex) incrementally.
	 */
	struct FBrowserSummary
	{
		int32 StartIndex = 0;
		int32 EndIndex = 0;
		int32 InRangeCount = 0;
		int32 MatchingCount = 0;
		int32 ResultCounts[4] = {};
		TMap<uint64, int32> OwnerCounts;
		TMap<uint64, FQueryPtr> LatestQueryByOwner;
		TArray<FQueryPtr> MatchingQueries;
	};
	void SummarizeBrowserScope(const FNavigationPathfindingScope& InRangeScope,
		const TSet<uint64>& OwnerFilter, ENavigationPathfindingResultFilter ResultFilter,
		FBrowserSummary& OutSummary) const;
	/**
	 * Scans only newly appended queries in [FromIndex, EndIndex) for an unchanged scope, returning the new EndIndex
	 * and populating DeltaSummary with the incremental counts, latest-per-owner updates, and newest-first matching rows.
	 */
	int32 SummarizeBrowserScopeDelta(const FNavigationPathfindingScope& InRangeScope,
		const TSet<uint64>& OwnerFilter, ENavigationPathfindingResultFilter ResultFilter,
		int32 FromIndex, FBrowserSummary& OutDelta) const;
	void ReadOwners(uint64 NavmeshObjectId, TArray<uint64>& OutOwnerIds) const;
	FNavigationPathfindingCounts CountQueries(const FNavigationPathfindingScope& Scope) const;
	void ReadIssues(const FNavigationPathfindingScope& Scope, TArray<FNavigationPathfindingIssue>& OutIssues);

	/** Reads the issues involving one pathfind that were detected at or before Time, newest first. */
	void ReadQueryIssues(uint64 QueryId, double Time, TArray<FNavigationPathfindingIssue>& OutIssues);
	void ReadQueryDirty(FNavigationPathfindingQueryKey Key, double Time,
		TArray<FNavigationPathfindingDirtyRelationship>& OutRelationships);
	/**
	 * Earliest time after Time at which the dirty relationships or issues of the query can change what ReadQueryDirty
	 * and ReadIssues return. Returns Time when the caches have not been built yet.
	 */
	double GetNextEvidenceTime(FNavigationPathfindingQueryKey Key, double Time);
	void ReadDirtyQueries(uint64 DirtyEventIndex, double Time,
		TArray<FNavigationPathfindingDirtyRelationship>& OutRelationships);
	/** Keeps recorded causes distinct from inferred replacement links; never infers a unique Dirty cause. */
	void ReadRepathRows(FNavigationPathfindingQueryKey Key, double Time,
		TArray<FNavigationPathfindingRepathRow>& OutRows);
	/** Resolves retained request rows before moving the cursor or pinning a tile. */
	bool OpenRelatedDirty(uint64 ExpectedGeneration, uint64 DirtyEventIndex, bool bFocus = true);
	static FText GetIssueTitle(ENavigationPathfindingIssueRule Rule);
	FText GetIssueTitle(const FNavigationPathfindingIssue& Issue) const;
	static bool HasRecordedNodeLimit(const UE::Navigation::FPathfindingRecord& Query);
	FNavigationPathfindingAsyncTiming ReadAsyncTiming(FNavigationPathfindingQueryKey Key, double Time) const;
	FText GetIssueReason(const FNavigationPathfindingIssue& Issue) const;
	static FText GetIssueAdvice(ENavigationPathfindingIssueRule Rule);
	static FText GetRelationshipText(ENavigationPathfindingDirtyRelationship Kind);
	uint64 ResolveWorld(const UE::Navigation::FPathfindingRecord& Query) const;
	uint64 ResolveNavmesh(const UE::Navigation::FPathfindingRecord& Query) const;
	FText GetOwnerLabel(uint64 OwnerId, uint64 WorldId = 0) const;
	FText GetIdentityToolTip(const UE::Navigation::FPathfindingRecord& Query) const;
	FBox GetItemBounds(const FNavigationPathfindingTarget& Target) const;
	static FText GetResultText(const UE::Navigation::FPathfindingRecord& Query);
	static FText GetFailureText(const UE::Navigation::FPathfindingRecord& Query);
	/** Formats an identifier without digit grouping, so ids read as ids rather than amounts. */
	static FText GetIdText(uint64 Id);
	/** Shares the selected pathfind's geometry, recorded at its own time, between rendering and picking. */
	TSharedPtr<const FNavigationPathfindingDrawData> GetDrawData(uint64 WorldId, double DrawZOffset);
	void CollectDiagnostics(double Time, TArray<FString>& OutLines);

	TArray<TSharedPtr<FNavigationPathfindingOwnerRow>> Owners;
	FNavigationPathfindingQueryKey SelectedQuery;
	FNavigationPathfindingTarget SelectedItem;
	FNavigationPathfindingTarget HoveredItem;
	TOptional<uint64> FocusedOwner;
	TSet<uint64> FocusedOwners;
	uint64 SelectionRevision = 0;
	uint64 HoverRevision = 0;
	/** Advances whenever the dirty-relationship and repath caches reset, including after a deferred live refresh. */
	uint64 DirtyCacheRevision = 0;
	uint64 GetIndexEpoch() const
	{
		return IndexEpoch;
	}
	uint64 IndexBuilds = 0;
	uint64 IssueBuilds = 0;
	uint64 DirtyJoinBuilds = 0;
	/** Counts the historical geometry searches GetItemBounds runs; repeated calls on an unchanged recording reuse the result. */
	mutable uint64 HistoricalBoundsLookups = 0;
	bool bQueryDetails = false;

private:
	const void* PreviewOwner = nullptr;
	const void* FocusedPreviewOwner = nullptr;
	FNavigationPathfindingTarget FocusedPreviewTarget;
	bool Matches(const UE::Navigation::FPathfindingRecord& Query, const FNavigationPathfindingScope& Scope) const;
	const TArray<FQueryPtr>& GetQueryIndex(const FNavigationPathfindingScope& Scope) const;
	/** The scope's issues, newest first, brought up to date once per index rebuild. */
	const TArray<FNavigationPathfindingIssue>& GetIssueCache(uint64 WorldId, uint64 NavmeshObjectId);
	FNavigationEventReadModel& Model;
	uint64 Generation = MAX_uint64;
	uint64 CachedRevision = MAX_uint64;
	uint64 CachedDirtyRevision = MAX_uint64;
	uint64 CachedStructureRevision = MAX_uint64;
	double LastIndexBuildTime = -DBL_MAX;
	/** The structure revision the indexes were built for; while it holds, a rebuild only adds the appended pathfinds. */
	uint64 IndexedStructureRevision = MAX_uint64;
	int32 IndexedArrivals = 0;
	/** Counts of the matching queries up to each time, for one world and navmesh, extended as the indexes grow. */
	struct FCountPrefix
	{
		uint64 Epoch = MAX_uint64;
		bool bAllQueries = false;
		int32 Scanned = 0;
		TArray<double> Times;
		TArray<FNavigationPathfindingCounts> Cumulative;
	};

	/** Advances whenever the indexes start over rather than grow. */
	uint64 IndexEpoch = 0;
	mutable TMap<TPair<uint64, uint64>, FCountPrefix> CountPrefixes;
	TMap<uint64, TSet<uint64>> SeenOwnersByMesh;
	TMap<uint64, TSharedPtr<FNavigationPathfindingOwnerRow>> OwnerRowsById;
	TArray<FQueryPtr> Queries;
	TMap<uint64, TArray<FQueryPtr>> QueriesByOwner;
	TMap<uint64, TArray<FQueryPtr>> QueriesByMesh;
	TMap<uint64, TArray<FQueryPtr>> QueriesByWorld;
	TMap<uint64, TArray<uint64>> OwnersByMesh;
	TMap<uint64, TMap<FString, TArray<uint64>>> OwnerNamesByWorld;
	TMap<uint64, FText> WorldLabels;
	TSharedPtr<const FNavigationPathfindingDrawData> DrawData;
	TSharedPtr<const FNavigationPathfindingDrawData> PreviewDrawData;
	/** The records the cached draw data was built from; a new pathfind elsewhere in the recording leaves them equal. */
	FQueryPtr PreviewDrawQuery;
	uint64 PreviewDrawRevision = MAX_uint64;
	uint64 PreviewDrawStateRevision = MAX_uint64;
	double PreviewDrawOffset = DBL_MAX;
	FQueryPtr DrawQuery;
	uint64 DrawRevision = MAX_uint64;
	uint64 DrawStateRevision = MAX_uint64;
	double DrawOffset = DBL_MAX;
	/** One world and navmesh scope: its incremental analysis and the issues it found, newest first. */
	struct FIssueCache
	{
		FNavigationPathfindingIssueAnalysis Analysis;
		TArray<FNavigationPathfindingIssue> Newest;
		/** The same issues grouped by involved query, in analysis order, so one pathfind reads only its own issues. */
		TMap<uint64, TArray<FNavigationPathfindingIssue>> ByQuery;
		int32 Merged = 0;
		int32 GroupedIssues = 0;
		uint64 FullUpdates = MAX_uint64;
		uint64 IndexRevision = MAX_uint64;
	};

	TMap<uint64, TMap<uint64, TUniquePtr<FIssueCache>>> IssuesByWorldAndMesh;
	TMap<uint64, TArray<FNavigationPathfindingDirtyRelationship>> QueryDirty;
	TMap<uint64, TArray<FNavigationPathfindingDirtyRelationship>> DirtyQueries;
	TMap<uint64, TArray<FNavigationPathfindingRepathRow>> RepathRowsByQuery;
	/** Historical geometry bounds by target. The Focus button asks for them on every paint, and the search reads whole cursor states. */
	struct FHistoricalBoundsCache
	{
		uint64 StateRevision = MAX_uint64;
		uint64 StructureRevision = MAX_uint64;
		uint64 RegistryRevision = MAX_uint64;
		TArray<TPair<FNavigationPathfindingTarget, FBox>> Entries;
	};

	mutable FHistoricalBoundsCache HistoricalBounds;
};
