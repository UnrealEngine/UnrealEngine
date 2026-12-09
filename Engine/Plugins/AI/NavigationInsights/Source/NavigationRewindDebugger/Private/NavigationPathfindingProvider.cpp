// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationTilesTrace.h"

#include "Algo/BinarySearch.h"

#include "Algo/Find.h"
#include "Math/UnrealMathUtility.h"
#include "NavigationPathfindingTrace.h"
#include "NavMesh/NavMeshDirtyStats.h"
#include "Templates/Greater.h"

namespace
{
	class FPathfindingSegmentTree
	{
	public:
		explicit FPathfindingSegmentTree(const UE::Navigation::FPathfindingRecord& InQuery)
		{
			if (InQuery.HasPoints())
			{
				if (InQuery.IsPointsPacked())
				{
					UE::Navigation::UnpackPathfindingPoints(InQuery, OwnedPoints);
					PointsView = OwnedPoints;
				}
				else
				{
					PointsView = InQuery.Points;
				}
				if (!PointsView.IsEmpty())
				{
					Build(0, PointsView.Num());
				}
			}
		}

		SIZE_T GetAllocatedSize() const
		{
			return Nodes.GetAllocatedSize();
		}

		bool Overlaps(const FBox& Bounds, uint64* Visits = nullptr) const
		{
			return Bounds.IsValid && !Nodes.IsEmpty() && OverlapsNode(0, Bounds, Visits);
		}

	private:
		struct FNode
		{
			FBox Bounds = FBox(ForceInit);
			int32 Begin = 0;
			int32 End = 0;
			int32 Left = INDEX_NONE;
			int32 Right = INDEX_NONE;
		};

		int32 Build(int32 Begin, int32 End)
		{
			const int32 Index = Nodes.AddDefaulted();
			Nodes[Index].Begin = Begin;
			Nodes[Index].End = End;
			if (End - Begin <= 8)
			{
				for (int32 Point = Begin; Point < End; ++Point)
				{
					Nodes[Index].Bounds += PointsView[Point].Location;
					Nodes[Index].Bounds += PointsView[FMath::Min(Point + 1, PointsView.Num() - 1)].Location;
				}
			}
			else
			{
				const int32 Middle = Begin + (End - Begin) / 2;
				const int32 Left = Build(Begin, Middle);
				const int32 Right = Build(Middle, End);
				Nodes[Index].Left = Left;
				Nodes[Index].Right = Right;
				Nodes[Index].Bounds = Nodes[Left].Bounds + Nodes[Right].Bounds;
			}
			return Index;
		}

		bool OverlapsNode(int32 Index, const FBox& Bounds, uint64* Visits) const
		{
			if (Visits)
			{
				++*Visits;
			}
			const FNode& Node = Nodes[Index];
			if (!Node.Bounds.Intersect(Bounds))
			{
				return false;
			}
			if (Node.Left != INDEX_NONE)
			{
				return OverlapsNode(Node.Left, Bounds, Visits) || OverlapsNode(Node.Right, Bounds, Visits);
			}
			for (int32 Point = Node.Begin; Point < Node.End; ++Point)
			{
				const FVector& Start = PointsView[Point].Location;
				const FVector& End = PointsView[FMath::Min(Point + 1, PointsView.Num() - 1)].Location;
				if (Bounds.IsInsideOrOn(Start) || FMath::LineBoxIntersection(Bounds, Start, End, End - Start))
				{
					return true;
				}
			}
			return false;
		}

		TArray<UE::Navigation::FPathfindingPoint> OwnedPoints;
		TConstArrayView<UE::Navigation::FPathfindingPoint> PointsView;
		TArray<FNode> Nodes;
	};
}

int64 FNavigationTilesProvider::GetAllocatedSize() const
{
	ReadAccessCheck();
	int64 Bytes = Events.GetAllocatedSize() + BandwidthNodes.GetAllocatedSize()
		+ PathfindingQueries.GetAllocatedSize()
		+ PathfindingQueriesByOwner.GetAllocatedSize() + PathfindingIdentities.GetAllocatedSize()
		+ PathfindingFilters.GetAllocatedSize() + PathfindingInvalidations.GetAllocatedSize()
		+ PathfindingDirtyEvents.GetAllocatedSize() + PathfindingDirtyEventsByMesh.GetAllocatedSize()
		+ PathfindingDirtyRequests.GetAllocatedSize() + PathfindingDirtyMarks.GetAllocatedSize()
		+ PathfindingQueryOrder.GetAllocatedSize() + GeometryByContentHash.GetAllocatedSize();
	for (const TPair<uint64, TArray<FStoredGeometry, TInlineAllocator<1>>>& Stored : GeometryByContentHash)
	{
		Bytes += Stored.Value.GetAllocatedSize();
	}
	TSet<const FNavigationTilePolygons*> Polygons;
	for (const FNavigationStateEventRef& EventRef : Events)
	{
		const FNavigationStateEvent& Event = *EventRef;
		Bytes += sizeof(FNavigationStateEvent) + Event.GetAllocatedSize();
		if (const FNavigationTilePolygons* const TilePolygons = Event.GetPolygonsPtr(); TilePolygons && !Polygons.Contains(TilePolygons))
		{
			Polygons.Add(TilePolygons);
			Bytes += FNavigationStateMemoryStats::GetPolygonPayloadBytes(*TilePolygons);
		}
		if (const UE::Navigation::FPathfindingRecord* const Query = Event.GetPathfindingPtr())
		{
			Bytes += FNavigationStateMemoryStats::GetPathfindingRecordBytes(*Query);
		}
		if (Event.GetPathfindingAsyncPtr())
		{
			Bytes += sizeof(UE::Navigation::FPathfindingAsyncEvent);
		}
		if (const UE::Navigation::FPathfindingInvalidation* const Invalidation = Event.GetPathInvalidationPtr())
		{
			Bytes += sizeof(UE::Navigation::FPathfindingInvalidation) + Invalidation->Tiles.GetAllocatedSize();
		}
		if (const FNavigationPathTileDrop* const Drop = Event.GetPathTileDropPtr())
		{
			Bytes += sizeof(FNavigationPathTileDrop) + Drop->TileRefs.GetAllocatedSize();
		}
	}
	for (const TPair<uint64, TArray<uint64>>& Owner : PathfindingQueriesByOwner)
	{
		Bytes += Owner.Value.GetAllocatedSize();
	}
	for (const TPair<uint64, UE::Navigation::FPathfindingIdentity>& Identity : PathfindingIdentities)
	{
		Bytes += Identity.Value.Name.GetAllocatedSize() + Identity.Value.ClassPath.GetAllocatedSize()
			+ Identity.Value.DisplayName.GetAllocatedSize();
	}
	Bytes += PathfindingFilters.Num() * sizeof(UE::Navigation::FPathfindingFilterSnapshot);
	for (const FPathfindingDirtyEvent& Dirty : PathfindingDirtyEvents)
	{
		Bytes += Dirty.MarkedTiles.GetAllocatedSize();
	}
	for (const TPair<uint64, TArray<int32>>& Mesh : PathfindingDirtyEventsByMesh)
	{
		Bytes += Mesh.Value.GetAllocatedSize();
	}
	for (const TPair<TPair<uint64, uint64>, TSet<FIntPoint>>& Marks : PathfindingDirtyMarks)
	{
		Bytes += Marks.Value.GetAllocatedSize();
	}
	return Bytes;
}

void FNavigationTilesProvider::AppendPathfinding(UE::Navigation::FPathfindingRecord Record)
{
	EditAccessCheck();
	if (!Record.Id || PathfindingQueries.Contains(Record.Id))
	{
		RejectPayload();
		return;
	}

	const uint64 Id = Record.Id;
	if (!Record.CallerResultLabel.IsEmpty())
	{
		Record.InternedCallerResultLabel = FNavigationStateModel::InternString(Record.CallerResultLabel);
		Record.CallerResultLabel.Empty();
	}
	UE::Navigation::PackPathfindingRecord(Record);
	PathfindingQueriesByOwner.FindOrAdd(Record.OwnerId).Add(Id);
	PathfindingQueryOrder.Add(Id);
	TSharedRef<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe> Payload =
		MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(MoveTemp(Record));
	PathfindingQueries.Add(Id, Payload);
	FNavigationStateEvent Event;
	Event.Kind = ENavigationRecordKind::Pathfind;
	Event.Time = Payload->RecordingTime;
	Event.NavDataId = ResolvePathfindingObjectId(Payload->NavDataId);
	Event.SetPathfinding(Payload);
	Append(MoveTemp(Event));
}

void FNavigationTilesProvider::AppendPathfindingIdentity(UE::Navigation::FPathfindingIdentity Identity)
{
	EditAccessCheck();
	PathfindingIdentities.Add(Identity.Id, MoveTemp(Identity));
	++PathfindingMetadataRevision;
}

void FNavigationTilesProvider::AppendPathfindingFilter(uint64 Id, UE::Navigation::FPathfindingFilterSnapshot Filter)
{
	EditAccessCheck();
	PathfindingFilters.Add(Id, MakeShared<UE::Navigation::FPathfindingFilterSnapshot, ESPMode::ThreadSafe>(MoveTemp(Filter)));
	++PathfindingMetadataRevision;
}

void FNavigationTilesProvider::AppendPathfindingAsync(UE::Navigation::FPathfindingAsyncEvent Payload)
{
	EditAccessCheck();
	FNavigationStateEvent Event;
	Event.Kind = ENavigationRecordKind::PathAsync;
	Event.NavDataId = ResolvePathfindingObjectId(Payload.NavDataId);
	Event.Time = Payload.RecordingTime;
	Event.SetPathfindingAsync(MakeShared<UE::Navigation::FPathfindingAsyncEvent, ESPMode::ThreadSafe>(MoveTemp(Payload)));
	Append(MoveTemp(Event));
}

void FNavigationTilesProvider::AppendPathfindingInvalidation(UE::Navigation::FPathfindingInvalidation Payload)
{
	EditAccessCheck();
	FNavigationStateEvent Event;
	Event.Kind = ENavigationRecordKind::PathInvalidated;
	Event.NavDataId = ResolvePathfindingObjectId(Payload.NavDataId);
	Event.Time = Payload.RecordingTime;
	TSharedRef<const UE::Navigation::FPathfindingInvalidation, ESPMode::ThreadSafe> Shared =
		MakeShared<UE::Navigation::FPathfindingInvalidation, ESPMode::ThreadSafe>(MoveTemp(Payload));
	PathfindingInvalidations.Add(Shared);
	Event.SetPathInvalidation(MoveTemp(Shared));
	Append(MoveTemp(Event));
}

uint64 FNavigationTilesProvider::ResolvePathfindingObjectId(uint64 IdentityId) const
{
	const UE::Navigation::FPathfindingIdentity* const Identity = PathfindingIdentities.Find(IdentityId);
	return Identity ? Identity->ObjectId : 0;
}

void FNavigationTilesProvider::ReadPathfindingQueries(uint64 OwnerId,
	TFunctionRef<void(const UE::Navigation::FPathfindingRecord&)> Callback) const
{
	ReadAccessCheck();
	if (const TArray<uint64>* const Ids = PathfindingQueriesByOwner.Find(OwnerId))
	{
		for (const uint64 Id : *Ids)
		{
			Callback(*PathfindingQueries.FindChecked(Id));
		}
	}
}

void FNavigationTilesProvider::ReadPathfindingQueriesForObject(uint64 ObjectId,
	TFunctionRef<void(const UE::Navigation::FPathfindingRecord&)> Callback) const
{
	ReadAccessCheck();
	if (ObjectId == 0)
	{
		ReadPathfindingQueries(0, Callback);
		return;
	}

	for (const TPair<uint64, UE::Navigation::FPathfindingIdentity>& Identity : PathfindingIdentities)
	{
		if (Identity.Value.ObjectId == ObjectId || Identity.Value.AliasObjectId == ObjectId)
		{
			ReadPathfindingQueries(Identity.Key, Callback);
		}
	}
}

const UE::Navigation::FPathfindingRecord* FNavigationTilesProvider::FindPathfindingQuery(uint64 Id) const
{
	ReadAccessCheck();
	const TSharedPtr<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>* const Query = PathfindingQueries.Find(Id);
	return Query ? Query->Get() : nullptr;
}

uint64 FNavigationTilesProvider::GetPathfindingMetadataRevision() const
{
	ReadAccessCheck();
	return PathfindingMetadataRevision;
}

void FNavigationTilesProvider::CopyPathfindingMetadata(
	TMap<uint64, UE::Navigation::FPathfindingIdentity>& OutIdentities,
	TMap<uint64, TSharedPtr<const UE::Navigation::FPathfindingFilterSnapshot, ESPMode::ThreadSafe>>& OutFilters) const
{
	ReadAccessCheck();
	OutIdentities = PathfindingIdentities;
	OutFilters = PathfindingFilters;
}

void FNavigationTilesProvider::IndexPathfindingDirtyEvent(const FNavigationStateEventRef& Event, uint64 Index)
{
	const FNavigationStateEvent& Dirty = *Event;
	if (Dirty.Kind != ENavigationRecordKind::Dirty && Dirty.Kind != ENavigationRecordKind::DirtyMarks)
	{
		return;
	}

	const uint64 DirtySequence = Dirty.GetDirtySequence();
	const TArray<FIntPoint>& DirtyMarkedTiles = Dirty.GetMarkedTiles();
	const TPair<uint64, uint64> RequestKey(Dirty.NavDataId, DirtySequence);
	TSet<FIntPoint>& Marks = PathfindingDirtyMarks.FindOrAdd(RequestKey);
	if (!DirtySequence)
	{
		Marks.Reset();
	}
	if (Dirty.Kind == ENavigationRecordKind::DirtyMarks)
	{
		const int32* const RequestIndex = DirtySequence ? PathfindingDirtyRequests.Find(RequestKey) : nullptr;
		for (const FIntPoint& Coordinate : DirtyMarkedTiles)
		{
			if (!Marks.Contains(Coordinate))
			{
				Marks.Add(Coordinate);
				if (RequestIndex)
				{
					PathfindingDirtyEvents[*RequestIndex].MarkedTiles.Add(Coordinate);
				}
			}
		}

		return;
	}

	for (const FIntPoint& Coordinate : DirtyMarkedTiles)
	{
		Marks.Add(Coordinate);
	}
	FPathfindingDirtyEvent& Indexed = PathfindingDirtyEvents.Add_GetRef({Index, Event});
	Indexed.MarkedTiles.Reserve(Marks.Num());
	for (const FIntPoint& Coordinate : Marks)
	{
		Indexed.MarkedTiles.Add(Coordinate);
	}

	const int32 DirtyIndex = PathfindingDirtyEvents.Num() - 1;
	PathfindingDirtyRequests.Add(RequestKey, DirtyIndex);
	TArray<int32>& MeshEvents = PathfindingDirtyEventsByMesh.FindOrAdd(Dirty.NavDataId);
	const auto EventTime = [this](int32 EventIndex)
	{
		return PathfindingDirtyEvents[EventIndex].Event->Time;
	};
	MeshEvents.Insert(DirtyIndex, Algo::UpperBoundBy(MeshEvents, EventTime(DirtyIndex), EventTime));
}

void FNavigationTilesProvider::FindPathfindingDirtyRelationships(uint64 QueryId,
	TArray<FNavigationPathfindingDirtyRelationship>& OutRelationships) const
{
	ReadAccessCheck();
	OutRelationships.Reset();
	const UE::Navigation::FPathfindingRecord* const Query = FindPathfindingQuery(QueryId);
	if (!Query)
	{
		return;
	}

	const uint64 NavDataId = ResolvePathfindingObjectId(Query->NavDataId);
	if (!NavDataId)
	{
		return;
	}

	double QueryEndTime = DBL_MAX;
	double NextRevisionTime = DBL_MAX;
	if (Query->PathId)
	{
		for (const TPair<uint64, TSharedPtr<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>>& Other : PathfindingQueries)
		{
#if WITH_DEV_AUTOMATION_TESTS
			++DirtyRelationshipQueryVisits;
#endif
			if (Other.Value->PathId == Query->PathId && Other.Value->NavDataId == Query->NavDataId
				&& (!Other.Value->WorldId || !Query->WorldId || Other.Value->WorldId == Query->WorldId)
				&& Other.Value->Revision > Query->Revision)
			{
				QueryEndTime = FMath::Min(QueryEndTime, Other.Value->RecordingTime);
				NextRevisionTime = FMath::Min(NextRevisionTime, Other.Value->RecordingTime);
			}
		}
	}

	FTileInvalidationTimes Invalidations;
	for (const TSharedRef<const UE::Navigation::FPathfindingInvalidation, ESPMode::ThreadSafe>& InvalidationRef : PathfindingInvalidations)
	{
		const UE::Navigation::FPathfindingInvalidation& Invalidation = *InvalidationRef;
		if (Invalidation.PathId == Query->PathId && Invalidation.NavDataId == Query->NavDataId
			&& Invalidation.Revision == Query->Revision
			&& Invalidation.RecordingTime >= Query->RecordingTime && Invalidation.RecordingTime < NextRevisionTime)
		{
			if (Query->PathId)
			{
				QueryEndTime = FMath::Min(QueryEndTime, Invalidation.RecordingTime);
			}

			if (ResolvePathfindingObjectId(Invalidation.NavDataId) == NavDataId)
			{
				for (const UE::Navigation::FPathfindingChangedTile& Tile : Invalidation.Tiles)
				{
					if (Tile.bHasCoordinates)
					{
						Invalidations.FindOrAdd(Tile.Coordinates).Add(Invalidation.RecordingTime);
					}
				}
			}
		}
	}

	for (TPair<FIntPoint, TArray<double>>& Tile : Invalidations)
	{
		Tile.Value.Sort();
	}

	const TArray<int32>* const MeshEvents = PathfindingDirtyEventsByMesh.Find(NavDataId);
	if (!MeshEvents)
	{
		return;
	}
	const FPathfindingSegmentTree Segments(*Query);
	const auto OverlapsPath = [this, &Segments](const FBox& Bounds)
	{
#if WITH_DEV_AUTOMATION_TESTS
		return Segments.Overlaps(Bounds, &DirtyRelationshipSegmentVisits);
#else
		return Segments.Overlaps(Bounds);
#endif
	};
	// Requests queued before the pathfind can still contribute to a later invalidation.
	const int32 FirstDirty = Invalidations.IsEmpty() ?
		Algo::LowerBoundBy(*MeshEvents, Query->RecordingTime, [this](int32 Index)
		{
			return PathfindingDirtyEvents[Index].Event->Time;
		}) : 0;
	for (int32 Index = FirstDirty; Index < MeshEvents->Num(); ++Index)
	{
		const FPathfindingDirtyEvent& Dirty = PathfindingDirtyEvents[(*MeshEvents)[Index]];
#if WITH_DEV_AUTOMATION_TESTS
		++DirtyRelationshipEventVisits;
#endif
		if (Dirty.Event->Time > QueryEndTime || Dirty.Event->Time >= NextRevisionTime)
		{
			break;
		}

		AddPathfindingDirtyRelationships(*Query, Dirty, Invalidations, QueryEndTime, OutRelationships, OverlapsPath);
	}
}

void FNavigationTilesProvider::AddPathfindingDirtyRelationships(const UE::Navigation::FPathfindingRecord& Query,
	const FPathfindingDirtyEvent& Dirty,
	const FTileInvalidationTimes& Invalidations,
	double QueryEndTime,
	TArray<FNavigationPathfindingDirtyRelationship>& OutRelationships,
	TFunctionRef<bool(const FBox&)> OverlapsPath) const
{
	const auto AddRelationship = [&OutRelationships, &Dirty, &Query](ENavigationPathfindingDirtyRelationship Kind,
		TOptional<double> InvalidationTime)
	{
		FNavigationPathfindingDirtyRelationship& Relationship = OutRelationships.AddDefaulted_GetRef();
		Relationship.QueryId = Query.Id;
		Relationship.DirtyEventIndex = Dirty.Index;
		Relationship.Kind = Kind;
		Relationship.InvalidationTime = InvalidationTime;
		Relationship.DirtyTime = Dirty.Event->Time;
		Relationship.NavDataId = Dirty.Event->NavDataId;
		Relationship.Source = Dirty.Event->GetSource();
		Relationship.Bounds = Dirty.Event->GetBounds();
		Relationship.MarkedTiles = Dirty.MarkedTiles;
		Relationship.bMarkedTilesCapped = Dirty.Event->GetTileMarks() > Dirty.MarkedTiles.Num();
	};
	if (Dirty.Event->Time >= Query.RecordingTime && OverlapsPath(Dirty.Event->GetBounds()))
	{
		AddRelationship(ENavigationPathfindingDirtyRelationship::OverlappedDirtyRequest, {});
	}

	TOptional<double> FirstInvalidationTime;
	const bool bMarkedTilesCapped = Dirty.Event->GetTileMarks() > Dirty.MarkedTiles.Num();
	for (const TPair<FIntPoint, TArray<double>>& Tile : Invalidations)
	{
		if (!bMarkedTilesCapped && !Dirty.MarkedTiles.Contains(Tile.Key))
		{
			continue;
		}
		const int32 Index = Algo::LowerBound(Tile.Value, Dirty.Event->Time);
		if (Tile.Value.IsValidIndex(Index) && Tile.Value[Index] <= QueryEndTime)
		{
			FirstInvalidationTime = FMath::Min(FirstInvalidationTime.Get(DBL_MAX), Tile.Value[Index]);
		}
	}
	if (FirstInvalidationTime.IsSet())
	{
		AddRelationship(ENavigationPathfindingDirtyRelationship::InvalidatedByTileUpdate, FirstInvalidationTime);
	}
}

void FNavigationTilesProvider::FindDirtyPathfindingRelationships(uint64 DirtyEventIndex,
	TArray<FNavigationPathfindingDirtyRelationship>& OutRelationships) const
{
	ReadAccessCheck();
	OutRelationships.Reset();
	const FPathfindingDirtyEvent* const Dirty = Algo::FindBy(PathfindingDirtyEvents, DirtyEventIndex,
		&FPathfindingDirtyEvent::Index);
	if (!Dirty)
	{
		return;
	}
	const FNavigationStateEvent& DirtyEvent = *Dirty->Event;

	using FWorldPath = TPair<uint64, uint64>;
	TMap<FWorldPath, uint32> LatestRevisions;
	TMap<FWorldPath, TMap<uint32, double>> RevisionTimes;
	for (const TPair<uint64, TSharedPtr<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>>& Query : PathfindingQueries)
	{
#if WITH_DEV_AUTOMATION_TESTS
		++DirtyRelationshipQueryVisits;
#endif
		if (ResolvePathfindingObjectId(Query.Value->NavDataId) != DirtyEvent.NavDataId)
		{
			continue;
		}
		const FWorldPath Key(Query.Value->WorldId, Query.Value->PathId);
		double& RevisionTime = RevisionTimes.FindOrAdd(Key).FindOrAdd(Query.Value->Revision, DBL_MAX);
		RevisionTime = FMath::Min(RevisionTime, Query.Value->RecordingTime);
		if (Query.Value->RecordingTime <= DirtyEvent.Time)
		{
			uint32& Latest = LatestRevisions.FindOrAdd(Key);
			Latest = FMath::Max(Latest, Query.Value->Revision);
		}
	}

	using FPathRevision = TPair<FWorldPath, uint32>;
	TMap<uint64, TArray<FWorldPath>> PathsById;
	for (const TPair<FWorldPath, TMap<uint32, double>>& Path : RevisionTimes)
	{
		PathsById.FindOrAdd(Path.Key.Value).Add(Path.Key);
	}
	TMap<FWorldPath, uint32> CompatibleLatestRevisions;
	TMap<FPathRevision, double> NextRevisionTimes;
	for (const TPair<FWorldPath, TMap<uint32, double>>& Path : RevisionTimes)
	{
		TMap<uint32, double> CompatibleTimes = Path.Value;
		uint32 Latest = LatestRevisions.FindRef(Path.Key);
		const auto MergeTimes = [&CompatibleTimes, &Latest, &LatestRevisions, &RevisionTimes](const FWorldPath& Other)
		{
			const TMap<uint32, double>* const Times = RevisionTimes.Find(Other);
			if (!Times)
			{
				return;
			}
			Latest = FMath::Max(Latest, LatestRevisions.FindRef(Other));
			for (const TPair<uint32, double>& Time : *Times)
			{
				double& FirstTime = CompatibleTimes.FindOrAdd(Time.Key, DBL_MAX);
				FirstTime = FMath::Min(FirstTime, Time.Value);
			}
		};
		if (!Path.Key.Key)
		{
			for (const FWorldPath& Other : PathsById.FindChecked(Path.Key.Value))
			{
				MergeTimes(Other);
			}
		}
		else
		{
			MergeTimes(FWorldPath(0, Path.Key.Value));
		}
		CompatibleLatestRevisions.Add(Path.Key, Latest);
		TArray<uint32> Revisions;
		CompatibleTimes.GenerateKeyArray(Revisions);
		Revisions.Sort(TGreater<uint32>());
		double NextTime = DBL_MAX;
		for (const uint32 Revision : Revisions)
		{
			NextRevisionTimes.Add(FPathRevision(Path.Key, Revision), NextTime);
			NextTime = FMath::Min(NextTime, CompatibleTimes.FindChecked(Revision));
		}
	}
	TMap<FPathRevision, TArray<double>> InvalidationTimes;
	TMap<FPathRevision, FTileInvalidationTimes> Invalidations;

	for (const TSharedRef<const UE::Navigation::FPathfindingInvalidation, ESPMode::ThreadSafe>& InvalidationRef : PathfindingInvalidations)
	{
		const UE::Navigation::FPathfindingInvalidation& Invalidation = *InvalidationRef;
		if (ResolvePathfindingObjectId(Invalidation.NavDataId) != DirtyEvent.NavDataId)
		{
			continue;
		}
		const TArray<FWorldPath>* const Paths = PathsById.Find(Invalidation.PathId);
		if (!Paths)
		{
			continue;
		}

		for (const FWorldPath& Path : *Paths)
		{
			const FPathRevision Key(Path, Invalidation.Revision);
			const double* const NextRevisionTime = NextRevisionTimes.Find(Key);
			const double* const RevisionTime = RevisionTimes.FindChecked(Path).Find(Invalidation.Revision);
			if (!RevisionTime || !NextRevisionTime || Invalidation.RecordingTime < *RevisionTime
				|| Invalidation.RecordingTime >= *NextRevisionTime)
			{
				continue;
			}

			InvalidationTimes.FindOrAdd(Key).Add(Invalidation.RecordingTime);
			FTileInvalidationTimes& TileTimes = Invalidations.FindOrAdd(Key);
			for (const UE::Navigation::FPathfindingChangedTile& Tile : Invalidation.Tiles)
			{
				if (Tile.bHasCoordinates)
				{
					TileTimes.FindOrAdd(Tile.Coordinates).Add(Invalidation.RecordingTime);
				}
			}
		}
	}

	for (TPair<FPathRevision, FTileInvalidationTimes>& Path : Invalidations)
	{
		for (TPair<FIntPoint, TArray<double>>& Tile : Path.Value)
		{
			Tile.Value.Sort();
		}
	}
	for (TPair<FPathRevision, TArray<double>>& Times : InvalidationTimes)
	{
		Times.Value.Sort();
	}

	for (const uint64 QueryId : PathfindingQueryOrder)
	{
#if WITH_DEV_AUTOMATION_TESTS
		++DirtyRelationshipQueryVisits;
#endif
		const UE::Navigation::FPathfindingRecord& Query = *PathfindingQueries.FindChecked(QueryId);
		const FWorldPath WorldPath(Query.WorldId, Query.PathId);
		const FPathRevision Key(WorldPath, Query.Revision);
		const TArray<double>* const Times = InvalidationTimes.Find(Key);
		const int32 InvalidationIndex = Times ? Algo::LowerBound(*Times, Query.RecordingTime) : INDEX_NONE;
		const bool bInvalidated = Times && Times->IsValidIndex(InvalidationIndex)
			&& (*Times)[InvalidationIndex] < DirtyEvent.Time;
		if (!DirtyEvent.NavDataId || ResolvePathfindingObjectId(Query.NavDataId) != DirtyEvent.NavDataId
			|| (Query.PathId && (CompatibleLatestRevisions.FindRef(WorldPath) > Query.Revision || bInvalidated)))
		{
			continue;
		}

		const FTileInvalidationTimes* const Matching = Invalidations.Find(Key);
		if (Query.RecordingTime > DirtyEvent.Time && !Matching)
		{
			continue;
		}

		const FTileInvalidationTimes Empty;
		// Built per lookup: only the pathfinds that pass the checks above need one, and a session-long index of every
		// pathfind would cost memory for a lookup that runs when the user opens a dirty request.
		const FPathfindingSegmentTree Segments(Query);
		const double QueryEndTime = Times && Times->IsValidIndex(InvalidationIndex) ?
			(*Times)[InvalidationIndex] : DBL_MAX;
		AddPathfindingDirtyRelationships(Query, *Dirty, Matching ? *Matching : Empty, QueryEndTime, OutRelationships,
			[&Segments](const FBox& Bounds)
			{
				return Segments.Overlaps(Bounds);
			});
	}
}

bool FNavigationTilesAnalyzer::OnPathfindingEvent(uint16 RouteId, const FOnEventContext& Context)
{
	using namespace UE::Navigation;
	TraceServices::FProviderEditScopeLock EditScope(Provider);
	const FEventData& Data = Context.EventData;
	const uint8 Version = Data.GetValue<uint8>("PayloadVersion");
	if (Version != LegacyPathfindingPayloadVersion && Version != PathfindingPayloadVersion)
	{
		Provider.RejectPayload();
		return true;
	}

	if (RouteId == PathQuery)
	{
		FPathfindingRecord Record;
		if (!DecodePathfindingRecord(Data.GetArrayView<uint8>("Payload"), Record, Version))
		{
			Provider.RejectPayload();
			return true;
		}
		Provider.AppendPathfinding(MoveTemp(Record));
		return true;
	}

	if (RouteId == PathIdentity)
	{
		FPathfindingIdentity Identity;
		Identity.Id = Data.GetValue<uint64>("Id");
		Identity.ObjectId = Data.GetValue<uint64>("ObjectId");
		Identity.WorldId = Data.GetValue<uint64>("WorldId");
		Identity.AliasObjectId = Data.GetValue<uint64>("AliasObjectId");
		Data.GetString("Name", Identity.Name);
		Identity.Kind = static_cast<EPathfindingOwnerKind>(Data.GetValue<uint8>("Kind"));
		Data.GetString("ClassPath", Identity.ClassPath);
		Data.GetString("DisplayName", Identity.DisplayName);
		Provider.AppendPathfindingIdentity(MoveTemp(Identity));
		return true;
	}

	if (RouteId == PathFilter)
	{
		const TConstArrayView<float> Costs = Data.GetArrayView<float>("AreaCosts");
		const TConstArrayView<float> EnteringCosts = Data.GetArrayView<float>("EnteringCosts");
		if (Costs.Num() != 64 || EnteringCosts.Num() != 64 || !Costs.GetData() || !EnteringCosts.GetData())
		{
			Provider.RejectPayload();
			return true;
		}

		UE::Navigation::FPathfindingFilterSnapshot Filter;
		Filter.MaxSearchNodes = Data.GetValue<uint32>("MaxSearchNodes");
		Filter.IncludeFlags = Data.GetValue<uint16>("IncludeFlags");
		Filter.ExcludeFlags = Data.GetValue<uint16>("ExcludeFlags");
		Filter.bHasRecastFilter = Data.GetValue<bool>("RecastFilter");
		Filter.bIsVirtualFilter = Data.GetValue<bool>("VirtualFilter");
		for (int32 Area = 0; Area < 64; ++Area)
		{
			Filter.AreaCosts[Area] = Costs[Area];
			Filter.EnteringCosts[Area] = EnteringCosts[Area];
		}

		Provider.AppendPathfindingFilter(Data.GetValue<uint64>("Id"), MoveTemp(Filter));
		return true;
	}

	const double Time = Data.GetValue<double>("RecordingTime");
	if (!FMath::IsFinite(Time))
	{
		Provider.RejectPayload();
		return true;
	}

	if (RouteId == PathInvalidation)
	{
		FPathfindingInvalidation Event;
		Event.NavDataId = Data.GetValue<uint64>("NavDataId");
		Event.PathId = Data.GetValue<uint64>("PathId");
		Event.Revision = Data.GetValue<uint32>("Revision");
		Event.RecordingTime = Time;
		const uint32 TileCount = Data.GetValue<uint32>("TileCount");
		const TConstArrayView<int32> Coordinates = Data.GetArrayView<int32>("Coordinates");
		if (Coordinates.Num() != static_cast<int64>(TileCount) * 3
			|| (TileCount && !Coordinates.GetData()))
		{
			Provider.RejectPayload();
			return true;
		}

		for (int32 Index = 0; Index < Coordinates.Num() / 3; ++Index)
		{
			Event.Tiles.Add({FIntPoint(Coordinates[Index * 3], Coordinates[Index * 3 + 1]),
				Coordinates[Index * 3 + 2] != 0});
		}

		Provider.AppendPathfindingInvalidation(MoveTemp(Event));
		return true;
	}

	FPathfindingAsyncEvent Event;
	Event.OwnerId = Data.GetValue<uint64>("OwnerId");
	Event.NavDataId = Data.GetValue<uint64>("NavDataId");
	Event.Cycle = Data.GetValue<uint64>("Cycle");
	Event.AsyncId = Data.GetValue<uint32>("AsyncId");
	Event.Stage = static_cast<ENavigationPathfindingAsyncStage>(Data.GetValue<uint8>("Stage"));
	Event.RecordingTime = Time;
	if (Event.Stage > ENavigationPathfindingAsyncStage::Cancelled)
	{
		Provider.RejectPayload();
		return true;
	}

	Provider.AppendPathfindingAsync(MoveTemp(Event));
	return true;
}

