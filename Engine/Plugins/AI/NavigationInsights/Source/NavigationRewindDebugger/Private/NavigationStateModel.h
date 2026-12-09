// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AI/Navigation/NavigationDirtyArea.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/SortedMap.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Math/Box.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "Misc/TVariant.h"
#include "NavigationPathfindingTrace.h"
#include "NavigationPathfindingTarget.h"
#include "NavMesh/NavigationTileDebug.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

struct FNavigationPathfindingSegment;
struct FNavigationConnectionIndex;

enum class ENavigationRecordKind : uint8
{
	Lifecycle, Info, Bounds, Dirty, Tiles, Invokers, Frame, Issue, Baseline, Path, Polygons, ViewerWindow,
	Pathfind, PathInvalidated, PathAsync, ViewerMetadata, DirtyMarks, PathTileDropped, Unknown
};

/** Layers of a tile column that the runtime dropped unbuilt because they waited past the limit for a path tile build. */
struct FNavigationPathTileDrop
{
	uint64 NavDataId = 0;
	FIntPoint Coordinate = FIntPoint::ZeroValue;
	/** Times of the first and the last recorded pathfind that crossed the dropped layers. */
	double FirstRequestTime = 0.;
	double LastRequestTime = 0.;
	double MaxWaitSeconds = 0.;
	/** Low bits of a polygon ref that select the polygon inside its tile; a polygon ref without them is its tile ref. */
	uint64 PolyRefMask = 0;
	TArray<uint64> TileRefs;
};

enum class ENavigationTileState : uint8
{
	Dirty, Queued, Running, Rebuilt, Removed, Idle
};

struct FNavigationTileKey
{
	int32 X = 0;
	int32 Y = 0;
	int32 Layer = 0;

	bool operator==(const FNavigationTileKey& Other) const = default;
	friend uint32 GetTypeHash(const FNavigationTileKey& Key)
	{
		return HashCombine(HashCombine(::GetTypeHash(Key.X), ::GetTypeHash(Key.Y)),
			::GetTypeHash(Key.Layer));
	}
};

/** A recorded link by its index in the tile's FNavigationTilePolygons::Links. */
struct FNavigationLinkKey
{
	uint64 NavDataId = 0;
	FNavigationTileKey Tile;
	int32 LinkIndex = INDEX_NONE;

	bool operator==(const FNavigationLinkKey& Other) const = default;
};

/** A polygon selected by the viewport card within a recorded tile payload. */
struct FNavigationPolygonKey
{
	uint64 NavDataId = 0;
	FNavigationTileKey Tile;
	int32 PolygonIndex = INDEX_NONE;

	bool operator==(const FNavigationPolygonKey& Other) const = default;
};

/** Immutable decoded polygon revision shared by cursor states and keyframes. */
struct FNavigationRecordedLink
{
	uint64 Id = 0;
	FVector Start = FVector::ZeroVector;
	FVector End = FVector::ZeroVector;
	uint8 Area = 0;
	bool bBidirectional = false;
	/** Created by navlink generation rather than placed by a link component. */
	bool bGenerated = false;
	/** Whether Start and End connect to ground polygons, as FRecastDebugGeometry::OMLE_Left and OMLE_Right. */
	bool bValidStart = false;
	bool bValidEnd = false;
	FString OwnerPath;
	FVector SecondaryStart = FVector::ZeroVector;
	FVector SecondaryEnd = FVector::ZeroVector;
	bool bSegment = false;

	bool operator==(const FNavigationRecordedLink& Other) const = default;
};

struct FNavigationTilePolygons
{
	FBox Bounds = FBox(ForceInit);
	FBox FittedBounds = FBox(ForceInit);
	/** Polygon corners first, then every polygon's detail vertices in polygon order. */
	TArray<FVector> Vertices;
	/** Detail mesh triangles, which the engine fills; TrianglePolygons gives each triangle's polygon. */
	TArray<int32> TriangleIndices;
	/** Corner pairs of every polygon outline. */
	TArray<int32> OutlineIndices;
	/** Vertex pairs of detail edges on polygon edges shared with another polygon or tile, as FRecastDebugGeometry::PolyEdges. */
	TArray<int32> ConnectedEdgeIndices;
	/** Vertex pairs of detail edges on the navmesh boundary, as FRecastDebugGeometry::NavMeshEdges. */
	TArray<int32> BoundaryEdgeIndices;
	TArray<uint8> Areas;
	TArray<int32> TrianglePolygons;
	TArray<FVector> Centers;
	TArray<uint16> Flags;
	TArray<FNavigationRecordedLink> Links;
	uint64 PolyRefBase = 0;
	uint64 ContentHash = 0;
	uint64 PayloadBytes = 0;
};

/** Exact Detour grid in Recast axes, independent of recorded polygon extents. */
struct FNavigationRecordedTileGrid
{
	FVector RecastOrigin = FVector::ZeroVector;
	double TileSize = 0.;

	bool IsValid() const
	{
		return FMath::IsFinite(RecastOrigin.X) && FMath::IsFinite(RecastOrigin.Y)
			&& FMath::IsFinite(RecastOrigin.Z) && FMath::IsFinite(TileSize) && TileSize > 0.;
	}
};

/** Cold payload for rare Info, Issue, ViewerWindow and ViewerMetadata events. */
struct FNavigationStateEventRarePayload
{
	FString IssueKey;
	FString Detail;
	FString Rule;
	FString Fix;
	FString AgentName;
	double AgentRadius = 0.;
	double AgentHeight = 0.;
	double AgentStepHeight = 0.;
	/** Info rows: navigation data class name, cell size and cell height. */
	FString NavDataClass;
	double CellSize = 0.;
	double CellHeight = 0.;
	/** Info rows: how many built tiles the navmesh had when the row was recorded. */
	int32 ActiveTiles = 0;
	TSortedMap<uint8, FString> AreaClasses;
	/** Info rows: the navigation system's supported agent names by agent index. */
	TArray<FString> AgentNames;
	/** Info rows: this navmesh's index in AgentNames, or INDEX_NONE. */
	int32 AgentIndex = INDEX_NONE;
	/** Info rows: FNavAgentSelector bits of each area class. */
	TSortedMap<uint8, uint32> AreaSupportedAgents;
	TOptional<FNavigationRecordedTileGrid> TileGrid;
	/** Issue rows: the tile column the issue is about. */
	TOptional<FIntPoint> IssueTile;
	uint64 ViewerId = 0;
	FNavigationViewerSource ViewerSource;
	FNavigationTileKey WindowMax;
	FName Setting;
	double SettingValue = 0.;
	TSortedMap<FName, double, FDefaultAllocator, FNameFastLess> Settings;
	/** Baseline end rows: dirty areas and boxes the first snapshot skipped on purpose to stay small. */
	int32 SnapshotOmitted = 0;
	FColor Color = FColor(0, 192, 96);
	bool bHasColor = false;
	bool bIssueRaised = false;

	int64 GetAllocatedSize() const;
};

/** Cold payload for Dirty and DirtyMarks events; other kinds leave the pointer null. */
struct FNavigationStateEventDirtyPayload
{
	FString Source;
	FString SourcePath;
	/** Shared interned strings owned by the decoder pool so repeated dirty sources avoid per-event FString heap copies. */
	TSharedPtr<const FString, ESPMode::ThreadSafe> InternedSource;
	TSharedPtr<const FString, ESPMode::ThreadSafe> InternedSourcePath;
	uint64 DirtySequence = 0;
	int32 TileMarks = 0;
	ENavigationDirtyFlag DirtyFlags = ENavigationDirtyFlag::None;
	TArray<FIntPoint> MarkedTiles;

	const FString& GetSource() const
	{
		static const FString Empty;
		return InternedSource ? *InternedSource : !Source.IsEmpty() ? Source : Empty;
	}

	const FString& GetSourcePath() const
	{
		static const FString Empty;
		return InternedSourcePath ? *InternedSourcePath : !SourcePath.IsEmpty() ? SourcePath : Empty;
	}

	int64 GetAllocatedSize() const;
};

/** Typed navigation delta decoded once at the trace boundary. */
struct FNavigationStateEvent
{
	uint64 NavDataId = 0;
	double Time = 0.;
	uint64 ProviderEventIndex = MAX_uint64;
	FNavigationTileKey Tile;
	// Float keeps the per-event footprint inside its budget; it still resolves build times to well under a millisecond.
	float BuildMilliseconds = 0.f;
	float WaitMilliseconds = -1.f;
	ENavigationRecordKind Kind = ENavigationRecordKind::Unknown;
	ENavigationTileState TileState = ENavigationTileState::Dirty;
	/** Rebuilt tile rows: the build's own frame queued the tile again. Unset in recordings made before the recorder wrote it. */
	TOptional<bool> Requeued;
	uint16 bClearBounds : 1 = false;
	uint16 bRemoved : 1 = false;
	uint16 bReset : 1 = false;
	uint16 bSpawnedAtRuntime : 1 = false;
	/** Queued tile rows: no dirty request marked the tile. */
	uint16 bQueuedByInvoker : 1 = false;
	/** Queued tile rows emitted after a running build was cancelled. */
	uint16 bRunningBuildCancelled : 1 = false;
	/** A polygon-channel removal clears only polygons; tile state belongs to the state rows. */
	uint16 bPolygonChannel : 1 = false;
	/** Snapshot rows: captured for a recorded pathfind outside every viewer window and kept for a while. */
	uint16 bPathPinned : 1 = false;
	/** Came from a recorded state row. Kind is Unknown when the row did not decode. */
	uint16 bRow : 1 = false;
	/** Tiles rows: baseline=1 on the recorded row. */
	uint16 bTileBaseline : 1 = false;
	/** Tiles rows: build_ms was explicitly present on the recorded row (including 0.000). */
	uint16 bHasBuildMilliseconds : 1 = false;
	/** Tiles rows: wait_ms was explicitly present on the recorded row. */
	uint16 bHasWaitMilliseconds : 1 = false;
	/** Tiles rows: invoker= was explicitly present on the recorded row. */
	uint16 bHasQueuedByInvoker : 1 = false;
	/** Tiles rows: cancelled= was explicitly present on the recorded row. */
	uint16 bHasRunningBuildCancelled : 1 = false;
	/** Text of a recorded state row; dropped for decoded Tiles and Dirty rows, whose text formats from typed fields. */
	FString Message;
	/** Cold payload for Dirty, DirtyMarks and Issue events that carry source or dirty-request fields. */
	TSharedPtr<FNavigationStateEventDirtyPayload, ESPMode::ThreadSafe> DirtyPayload;
	/** Cold payload for rare Info, Issue, ViewerWindow, ViewerMetadata, Baseline and setting events. */
	TSharedPtr<FNavigationStateEventRarePayload, ESPMode::ThreadSafe> RarePayload;
	/** Mutually exclusive per-event payload (polygon snapshot, pathfinding event, path tile drop, histogram metrics, or cold bounds). */
	using FEventPayload = TVariant<
		FEmptyVariantState,
		TSharedPtr<const FNavigationTilePolygons>,
		TSharedPtr<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>,
		TSharedPtr<const UE::Navigation::FPathfindingInvalidation, ESPMode::ThreadSafe>,
		TSharedPtr<const UE::Navigation::FPathfindingAsyncEvent, ESPMode::ThreadSafe>,
		TSharedPtr<const FNavigationPathTileDrop>,
		TSharedPtr<const TArray<double>, ESPMode::ThreadSafe>,
		TSharedPtr<const FBox, ESPMode::ThreadSafe>>;
	FEventPayload Payload;

	const FBox& GetBounds() const
	{
		if (const auto* const Found = Payload.TryGet<TSharedPtr<const FBox, ESPMode::ThreadSafe>>(); Found && *Found)
		{
			return **Found;
		}
		if (const TSharedPtr<const FNavigationTilePolygons>* const Polygons = Payload.TryGet<TSharedPtr<const FNavigationTilePolygons>>();
			Polygons && *Polygons)
		{
			return (*Polygons)->Bounds;
		}
		static const FBox InvalidBounds(ForceInit);
		return InvalidBounds;
	}

	bool HasValidBounds() const
	{
		return GetBounds().IsValid != 0;
	}

	void SetBounds(const FBox& InBounds)
	{
		if (InBounds.IsValid)
		{
			if (!Payload.IsType<TSharedPtr<const FNavigationTilePolygons>>())
			{
				Payload.Emplace<TSharedPtr<const FBox, ESPMode::ThreadSafe>>(
					MakeShared<const FBox, ESPMode::ThreadSafe>(InBounds));
			}
		}
		else if (Payload.IsType<TSharedPtr<const FBox, ESPMode::ThreadSafe>>())
		{
			Payload.Emplace<FEmptyVariantState>();
		}
	}

	TSharedPtr<const FNavigationTilePolygons> GetPolygons() const
	{
		if (const TSharedPtr<const FNavigationTilePolygons>* const Found = Payload.TryGet<TSharedPtr<const FNavigationTilePolygons>>())
		{
			return *Found;
		}
		return nullptr;
	}

	const FNavigationTilePolygons* GetPolygonsPtr() const
	{
		const TSharedPtr<const FNavigationTilePolygons>* const Found = Payload.TryGet<TSharedPtr<const FNavigationTilePolygons>>();
		return Found ? Found->Get() : nullptr;
	}

	void SetPolygons(TSharedPtr<const FNavigationTilePolygons> InPolygons)
	{
		if (InPolygons)
		{
			Payload.Emplace<TSharedPtr<const FNavigationTilePolygons>>(MoveTemp(InPolygons));
		}
		else if (Payload.IsType<TSharedPtr<const FNavigationTilePolygons>>())
		{
			Payload.Emplace<FEmptyVariantState>();
		}
	}

	TSharedPtr<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe> GetPathfinding() const
	{
		if (const auto* const Found = Payload.TryGet<TSharedPtr<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>>())
		{
			return *Found;
		}
		return nullptr;
	}

	const UE::Navigation::FPathfindingRecord* GetPathfindingPtr() const
	{
		const auto* const Found = Payload.TryGet<TSharedPtr<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>>();
		return Found ? Found->Get() : nullptr;
	}

	void SetPathfinding(TSharedPtr<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe> InPathfinding)
	{
		if (InPathfinding)
		{
			Payload.Emplace<TSharedPtr<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>>(MoveTemp(InPathfinding));
		}
		else if (Payload.IsType<TSharedPtr<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>>())
		{
			Payload.Emplace<FEmptyVariantState>();
		}
	}

	TSharedPtr<const UE::Navigation::FPathfindingInvalidation, ESPMode::ThreadSafe> GetPathInvalidation() const
	{
		if (const auto* const Found = Payload.TryGet<TSharedPtr<const UE::Navigation::FPathfindingInvalidation, ESPMode::ThreadSafe>>())
		{
			return *Found;
		}
		return nullptr;
	}

	const UE::Navigation::FPathfindingInvalidation* GetPathInvalidationPtr() const
	{
		const auto* const Found = Payload.TryGet<TSharedPtr<const UE::Navigation::FPathfindingInvalidation, ESPMode::ThreadSafe>>();
		return Found ? Found->Get() : nullptr;
	}

	void SetPathInvalidation(TSharedPtr<const UE::Navigation::FPathfindingInvalidation, ESPMode::ThreadSafe> InInvalidation)
	{
		if (InInvalidation)
		{
			Payload.Emplace<TSharedPtr<const UE::Navigation::FPathfindingInvalidation, ESPMode::ThreadSafe>>(MoveTemp(InInvalidation));
		}
		else if (Payload.IsType<TSharedPtr<const UE::Navigation::FPathfindingInvalidation, ESPMode::ThreadSafe>>())
		{
			Payload.Emplace<FEmptyVariantState>();
		}
	}

	TSharedPtr<const UE::Navigation::FPathfindingAsyncEvent, ESPMode::ThreadSafe> GetPathfindingAsync() const
	{
		if (const auto* const Found = Payload.TryGet<TSharedPtr<const UE::Navigation::FPathfindingAsyncEvent, ESPMode::ThreadSafe>>())
		{
			return *Found;
		}
		return nullptr;
	}

	const UE::Navigation::FPathfindingAsyncEvent* GetPathfindingAsyncPtr() const
	{
		const auto* const Found = Payload.TryGet<TSharedPtr<const UE::Navigation::FPathfindingAsyncEvent, ESPMode::ThreadSafe>>();
		return Found ? Found->Get() : nullptr;
	}

	void SetPathfindingAsync(TSharedPtr<const UE::Navigation::FPathfindingAsyncEvent, ESPMode::ThreadSafe> InAsync)
	{
		if (InAsync)
		{
			Payload.Emplace<TSharedPtr<const UE::Navigation::FPathfindingAsyncEvent, ESPMode::ThreadSafe>>(MoveTemp(InAsync));
		}
		else if (Payload.IsType<TSharedPtr<const UE::Navigation::FPathfindingAsyncEvent, ESPMode::ThreadSafe>>())
		{
			Payload.Emplace<FEmptyVariantState>();
		}
	}

	TSharedPtr<const FNavigationPathTileDrop> GetPathTileDrop() const
	{
		if (const auto* const Found = Payload.TryGet<TSharedPtr<const FNavigationPathTileDrop>>())
		{
			return *Found;
		}
		return nullptr;
	}

	const FNavigationPathTileDrop* GetPathTileDropPtr() const
	{
		const auto* const Found = Payload.TryGet<TSharedPtr<const FNavigationPathTileDrop>>();
		return Found ? Found->Get() : nullptr;
	}

	void SetPathTileDrop(TSharedPtr<const FNavigationPathTileDrop> InDrop)
	{
		if (InDrop)
		{
			Payload.Emplace<TSharedPtr<const FNavigationPathTileDrop>>(MoveTemp(InDrop));
		}
		else if (Payload.IsType<TSharedPtr<const FNavigationPathTileDrop>>())
		{
			Payload.Emplace<FEmptyVariantState>();
		}
	}

	TConstArrayView<double> GetMetrics() const
	{
		const auto* const Found = Payload.TryGet<TSharedPtr<const TArray<double>, ESPMode::ThreadSafe>>();
		return Found && *Found ? TConstArrayView<double>(**Found) : TConstArrayView<double>();
	}

	void SetMetrics(TConstArrayView<double> Values)
	{
		if (!Values.IsEmpty())
		{
			TSharedRef<TArray<double>, ESPMode::ThreadSafe> Stored = MakeShared<TArray<double>, ESPMode::ThreadSafe>();
			Stored->Append(Values.GetData(), Values.Num());
			Payload.Emplace<TSharedPtr<const TArray<double>, ESPMode::ThreadSafe>>(MoveTemp(Stored));
		}
		else if (Payload.IsType<TSharedPtr<const TArray<double>, ESPMode::ThreadSafe>>())
		{
			Payload.Emplace<FEmptyVariantState>();
		}
	}

	FNavigationStateEventDirtyPayload& GetOrAddDirtyPayload()
	{
		if (!DirtyPayload)
		{
			DirtyPayload = MakeShared<FNavigationStateEventDirtyPayload, ESPMode::ThreadSafe>();
		}
		return *DirtyPayload;
	}

	FNavigationStateEventRarePayload& GetOrAddRarePayload()
	{
		if (!RarePayload)
		{
			RarePayload = MakeShared<FNavigationStateEventRarePayload, ESPMode::ThreadSafe>();
		}
		return *RarePayload;
	}

	const FString& GetSource() const
	{
		static const FString Empty;
		return DirtyPayload ? DirtyPayload->GetSource() : Empty;
	}

	const FString& GetSourcePath() const
	{
		static const FString Empty;
		return DirtyPayload ? DirtyPayload->GetSourcePath() : Empty;
	}

	uint64 GetDirtySequence() const
	{
		return DirtyPayload ? DirtyPayload->DirtySequence : 0;
	}

	int32 GetTileMarks() const
	{
		return DirtyPayload ? DirtyPayload->TileMarks : 0;
	}

	ENavigationDirtyFlag GetDirtyFlags() const
	{
		return DirtyPayload ? DirtyPayload->DirtyFlags : ENavigationDirtyFlag::None;
	}

	const TArray<FIntPoint>& GetMarkedTiles() const
	{
		static const TArray<FIntPoint> Empty;
		return DirtyPayload ? DirtyPayload->MarkedTiles : Empty;
	}

	/** Formats the recorded row text from typed fields when Message was dropped for Tiles or Dirty rows. */
	FString FormatRowText() const;

	/** Heap allocations owned by this event, excluding shared payloads. */
	int64 GetAllocatedSize() const;
};

/** One immutable event the provider owns for the whole session; readers keep it after their provider scope ends. */
using FNavigationStateEventRef = TSharedRef<const FNavigationStateEvent, ESPMode::ThreadSafe>;

struct FNavigationCursorTile
{
	bool bWasInViewerWindow = false;
	/**
	 * The polygons were recorded for a pathfind outside every viewer window. Only the pathfinding readers use them;
	 * the navmesh overlay still draws viewer-window tiles alone. A removal or a window snapshot clears the flag.
	 */
	bool bPathPinned = false;
	/** False until a state row reaches the tile; a polygon snapshot alone does not set it. */
	bool bHasState = false;
	ENavigationTileState State = ENavigationTileState::Rebuilt;
	bool bDirty = false;
	bool bQueued = false;
	bool bRunning = false;
	FBox Bounds = FBox(ForceInit);
	double LastRebuilt = -DBL_MAX;
	double StateTime = 0.;
	double LastQueued = -DBL_MAX;
	double BuildMilliseconds = 0.;
	double PolygonTime = 0.;
	/** The tile is queued and no dirty request marked it, so navigation invoker coverage queued it. */
	bool bQueuedByInvoker = false;
	/** Rebuilds with a measured build time; baseline rows and builds started before recording are not counted. */
	int32 Rebuilds = 0;
	double TotalBuildMilliseconds = 0.;
	double MaxBuildMilliseconds = 0.;
	static constexpr int32 RecentBuildLimit = 8;
	/** Newest measured build times, oldest first, at most RecentBuildLimit; stored inline so tiles make zero heap allocations. */
	TArray<double, TInlineAllocator<RecentBuildLimit>> RecentBuildMilliseconds;
	/** When the tile became dirty, until it rebuilds; -DBL_MAX while clean. */
	double DirtySince = -DBL_MAX;
	/** Time from becoming dirty to the latest rebuild; negative when unknown. */
	double LastWait = -1.;
	TSharedPtr<const FNavigationTilePolygons> Polygons;

	/** Whether the snapshot belongs to the tile's current rebuilt state. */
	bool HasCurrentPolygons() const
	{
		return Polygons && PolygonTime >= LastRebuilt && State != ENavigationTileState::Removed;
	}
};

struct FNavigationDirtyRequest
{
	double Time = 0.;
	uint64 Sequence = 0;
	/** When the last marked tile column was rebuilt; negative while tiles are still waiting. */
	double CompletedTime = -1.;
	FString Source;
	FString SourcePath;
	/** Bounds requested by the dirty area source. */
	FBox Bounds = FBox(ForceInit);
	ENavigationDirtyFlag Flags = ENavigationDirtyFlag::None;
	/** The source element is neither placed in the level nor in a base navigation data layer. */
	bool bSpawnedAtRuntime = false;
	/** Unique marked tile columns. */
	int32 TileMarks = 0;
	TSet<FNavigationTileKey> RebuiltTiles;
	/**
	 * Columns credited by a rebuild whose estimated start is before the request, keyed to that rebuild's time.
	 * A Queued row for the column at the same time means the request still waits, so it undoes the credit.
	 */
	TMap<FIntPoint, double> ProvisionalRebuiltTiles;

	/** Sets the columns from the initial dirty event, preserving their order for focus ties. */
	void SetMarkedTiles(TArray<FIntPoint> InMarkedTiles);
	/** Adds unique continuation columns in recording order. */
	void AppendMarkedTiles(TConstArrayView<FIntPoint> Columns);
	/** Returns the recorded tile columns in their original order. */
	const TArray<FIntPoint>& GetMarkedTiles() const { return MarkedTiles; }
	/** Tests recorded membership independently of any overlap fallback. */
	bool HasMarkedColumn(const FIntPoint& Column) const;
	/** Heap bytes used by the large-request membership lookup. */
	SIZE_T GetMarkedColumnLookupAllocatedSize() const { return MarkedColumnLookup.GetAllocatedSize(); }
	/** Total heap bytes owned by this dirty request (strings, marked tiles, lookup, rebuilt and provisional maps). */
	int64 GetAllocatedSize() const
	{
		return static_cast<int64>(Source.GetAllocatedSize()) + static_cast<int64>(SourcePath.GetAllocatedSize())
			+ static_cast<int64>(MarkedTiles.GetAllocatedSize()) + static_cast<int64>(MarkedColumnLookup.GetAllocatedSize())
			+ static_cast<int64>(RebuiltTiles.GetAllocatedSize()) + static_cast<int64>(ProvisionalRebuiltTiles.GetAllocatedSize());
	}

	/** True after every exact marked column arrives, including bounded continuation rows. */
	bool HasAllMarkedTiles() const;
	/** Exact when HasAllMarkedTiles, otherwise also true for tiles whose bounds overlap the request in XY. */
	bool MarksTile(const FNavigationTileKey& Tile, const FBox& TileBounds) const;
	/** Number of rebuilt tile columns that complete the request. */
	int32 GetExpectedRebuiltTiles() const;

private:
	static constexpr int32 MaxLinearMarkedColumns = 8;
	TArray<FIntPoint> MarkedTiles;
	TSet<FIntPoint> MarkedColumnLookup;
};

/** Totals of dirty requests, with the newest request's fields. */
struct FNavigationDirtyTotals
{
	/** Identity of the newest request contributing to these totals. */
	FString LastSourcePath;
	bool bLastSourceSpawnedAtRuntime = false;
	int32 Requests = 0;
	double LastTime = -DBL_MAX;
	/** Negative while the newest request still has tiles waiting. */
	double LastCompletedTime = -1.;
	/** Bounds of the newest request, fitted to its nearest marked tile when available. */
	FBox LastBounds = FBox(ForceInit);
	ENavigationDirtyFlag LastFlags = ENavigationDirtyFlag::None;
	/** Tiles the newest request marked: exact when the runtime sent every marked tile. */
	int32 LastTiles = 0;
	/** Tile columns of the newest request that are queued or running at the cursor; INDEX_NONE when it was folded. */
	int32 LastWaitingTiles = INDEX_NONE;
	bool bLastProgressRetained = true;

	void Add(const FNavigationDirtyRequest& Request);
	void Add(const FNavigationDirtyTotals& Other);
};

/** Dirty requests of one source folded out of FNavigationCursorMesh::DirtyRequests to bound memory. */
struct FNavigationFoldedDirtySource
{
	FString SourcePath;
	bool bSpawnedAtRuntime = false;
	FNavigationDirtyTotals Totals;
	/** Requests with an exact marked tile list, per tile column. */
	TMap<FIntPoint, FNavigationDirtyTotals> TileTotals;
	/** Requests without an exact tile list, attributed to columns recorded when the requests fold. */
	FNavigationDirtyTotals InexactTotals;
	TMap<FIntPoint, FNavigationDirtyTotals> InexactTileTotals;
	int32 InexactTiles = 0;
};

/** One source's dirty requests up to the cursor, folded requests included. */
struct FNavigationDirtySourceSummary
{
	FString Source;
	FString SourcePath;
	bool bSpawnedAtRuntime = false;
	FNavigationDirtyTotals Totals;
	/** Distinct tile columns the source marked; only filled for an unfiltered summary. */
	int32 Tiles = 0;
};

struct FNavigationActiveIssue
{
	double Time = 0.;
	FString Message;
	FString Rule;
	FString Fix;
	FString Source;
	FString SourcePath;
	TOptional<FIntPoint> Tile;
	bool bSpawnedAtRuntime = false;
};

/** Tile counts by tile column (X and Y), as the engine counts build tasks; the layers of one column count once. */
struct FNavigationCursorCounts
{
	int32 Dirty = 0;
	int32 Queued = 0;
	int32 Running = 0;
	int32 Rebuilt = 0;
	int32 Polygons = 0;
	int32 Issues = 0;
};

/** A connected recorded item, or an unrecorded tile across a polygon edge. */
struct FNavigationConnection
{
	FNavigationTileKey Tile;
	int32 PolygonIndex = INDEX_NONE;
	int32 LinkIndex = INDEX_NONE;
	bool bIncoming = false;
	double SharedEdgeLength = 0.;
	FNavigationPathfindingTarget PathfindingTarget;
};

struct FNavigationCursorMesh
{
	bool bRemoved = false;
	double RemovedTime = -1.;
	FString AgentName;
	double AgentRadius = 0.;
	double AgentHeight = 0.;
	double AgentStepHeight = 0.;
	FString NavDataClass;
	double CellSize = 0.;
	double CellHeight = 0.;
	TSortedMap<uint8, FString> AreaClasses;
	TArray<FString> AgentNames;
	int32 AgentIndex = INDEX_NONE;
	TSortedMap<uint8, uint32> AreaSupportedAgents;
	TOptional<FNavigationRecordedTileGrid> TileGrid;
	TMap<uint64, TPair<FNavigationTileKey, FNavigationTileKey>> ViewerWindows;
	TMap<uint64, FNavigationViewerSource> ViewerSources;
	FColor Color = FColor(0, 192, 96);
	TMap<FNavigationTileKey, FNavigationCursorTile> Tiles;
	/** Range of the layers Tiles has held, so a window event probes the tiles of a window instead of scanning every tile. */
	int32 MinTileLayer = 0;
	int32 MaxTileLayer = 0;
	TMap<FString, FString> Issues;
	TMap<FString, FNavigationActiveIssue> IssueDetails;
	/** Dirty requests in time order; older completed ones are folded into FoldedDirtySources. */
	TArray<FNavigationDirtyRequest> DirtyRequests;
	/** Indices into DirtyRequests that are still open or hold provisional credits, so tile replay skips completed requests. */
	TArray<int32> ActiveDirtyRequestIndices;
	TMap<FString, FNavigationFoldedDirtySource> FoldedDirtySources;
	TMap<FName, double> Settings;
	TMap<FName, double> SettingDefaults;
	TMap<FName, double> SettingTimes;
	/** Measured rebuilds slower than the slow build threshold at their time; it survives folding, unlike the events. */
	int32 SlowBuilds = 0;
	/** True when the tile lies inside a player's recording window at the cursor. */
	bool IsTileInViewerWindow(const FNavigationTileKey& Tile) const;
	/**
	 * Polygon payloads the drawing, picking and pathfinding readers use: viewer-window tiles and tiles recorded for a
	 * pathfind outside the windows. Callers also check HasCurrentPolygons, so only payloads still valid at the cursor count.
	 */
	bool IsTileGeometryVisible(const FNavigationTileKey& Tile) const;
	/** Optionally returns the closest interpolated surface's vertical distance, within the 50 cm tolerance. */
	bool IsPointOnPolygon(const FNavigationTileKey& Tile, int32 PolygonIndex, const FVector& Point,
		double* OutSurfaceDistance = nullptr) const;
	TOptional<FNavigationConnection> FindPolygonAt(const FVector& Point) const;
	TArray<FNavigationConnection> GetPolygonConnections(const FNavigationTileKey& Tile, int32 PolygonIndex,
		uint64* OutGeometryVisits = nullptr) const;
	TArray<FNavigationConnection> GetLinkConnections(const FNavigationRecordedLink& Link,
		const FNavigationConnection* OnlyPolygon = nullptr, const FNavigationConnectionIndex* Geometry = nullptr) const;
	/** Adds path items to the same connections used for polygon and link inspection. */
	TArray<FNavigationConnection> GetConnections(const FNavigationPathfindingTarget& Target,
		const UE::Navigation::FPathfindingRecord& Query,
		TConstArrayView<FNavigationPathfindingSegment> Segments) const;
	FBox GetPolygonBounds(const FNavigationTileKey& Tile, int32 PolygonIndex, double* OutSize = nullptr) const;
	/** Issues and rebuilds count only those at or before Time. */
	FNavigationCursorCounts CountAt(double Time, double RebuiltHold) const;
	/** The recorded slow_tile_build_ms setting; unset until an Info row carries it. */
	TOptional<double> GetSlowBuildThreshold() const;
	/** A tile rebuild row slower than Threshold. */
	static bool IsSlowBuild(const FNavigationStateEvent& Event, const TOptional<double>& Threshold);
	/** Folds requests completed before Time; unresolved requests remain available to later rebuilds. */
	void FoldDirtyRequestsBefore(double Time);
	/**
	 * Sources newest first, counting only requests at or before MaxTime. With a tile, only requests that marked it count.
	 * Each source's LastBounds is its newest request's focus bounds and LastWaitingTiles its waiting tile count; both
	 * scan the mesh tiles once per source, so callers that only list sources pass false for bIncludeNewestRequestScans.
	 */
	TArray<FNavigationDirtySourceSummary> GetDirtySources(const FNavigationTileKey* Tile = nullptr,
		const FBox& TileBounds = FBox(ForceInit), double MaxTime = DBL_MAX, double MinTime = -DBL_MAX,
		bool bIncludeNewestRequestScans = true) const;
	/**
	 * Where Focus looks for a tile column: the tile in XY, from the recorded grid when known, and the Z range of the
	 * column's recorded polygons, else of every recorded polygon of the navmesh, else of the recorded tile bounds.
	 */
	FBox GetTileFocusBounds(const FIntPoint& Column) const;
	/**
	 * Where Focus looks for a dirty request: the focus bounds of its marked tile nearest to the center of the bounds it
	 * asked for, cut to those bounds where they overlap. When the runtime capped the tile list, the nearest recorded tile
	 * under the request stands for it.
	 */
	FBox GetRequestFocusBounds(const FNavigationDirtyRequest& Request) const;
	/** Tile columns of the request with a layer queued or running. */
	int32 CountWaitingTiles(const FNavigationDirtyRequest& Request) const;
	/** Where Focus moves the camera for an issue: its tile column, else its source's newest request up to the issue. */
	FBox GetIssueBounds(const FNavigationActiveIssue& Issue) const;
};

struct FNavigationCursorState
{
	double Time = 0.;
	TMap<uint64, FNavigationCursorMesh> Meshes;
};

/** One bar of the build time timeline. */
struct FNavigationBuildBar
{
	double Time = 0.;
	double BuildMilliseconds = 0.;
	bool bSlow = false;
};

/** Where a replay stopped, so a later read can continue it instead of starting again. */
struct FNavigationStateReplayPosition
{
	uint64 StructureRevision = MAX_uint64;
	int32 NextEvent = 0;
	double Time = -DBL_MAX;
};

/** Byte counts of what a FNavigationStateModel retains; the heap numbers are estimates from container capacities. */
struct FNavigationStateMemoryStats
{
	int64 EventCount = 0;
	int64 EventStructBytes = 0;
	/** Strings, maps and arrays the events own, without the shared payloads below. */
	int64 EventHeapBytes = 0;
	int64 MessageBytes = 0;
	int64 PolygonPayloadCount = 0;
	int64 PolygonPayloadBytes = 0;
	int64 PathfindingRecordCount = 0;
	int64 PathfindingRecordBytes = 0;
	int64 KeyframeCount = 0;
	int64 KeyframeTileCount = 0;
	int64 KeyframeBytes = 0;

	/** Estimated bytes one pathfind record owns, including its points and corridor. */
	static int64 GetPathfindingRecordBytes(const UE::Navigation::FPathfindingRecord& Record);
	/** Estimated bytes one polygon payload owns, including geometry and links. */
	static int64 GetPolygonPayloadBytes(const FNavigationTilePolygons& Payload);

	enum class ESharedPayloads : uint8
	{
		Include,
		Exclude
	};
};

/** Work the state models did since the last reset, for NavigationRewind.PerfLog and the tests. Game thread only. */
struct FNavigationStateWorkCounters
{
	/** Events that folds applied to a base state. */
	int64 FoldedEvents = 0;
	/** States whose dirty requests a fold folded: the base state, kept keyframes and cached replays. */
	int64 FoldedStates = 0;
	/** Dirty requests folded into per-source totals, counted once per folded state. */
	int64 FoldedDirtyRequests = 0;
	/** Tile columns whose focus bounds were looked up. */
	int64 ColumnFocusLookups = 0;
	/** Tiles visited to find focus bounds. */
	int64 FocusTileVisits = 0;
	/** Tiles visited to fold dirty requests that have no complete tile list. */
	int64 InexactTileVisits = 0;
	/** Tiles visited to mark the tiles of Dirty and DirtyMarks rows. */
	int64 DirtyTileVisits = 0;
	/** Marked tile columns compared while testing whether a request marks a tile. */
	int64 MarkedColumnChecks = 0;
};

/** Replays all earlier deltas, including late records, independently of display-frame width. */
class FNavigationStateModel
{
public:
	static FNavigationStateWorkCounters& GetWorkCounters();
	static bool DecodeRow(uint64 NavDataId, double Time, const FString& Row, FNavigationStateEvent& OutEvent);
	/**
	 * Decodes a recorded event's state row, if it has one, into the typed fields and sets bRow. The row text, the provider
	 * index and the time stay. Typed events, which have no row text, come back unchanged. An event with row text whose kind
	 * is already set counts as decoded: it keeps its typed fields and only gets bRow.
	 */
	static FNavigationStateEvent DecodeRecordedEvent(FNavigationStateEvent Event);
	static ENavigationRecordKind GetKind(const FString& Row);
	static FName GetKindName(ENavigationRecordKind Kind);
	static FColor GetSourceColor(const FString& Source);
	/** Plain title of a recorded dirty-issue rule; unknown rules keep their recorded name. */
	static FString GetIssueTitle(const FString& Rule);
	/** Ages before or at the cursor and waits after it, in seconds. */
	static FString FormatTimeFromCursor(double CursorTime, double Time);
	const TArray<FNavigationStateEventRef>& GetEvents() const
	{
		return Events;
	}
	void Append(FNavigationStateEvent Event);
	/** Shares the event instead of copying it. */
	void Append(FNavigationStateEventRef Event);
	void Reset();
	/** OutPosition, when given, receives where the replay stopped. */
	void ReadAt(double Time, double KeyframeInterval, FNavigationCursorState& OutState,
		FNavigationStateReplayPosition* OutPosition = nullptr);
	/**
	 * Continues a ReadAt replay to a later time by applying only the events recorded since. Returns false when the
	 * model was reordered or reset since the replay, or Time is earlier; the caller then reads again.
	 */
	bool AdvanceState(FNavigationCursorState& InOutState, FNavigationStateReplayPosition& InOutPosition, double Time);
	/** Retained dirty requests overlapping the range, including requests closed by a baseline or lifecycle reset. */
	void GetDirtyRequests(uint64 NavDataId, double Begin, double End, TArray<FNavigationDirtyRequest>& OutRequests);
	/** Rebuild bars of one navmesh from Begin to End, oldest first. */
	void GetBuildBars(uint64 NavDataId, double Begin, double End, TArray<FNavigationBuildBar>& OutBars);
	void GetTileBuilds(uint64 NavDataId, const FNavigationTileKey& Tile, double Begin, double End,
		TArray<FNavigationBuildBar>& OutBars);
	/** Heap use of the retained events and keyframes, for the internal memory stats; shared payloads count once. */
	FNavigationStateMemoryStats GetMemoryStats(
		FNavigationStateMemoryStats::ESharedPayloads SharedPayloads = FNavigationStateMemoryStats::ESharedPayloads::Include) const;
	/** Byte budget for cached scrub keyframes; evicts least-recently-used keyframes above the cap and rebuilds on demand. */
	void SetKeyframeByteBudget(int64 InMaxBytes)
	{
		MaxKeyframeBytes = FMath::Max<int64>(0, InMaxBytes);
	}
	int64 GetKeyframeByteBudget() const
	{
		return MaxKeyframeBytes;
	}
	int64 GetCachedKeyframeBytes() const
	{
		return CachedKeyframeBytes;
	}
	static constexpr int64 DefaultKeyframeByteBudget = 32ll * 1024ll * 1024ll;

	/** Estimated heap bytes owned by one cursor mesh, excluding its Tiles map when bIncludeTiles is false. */
	static int64 EstimateMeshBytes(const FNavigationCursorMesh& Mesh, bool bIncludeTiles = true);
	/** Returns the estimated heap bytes owned by a cursor state, matching the keyframe budget accounting. */
	static int64 EstimateStateBytes(const FNavigationCursorState& State);
	/** Shared string pool for repeated dirty Source / SourcePath values across events. */
	static TSharedPtr<const FString, ESPMode::ThreadSafe> InternString(FStringView Value);

	int32 GetKeyframeCount() const
	{
		return Keyframes.Num();
	}
	int32 GetLastReplayCount() const
	{
		return LastReplayCount;
	}
	/** Totals that explain read cost: how often late events forced a sort, and how many events reads replayed. */
	struct FReplayCounters
	{
		int64 OutOfOrderAppends = 0;
		int64 Sorts = 0;
		int64 ReadAtCalls = 0;
		int64 ReadAtEventsReplayed = 0;
		/** Reads that found no usable keyframe and started from the base state. */
		int64 ReadAtFromBase = 0;
		/** Reads that replayed more than 2000 events. */
		int64 ReadAtLong = 0;
	};
	const FReplayCounters& GetReplayCounters() const
	{
		return ReplayCounters;
	}
	/** Dirty request replays that started from the base state, which costs a pass over the retained events. */
	int32 GetDirtyReplayRebuildCount() const
	{
		return DirtyReplayRebuildCount;
	}
	/** Events the dirty request replays have applied in total, for tests and perf checks. */
	int64 GetDirtyReplayEventsApplied() const
	{
		return DirtyReplayEventsApplied;
	}
	uint64 GetRevision() const
	{
		return Revision;
	}

	/**
	 * A revision that changes when the state read at Time can change, including when a later tile polygon snapshot
	 * arrives that may fill an unchanged tile retroactively.
	 */
	uint64 GetRevisionAt(double Time) const
	{
		const bool bSettled = !bNeedsSort && !Events.IsEmpty() && Time < Events.Last()->Time;

		return bSettled ? ((StructureRevision + SnapshotRevision) | (uint64(1) << 63)) : Revision;
	}

private:
	/** A tile polygon snapshot with its validity interval [ValidFrom, ValidUntil) derived from rebuilds and removals. */
	struct FTileSnapshotSpan
	{
		double ValidFrom = -DBL_MAX;
		double CaptureTime = 0.;
		double ValidUntil = DBL_MAX;
		bool bPathPinned = false;
		TSharedPtr<const FNavigationTilePolygons> Polygons;
	};
	/** Immutable chunk of tiles shared across keyframes via copy-on-write when tiles in the chunk do not change. */
	struct FKeyframeTileChunk
	{
		TMap<FNavigationTileKey, FNavigationCursorTile> Tiles;
		int64 AllocatedBytes = 0;
	};
	static FIntPoint GetTileChunkKey(const FNavigationTileKey& Tile)
	{
		return FIntPoint(FMath::FloorToInt(static_cast<float>(Tile.X) / 8.f),
			FMath::FloorToInt(static_cast<float>(Tile.Y) / 8.f));
	}
	struct FKeyframeMesh
	{
		/** Mesh metadata, dirty requests, issues, windows, and settings; its Tiles map stays empty in keyframe storage. */
		FNavigationCursorMesh Metadata;
		/** Copy-on-write 8x8 tile chunks; unchanged chunks share the same TSharedPtr across keyframes. */
		TMap<FIntPoint, TSharedPtr<const FKeyframeTileChunk>> TileChunks;
	};
	struct FKeyframe
	{
		int32 NextEvent = 0;
		double Time = 0.;
		int64 EstimatedBytes = 0;
		uint64 LastUsed = 0;
		TMap<uint64, FKeyframeMesh> Meshes;
	};
	FKeyframe CaptureKeyframe(const FNavigationCursorState& State, int32 NextEvent,
		const FKeyframe* BaseKeyframe, const TMap<uint64, TSet<FIntPoint>>& DirtyChunksByMesh,
		const TSet<uint64>& ResetMeshes) const;
	static void MaterializeKeyframe(const FKeyframe& Keyframe, FNavigationCursorState& OutState);
	int64 RecalculateCachedKeyframeBytes() const;
	/** One navmesh's dirty request replay that continues with appended events instead of starting again. */
	struct FDirtyRequestReplay
	{
		uint64 StructureRevision = MAX_uint64;
		int32 NextEvent = 0;
		FNavigationCursorState State;
		/** Requests that a reset event closed, with CompletedTime set to the reset time unless already completed. */
		TArray<FNavigationDirtyRequest> Closed;
	};
	/** Applies the events at or before End that the replay has not seen yet; the replay must not be past End. */
	void AdvanceDirtyRequestReplay(uint64 NavDataId, double End, FDirtyRequestReplay& InOutReplay);
	void Apply(const FNavigationStateEvent& Event, FNavigationCursorState& State) const;
	void SortEvents();
	void RebuildTileSnapshotSpans();
	void ApplyValidSnapshotsAt(double Time, FNavigationCursorState& OutState);
	void EvictKeyframesToBudget(int64 IncomingBytes);
	TArray<FNavigationStateEventRef> Events;
	TArray<FKeyframe> Keyframes;
	TMap<uint64, TMap<FNavigationTileKey, TArray<FTileSnapshotSpan>>> TileSnapshotSpans;
	bool bSnapshotSpansDirty = false;
	int64 CachedKeyframeBytes = 0;
	int64 MaxKeyframeBytes = DefaultKeyframeByteBudget;
	uint64 KeyframeAccessCounter = 0;
	/** Live timelines ask for dirty requests every frame, and a full replay of a long history costs seconds. */
	TMap<uint64, FDirtyRequestReplay> DirtyRequestReplays;
	bool bNeedsSort = false;
	double CachedInterval = 0.;
	double KeyframeSpacing = 0.;
	int32 LastReplayCount = 0;
	FReplayCounters ReplayCounters;
	int32 DirtyReplayRebuildCount = 0;
	int64 DirtyReplayEventsApplied = 0;
	uint64 Revision = 0;
	uint64 StructureRevision = 0;
	uint64 SnapshotRevision = 0;
};

/** Owns the viewport's paused cursor state without retaining it after the viewport closes. */
class FNavigationViewportStateCache
{
public:
	/** The returned state remains valid until the next read or cache destruction. */
	const FNavigationCursorState& ReadAt(FNavigationStateModel& Model, uint64 SessionGeneration,
		double Time, double KeyframeInterval);

private:
	const FNavigationStateModel* CachedModel = nullptr;
	uint64 CachedGeneration = 0;
	uint64 CachedRevision = 0;
	double CachedTime = 0.;
	double CachedInterval = 0.;
	FNavigationStateReplayPosition Position;
	FNavigationCursorState State;
};
