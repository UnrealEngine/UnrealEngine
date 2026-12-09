// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationEventReadModel.h"

#include "Algo/Find.h"
#include "Algo/BinarySearch.h"
#include "Algo/Sort.h"
#include "Algo/StableSort.h"
#include "Common/ProviderLock.h"
#include "HAL/LowLevelMemTracker.h"
#include "IGameplayProvider.h"
#include "Math/UnrealMathUtility.h"
#include "NavigationData.h"
#include "NavigationPerfStats.h"
#include "NavigationTilesTrace.h"
#include "RewindDebuggerTrack.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "UObject/Class.h"

#include <cfloat>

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
	LLM_SCOPE_BYNAME(TEXT("Insights/FNavigationTilesAnalyzer"));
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
		const bool bLazyFromProvider = !bEventRowsMaterialized && PendingEventRows.IsEmpty();
		Tiles->ReadEvents(ProviderCursor, [this, Tiles, bLazyFromProvider](const FNavigationStateEventRef& Event)
		{
			uint64 NavDataId = Event->NavDataId;
			if (const UE::Navigation::FPathfindingRecord* const Query = Event->GetPathfindingPtr())
			{
				NavDataId = Tiles->ResolvePathfindingObjectId(Query->NavDataId);
			}
			else if (const UE::Navigation::FPathfindingAsyncEvent* const Async = Event->GetPathfindingAsyncPtr())
			{
				NavDataId = Tiles->ResolvePathfindingObjectId(Async->NavDataId);
			}
			else if (const UE::Navigation::FPathfindingInvalidation* const Invalidation = Event->GetPathInvalidationPtr())
			{
				NavDataId = Tiles->ResolvePathfindingObjectId(Invalidation->NavDataId);
			}

			AppendNavigationEvent(Event, NavDataId);
			if (Event->GetPolygonsPtr() && !bLazyFromProvider)
			{
				EnqueueEventRow(Event, Event->NavDataId, ENavigationRecordKind::Polygons);
			}
		});
		if (bLazyFromProvider)
		{
			PendingProviderEventEnd = ProviderCursor;
		}
		PolygonTilesReceived = Tiles->GetTilesReceived();
		PolygonBytesReceived = Tiles->GetBytesReceived();
		PolygonKBPerSecond = Tiles->GetKBPerSecond();
		if (ProviderCursor != PreviousCursor)
		{
			++Revision;
		}
	}

	bHasGameplayProvider = Gameplay != nullptr;
	if (!Gameplay)
	{
		RefreshWorldCandidates();
		return true;
	}

	{
		TraceServices::FProviderReadScopeLock GameplayRead(*Gameplay);
		const bool bHasUnresolvedMeshes = ResolvedMeshNavDataIds.Num() < RecordedNavDataIds.Num();
		const bool bNeedWorldMetadataRefresh = WorldMetadata.IsEmpty() || bHasUnresolvedMeshes || bUnresolvedWorlds
			|| LastGameplayWorldRefreshCount == 0;
		if (bNeedWorldMetadataRefresh)
		{
			++LastGameplayWorldRefreshCount;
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
		}

		if (bHasUnresolvedMeshes)
		{
			static const FString NavClassPath = ANavigationData::StaticClass()->GetPathName();
			const FClassInfo* const NavClass = Gameplay->FindClassInfo(*NavClassPath);
			if (NavClass)
			{
				for (const uint64 RecordedId : RecordedNavDataIds)
				{
					if (ResolvedMeshNavDataIds.Contains(RecordedId))
					{
						continue;
					}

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
					if (Mesh.WorldId != 0 && !Mesh.Name.IsEmpty())
					{
						ResolvedMeshNavDataIds.Add(RecordedId);
					}
				}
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
	ResolvedMeshNavDataIds.Reset();
	LastGameplayWorldRefreshCount = 0;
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
	PendingEventRows.Reset();
	PendingProviderEventEnd = 0;
	bEventRowsMaterialized = false;
	PathfindingQueries.Reset();
	PathfindingArrivals.Reset();
	PathfindingQueriesByOwner.Reset();
	PathfindingIdentities.Reset();
	PathfindingFilters.Reset();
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
	EarliestEventTime = DBL_MAX;
	Samples.Reset();
	PolygonSnapshotsByMesh.Reset();
	DroppedSamplesByMesh.Reset();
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
	if (Track)
	{
		return HasMesh(Track->GetAssociatedObjectId());
	}

	return SelectedObjectId.IsSet() && HasMesh(SelectedObjectId);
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
	const int32 ActiveTiles = Event.RarePayload ? Event.RarePayload->ActiveTiles : 0;
	if (Event.Kind == ENavigationRecordKind::Info && Event.NavDataId != 0)
	{
		LastActiveTilesByNavData.Add(Event.NavDataId, ActiveTiles);
	}

	if (Event.Kind == ENavigationRecordKind::Info && ActiveTiles > 0 && Event.NavDataId != 0)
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
	const bool bHasPolygons = Event.GetPolygonsPtr() != nullptr;
	if (bBuiltTile || bHasPolygons)
	{
		FNavigationMeshActivity& Activity = MeshActivityByNavData.FindOrAdd(Event.NavDataId);
		if (!Activity.bHasTiles)
		{
			Activity.bHasTiles = true;
			++MeshActivityRevision;
		}
	}

	// Polygon snapshots and polygon-channel removals are not rebuilds; only the tile state rows are.
	if (Event.TileState == ENavigationTileState::Rebuilt && !bHasPolygons && !Event.bPolygonChannel)
	{
		++MeshActivityByNavData.FindOrAdd(Event.NavDataId).TilesRebuilt;
		++MeshActivityRevision;
	}
}

void FNavigationEventReadModel::AppendNavigationEvent(const FNavigationStateEvent& Event)
{
	AppendNavigationEvent(FNavigationStateEventRef(MakeShared<const FNavigationStateEvent, ESPMode::ThreadSafe>(
		FNavigationStateModel::DecodeRecordedEvent(Event))), Event.NavDataId);
}

void FNavigationEventReadModel::AppendNavigationEvent(const FNavigationStateEventRef& Event)
{
	AppendNavigationEvent(Event, Event->NavDataId);
}

void FNavigationEventReadModel::AppendNavigationEvent(const FNavigationStateEventRef& EventRef, uint64 NavDataId)
{
	const FNavigationStateEvent& Event = *EventRef;
	if (!FMath::IsFinite(Event.Time))
	{
		return;
	}
	LLM_SCOPE_BYNAME(TEXT("Insights/FNavigationTilesAnalyzer"));
	const TSharedPtr<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe> Pathfinding = Event.GetPathfinding();
	if (Pathfinding && !PathfindingQueries.Contains(Pathfinding->Id))
	{
		const UE::Navigation::FPathfindingRecord& Query = *Pathfinding;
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
	EarliestEventTime = FMath::Min(EarliestEventTime, Event.Time);
	const RewindDebugger::FObjectId ObjectId(NavDataId);
	const TSharedPtr<const UE::Navigation::FPathfindingInvalidation, ESPMode::ThreadSafe> PathInvalidation = Event.GetPathInvalidation();
	const TSharedPtr<const UE::Navigation::FPathfindingAsyncEvent, ESPMode::ThreadSafe> PathfindingAsync = Event.GetPathfindingAsync();
	if (Pathfinding || PathInvalidation || PathfindingAsync)
	{
		++PathfindingRevision;
		if (Pathfinding)
		{
			const UE::Navigation::FPathfindingRecord& Query = *Pathfinding;
			const bool bKnownQuery = PathfindingQueries.Contains(Query.Id);
			if (const auto* const Previous = PathfindingQueries.Find(Query.Id); Previous && Previous->Get() != Pathfinding.Get())
			{
				// A replaced record is a change to a known query, which indexes keep pointers to.
				++PathfindingStructureRevision;
			}
			PathfindingQueries.Add(Query.Id, Pathfinding);
			if (!bKnownQuery)
			{
				if (PathfindingArrivalsRevision != PathfindingStructureRevision)
				{
					PathfindingArrivals.Reset();
					PathfindingArrivalsRevision = PathfindingStructureRevision;
				}

				PathfindingArrivals.Add(Pathfinding);
				TArray<uint64>& OwnerQueries = PathfindingQueriesByOwner.FindOrAdd(Query.OwnerId);
				const auto CompareQueryId = [this](uint64 Left, uint64 Right)
				{
					const UE::Navigation::FPathfindingRecord& LeftQuery = *PathfindingQueries.FindChecked(Left);
					const UE::Navigation::FPathfindingRecord& RightQuery = *PathfindingQueries.FindChecked(Right);
					return LeftQuery.RecordingTime != RightQuery.RecordingTime
						? LeftQuery.RecordingTime < RightQuery.RecordingTime : Left < Right;
				};
				if (OwnerQueries.IsEmpty() || !CompareQueryId(Query.Id, OwnerQueries.Last()))
				{
					OwnerQueries.Add(Query.Id);
				}
				else
				{
					OwnerQueries.Insert(Query.Id, Algo::UpperBound(OwnerQueries, Query.Id, CompareQueryId));
				}
			}
		}
		else if (PathInvalidation)
		{
			const UE::Navigation::FPathfindingInvalidation& Invalidation = *PathInvalidation;
			if (PathfindingInvalidations.IsEmpty()
				|| PathfindingInvalidations.Last()->RecordingTime <= Invalidation.RecordingTime)
			{
				PathfindingInvalidations.Add(PathInvalidation);
			}
			else
			{
				PathfindingInvalidations.Insert(PathInvalidation,
					Algo::UpperBoundBy(PathfindingInvalidations, Invalidation.RecordingTime, [](const auto& Value)
					{
						return Value->RecordingTime;
					}));
			}
		}
		else
		{
			const UE::Navigation::FPathfindingAsyncEvent& Async = *PathfindingAsync;
			auto& Stages = PathfindingAsyncEvents.FindOrAdd(Async.AsyncId);
			if (Stages.IsEmpty() || Stages.Last()->RecordingTime <= Async.RecordingTime)
			{
				Stages.Add(PathfindingAsync);
			}
			else
			{
				Stages.Insert(PathfindingAsync, Algo::UpperBoundBy(Stages, Async.RecordingTime, [](const auto& Value)
				{
					return Value->RecordingTime;
				}));
			}
		}

		if (NavDataId)
		{
			AddRecordedData(NavDataId);
		}

		EnqueueEventRow(EventRef, NavDataId, Event.Kind);
		++Revision;
		return;
	}

	if (const TSharedPtr<const FNavigationPathTileDrop> PathTileDrop = Event.GetPathTileDrop())
	{
		AddRecordedData(NavDataId);
		PathTileDrops.Add(PathTileDrop);
		++PathfindingRevision;
		++Revision;
		return;
	}

	const TConstArrayView<double> Metrics = Event.GetMetrics();
	if (!Metrics.IsEmpty())
	{
		AddRecordedData(Event.NavDataId);
		for (int32 MetricIndex = 0; MetricIndex < Metrics.Num(); ++MetricIndex)
		{
			if (!FMath::IsFinite(Metrics[MetricIndex]))
			{
				continue;
			}

			FNavigationMetricSample Sample;
			Sample.ObjectId = ObjectId;
			Sample.Metric = static_cast<ENavigationHistogramMetric>(MetricIndex);
			Sample.RecordingTime = Event.Time;
			Sample.Value = Metrics[MetricIndex];
			if (Samples.IsEmpty() || Samples.Last().RecordingTime <= Sample.RecordingTime)
			{
				Samples.Add(Sample);
			}
			else
			{
				Samples.Insert(Sample, Algo::UpperBoundBy(Samples, Sample.RecordingTime, &FNavigationMetricSample::RecordingTime));
			}

			if (Sample.Metric == ENavigationHistogramMetric::DroppedRecords)
			{
				TArray<FDroppedRecordSample>& MeshDropped = DroppedSamplesByMesh.FindOrAdd(Sample.ObjectId.GetMainId());
				const FDroppedRecordSample Entry{Sample.RecordingTime, Sample.Value};
				if (MeshDropped.IsEmpty() || MeshDropped.Last().RecordingTime <= Entry.RecordingTime)
				{
					MeshDropped.Add(Entry);
				}
				else
				{
					MeshDropped.Insert(Entry, Algo::UpperBoundBy(MeshDropped, Entry.RecordingTime, &FDroppedRecordSample::RecordingTime));
				}
			}
		}

		++Revision;
		return;
	}

	if (!Event.bRow)
	{
		if (Event.Kind == ENavigationRecordKind::Dirty)
		{
			++DirtyRelationshipRevision;
		}

		if (Event.Kind != ENavigationRecordKind::Unknown)
		{
			AddRecordedData(NavDataId);
		}

		if (const FNavigationTilePolygons* const TilePolygons = Event.GetPolygonsPtr())
		{
			TArray<FPolygonSnapshotIndexEntry>& MeshSnapshots = PolygonSnapshotsByMesh.FindOrAdd(Event.NavDataId);
			const FPolygonSnapshotIndexEntry Entry{Event.Time, TilePolygons->PayloadBytes};
			if (MeshSnapshots.IsEmpty() || MeshSnapshots.Last().Time <= Entry.Time)
			{
				MeshSnapshots.Add(Entry);
			}
			else
			{
				MeshSnapshots.Insert(Entry,
					Algo::UpperBoundBy(MeshSnapshots, Entry.Time, &FPolygonSnapshotIndexEntry::Time));
			}
		}

		CountRebuiltTile(Event);
		StateModel.Append(EventRef);
		return;
	}

	ENavigationRecordKind RowKind = Event.Kind;
	if (Event.Kind != ENavigationRecordKind::Unknown)
	{
		AddRecordedData(NavDataId);
		CountRebuiltTile(Event);
		StateModel.Append(EventRef);
	}
	else
	{
		// The row did not decode. It keeps the kind its text names, and counts as dropped when that kind is known.
		RowKind = FNavigationStateModel::GetKind(Event.Message);
		DroppedRows += RowKind != ENavigationRecordKind::Unknown;
	}

	++Revision;
	if (RowKind == ENavigationRecordKind::Dirty || RowKind == ENavigationRecordKind::DirtyMarks)
	{
		++DirtyRelationshipRevision;
	}
	EnqueueEventRow(EventRef, NavDataId, RowKind);
}

FString FNavigationEventRow::GetMessage() const
{
	if (!Event)
	{
		return Message;
	}
	if (Event->bRow)
	{
		return Event->FormatRowText();
	}
	if (const UE::Navigation::FPathfindingRecord* const Query = Event->GetPathfindingPtr())
	{
		return FString::Printf(
			TEXT("Pathfind: id=%llu owner=%llu path=%llu revision=%u result=%u partial=%d points=%d duration_ms=%.6f"),
			Query->Id, Query->OwnerId, Query->PathId, Query->Revision, Query->Result, Query->bPartial,
			Query->GetPointCount(), Query->DurationSeconds * 1000.);
	}
	if (const UE::Navigation::FPathfindingInvalidation* const Invalidation = Event->GetPathInvalidationPtr())
	{
		return FString::Printf(TEXT("PathInvalidated: path=%llu revision=%u tiles=%d"),
			Invalidation->PathId, Invalidation->Revision, Invalidation->Tiles.Num());
	}
	if (const UE::Navigation::FPathfindingAsyncEvent* const Async = Event->GetPathfindingAsyncPtr())
	{
		return FString::Printf(TEXT("PathAsync: id=%u stage=%u cycle=%llu"),
			Async->AsyncId, static_cast<uint8>(Async->Stage), Async->Cycle);
	}
	if (const FNavigationTilePolygons* const Polygons = Event->GetPolygonsPtr())
	{
		return FString::Printf(TEXT("Polygons: tile (%d,%d) layer %d, %d polygons, %d links"),
			Event->Tile.X, Event->Tile.Y, Event->Tile.Layer, Polygons->Areas.Num(), Polygons->Links.Num());
	}
	return Message;
}

const FNavigationStateEvent* FNavigationEventRow::GetDecodedRow() const
{
	return Event && Event->bRow && Event->Kind != ENavigationRecordKind::Unknown ? Event.Get() : nullptr;
}

const FString& FNavigationEventRow::GetSource() const
{
	static const FString Empty;
	const FNavigationStateEvent* const Decoded = GetDecodedRow();
	return Decoded ? Decoded->GetSource() : Empty;
}

const FString& FNavigationEventRow::GetSourcePath() const
{
	static const FString Empty;
	const FNavigationStateEvent* const Decoded = GetDecodedRow();
	return Decoded ? Decoded->GetSourcePath() : Empty;
}

bool FNavigationEventRow::IsSpawnedAtRuntime() const
{
	const FNavigationStateEvent* const Decoded = GetDecodedRow();
	return Decoded && Decoded->bSpawnedAtRuntime;
}

FNavigationTileKey FNavigationEventRow::GetTile() const
{
	return Event ? Event->Tile : FNavigationTileKey();
}

const FBox& FNavigationEventRow::GetBounds() const
{
	static const FBox InvalidBounds(ForceInit);
	return Event ? Event->GetBounds() : InvalidBounds;
}

void FNavigationEventReadModel::BuildAndAddEventRow(const FNavigationStateEventRef& EventRef, uint64 NavDataId, ENavigationRecordKind Kind) const
{
	const FNavigationStateEvent& Event = *EventRef;
	TSharedRef<FNavigationEventRow> Row = MakeShared<FNavigationEventRow>();
	Row->SessionGeneration = SessionGeneration;
	uint64 ResolvedNavDataId = NavDataId;
	if (const UE::Navigation::FPathfindingRecord* const Query = Event.GetPathfindingPtr())
	{
		Row->PathfindingNavDataId = Query->NavDataId;
		Row->WorldId = Query->WorldId;
		if (const UE::Navigation::FPathfindingIdentity* const Identity = PathfindingIdentities.Find(Query->NavDataId))
		{
			ResolvedNavDataId = Identity->ObjectId;
		}
	}
	else if (const UE::Navigation::FPathfindingInvalidation* const Invalidation = Event.GetPathInvalidationPtr())
	{
		Row->PathfindingNavDataId = Invalidation->NavDataId;
		if (const UE::Navigation::FPathfindingIdentity* const Identity = PathfindingIdentities.Find(Invalidation->NavDataId))
		{
			ResolvedNavDataId = Identity->ObjectId;
		}
	}
	else if (const UE::Navigation::FPathfindingAsyncEvent* const Async = Event.GetPathfindingAsyncPtr())
	{
		Row->PathfindingNavDataId = Async->NavDataId;
		if (const UE::Navigation::FPathfindingIdentity* const Identity = PathfindingIdentities.Find(Async->NavDataId))
		{
			ResolvedNavDataId = Identity->ObjectId;
		}
	}
	else if (Event.bRow)
	{
		Row->ProviderEventIndex = Event.ProviderEventIndex;
	}
	Row->ObjectId = RewindDebugger::FObjectId(ResolvedNavDataId);
	Row->RecordingTime = Event.Time;
	Row->Kind = Kind;
	Row->Event = EventRef;
	AddEventRow(MoveTemp(Row));
}

void FNavigationEventReadModel::EnqueueEventRow(const FNavigationStateEventRef& EventRef, uint64 NavDataId, ENavigationRecordKind Kind)
{
	if (!bEventRowsMaterialized)
	{
		// When bound to a live/recorded provider session with no direct non-provider appends, Refresh() tracks
		// PendingProviderEventEnd so headless recording pays 0 bytes and 0 work per event until GetEvents() is called.
		if (bSessionBound && PendingEventRows.IsEmpty() && EventRef->ProviderEventIndex != MAX_uint64)
		{
			return;
		}
		PendingEventRows.Add({EventRef, NavDataId, Kind});
		return;
	}

	BuildAndAddEventRow(EventRef, NavDataId, Kind);
}

void FNavigationEventReadModel::MaterializeEventRows() const
{
	if (bEventRowsMaterialized && PendingEventRows.IsEmpty() && PendingProviderEventEnd == 0)
	{
		return;
	}

	bEventRowsMaterialized = true;
	LLM_SCOPE_BYNAME(TEXT("Insights/FNavigationTilesAnalyzer"));

	if (PendingProviderEventEnd > 0)
	{
		const uint64 TargetEnd = PendingProviderEventEnd;
		PendingProviderEventEnd = 0;
		if (const TSharedPtr<const TraceServices::IAnalysisSession> Session = AnalysisSession.Pin())
		{
			const FNavigationTilesProvider* Tiles = nullptr;
			{
				TraceServices::FAnalysisSessionReadScope SessionRead(*Session);
				Tiles = Session->ReadProvider<FNavigationTilesProvider>("NavigationTilesProvider");
			}
			if (Tiles)
			{
				TraceServices::FProviderReadScopeLock TilesRead(*Tiles);
				Events.Reserve(Events.Num() + static_cast<int32>(FMath::Min<uint64>(TargetEnd, MAX_int32)));
				uint64 ReplayCursor = 0;
				Tiles->ReadEvents(ReplayCursor, [this, Tiles, TargetEnd](const FNavigationStateEventRef& EventRef)
				{
					if (EventRef->ProviderEventIndex >= TargetEnd)
					{
						return;
					}
					const FNavigationStateEvent& Event = *EventRef;
					if (!FMath::IsFinite(Event.Time))
					{
						return;
					}
					if (const UE::Navigation::FPathfindingRecord* const Query = Event.GetPathfindingPtr())
					{
						BuildAndAddEventRow(EventRef, Tiles->ResolvePathfindingObjectId(Query->NavDataId), Event.Kind);
						return;
					}
					if (const UE::Navigation::FPathfindingInvalidation* const Invalidation = Event.GetPathInvalidationPtr())
					{
						BuildAndAddEventRow(EventRef, Tiles->ResolvePathfindingObjectId(Invalidation->NavDataId), Event.Kind);
						return;
					}
					if (const UE::Navigation::FPathfindingAsyncEvent* const Async = Event.GetPathfindingAsyncPtr())
					{
						BuildAndAddEventRow(EventRef, Tiles->ResolvePathfindingObjectId(Async->NavDataId), Event.Kind);
						return;
					}
					if (Event.GetPathTileDropPtr() || !Event.GetMetrics().IsEmpty())
					{
						return;
					}
					if (Event.GetPolygonsPtr())
					{
						BuildAndAddEventRow(EventRef, Event.NavDataId, ENavigationRecordKind::Polygons);
						return;
					}
					if (!Event.bRow)
					{
						return;
					}
					const ENavigationRecordKind RowKind = Event.Kind != ENavigationRecordKind::Unknown
						? Event.Kind
						: FNavigationStateModel::GetKind(Event.Message);
					BuildAndAddEventRow(EventRef, Event.NavDataId, RowKind);
				});
			}
		}
	}

	if (!PendingEventRows.IsEmpty())
	{
		Events.Reserve(Events.Num() + PendingEventRows.Num());
		for (const FPendingEventRow& Pending : PendingEventRows)
		{
			BuildAndAddEventRow(Pending.Event, Pending.NavDataId, Pending.Kind);
		}
		PendingEventRows.Empty();
	}
}

const TArray<TSharedPtr<FNavigationEventRow>>& FNavigationEventReadModel::GetEvents() const
{
	MaterializeEventRows();
	return Events;
}

void FNavigationEventReadModel::AddEventRow(TSharedRef<FNavigationEventRow> Row) const
{
	if (Row->PathfindingNavDataId)
	{
		PathfindingEventRows.FindOrAdd(Row->PathfindingNavDataId).Add(Row);
	}
	if (Events.IsEmpty() || Events.Last()->RecordingTime <= Row->RecordingTime)
	{
		Events.Add(MoveTemp(Row));
		return;
	}
	const int32 Index = Algo::UpperBoundBy(Events, Row->RecordingTime,
		[](const TSharedPtr<FNavigationEventRow>& Event)
		{
			return Event->RecordingTime;
		});
	Events.Insert(MoveTemp(Row), Index);
}

TOptional<double> FNavigationEventReadModel::GetEarliestEventTime() const
{
	return EarliestEventTime == DBL_MAX ? TOptional<double>() : TOptional<double>(EarliestEventTime);
}

int64 FNavigationEventReadModel::GetAllocatedSize() const
{
	// Events, their text and the pathfinding payloads belong to the provider; only the index rows and maps count here.
	const FNavigationStateMemoryStats State = StateModel.GetMemoryStats(FNavigationStateMemoryStats::ESharedPayloads::Exclude);
	int64 Bytes = State.EventStructBytes + State.EventHeapBytes + State.MessageBytes + State.KeyframeBytes
		+ Events.GetAllocatedSize() + PendingEventRows.GetAllocatedSize() + Samples.GetAllocatedSize()
		+ PathfindingQueries.GetAllocatedSize() + PathfindingArrivals.GetAllocatedSize()
		+ PathfindingQueriesByOwner.GetAllocatedSize() + PathfindingEventRows.GetAllocatedSize()
		+ PathfindingIdentities.GetAllocatedSize() + PathfindingFilters.GetAllocatedSize()
		+ PathfindingInvalidations.GetAllocatedSize() + PathfindingAsyncEvents.GetAllocatedSize()
		+ PathTileDrops.GetAllocatedSize()
		+ PolygonSnapshotsByMesh.GetAllocatedSize() + DroppedSamplesByMesh.GetAllocatedSize();
	for (const TPair<uint64, TArray<FPolygonSnapshotIndexEntry>>& Pair : PolygonSnapshotsByMesh)
	{
		Bytes += Pair.Value.GetAllocatedSize();
	}
	for (const TPair<uint64, TArray<FDroppedRecordSample>>& Pair : DroppedSamplesByMesh)
	{
		Bytes += Pair.Value.GetAllocatedSize();
	}
	for (const TSharedPtr<FNavigationEventRow>& Row : Events)
	{
		Bytes += sizeof(FNavigationEventRow) + Row->Message.GetAllocatedSize();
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

void FNavigationEventReadModel::ReadProviderEventStats(uint64& OutEventCount, TOptional<double>& OutEarliestTime) const
{
	const TSharedPtr<const TraceServices::IAnalysisSession> Session = AnalysisSession.Pin();
	if (!Session)
	{
		return;
	}

	const FNavigationTilesProvider* Provider;
	{
		TraceServices::FAnalysisSessionReadScope SessionRead(*Session);
		Provider = Session->ReadProvider<FNavigationTilesProvider>("NavigationTilesProvider");
	}
	if (!Provider)
	{
		return;
	}

	TraceServices::FProviderReadScopeLock Read(*Provider);
	OutEventCount = Provider->GetEventCount();
	OutEarliestTime = Provider->GetEarliestEventTime();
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
	double Total = 0.;
	for (const TPair<uint64, TArray<FDroppedRecordSample>>& Pair : DroppedSamplesByMesh)
	{
		const RewindDebugger::FObjectId MeshObjectId(Pair.Key);
		const FNavigationRecordedMesh* const Mesh = FindMesh(MeshObjectId);
		if (!Mesh || (WorldId != 0 && Mesh->WorldId != WorldId)
			|| (ObjectId.GetMainId() != 0 && MeshObjectId != ObjectId))
		{
			continue;
		}

		const TArray<FDroppedRecordSample>& MeshSamples = Pair.Value;
		const int32 Upper = Algo::UpperBoundBy(MeshSamples, RecordingTime, &FDroppedRecordSample::RecordingTime);
		if (Upper > 0)
		{
			Total += MeshSamples[Upper - 1].Value;
		}
	}

	return Total;
}

void FNavigationEventReadModel::GetPolygonStatsAt(double Time, uint64 NavDataId,
	uint64& OutSnapshots, double& OutKBPerSecond) const
{
	OutSnapshots = 0;
	OutKBPerSecond = 0.;
	const double WindowStart = Time - 1.;
	const auto AccumulateMesh = [this, Time, WindowStart, &OutSnapshots, &OutKBPerSecond](
		uint64 MeshNavDataId, const TArray<FPolygonSnapshotIndexEntry>& MeshSnapshots)
	{
		if (!IsMeshEligible(MeshNavDataId))
		{
			return;
		}

		const int32 EndIndex = Algo::UpperBoundBy(MeshSnapshots, Time, &FPolygonSnapshotIndexEntry::Time);
		OutSnapshots += static_cast<uint64>(EndIndex);
		const int32 WindowIndex = Algo::LowerBoundBy(MeshSnapshots, WindowStart, &FPolygonSnapshotIndexEntry::Time);
		for (int32 Index = WindowIndex; Index < EndIndex; ++Index)
		{
			OutKBPerSecond += MeshSnapshots[Index].PayloadBytes / 1024.;
		}
	};

	if (NavDataId != 0)
	{
		if (const TArray<FPolygonSnapshotIndexEntry>* const MeshSnapshots = PolygonSnapshotsByMesh.Find(NavDataId))
		{
			AccumulateMesh(NavDataId, *MeshSnapshots);
		}
		return;
	}

	for (const TPair<uint64, TArray<FPolygonSnapshotIndexEntry>>& Pair : PolygonSnapshotsByMesh)
	{
		AccumulateMesh(Pair.Key, Pair.Value);
	}
}

void FNavigationEventReadModel::FilterEvents(uint64 WorldId,
	const RewindDebugger::FObjectId& ObjectId, FName Category, const FString& Text,
	TArray<TSharedPtr<FNavigationEventRow>>& OutRows, double Begin, double End) const
{
	OutRows.Reset();
	const TArray<TSharedPtr<FNavigationEventRow>>& Rows = GetEvents();
	const auto GetTime = [](const TSharedPtr<FNavigationEventRow>& Row)
	{
		return Row->RecordingTime;
	};
	const int32 First = Algo::LowerBoundBy(Rows, Begin, GetTime);
	const int32 Last = Algo::UpperBoundBy(Rows, End, GetTime);
	for (int32 Index = First; Index < Last; ++Index)
	{
		const TSharedPtr<FNavigationEventRow>& Row = Rows[Index];
		const FNavigationRecordedMesh* const Mesh = FindMesh(Row->ObjectId);
		if (!Mesh || (WorldId != 0 && Mesh->WorldId != WorldId)
			|| (ObjectId.GetMainId() != 0 && Row->ObjectId != ObjectId)
			|| (!Category.IsNone() && FNavigationStateModel::GetKindName(Row->Kind) != Category)
			|| (!Text.IsEmpty() && !Row->GetMessage().Contains(Text)))
		{
			continue;
		}

		OutRows.Add(Row);
	}
}

