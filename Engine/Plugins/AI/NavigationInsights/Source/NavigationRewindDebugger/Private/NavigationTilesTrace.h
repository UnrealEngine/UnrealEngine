// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Common/ProviderLock.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Containers/Map.h"
#include "Hash/xxhash.h"
#include "Misc/Optional.h"
#include "NavigationPathfindingAnalysis.h"
#include "NavigationStateModel.h"
#include "Templates/Function.h"
#include "Trace/Analyzer.h"
#include "TraceServices/ModuleService.h"

/**
 * Session-owned navigation events. Each event is immutable once appended, so readers keep the shared refs they read
 * under a provider read scope instead of copying the events.
 */
class FNavigationTilesProvider final : public TraceServices::IProvider,
	public TraceServices::IEditableProvider
{
public:
	virtual void BeginRead() const override;
	virtual void EndRead() const override;
	virtual void ReadAccessCheck() const override;
	virtual void BeginEdit() const override;
	virtual void EndEdit() const override;
	virtual void EditAccessCheck() const override;
	/** Decodes a state row once, as FNavigationStateModel::DecodeRecordedEvent does, then stores the event for the session. */
	void Append(FNavigationStateEvent Event);
	/** Estimated session allocation, including shared payloads. Requires a provider read scope. */
	int64 GetAllocatedSize() const;
	void ReadEvents(uint64& Cursor, TFunctionRef<void(const FNavigationStateEventRef&)> Callback) const;
	uint64 GetEventCount() const
	{
		ReadAccessCheck();
		return Events.Num();
	}
	/** Recording time of the first event, which every reader can still reach; unset before any event. */
	TOptional<double> GetEarliestEventTime() const;
	void AppendPathfinding(UE::Navigation::FPathfindingRecord Record);
	void AppendPathfindingIdentity(UE::Navigation::FPathfindingIdentity Identity);
	void AppendPathfindingFilter(uint64 Id, UE::Navigation::FPathfindingFilterSnapshot Filter);
	void AppendPathfindingAsync(UE::Navigation::FPathfindingAsyncEvent Event);
	void AppendPathfindingInvalidation(UE::Navigation::FPathfindingInvalidation Event);
	uint64 ResolvePathfindingObjectId(uint64 IdentityId) const;
	void ReadPathfindingQueries(uint64 OwnerId,
		TFunctionRef<void(const UE::Navigation::FPathfindingRecord&)> Callback) const;
	void ReadPathfindingQueriesForObject(uint64 ObjectId,
		TFunctionRef<void(const UE::Navigation::FPathfindingRecord&)> Callback) const;
	const UE::Navigation::FPathfindingRecord* FindPathfindingQuery(uint64 Id) const;
	void FindPathfindingDirtyRelationships(uint64 QueryId,
		TArray<FNavigationPathfindingDirtyRelationship>& OutRelationships) const;
	void FindDirtyPathfindingRelationships(uint64 DirtyEventIndex,
		TArray<FNavigationPathfindingDirtyRelationship>& OutRelationships) const;
	uint64 GetPathfindingMetadataRevision() const;
	void CopyPathfindingMetadata(TMap<uint64, UE::Navigation::FPathfindingIdentity>& OutIdentities,
		TMap<uint64, TSharedPtr<const UE::Navigation::FPathfindingFilterSnapshot, ESPMode::ThreadSafe>>& OutFilters) const;
	uint64 GetTilesReceived() const
	{
		ReadAccessCheck();
		return TilesReceived;
	}

	uint64 GetBytesReceived() const
	{
		ReadAccessCheck();
		return BytesReceived;
	}

	double GetKBPerSecond() const
	{
		ReadAccessCheck();
		return KBPerSecond;
	}

	uint64 GetRejectedPayloads() const
	{
		ReadAccessCheck();
		return RejectedPayloads;
	}
	void RejectPayload();

	/**
	 * Returns the decoded payload stored for these exact snapshot bytes and counts the reuse, or null when none is stored.
	 * ContentHash selects the bucket; Digest covers every received field, so a ContentHash collision never aliases.
	 * Requires a provider edit scope.
	 */
	TSharedPtr<const FNavigationTilePolygons> ReuseGeometry(uint64 ContentHash, const FXxHash128& Digest);
	/** Stores a decoded payload so later snapshots with the same bytes share it. Requires a provider edit scope. */
	void StoreGeometry(uint64 ContentHash, const FXxHash128& Digest, TSharedRef<const FNavigationTilePolygons> Polygons);

	/** Distinct decoded payloads the session stores. */
	uint64 GetStoredGeometryCount() const
	{
		ReadAccessCheck();
		return StoredGeometryCount;
	}

	/** Snapshots that reused a stored payload instead of decoding their own copy. */
	uint64 GetReusedGeometryCount() const
	{
		ReadAccessCheck();
		return ReusedGeometryCount;
	}

#if WITH_DEV_AUTOMATION_TESTS
	uint64 GetDirtyRelationshipQueryVisits() const
	{
		ReadAccessCheck();
		return DirtyRelationshipQueryVisits;
	}
	uint64 GetDirtyRelationshipEventVisits() const
	{
		ReadAccessCheck();
		return DirtyRelationshipEventVisits;
	}
	uint64 GetDirtyRelationshipSegmentVisits() const
	{
		ReadAccessCheck();
		return DirtyRelationshipSegmentVisits;
	}

	uint64 GetBandwidthNodeVisits() const
	{
		ReadAccessCheck();
		return BandwidthNodeVisits;
	}
#endif

private:
	struct FPathfindingDirtyEvent
	{
		uint64 Index = 0;
		FNavigationStateEventRef Event;
		/** Every tile the request marked so far, including its continuation rows. */
		TArray<FIntPoint> MarkedTiles;
	};
	void IndexPathfindingDirtyEvent(const FNavigationStateEventRef& Event, uint64 Index);
	using FTileInvalidationTimes = TMap<FIntPoint, TArray<double>>;
	void AddPathfindingDirtyRelationships(const UE::Navigation::FPathfindingRecord& Query,
		const FPathfindingDirtyEvent& Dirty,
		const FTileInvalidationTimes& Invalidations,
		double QueryEndTime,
		TArray<FNavigationPathfindingDirtyRelationship>& OutRelationships,
		TFunctionRef<bool(const FBox&)> OverlapsPath) const;
	TMap<uint64, TSharedPtr<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>> PathfindingQueries;
	TMap<uint64, TArray<uint64>> PathfindingQueriesByOwner;
	TMap<uint64, UE::Navigation::FPathfindingIdentity> PathfindingIdentities;
	TMap<uint64, TSharedPtr<const UE::Navigation::FPathfindingFilterSnapshot, ESPMode::ThreadSafe>> PathfindingFilters;
	/** Shared with the invalidation events. */
	TArray<TSharedRef<const UE::Navigation::FPathfindingInvalidation, ESPMode::ThreadSafe>> PathfindingInvalidations;
	TArray<FPathfindingDirtyEvent> PathfindingDirtyEvents;
	TMap<uint64, TArray<int32>> PathfindingDirtyEventsByMesh;
	TMap<TPair<uint64, uint64>, int32> PathfindingDirtyRequests;
	TMap<TPair<uint64, uint64>, TSet<FIntPoint>> PathfindingDirtyMarks;
	TArray<uint64> PathfindingQueryOrder;
	uint64 PathfindingMetadataRevision = 0;
	struct FBandwidthNode
	{
		double Time = 0.;
		uint64 Bytes = 0;
		uint64 SubtreeBytes = 0;
		int32 Left = INDEX_NONE;
		int32 Right = INDEX_NONE;
		int32 Height = 1;
	};
	int32 AddBandwidth(int32 NodeIndex, double Time, uint64 Bytes);
	uint64 SumBandwidth(double Time, bool bInclusive) const;
	void UpdateBandwidthNode(int32 NodeIndex);
	int32 RotateBandwidthNode(int32 NodeIndex, bool bLeft);
	int32 GetBandwidthHeight(int32 NodeIndex) const;
	uint64 GetBandwidthBytes(int32 NodeIndex) const;

	mutable TraceServices::FProviderLock Lock;
	// Like other trace providers, keeps the whole session so Rewind can scrub to any time.
	TArray<FNavigationStateEventRef> Events;
	double EarliestEventTime = DBL_MAX;
	// An AVL tree retains timestamp totals for delayed snapshots without walking event history.
	TArray<FBandwidthNode> BandwidthNodes;
	int32 BandwidthRoot = INDEX_NONE;
#if WITH_DEV_AUTOMATION_TESTS
	mutable uint64 BandwidthNodeVisits = 0;
	mutable uint64 DirtyRelationshipQueryVisits = 0;
	mutable uint64 DirtyRelationshipEventVisits = 0;
	mutable uint64 DirtyRelationshipSegmentVisits = 0;
#endif
	struct FStoredGeometry
	{
		FXxHash128 Digest;
		TSharedRef<const FNavigationTilePolygons> Polygons;
	};
	// Events keep every payload for the session, so the store holds no extra payload memory and never evicts.
	TMap<uint64, TArray<FStoredGeometry, TInlineAllocator<1>>> GeometryByContentHash;
	uint64 StoredGeometryCount = 0;
	uint64 ReusedGeometryCount = 0;
	uint64 TilesReceived = 0;
	uint64 BytesReceived = 0;
	uint64 RejectedPayloads = 0;
	double KBPerSecond = 0.;
};

/** Ground polygon arrays of one tile snapshot, in the layout of the runtime's TileSnapshot event. */
struct FNavigationTileSnapshotPolygons
{
	TConstArrayView<uint16> Vertices;
	TConstArrayView<uint8> Counts;
	TConstArrayView<uint16> Indices;
	TConstArrayView<uint8> Areas;
	TConstArrayView<uint16> DetailVertices;
	TConstArrayView<uint8> DetailVertexCounts;
	TConstArrayView<uint8> DetailTriangleCounts;
	/** Three corner indices and one byte of ENavigationTileEdgeKind pairs per triangle. */
	TConstArrayView<uint8> DetailTriangles;
};

/** Consumes the NavigationTiles logger: polygons, state rows and metrics; no live navigation object is required. */
class FNavigationTilesAnalyzer final : public UE::Trace::IAnalyzer
{
public:
	explicit FNavigationTilesAnalyzer(FNavigationTilesProvider& InProvider);
	virtual void OnAnalysisBegin(const FOnAnalysisContext& Context) override;
	virtual bool OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context) override;
	bool OnPathfindingEvent(uint16 RouteId, const FOnEventContext& Context);
	static TSharedPtr<FNavigationTilePolygons> DecodePolygons(
		const FBox& Bounds, uint64 ContentHash, const FNavigationTileSnapshotPolygons& Snapshot);
	/** Flags holds ENavigationTileLinkFlags per link. */
	static bool DecodeLinks(FNavigationTilePolygons& Polygons,
		TConstArrayView<uint64> Ids, TConstArrayView<double> Starts, TConstArrayView<double> Ends,
		TConstArrayView<uint8> Areas, TConstArrayView<uint8> Flags,
		TConstArrayView<uint8> Owners,
		TConstArrayView<double> SecondaryStarts = {}, TConstArrayView<double> SecondaryEnds = {});

private:
	enum : uint16
	{
		Snapshot,
		Removed,
		Settings,
		ViewerWindow,
		ViewerMetadata,
		PathTileDropped,
		Row,
		Metrics,
		PathQuery,
		PathFilter,
		PathAsyncRequest,
		PathAsyncDelivery,
		PathInvalidation,
		PathIdentity
	};
	FNavigationTilesProvider& Provider;
};

class FNavigationTilesTraceModule final : public TraceServices::IModule
{
public:
	virtual void GetModuleInfo(TraceServices::FModuleInfo& OutModuleInfo) override;
	virtual void OnAnalysisBegin(TraceServices::IAnalysisSession& Session) override;
	virtual void GetLoggers(TArray<const TCHAR*>& OutLoggers) override;
};
