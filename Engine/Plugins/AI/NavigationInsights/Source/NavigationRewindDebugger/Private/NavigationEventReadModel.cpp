// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigationEventReadModel.h"

#include "Algo/Find.h"
#include "Algo/BinarySearch.h"
#include "Algo/Sort.h"
#include "Algo/StableSort.h"
#include "Common/ProviderLock.h"
#include "IGameplayProvider.h"
#include "Math/UnrealMathUtility.h"
#include "NavigationData.h"
#include "NavigationPerfStats.h"
#include "NavigationRewindSettings.h"
#include "NavigationTilesTrace.h"
#include "RewindDebuggerTrack.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "UObject/Class.h"

#include <cfloat>
#include <cmath>

bool FNavigationEventReadModel::SetSession(const TSharedPtr<const TraceServices::IAnalysisSession>& Session)
{
	if (AnalysisSession.Pin() == Session && (Session || !bSessionBound))
	{
		return false;
	}

	Reset();
	AnalysisSession = Session;
	bSessionBound = Session.IsValid();
	if (Session && PreferredSession.Pin() != Session)
	{
		PreferredObjectId = RewindDebugger::FObjectId();
		PreferredSession.Reset();
	}
	return true;
}

bool FNavigationEventReadModel::IsSessionCurrent(
	const TSharedPtr<const TraceServices::IAnalysisSession>& Session, uint64 ExpectedGeneration) const
{
	return Session && bSessionBound && ExpectedGeneration == SessionGeneration && AnalysisSession.Pin() == Session;
}

bool FNavigationEventReadModel::IsAnalysisLive() const
{
	const TSharedPtr<const TraceServices::IAnalysisSession> Session = AnalysisSession.Pin();
	return bSessionBound && Session && !Session->IsAnalysisComplete();
}

bool FNavigationEventReadModel::Refresh(
	const TSharedPtr<const TraceServices::IAnalysisSession>& Session, uint64 ExpectedGeneration)
{
	if (!IsSessionCurrent(Session, ExpectedGeneration))
	{
		return false;
	}

	const FNavigationTilesProvider* Tiles = nullptr;
	const IGameplayProvider* Gameplay = nullptr;
	{
		// Release the session lock before waiting on providers: analyzers acquire these locks in the opposite order.
		TraceServices::FAnalysisSessionReadScope SessionRead(*Session);
		Tiles = Session->ReadProvider<FNavigationTilesProvider>("NavigationTilesProvider");
		Gameplay = Session->ReadProvider<IGameplayProvider>("GameplayProvider");
	}
	if (Tiles)
	{
		TraceServices::FProviderReadScopeLock TilesRead(*Tiles);
		UE::Navigation::Rewind::Perf::FScope ReadScope(UE::Navigation::Rewind::Perf::ESlot::ProviderRead);
		if (PathfindingMetadataRevision != Tiles->GetPathfindingMetadataRevision())
		{
			TMap<uint64, UE::Navigation::FPathfindingIdentity> PreviousIdentities = MoveTemp(PathfindingIdentities);
			Tiles->CopyPathfindingMetadata(PathfindingIdentities, PathfindingFilters);
			PathfindingMetadataRevision = Tiles->GetPathfindingMetadataRevision();
			++PathfindingRevision;
			++PathfindingStructureRevision;
			++Revision;
			bool bIdentityDomainsChanged = false;
			for (const TPair<uint64, UE::Navigation::FPathfindingIdentity>& Identity : PathfindingIdentities)
			{
				const UE::Navigation::FPathfindingIdentity* const Previous = PreviousIdentities.Find(Identity.Key);
				if (Previous && Previous->ObjectId == Identity.Value.ObjectId && Previous->WorldId == Identity.Value.WorldId)
				{
					continue;
				}
				if (Identity.Value.Kind == UE::Navigation::EPathfindingOwnerKind::NavigationData)
				{
					bIdentityDomainsChanged = true;
					AddRecordedData(Identity.Value.ObjectId);
				}
				if (TArray<TWeakPtr<FNavigationEventRow>>* const Rows = PathfindingEventRows.Find(Identity.Key))
				{
					for (const TWeakPtr<FNavigationEventRow>& WeakRow : *Rows)
					{
						if (const TSharedPtr<FNavigationEventRow> Row = WeakRow.Pin())
						{
							Row->ObjectId = RewindDebugger::FObjectId(Identity.Value.ObjectId);
						}
					}
				}
			}
			if (bIdentityDomainsChanged)
			{
				++RegistryRevision;
			}
		}

		const uint64 PreviousCursor = ProviderCursor;
		bAppendingProviderEvents = true;
		int32 EventsSinceRetention = 0;
		Tiles->ReadEvents(ProviderCursor, [this, Tiles, &EventsSinceRetention](const FNavigationStateEvent& Event)
		{
			FNavigationStateEvent Resolved = Event;
			if (Event.Pathfinding)
			{
				Resolved.NavDataId = Tiles->ResolvePathfindingObjectId(Event.Pathfinding->NavDataId);
			}
			else if (Event.PathfindingAsync)
			{
				Resolved.NavDataId = Tiles->ResolvePathfindingObjectId(Event.PathfindingAsync->NavDataId);
			}
			else if (Event.PathInvalidation)
			{
				Resolved.NavDataId = Tiles->ResolvePathfindingObjectId(Event.PathInvalidation->NavDataId);
			}

			AppendNavigationEvent(Resolved);
			if (Event.Polygons)
			{
				TSharedRef<FNavigationEventRow> Row = MakeShared<FNavigationEventRow>();
				Row->SessionGeneration = SessionGeneration;
				Row->ObjectId = RewindDebugger::FObjectId(Event.NavDataId);
				Row->RecordingTime = Event.Time;
				Row->Kind = ENavigationRecordKind::Polygons;
				Row->Tile = Event.Tile;
				Row->Bounds = Event.Bounds;
				Row->Message = FString::Printf(TEXT("Polygons: tile (%d,%d) layer %d, %d polygons, %d links"),
					Event.Tile.X, Event.Tile.Y, Event.Tile.Layer, Event.Polygons->Areas.Num(), Event.Polygons->Links.Num());
				AddEventRow(MoveTemp(Row));
			}
			if (++EventsSinceRetention == 256)
			{
				bAppendingProviderEvents = false;
				UpdateHistoryRetention(GetDefault<UNavigationRewindSettings>()->KeepHistoryMinutes, Event.Time);
				bAppendingProviderEvents = true;
				EventsSinceRetention = 0;
			}
		});
		bAppendingProviderEvents = false;
		PolygonTilesReceived = Tiles->GetTilesReceived();
		PolygonBytesReceived = Tiles->GetBytesReceived();
		PolygonKBPerSecond = Tiles->GetKBPerSecond();
		if (ProviderCursor != PreviousCursor)
		{
			++Revision;
		}
	}
	UpdateHistoryRetention(GetDefault<UNavigationRewindSettings>()->KeepHistoryMinutes);

	bHasGameplayProvider = Gameplay != nullptr;
	if (!Gameplay)
	{
		RefreshWorldCandidates();
		return true;
	}

	{
		TraceServices::FProviderReadScopeLock GameplayRead(*Gameplay);
		Gameplay->EnumerateWorlds([this, Gameplay](const FWorldInfo& World)
		{
			FNavigationWorldCandidate Metadata;
			Metadata.WorldId = World.Id;
			const FObjectInfo* const Object = Gameplay->FindObjectInfo(World.Id);
			if (Object && Object->Name)
			{
				Metadata.Name = Object->Name;
			}

			if (World.Type == FWorldInfo::EType::Game || World.Type == FWorldInfo::EType::PIE)
			{
				switch (World.NetMode)
				{
				case FWorldInfo::ENetMode::DedicatedServer:
					Metadata.Role = ENavigationRecordedWorldRole::DedicatedServer;
					break;
				case FWorldInfo::ENetMode::ListenServer:
					Metadata.Role = ENavigationRecordedWorldRole::ListenServer;
					break;
				case FWorldInfo::ENetMode::Standalone:
					Metadata.Role = ENavigationRecordedWorldRole::Standalone;
					break;
				case FWorldInfo::ENetMode::Client:
					Metadata.Role = ENavigationRecordedWorldRole::Client;
					break;
				default:
					break;
				}
			}
			else if (World.Type != FWorldInfo::EType::None)
			{
				Metadata.Role = ENavigationRecordedWorldRole::NonGame;
			}

			SetWorldMetadata(Metadata);
		});
		const FString ClassPath = ANavigationData::StaticClass()->GetPathName();
		const FClassInfo* const NavClass = Gameplay->FindClassInfo(*ClassPath);
		if (NavClass)
		{
			for (const uint64 RecordedId : RecordedNavDataIds)
			{
				const FObjectInfo* const Object = Gameplay->FindObjectInfo(RecordedId);
				if (!Object || !Gameplay->FindClassInfo(Object->ClassId)
					|| !Gameplay->IsSubClassOf(Object->ClassId, NavClass->Id))
				{
					continue;
				}

				const FWorldInfo* const World = Gameplay->FindWorldInfoFromObject(Object->GetUObjectId());
				FNavigationRecordedMesh Mesh;
				Mesh.ObjectId = Object->GetId();
				Mesh.WorldId = World ? World->Id : 0;
				if (Object->Name)
				{
					Mesh.Name = Object->Name;
				}

				AddMesh(Mesh);
			}
		}
	}

	RefreshWorldCandidates();
	return true;
}

void FNavigationEventReadModel::Reset()
{
	AnalysisSession.Reset();
	bSessionBound = false;
	++SessionGeneration;
	RecordedNavDataIds.Reset();
	WorldMetadata.Reset();
	WorldCandidates.Reset();
	EligibleMeshIds.Reset();
	WorldSelection = FNavigationWorldSelectionResult();
	WorldSelection.Generation = SessionGeneration;
	SelectedCandidateRevision = MAX_uint64;
	bCandidatesDirty = false;
	bUnresolvedWorlds = false;
	++WorldCandidateRevision;
	++WorldSelectionRevision;
	++EligibleMeshesRevision;
	Meshes.Reset();
	Events.Reset();
	PathfindingQueries.Reset();
	PathfindingArrivals.Reset();
	PathfindingQueriesByOwner.Reset();
	PathfindingIdentities.Reset();
	PathfindingFilters.Reset();
	PathfindingPayloadHistory.Reset();
	PathfindingEventRows.Reset();
	PathfindingInvalidations.Reset();
	PathfindingAsyncEvents.Reset();
	PathTileDrops.Reset();
	PathfindingTotals = {};
	PathfindingCountsByOwner.Reset();
	MeshActivityByNavData.Reset();
	PathfindsByIdentity.Reset();
	LastActiveTilesByNavData.Reset();
	++MeshActivityRevision;
	MeshSync = FNavigationMeshSyncGuard();
	SelectedPathfindingQueryId = 0;
	++PathfindingRevision;
	++PathfindingStructureRevision;
	++DirtyRelationshipRevision;
	PathfindingMetadataRevision = 0;
	HistoryTimes.Reset();
	bHistoryTimesNeedSort = false;
	HistoryCuts.Reset();
	HistoryNewestTimes.Reset();
	HistoryOldestTimes.Reset();
	HistoryRegistryRevision = RegistryRevision;
	bHistoryCutByMemory = false;
	Samples.Reset();
	StateModel.Reset();
	ProviderCursor = 0;
	PolygonTilesReceived = 0;
	PolygonBytesReceived = 0;
	PolygonKBPerSecond = 0.;
	SelectedObjectId = RewindDebugger::FObjectId();
	if (!PreferredSession.IsValid())
	{
		PreferredObjectId = RewindDebugger::FObjectId();
	}
	SelectedWorldId = 0;
	SelectedSource.Reset();
	HoveredLink = FNavigationLinkKey();
	HoveredPolygon = FNavigationPolygonKey();
	PointerLink = FNavigationLinkKey();
	PointerPolygon = FNavigationPolygonKey();
	bHoverPinned = false;
	ViewportHighlightOwner = nullptr;
	DroppedRows = 0;
	bHasGameplayProvider = false;
	++Revision;
	++RegistryRevision;
}

const FNavigationRecordedMesh* FNavigationEventReadModel::FindMesh(
	const RewindDebugger::FObjectId& ObjectId) const
{
	return Algo::FindBy(Meshes, ObjectId, &FNavigationRecordedMesh::ObjectId);
}

bool FNavigationEventReadModel::HasMesh(const RewindDebugger::FObjectId& ObjectId) const
{
	return FindMesh(ObjectId) != nullptr;
}

void FNavigationEventReadModel::RegisterNavigationTrack(const RewindDebugger::FRewindDebuggerTrack* Track)
{
	NavigationTracks.Add(Track);
}

void FNavigationEventReadModel::UnregisterNavigationTrack(const RewindDebugger::FRewindDebuggerTrack* Track)
{
	NavigationTracks.Remove(Track);
}

bool FNavigationEventReadModel::HasVisibleNavigationTrack() const
{
	for (const RewindDebugger::FRewindDebuggerTrack* const Track : NavigationTracks)
	{
		if (Track->IsVisible())
		{
			return true;
		}
	}

	return false;
}

bool FNavigationEventReadModel::IsNavigationTrackSelected(const RewindDebugger::FRewindDebuggerTrack* Track) const
{
	return Track && HasMesh(Track->GetAssociatedObjectId());
}

void FNavigationEventReadModel::AddMesh(const FNavigationRecordedMesh& Mesh)
{
	FNavigationRecordedMesh* const ExistingMesh = Algo::FindBy(
		Meshes, Mesh.ObjectId, &FNavigationRecordedMesh::ObjectId);
	if (!ExistingMesh)
	{
		Meshes.Add(Mesh);
		++Revision;
		++RegistryRevision;
		++PathfindingRevision;
		++PathfindingStructureRevision;
		bCandidatesDirty = true;
	}
	else if (ExistingMesh->WorldId != Mesh.WorldId || ExistingMesh->Name != Mesh.Name)
	{
		*ExistingMesh = Mesh;
		++Revision;
		++RegistryRevision;
		++PathfindingRevision;
		++PathfindingStructureRevision;
		bCandidatesDirty = true;
	}
}

void FNavigationEventReadModel::SetWorldMetadata(const FNavigationWorldCandidate& World)
{
	if (World.WorldId == 0)
	{
		return;
	}

	const FNavigationWorldCandidate* const Existing = WorldMetadata.Find(World.WorldId);
	if (!Existing || *Existing != World)
	{
		WorldMetadata.Add(World.WorldId, World);
		bCandidatesDirty = true;
		++PathfindingRevision;
		++PathfindingStructureRevision;
	}
}

void FNavigationEventReadModel::AddRecordedData(uint64 NavDataId)
{
	if (NavDataId != 0 && !RecordedNavDataIds.Contains(NavDataId))
	{
		RecordedNavDataIds.Add(NavDataId);
		bCandidatesDirty = true;
	}
}

void FNavigationEventReadModel::CountRebuiltTile(const FNavigationStateEvent& Event)
{
	if (Event.Kind == ENavigationRecordKind::Info && Event.NavDataId != 0)
	{
		LastActiveTilesByNavData.Add(Event.NavDataId, Event.ActiveTiles);
	}

	if (Event.Kind == ENavigationRecordKind::Info && Event.ActiveTiles > 0 && Event.NavDataId != 0)
	{
		// Recording start only queues unfinished tiles, so the navmesh's own built tile count proves it is not empty.
		FNavigationMeshActivity& Activity = MeshActivityByNavData.FindOrAdd(Event.NavDataId);
		if (!Activity.bHasTiles)
		{
			Activity.bHasTiles = true;
			++MeshActivityRevision;
		}

		return;
	}

	if (Event.Kind != ENavigationRecordKind::Tiles || Event.bRemoved || Event.NavDataId == 0)
	{
		return;
	}

	// A built or idle tile and a polygon snapshot both prove the navmesh is not empty.
	const bool bBuiltTile = Event.TileState == ENavigationTileState::Rebuilt || Event.TileState == ENavigationTileState::Idle;
	if (bBuiltTile || Event.Polygons)
	{
		FNavigationMeshActivity& Activity = MeshActivityByNavData.FindOrAdd(Event.NavDataId);
		if (!Activity.bHasTiles)
		{
			Activity.bHasTiles = true;
			++MeshActivityRevision;
		}
	}

	// Polygon snapshots and polygon-channel removals are not rebuilds; only the tile state rows are.
	if (Event.TileState == ENavigationTileState::Rebuilt && !Event.Polygons && !Event.bPolygonChannel)
	{
		++MeshActivityByNavData.FindOrAdd(Event.NavDataId).TilesRebuilt;
		++MeshActivityRevision;
	}
}

void FNavigationEventReadModel::AppendNavigationEvent(const FNavigationStateEvent& Event)
{
	if (!FMath::IsFinite(Event.Time))
	{
		return;
	}
	if (Event.Pathfinding && !PathfindingQueries.Contains(Event.Pathfinding->Id))
	{
		const UE::Navigation::FPathfindingRecord& Query = *Event.Pathfinding;
		FNavigationPathfindingCounts& OwnerCounts = PathfindingCountsByOwner.FindOrAdd(Query.OwnerId);
		++OwnerCounts.Queries;
		++PathfindingTotals.Queries;
		const bool bFailed = Query.Result != static_cast<uint8>(ENavigationQueryResult::Success);
		OwnerCounts.Failed += bFailed;
		PathfindingTotals.Failed += bFailed;
		OwnerCounts.Partial += Query.bPartial;
		PathfindingTotals.Partial += Query.bPartial;
		++PathfindsByIdentity.FindOrAdd(Query.NavDataId);
		++MeshActivityRevision;
	}
	const uint64 WorldId = Event.Pathfinding ? Event.Pathfinding->WorldId : 0;
	const uint64 PathfindingNavDataId = Event.Pathfinding ? Event.Pathfinding->NavDataId :
		Event.PathfindingAsync ? Event.PathfindingAsync->NavDataId :
		Event.PathInvalidation ? Event.PathInvalidation->NavDataId : 0;
	if (Event.Time < GetHistoryCut(Event.NavDataId, WorldId, PathfindingNavDataId))
	{
		// Late tile rows still contribute to the recording's cumulative rebuild count.
		if (Event.Message.IsEmpty() && Event.Kind == ENavigationRecordKind::Tiles)
		{
			CountRebuiltTile(Event);
		}
		else if (FNavigationStateModel::GetKind(Event.Message) == ENavigationRecordKind::Tiles)
		{
			FNavigationStateEvent TileEvent;
			if (FNavigationStateModel::DecodeRow(Event.NavDataId, Event.Time, Event.Message, TileEvent))
			{
				CountRebuiltTile(TileEvent);
			}
			else
			{
				++DroppedRows;
			}
		}
		return;
	}
	const FHistoryDomain Domain = GetHistoryDomain(Event.NavDataId, WorldId, PathfindingNavDataId);
	double& Newest = HistoryNewestTimes.FindOrAdd(Domain, -DBL_MAX);
	Newest = FMath::Max(Newest, Event.Time);
	double& Oldest = HistoryOldestTimes.FindOrAdd(Domain, DBL_MAX);
	Oldest = FMath::Min(Oldest, Event.Time);
	bHistoryTimesNeedSort |= !HistoryTimes.IsEmpty() && HistoryTimes.Last().Time > Event.Time;
	HistoryTimes.Add({Event.NavDataId, WorldId, Event.Time, PathfindingNavDataId});
	const RewindDebugger::FObjectId ObjectId(Event.NavDataId);
	if (Event.Pathfinding || Event.PathInvalidation || Event.PathfindingAsync)
	{
		++PathfindingRevision;
		const void* const Payload = Event.Pathfinding ? static_cast<const void*>(Event.Pathfinding.Get())
			: Event.PathInvalidation ? static_cast<const void*>(Event.PathInvalidation.Get()) : static_cast<const void*>(Event.PathfindingAsync.Get());
		PathfindingPayloadHistory.Add(Payload, {Event.NavDataId, WorldId, Event.Time, PathfindingNavDataId});
		TSharedRef<FNavigationEventRow> Row = MakeShared<FNavigationEventRow>();
		Row->SessionGeneration = SessionGeneration;
		Row->ObjectId = ObjectId;
		Row->RecordingTime = Event.Time;
		Row->Kind = Event.Kind;
		if (Event.Pathfinding)
		{
			const UE::Navigation::FPathfindingRecord& Query = *Event.Pathfinding;
			Row->PathfindingNavDataId = Query.NavDataId;
			Row->WorldId = Query.WorldId;
			const bool bKnownQuery = PathfindingQueries.Contains(Query.Id);
			if (const auto* const Previous = PathfindingQueries.Find(Query.Id); Previous && Previous->Get() != Event.Pathfinding.Get())
			{
				PathfindingPayloadHistory.Remove(Previous->Get());
				// A replaced record is a change to a retained query, which indexes keep pointers to.
				++PathfindingStructureRevision;
			}
			PathfindingQueries.Add(Query.Id, Event.Pathfinding);
			if (!bKnownQuery)
			{
				if (PathfindingArrivalsRevision != PathfindingStructureRevision)
				{
					PathfindingArrivals.Reset();
					PathfindingArrivalsRevision = PathfindingStructureRevision;
				}

				PathfindingArrivals.Add(Event.Pathfinding);
				TArray<uint64>& OwnerQueries = PathfindingQueriesByOwner.FindOrAdd(Query.OwnerId);
				OwnerQueries.Insert(Query.Id, Algo::UpperBound(OwnerQueries, Query.Id, [this](uint64 Left, uint64 Right)
				{
					const UE::Navigation::FPathfindingRecord& LeftQuery = *PathfindingQueries.FindChecked(Left);
					const UE::Navigation::FPathfindingRecord& RightQuery = *PathfindingQueries.FindChecked(Right);
					return LeftQuery.RecordingTime != RightQuery.RecordingTime
						? LeftQuery.RecordingTime < RightQuery.RecordingTime : Left < Right;
				}));
			}
			Row->Message = FString::Printf(
				TEXT("Pathfind: id=%llu owner=%llu path=%llu revision=%u result=%u partial=%d points=%d duration_ms=%.6f"),
				Query.Id, Query.OwnerId, Query.PathId, Query.Revision, Query.Result, Query.bPartial,
				Query.Points.Num(), Query.DurationSeconds * 1000.);
		}
		else if (Event.PathInvalidation)
		{
			const UE::Navigation::FPathfindingInvalidation& Invalidation = *Event.PathInvalidation;
			Row->PathfindingNavDataId = Invalidation.NavDataId;
			PathfindingInvalidations.Insert(Event.PathInvalidation,
				Algo::UpperBoundBy(PathfindingInvalidations, Invalidation.RecordingTime, [](const auto& Value)
				{
					return Value->RecordingTime;
				}));
			Row->Message = FString::Printf(TEXT("PathInvalidated: path=%llu revision=%u tiles=%d"),
				Invalidation.PathId, Invalidation.Revision, Invalidation.Tiles.Num());
		}
		else
		{
			const UE::Navigation::FPathfindingAsyncEvent& Async = *Event.PathfindingAsync;
			Row->PathfindingNavDataId = Async.NavDataId;
			auto& Stages = PathfindingAsyncEvents.FindOrAdd(Async.AsyncId);
			Stages.Insert(Event.PathfindingAsync, Algo::UpperBoundBy(Stages, Async.RecordingTime, [](const auto& Value)
			{
				return Value->RecordingTime;
			}));
			Row->Message = FString::Printf(TEXT("PathAsync: id=%u stage=%u cycle=%llu"),
				Async.AsyncId, static_cast<uint8>(Async.Stage), Async.Cycle);
		}

		if (Event.NavDataId)
		{
			AddRecordedData(Event.NavDataId);
		}

		AddEventRow(MoveTemp(Row));
		++Revision;
		UpdateHistoryRetention(GetDefault<UNavigationRewindSettings>()->KeepHistoryMinutes);
		return;
	}

	if (Event.PathTileDrop)
	{
		AddRecordedData(Event.NavDataId);
		PathTileDrops.Add(Event.PathTileDrop);
		++PathfindingRevision;
		++Revision;
		UpdateHistoryRetention(GetDefault<UNavigationRewindSettings>()->KeepHistoryMinutes);
		return;
	}

	if (!Event.Metrics.IsEmpty())
	{
		AddRecordedData(Event.NavDataId);
		for (int32 MetricIndex = 0; MetricIndex < Event.Metrics.Num(); ++MetricIndex)
		{
			if (!FMath::IsFinite(Event.Metrics[MetricIndex]))
			{
				continue;
			}

			FNavigationMetricSample Sample;
			Sample.ObjectId = ObjectId;
			Sample.Metric = static_cast<ENavigationHistogramMetric>(MetricIndex);
			Sample.RecordingTime = Event.Time;
			Sample.Value = Event.Metrics[MetricIndex];
			Samples.Insert(Sample, Algo::UpperBoundBy(Samples, Sample.RecordingTime, &FNavigationMetricSample::RecordingTime));
		}

		++Revision;
		UpdateHistoryRetention(GetDefault<UNavigationRewindSettings>()->KeepHistoryMinutes);
		return;
	}

	if (Event.Message.IsEmpty())
	{
		if (Event.Kind == ENavigationRecordKind::Dirty)
		{
			++DirtyRelationshipRevision;
		}

		if (Event.Kind != ENavigationRecordKind::Unknown)
		{
			AddRecordedData(Event.NavDataId);
		}

		CountRebuiltTile(Event);
		StateModel.Append(Event);
		UpdateHistoryRetention(GetDefault<UNavigationRewindSettings>()->KeepHistoryMinutes);
		return;
	}

	TSharedRef<FNavigationEventRow> Row = MakeShared<FNavigationEventRow>();
	Row->Kind = FNavigationStateModel::GetKind(Event.Message);
	FNavigationStateEvent StateEvent;
	if (FNavigationStateModel::DecodeRow(Event.NavDataId, Event.Time, Event.Message, StateEvent))
	{
		Row->Source = StateEvent.Source;
		Row->SourcePath = StateEvent.SourcePath;
		Row->bSpawnedAtRuntime = StateEvent.bSpawnedAtRuntime;
		Row->Tile = StateEvent.Tile;
		Row->Bounds = StateEvent.Bounds;
		AddRecordedData(Event.NavDataId);
		CountRebuiltTile(StateEvent);
		StateModel.Append(MoveTemp(StateEvent));
	}
	else if (Row->Kind != ENavigationRecordKind::Unknown)
	{
		++DroppedRows;
	}

	++Revision;
	Row->SessionGeneration = SessionGeneration;
	Row->ObjectId = ObjectId;
	Row->RecordingTime = Event.Time;
	Row->Message = Event.Message;
	if (Row->Kind == ENavigationRecordKind::Dirty || Row->Kind == ENavigationRecordKind::DirtyMarks)
	{
		++DirtyRelationshipRevision;
	}
	Row->ProviderEventIndex = Event.ProviderEventIndex;
	AddEventRow(MoveTemp(Row));
	UpdateHistoryRetention(GetDefault<UNavigationRewindSettings>()->KeepHistoryMinutes);
}

void FNavigationEventReadModel::AddEventRow(TSharedRef<FNavigationEventRow> Row)
{
	if (Row->RecordingTime < GetHistoryCut(Row->ObjectId.GetMainId(), Row->WorldId, Row->PathfindingNavDataId))
	{
		return;
	}

	const int32 Index = Algo::UpperBoundBy(Events, Row->RecordingTime,
		[](const TSharedPtr<FNavigationEventRow>& Event)
		{
			return Event->RecordingTime;
		});
	if (Row->PathfindingNavDataId)
	{
		PathfindingEventRows.FindOrAdd(Row->PathfindingNavDataId).Add(Row);
	}
	Events.Insert(MoveTemp(Row), Index);
}

FNavigationEventReadModel::FHistoryDomain FNavigationEventReadModel::GetHistoryDomain(uint64 NavDataId, uint64 WorldId, uint64 PathfindingNavDataId) const
{
	if (const UE::Navigation::FPathfindingIdentity* const Identity = PathfindingIdentities.Find(PathfindingNavDataId))
	{
		NavDataId = Identity->ObjectId;
		WorldId = WorldId ? WorldId : Identity->WorldId;
	}
	const FNavigationRecordedMesh* const Mesh = WorldId ? nullptr : FindMesh(RewindDebugger::FObjectId(NavDataId));
	if (Mesh)
	{
		WorldId = Mesh->WorldId;
	}
	return WorldId || NavDataId || !PathfindingNavDataId ? FHistoryDomain(WorldId, WorldId ? 0 : NavDataId) : FHistoryDomain(MAX_uint64, PathfindingNavDataId);
}

double FNavigationEventReadModel::GetPathfindingPayloadHistoryCut(const void* Payload) const
{
	const FHistoryTime* const History = PathfindingPayloadHistory.Find(Payload);
	return History ? GetHistoryCut(History->NavDataId, History->WorldId, History->PathfindingNavDataId) : -DBL_MAX;
}

double FNavigationEventReadModel::GetHistoryCut(uint64 NavDataId, uint64 WorldId, uint64 PathfindingNavDataId) const
{
	const double* const Cut = HistoryCuts.Find(GetHistoryDomain(NavDataId, WorldId, PathfindingNavDataId));
	const double* const UnresolvedCut = NavDataId ? HistoryCuts.Find(FHistoryDomain(0, NavDataId)) : nullptr;
	const double* const RawCut = PathfindingNavDataId ? HistoryCuts.Find(FHistoryDomain(MAX_uint64, PathfindingNavDataId)) : nullptr;
	return FMath::Max3(Cut ? *Cut : -DBL_MAX, UnresolvedCut ? *UnresolvedCut : -DBL_MAX, RawCut ? *RawCut : -DBL_MAX);
}

double FNavigationEventReadModel::GetEventsFoldedBefore(uint64 NavDataId) const
{
	if (NavDataId)
	{
		return GetHistoryCut(NavDataId);
	}
	double Cut = DBL_MAX;
	for (const TPair<FHistoryDomain, double>& Domain : HistoryNewestTimes)
	{
		if (!SelectedWorldId || Domain.Key.Key == SelectedWorldId)
		{
			const double* const DomainCut = HistoryCuts.Find(Domain.Key);
			Cut = FMath::Min(Cut, DomainCut ? *DomainCut : -DBL_MAX);
		}
	}
	for (const TPair<FHistoryDomain, double>& Domain : HistoryCuts)
	{
		if (!SelectedWorldId || Domain.Key.Key == SelectedWorldId)
		{
			Cut = FMath::Min(Cut, Domain.Value);
		}
	}
	return Cut == DBL_MAX ? -DBL_MAX : Cut;
}

double FNavigationEventReadModel::GetLatestHistoryCut() const
{
	double Cut = -DBL_MAX;
	for (const TPair<FHistoryDomain, double>& Domain : HistoryCuts)
	{
		Cut = FMath::Max(Cut, Domain.Value);
	}
	return Cut;
}

int64 FNavigationEventReadModel::GetAllocatedSize() const
{
	const FNavigationStateMemoryStats State = StateModel.GetMemoryStats(FNavigationStateMemoryStats::ESharedPayloads::Exclude);
	int64 Bytes = State.EventStructBytes + State.EventHeapBytes + State.MessageBytes + State.KeyframeBytes
		+ Events.GetAllocatedSize() + Samples.GetAllocatedSize()
		+ PathfindingQueries.GetAllocatedSize() + PathfindingArrivals.GetAllocatedSize()
		+ PathfindingQueriesByOwner.GetAllocatedSize() + PathfindingEventRows.GetAllocatedSize()
		+ PathfindingIdentities.GetAllocatedSize() + PathfindingFilters.GetAllocatedSize()
		+ PathfindingInvalidations.GetAllocatedSize() + PathfindingAsyncEvents.GetAllocatedSize()
		+ PathTileDrops.GetAllocatedSize() + PathfindingPayloadHistory.GetAllocatedSize()
		+ HistoryTimes.GetAllocatedSize() + HistoryCuts.GetAllocatedSize()
		+ HistoryNewestTimes.GetAllocatedSize() + HistoryOldestTimes.GetAllocatedSize();
	for (const TSharedPtr<FNavigationEventRow>& Row : Events)
	{
		Bytes += sizeof(FNavigationEventRow) + Row->Message.GetAllocatedSize()
			+ Row->Source.GetAllocatedSize() + Row->SourcePath.GetAllocatedSize();
	}
	for (const TPair<uint64, TSharedPtr<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>>& Query : PathfindingQueries)
	{
		Bytes += FNavigationStateMemoryStats::GetPathfindingRecordBytes(*Query.Value);
	}
	for (const TPair<uint64, TArray<uint64>>& Owner : PathfindingQueriesByOwner)
	{
		Bytes += Owner.Value.GetAllocatedSize();
	}
	for (const TPair<uint64, TArray<TWeakPtr<FNavigationEventRow>>>& Rows : PathfindingEventRows)
	{
		Bytes += Rows.Value.GetAllocatedSize();
	}
	for (const TPair<uint64, UE::Navigation::FPathfindingIdentity>& Identity : PathfindingIdentities)
	{
		Bytes += Identity.Value.Name.GetAllocatedSize() + Identity.Value.ClassPath.GetAllocatedSize()
			+ Identity.Value.DisplayName.GetAllocatedSize();
	}
	for (const TPair<uint32, TArray<TSharedPtr<const UE::Navigation::FPathfindingAsyncEvent, ESPMode::ThreadSafe>>>& Async : PathfindingAsyncEvents)
	{
		Bytes += Async.Value.GetAllocatedSize();
	}
	return Bytes;
}

int64 FNavigationEventReadModel::GetProviderAllocatedSize() const
{
	const TSharedPtr<const TraceServices::IAnalysisSession> Session = AnalysisSession.Pin();
	if (!Session)
	{
		return 0;
	}

	const FNavigationTilesProvider* Provider;
	{
		TraceServices::FAnalysisSessionReadScope SessionRead(*Session);
		Provider = Session->ReadProvider<FNavigationTilesProvider>("NavigationTilesProvider");
	}
	if (!Provider)
	{
		return 0;
	}

	TraceServices::FProviderReadScopeLock Read(*Provider);
	return Provider->GetAllocatedSize();
}

void FNavigationEventReadModel::UpdateHistoryRetention(double KeepMinutes, TOptional<double> UnfinishedTimestamp)
{
	if (bAppendingProviderEvents)
	{
		return;
	}
	bool bRegistryCutChanged = false;
	if (HistoryRegistryRevision != RegistryRevision)
	{
		bRegistryCutChanged = true;
		HistoryRegistryRevision = RegistryRevision;
		HistoryNewestTimes.Reset();
		HistoryOldestTimes.Reset();
		TArray<TPair<FHistoryDomain, double>> ResolvedNativeCuts;
		for (const TPair<FHistoryDomain, double>& Previous : HistoryCuts)
		{
			if (Previous.Key.Key == 0 && Previous.Key.Value != 0)
			{
				const FHistoryDomain Domain = GetHistoryDomain(Previous.Key.Value);
				if (Domain != Previous.Key)
				{
					ResolvedNativeCuts.Emplace(Domain, Previous.Value);
				}
			}
		}
		for (const TPair<FHistoryDomain, double>& Resolved : ResolvedNativeCuts)
		{
			double& Cut = HistoryCuts.FindOrAdd(Resolved.Key, -DBL_MAX);
			Cut = FMath::Max(Cut, Resolved.Value);
		}
		for (const TPair<uint64, UE::Navigation::FPathfindingIdentity>& Identity : PathfindingIdentities)
		{
			const double* const RawCut = HistoryCuts.Find(FHistoryDomain(MAX_uint64, Identity.Key));
			if (RawCut)
			{
				const double PreviousCut = *RawCut;
				double& Cut = HistoryCuts.FindOrAdd(GetHistoryDomain(0, 0, Identity.Key), -DBL_MAX);
				Cut = FMath::Max(Cut, PreviousCut);
			}
		}

		for (const FHistoryTime& Event : HistoryTimes)
		{
			const FHistoryDomain Domain = GetHistoryDomain(Event.NavDataId, Event.WorldId, Event.PathfindingNavDataId);
			double& Newest = HistoryNewestTimes.FindOrAdd(Domain, -DBL_MAX);
			Newest = FMath::Max(Newest, Event.Time);
			double& Oldest = HistoryOldestTimes.FindOrAdd(Domain, DBL_MAX);
			Oldest = FMath::Min(Oldest, Event.Time);
			const double* const NativeCut = Event.NavDataId ? HistoryCuts.Find(FHistoryDomain(0, Event.NavDataId)) : nullptr;
			const double* const RawCut = Event.PathfindingNavDataId ?
				HistoryCuts.Find(FHistoryDomain(MAX_uint64, Event.PathfindingNavDataId)) : nullptr;
			if (NativeCut || RawCut)
			{
				const double PreviousCut = FMath::Max(NativeCut ? *NativeCut : -DBL_MAX, RawCut ? *RawCut : -DBL_MAX);
				double& Cut = HistoryCuts.FindOrAdd(Domain, -DBL_MAX);
				bRegistryCutChanged |= PreviousCut > Cut;
				Cut = FMath::Max(Cut, PreviousCut);
			}
		}
	}
	TMap<FHistoryDomain, double> NewCuts;
	// While recording is live, the time cut waits until the history is a tenth longer than asked. Each trim then removes
	// a batch rather than a few events every frame, and every trim restarts the indexes derived from the history.
	const double KeepSeconds = FMath::Clamp(KeepMinutes, 1., 60.) * 60.;
	const double TrimSlack = IsAnalysisLive() ? KeepSeconds / 10. : 0.;
	for (const TPair<FHistoryDomain, double>& Domain : HistoryNewestTimes)
	{
		const double Cut = Domain.Value - KeepSeconds;
		const double* const Oldest = HistoryOldestTimes.Find(Domain.Key);
		if (Oldest && Cut - TrimSlack > *Oldest)
		{
			NewCuts.Add(Domain.Key, Cut);
		}
	}
	bool bMemory = false;
	if (HistoryTimes.Num() > HistorySafetyEventLimit)
	{
		if (bHistoryTimesNeedSort)
		{
			Algo::SortBy(HistoryTimes, &FHistoryTime::Time);
			bHistoryTimesNeedSort = false;
		}

		const int32 Planned = HistoryTimes.Num() - HistorySafetyEventLimit * 3 / 4;
		double MemoryCut = HistoryTimes[Planned].Time;
		if (HistoryTimes.Num() - Algo::LowerBoundBy(HistoryTimes, MemoryCut, &FHistoryTime::Time) > HistorySafetyEventLimit)
		{
			const int32 GroupEnd = Algo::UpperBoundBy(HistoryTimes, MemoryCut, &FHistoryTime::Time);
			MemoryCut = HistoryTimes.IsValidIndex(GroupEnd) ? HistoryTimes[GroupEnd].Time :
				MemoryCut == 0. ? DBL_MIN : std::nextafter(MemoryCut, DBL_MAX);
		}
		if (UnfinishedTimestamp.IsSet())
		{
			MemoryCut = FMath::Min(MemoryCut, UnfinishedTimestamp.GetValue());
		}

		for (const FHistoryTime& Event : HistoryTimes)
		{
			if (Event.Time >= MemoryCut)
			{
				break;
			}
			double& Cut = NewCuts.FindOrAdd(GetHistoryDomain(Event.NavDataId, Event.WorldId, Event.PathfindingNavDataId), -DBL_MAX);
			bMemory |= MemoryCut > Cut;
			Cut = FMath::Max(Cut, MemoryCut);
		}
	}
	bool bCutChanged = bRegistryCutChanged;
	for (const TPair<FHistoryDomain, double>& NewCut : NewCuts)
	{
		double& Cut = HistoryCuts.FindOrAdd(NewCut.Key, -DBL_MAX);
		bCutChanged |= NewCut.Value > Cut;
		Cut = FMath::Max(Cut, NewCut.Value);
	}
	if (!bCutChanged)
	{
		return;
	}
	UE::Navigation::Rewind::Perf::FScope TrimScope(UE::Navigation::Rewind::Perf::ESlot::HistoryTrim);
	++PathfindingRevision;
	++PathfindingStructureRevision;
	++DirtyRelationshipRevision;
	for (auto Owner = PathfindingQueriesByOwner.CreateIterator(); Owner; ++Owner)
	{
		Owner.Value().RemoveAll([this](uint64 Id)
		{
			const UE::Navigation::FPathfindingRecord& Query = *PathfindingQueries.FindChecked(Id);
			if (Query.RecordingTime < GetPathfindingPayloadHistoryCut(&Query))
			{
				PathfindingPayloadHistory.Remove(&Query);
				PathfindingQueries.Remove(Id);
				return true;
			}
			return false;
		});
		if (Owner.Value().IsEmpty())
		{
			Owner.RemoveCurrent();
		}
	}
	if (!PathfindingQueries.Contains(SelectedPathfindingQueryId))
	{
		SelectedPathfindingQueryId = 0;
	}
	PathfindingInvalidations.RemoveAll([this](const auto& Event)
	{
		if (Event->RecordingTime < GetPathfindingPayloadHistoryCut(Event.Get()))
		{
			PathfindingPayloadHistory.Remove(Event.Get());
			return true;
		}
		return false;
	});
	// A drop only explains pathfinds recorded up to its last request, so it goes with them.
	PathTileDrops.RemoveAll([this](const TSharedPtr<const FNavigationPathTileDrop>& Drop)
	{
		return Drop->LastRequestTime < GetHistoryCut(Drop->NavDataId);
	});
	for (auto Async = PathfindingAsyncEvents.CreateIterator(); Async; ++Async)
	{
		Async.Value().RemoveAll([this](const auto& Event)
		{
			if (Event->RecordingTime < GetPathfindingPayloadHistoryCut(Event.Get()))
			{
				PathfindingPayloadHistory.Remove(Event.Get());
				return true;
			}
			return false;
		});
		if (Async.Value().IsEmpty())
		{
			Async.RemoveCurrent();
		}
	}
	bHistoryCutByMemory = bMemory;
	HistoryTimes.RemoveAll([this](const FHistoryTime& Event)
	{
		return Event.Time < GetHistoryCut(Event.NavDataId, Event.WorldId, Event.PathfindingNavDataId);
	});
	HistoryOldestTimes.Reset();
	for (const FHistoryTime& Event : HistoryTimes)
	{
		double& Oldest = HistoryOldestTimes.FindOrAdd(GetHistoryDomain(Event.NavDataId, Event.WorldId, Event.PathfindingNavDataId), DBL_MAX);
		Oldest = FMath::Min(Oldest, Event.Time);
	}
	Events.RemoveAll([this](const TSharedPtr<FNavigationEventRow>& Row)
	{
		return Row->RecordingTime < GetHistoryCut(Row->ObjectId.GetMainId(), Row->WorldId, Row->PathfindingNavDataId);
	});
	for (auto Rows = PathfindingEventRows.CreateIterator(); Rows; ++Rows)
	{
		Rows.Value().RemoveAll([](const TWeakPtr<FNavigationEventRow>& Row)
		{
			return !Row.IsValid();
		});
		if (Rows.Value().IsEmpty())
		{
			Rows.RemoveCurrent();
		}
	}
	TMap<uint64, FNavigationMetricSample> DroppedBaselines;
	Samples.RemoveAll([this, &DroppedBaselines](const FNavigationMetricSample& Sample)
	{
		if (Sample.RecordingTime >= GetHistoryCut(Sample.ObjectId.GetMainId()))
		{
			return false;
		}
		if (Sample.Metric == ENavigationHistogramMetric::DroppedRecords)
		{
			FNavigationMetricSample* const Previous = DroppedBaselines.Find(Sample.ObjectId.GetMainId());
			if (!Previous || Previous->RecordingTime <= Sample.RecordingTime)
			{
				DroppedBaselines.Add(Sample.ObjectId.GetMainId(), Sample);
			}
		}
		return true;
	});
	for (const TPair<uint64, FNavigationMetricSample>& Baseline : DroppedBaselines)
	{
		Samples.Insert(Baseline.Value,
			Algo::UpperBoundBy(Samples, Baseline.Value.RecordingTime, &FNavigationMetricSample::RecordingTime));
	}
	UE::Navigation::Rewind::Perf::FScope FoldScope(UE::Navigation::Rewind::Perf::ESlot::StateFold);
	TMap<uint64, double> StateCuts;
	for (const FNavigationRecordedMesh& Mesh : Meshes)
	{
		StateCuts.Add(Mesh.ObjectId.GetMainId(), GetHistoryCut(Mesh.ObjectId.GetMainId()));
	}
	for (const FNavigationStateEvent& Event : StateModel.GetEvents())
	{
		StateCuts.Add(Event.NavDataId, GetHistoryCut(Event.NavDataId));
	}
	StateModel.FoldBefore(StateCuts);
	++Revision;
}

FString FNavigationEventReadModel::GetHistoryCutReason() const
{
	return bHistoryCutByMemory ? TEXT("memory limit") : TEXT("time setting");
}

void FNavigationEventReadModel::SelectMesh(const RewindDebugger::FObjectId& ObjectId)
{
	SelectedObjectId = ObjectId;
	PreferMesh(ObjectId);
}

FNavigationMeshActivity FNavigationEventReadModel::GetMeshActivity(uint64 NavDataId) const
{
	const FNavigationMeshActivity* const Found = MeshActivityByNavData.Find(NavDataId);
	FNavigationMeshActivity Activity = Found ? *Found : FNavigationMeshActivity();
	// The map holds one entry per navmesh identity, so this loop is as short as the navmesh list.
	if (NavDataId != 0)
	{
		for (const TPair<uint64, int32>& Identified : PathfindsByIdentity)
		{
			if (ResolvePathfindNavmesh(Identified.Key) == NavDataId)
			{
				Activity.Pathfinds += Identified.Value;
			}
		}
	}

	return Activity;
}

uint64 FNavigationEventReadModel::ResolvePathfindNavmesh(uint64 IdentityId) const
{
	const UE::Navigation::FPathfindingIdentity* const Identity = PathfindingIdentities.Find(IdentityId);
	return Identity ? Identity->ObjectId : 0;
}

int32 FNavigationEventReadModel::GetLastActiveTiles(uint64 NavDataId) const
{
	const int32* const Found = LastActiveTilesByNavData.Find(NavDataId);
	return Found ? *Found : INDEX_NONE;
}

bool FNavigationEventReadModel::HasUsedMesh() const
{
	const TTuple<uint64, uint64, int32> Key = MakeTuple(MeshActivityRevision, PathfindingMetadataRevision, Meshes.Num());
	if (Key != UsedMeshCacheKey)
	{
		UsedMeshCacheKey = Key;
		bUsedMeshCache = Meshes.ContainsByPredicate([this](const FNavigationRecordedMesh& Mesh)
		{
			return GetMeshActivity(Mesh.ObjectId.GetMainId()).IsUsed();
		});
	}

	return bUsedMeshCache;
}

void FNavigationEventReadModel::SelectMeshFromPick(const RewindDebugger::FObjectId& ObjectId)
{
	SelectMesh(ObjectId);
	SelectedSource.Reset();
	++Revision;
}

void FNavigationEventReadModel::PreferMesh(const RewindDebugger::FObjectId& ObjectId)
{
	PreferredObjectId = ObjectId;
	PreferredSession = AnalysisSession;
}

void FNavigationEventReadModel::RefreshWorldCandidates()
{
	if (!bCandidatesDirty)
	{
		return;
	}

	bCandidatesDirty = false;
	TArray<FNavigationWorldCandidate> Candidates;
	bool bUnresolved = false;
	for (const uint64 NavDataId : RecordedNavDataIds)
	{
		const FNavigationRecordedMesh* const Mesh = FindMesh(RewindDebugger::FObjectId(NavDataId));
		const FNavigationWorldCandidate* const World = Mesh ? WorldMetadata.Find(Mesh->WorldId) : nullptr;
		if (!Mesh || Mesh->WorldId == 0)
		{
			bUnresolved = true;
			continue;
		}

		FNavigationWorldCandidate Candidate;
		Candidate.WorldId = Mesh->WorldId;
		Candidates.AddUnique(World ? *World : Candidate);
	}

	Algo::SortBy(Candidates, &FNavigationWorldCandidate::WorldId);
	if (WorldCandidates != Candidates || bUnresolvedWorlds != bUnresolved)
	{
		WorldCandidates = MoveTemp(Candidates);
		bUnresolvedWorlds = bUnresolved;
		++WorldCandidateRevision;
	}
}

bool FNavigationEventReadModel::CommitWorldSelection(
	uint64 ExpectedGeneration, const FNavigationNativeWorldObservation& Native)
{
	if (ExpectedGeneration != SessionGeneration)
	{
		return false;
	}

	RefreshWorldCandidates();
	if (WorldSelection.Generation != SessionGeneration || WorldSelection.Native != Native
		|| SelectedCandidateRevision != WorldCandidateRevision)
	{
		const uint64 PreviousWorldId = WorldSelection.WorldId;
		WorldSelection = SelectNavigationWorld(ExpectedGeneration, SessionGeneration, Native, WorldCandidates, bUnresolvedWorlds);
		SelectedCandidateRevision = WorldCandidateRevision;
		SelectedWorldId = WorldSelection.WorldId;
		if (PreviousWorldId != WorldSelection.WorldId)
		{
			const FNavigationRecordedMesh* const Mesh = FindMesh(SelectedObjectId);
			if (!Mesh || Mesh->WorldId != WorldSelection.WorldId)
			{
				SelectedObjectId = RewindDebugger::FObjectId();
			}

			SelectedSource.Reset();
		}

		++WorldSelectionRevision;
		++Revision;
	}

	TArray<uint64> MeshIds;
	if (WorldSelection.WorldId != 0)
	{
		for (const FNavigationRecordedMesh& Mesh : Meshes)
		{
			if (Mesh.WorldId == WorldSelection.WorldId && RecordedNavDataIds.Contains(Mesh.ObjectId.GetMainId()))
			{
				MeshIds.Add(Mesh.ObjectId.GetMainId());
			}
		}
	}

	MeshIds.Sort();
	if (MeshIds != EligibleMeshIds)
	{
		EligibleMeshIds = MoveTemp(MeshIds);
		if (SelectedObjectId.GetMainId() != 0 && !EligibleMeshIds.Contains(SelectedObjectId.GetMainId()))
		{
			SelectedObjectId = RewindDebugger::FObjectId();
			SelectedSource.Reset();
		}

		++EligibleMeshesRevision;
		++Revision;
	}

	// Stopping a recording can briefly change the shown world, which clears the selection above.
	if (SelectedObjectId.GetMainId() == 0 && PreferredObjectId.GetMainId() != 0
		&& EligibleMeshIds.Contains(PreferredObjectId.GetMainId()))
	{
		SelectedObjectId = PreferredObjectId;
		++Revision;
	}

	return true;
}

bool FNavigationEventReadModel::IsMeshEligible(uint64 NavDataId) const
{
	return WorldSelection.Generation == SessionGeneration && EligibleMeshIds.Contains(NavDataId);
}

const TArray<uint64>& FNavigationEventReadModel::GetEligibleMeshIds() const
{
	return EligibleMeshIds;
}

const TMap<uint64, FNavigationWorldCandidate>& FNavigationEventReadModel::GetWorldMetadata() const
{
	return WorldMetadata;
}

const TArray<FNavigationWorldCandidate>& FNavigationEventReadModel::GetWorldCandidates() const
{
	return WorldCandidates;
}

const FNavigationWorldSelectionResult& FNavigationEventReadModel::GetWorldSelection() const
{
	return WorldSelection;
}

uint64 FNavigationEventReadModel::GetSessionGeneration() const
{
	return SessionGeneration;
}

double FNavigationEventReadModel::GetDroppedRecordsAt(uint64 WorldId,
	const RewindDebugger::FObjectId& ObjectId, double RecordingTime) const
{
	TMap<uint64, const FNavigationMetricSample*> LatestPerMesh;
	for (const FNavigationMetricSample& Sample : Samples)
	{
		const FNavigationRecordedMesh* const Mesh = FindMesh(Sample.ObjectId);
		if (!Mesh || Sample.Metric != ENavigationHistogramMetric::DroppedRecords
			|| Sample.RecordingTime > RecordingTime || (WorldId != 0 && Mesh->WorldId != WorldId)
			|| (ObjectId.GetMainId() != 0 && Sample.ObjectId != ObjectId))
		{
			continue;
		}

		const FNavigationMetricSample*& Latest = LatestPerMesh.FindOrAdd(Sample.ObjectId.GetMainId());
		if (!Latest || Latest->RecordingTime <= Sample.RecordingTime)
		{
			Latest = &Sample;
		}
	}

	double Total = 0.;
	for (const TPair<uint64, const FNavigationMetricSample*>& Latest : LatestPerMesh)
	{
		Total += Latest.Value->Value;
	}

	return Total;
}

void FNavigationEventReadModel::GetPolygonStatsAt(double Time, uint64 NavDataId,
	uint64& OutSnapshots, double& OutKBPerSecond) const
{
	OutSnapshots = 0;
	OutKBPerSecond = 0.;
	bool bIncompleteBandwidth = false;
	for (const TPair<uint64, uint64>& Folded : StateModel.GetFoldedPolygonSnapshots())
	{
		if ((NavDataId == 0 || Folded.Key == NavDataId) && IsMeshEligible(Folded.Key)
			&& !StateModel.IsFoldedAt(Time, Folded.Key))
		{
			OutSnapshots += Folded.Value;
			bIncompleteBandwidth |= Folded.Value != 0 && StateModel.GetTrimmedBefore(Folded.Key) >= Time - 1.;
		}
	}
	for (const FNavigationStateEvent& Event : StateModel.GetEvents())
	{
		if (!Event.Polygons || Event.Time > Time || (NavDataId != 0 && Event.NavDataId != NavDataId))
		{
			continue;
		}
		if (!IsMeshEligible(Event.NavDataId))
		{
			continue;
		}
		++OutSnapshots;
		if (Event.Time >= Time - 1.)
		{
			OutKBPerSecond += Event.Polygons->PayloadBytes / 1024.;
		}
	}
	if (bIncompleteBandwidth)
	{
		OutKBPerSecond = -1.;
	}
}

void FNavigationEventReadModel::FilterEvents(uint64 WorldId,
	const RewindDebugger::FObjectId& ObjectId, FName Category, const FString& Text,
	TArray<TSharedPtr<FNavigationEventRow>>& OutRows, double Begin, double End) const
{
	OutRows.Reset();
	const auto GetTime = [](const TSharedPtr<FNavigationEventRow>& Row)
	{
		return Row->RecordingTime;
	};
	const int32 First = Algo::LowerBoundBy(Events, Begin, GetTime);
	const int32 Last = Algo::UpperBoundBy(Events, End, GetTime);
	for (int32 Index = First; Index < Last; ++Index)
	{
		const TSharedPtr<FNavigationEventRow>& Row = Events[Index];
		const FNavigationRecordedMesh* const Mesh = FindMesh(Row->ObjectId);
		if (!Mesh || (WorldId != 0 && Mesh->WorldId != WorldId)
			|| (ObjectId.GetMainId() != 0 && Row->ObjectId != ObjectId)
			|| (!Category.IsNone() && FNavigationStateModel::GetKindName(Row->Kind) != Category)
			|| (!Text.IsEmpty() && !Row->Message.Contains(Text)))
		{
			continue;
		}

		OutRows.Add(Row);
	}
}

