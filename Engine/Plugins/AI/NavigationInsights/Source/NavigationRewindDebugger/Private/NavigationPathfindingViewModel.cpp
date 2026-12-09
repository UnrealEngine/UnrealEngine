// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationPathfindingViewModel.h"

#include "AI/Navigation/NavigationTypes.h"
#include "Algo/BinarySearch.h"
#include "Algo/Sort.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "IRewindDebugger.h"
#include "NavigationEventReadModel.h"
#include "NavigationHistoricalGeometry.h"
#include "NavigationObjectResolver.h"
#include "NavigationPathfindingDrawData.h"
#include "NavigationPathfindingPresentation.h"
#include "NavigationRewindSettings.h"

#define LOCTEXT_NAMESPACE "NavigationPathfindingViewModel"

namespace UE::Navigation::Rewind
{
	static float GLiveIndexRefreshSeconds = 1.f;
	static FAutoConsoleVariableRef CVarLiveIndexRefreshSeconds(
		TEXT("NavigationRewind.LiveIndexRefreshSeconds"),
		GLiveIndexRefreshSeconds,
		TEXT("Seconds between rebuilds of the pathfind lists and issue caches while recording is live and only new pathfinds arrived. 0 rebuilds on every change."),
		ECVF_Default);
}

bool FNavigationPathfindingViewModel::CanDeferLiveIndex(bool bOnlyLiveAppends, double Now, double LastBuildTime,
	double RefreshSeconds)
{
	return bOnlyLiveAppends && RefreshSeconds > 0. && Now - LastBuildTime < RefreshSeconds;
}

FNavigationPathfindingViewModel& FNavigationEventReadModel::GetPathfindingViewModel()
{
	if (!PathfindingViewModel)
	{
		PathfindingViewModel = MakeShared<FNavigationPathfindingViewModel>(*this);
	}

	PathfindingViewModel->Refresh();
	return *PathfindingViewModel;
}

FNavigationPathfindingViewModel::FNavigationPathfindingViewModel(FNavigationEventReadModel& InModel)
	: Model(InModel)
{
}

void FNavigationPathfindingViewModel::Refresh()
{
	if (Generation != Model.GetSessionGeneration())
	{
		Generation = Model.GetSessionGeneration();
		SelectedQuery = {};
		SelectedItem = {};
		FocusedOwner.Reset();
		FocusedOwners.Reset();
		HoveredItem = {};
		PreviewOwner = nullptr;
		FocusedPreviewOwner = nullptr;
		FocusedPreviewTarget = {};
		bQueryDetails = false;
		CachedRevision = MAX_uint64;
		CachedDirtyRevision = MAX_uint64;
		IndexedStructureRevision = MAX_uint64;
		++SelectionRevision;
	}

	if (Model.SelectedPathfindingQueryId && SelectedQuery.QueryId != Model.SelectedPathfindingQueryId)
	{
		SelectedQuery = MakeKey(Model.SelectedPathfindingQueryId);
		SelectedItem = {SelectedQuery};
		bQueryDetails = true;
		++SelectionRevision;
	}
	else if (!Model.SelectedPathfindingQueryId && SelectedQuery.QueryId && FindQuery(SelectedQuery))
	{
		SelectedQuery = {};
		SelectedItem = {};
		bQueryDetails = false;
		++SelectionRevision;
	}

	if (CachedDirtyRevision != Model.DirtyRelationshipRevision || CachedRevision != Model.PathfindingRevision)
	{
		// While recording is live, new pathfinds and dirty events arrive every frame; catch up at a fixed rate
		// unless structural metadata changed.
		if (CanDeferLiveIndex(CachedRevision != MAX_uint64
				&& CachedStructureRevision == Model.PathfindingStructureRevision && Model.IsAnalysisLive(),
			FPlatformTime::Seconds(), LastIndexBuildTime, UE::Navigation::Rewind::GLiveIndexRefreshSeconds))
		{
			return;
		}

		CachedStructureRevision = Model.PathfindingStructureRevision;
		LastIndexBuildTime = FPlatformTime::Seconds();
		CachedDirtyRevision = Model.DirtyRelationshipRevision;
		QueryDirty.Reset();
		DirtyQueries.Reset();
		RepathRowsByQuery.Reset();
		++DirtyCacheRevision;
	}

	if (CachedRevision == Model.PathfindingRevision)
	{
		return;
	}

	CachedRevision = Model.PathfindingRevision;
	++IndexBuilds;
	// While nothing but appended pathfinds changed, index only the ones after the last indexed query. A pathfind that
	// landed before it shows as a different count of earlier queries and makes the indexes start over.
	TArray<FQueryPtr> NewQueries;
	const int32 ArrivalCount = Model.GetPathfindingArrivalCount();
	// Every pathfind must have come through the arrival log; one added any other way makes the counts disagree.
	bool bAppend = IndexedStructureRevision == Model.PathfindingStructureRevision && !Queries.IsEmpty()
		&& IndexedArrivals <= ArrivalCount
		&& Model.PathfindingQueries.Num() == Queries.Num() + (ArrivalCount - IndexedArrivals);
	if (bAppend)
	{
		const UE::Navigation::FPathfindingRecord& Last = *Queries.Last();
		for (int32 ArrivalIndex = IndexedArrivals; ArrivalIndex < ArrivalCount; ++ArrivalIndex)
		{
			const FQueryPtr& Arrival = Model.PathfindingArrivals[ArrivalIndex];
			if (Arrival->RecordingTime < Last.RecordingTime
				|| (Arrival->RecordingTime == Last.RecordingTime && Arrival->Id < Last.Id))
			{
				bAppend = false;
				break;
			}

			NewQueries.Add(Arrival);
		}

		if (bAppend)
		{
			NewQueries.Sort([](const FQueryPtr& Left, const FQueryPtr& Right)
			{
				return Left->RecordingTime != Right->RecordingTime ?
					Left->RecordingTime < Right->RecordingTime : Left->Id < Right->Id;
			});
			Queries.Append(NewQueries);
		}
	}

	IndexedArrivals = ArrivalCount;

	if (!bAppend)
	{
		Model.GetPathfindingQueriesAtOrBefore({}, DBL_MAX, Queries);
		NewQueries = Queries;
		Owners.Reset();
		OwnersByMesh.Reset();
		QueriesByOwner.Reset();
		QueriesByMesh.Reset();
		QueriesByWorld.Reset();
		OwnerRowsById.Reset();
		SeenOwnersByMesh.Reset();
		CountPrefixes.Empty();
		++IndexEpoch;
	}

	IndexedStructureRevision = Model.PathfindingStructureRevision;
	const int32 PreviousOwnerCount = Owners.Num();
	const int32 PreviousWorldCount = QueriesByWorld.Num();
	TMap<uint64, TSharedPtr<FNavigationPathfindingOwnerRow>>& ByOwner = OwnerRowsById;
	for (const FQueryPtr& Query : NewQueries)
	{
		const uint64 MeshId = ResolveNavmesh(*Query);
		bool bAlreadyIndexed = false;
		SeenOwnersByMesh.FindOrAdd(MeshId).Add(Query->OwnerId, &bAlreadyIndexed);
		if (!bAlreadyIndexed)
		{
			OwnersByMesh.FindOrAdd(MeshId).Add(Query->OwnerId);
		}
		QueriesByOwner.FindOrAdd(Query->OwnerId).Add(Query);
		QueriesByMesh.FindOrAdd(MeshId).Add(Query);
		QueriesByWorld.FindOrAdd(ResolveWorld(*Query)).Add(Query);
		TSharedPtr<FNavigationPathfindingOwnerRow>& Owner = ByOwner.FindOrAdd(Query->OwnerId);
		if (!Owner)
		{
			Owner = MakeShared<FNavigationPathfindingOwnerRow>();
			Owner->OwnerId = Query->OwnerId;
			Owner->WorldId = ResolveWorld(*Query);
			const UE::Navigation::FPathfindingIdentity* const Identity = Model.PathfindingIdentities.Find(Query->OwnerId);
			Owner->ObjectId = Identity ? Identity->ObjectId : 0;
			Owner->Kind = Identity && Identity->Kind == UE::Navigation::EPathfindingOwnerKind::VerseSubobject ?
				LOCTEXT("EntityKind", "Verse entity") : Identity ? FText::FromString(Identity->ClassPath) :
				Query->OwnerId ? LOCTEXT("UnknownKind", "Unresolved") : LOCTEXT("UnownedKind", "Unowned");
			Owners.Add(Owner);
		}

		++Owner->QueryCount;
	}

	// Owner labels, disambiguation, and sort order only change on full rebuilds or when a new owner or world arrives.
	if (!bAppend || Owners.Num() != PreviousOwnerCount || QueriesByWorld.Num() != PreviousWorldCount)
	{
		OwnerNamesByWorld.Reset();
		WorldLabels.Reset();
		for (const TSharedPtr<FNavigationPathfindingOwnerRow>& Owner : Owners)
		{
			const UE::Navigation::FPathfindingIdentity* const Identity = Model.PathfindingIdentities.Find(Owner->OwnerId);
			const FString Name = !Identity ? FString() : UE::Navigation::Rewind::GetReadablePathfindingOwnerName(
				!Identity->DisplayName.IsEmpty() ? Identity->DisplayName : Identity->Name);
			OwnerNamesByWorld.FindOrAdd(Owner->WorldId).FindOrAdd(Name).Add(Owner->OwnerId);
		}

		for (TPair<uint64, TMap<FString, TArray<uint64>>>& WorldNames : OwnerNamesByWorld)
		{
			for (TPair<FString, TArray<uint64>>& Name : WorldNames.Value)
			{
				Name.Value.Sort();
			}
		}

		TArray<uint64> Worlds;
		QueriesByWorld.GetKeys(Worlds);
		Worlds.Remove(0);
		Worlds.Sort();
		if (Worlds.Num() > 1)
		{
			TMap<int32, int32> Ordinals;
			for (const uint64 WorldId : Worlds)
			{
				const FNavigationWorldCandidate* const World = Model.GetWorldMetadata().Find(WorldId);
				const int32 Role = World && World->Role == ENavigationRecordedWorldRole::Client ? 1 :
					World && (World->Role == ENavigationRecordedWorldRole::DedicatedServer
						|| World->Role == ENavigationRecordedWorldRole::ListenServer) ? 2 : 0;
				const FText RoleText = Role == 1 ? LOCTEXT("Client", "Client") :
					Role == 2 ? LOCTEXT("Server", "Server") : LOCTEXT("RecordedWorld", "Recorded world");
				WorldLabels.Add(WorldId, FText::Format(LOCTEXT("WorldLabel", "{0}{1}"),
					RoleText, FText::AsNumber(++Ordinals.FindOrAdd(Role))));
			}
		}

		for (const TSharedPtr<FNavigationPathfindingOwnerRow>& Owner : Owners)
		{
			Owner->Label = GetOwnerLabel(Owner->OwnerId, Owner->WorldId);
		}

		Algo::SortBy(Owners, [](const TSharedPtr<FNavigationPathfindingOwnerRow>& Owner)
		{
			return Owner->OwnerId;
		});
	}
}

FNavigationPathfindingQueryKey FNavigationPathfindingViewModel::MakeKey(uint64 QueryId) const
{
	return {Model.GetSessionGeneration(), QueryId};
}

bool FNavigationPathfindingViewModel::IsRecordingVisible(double RecordingTime, double CursorTime)
{
	return RecordingTime <= CursorTime + 1.e-4;
}

bool FNavigationPathfindingViewModel::SelectQuery(FNavigationPathfindingQueryKey Key, bool bSeek)
{
	const FQueryPtr Query = FindQuery(Key);
	if (!Query || !Model.SelectPathfindingQuery(Key.QueryId))
	{
		return false;
	}

	SelectedQuery = Key;
	SelectedItem = {Key};
	HoveredItem = {};
	PreviewOwner = nullptr;
	FocusedPreviewOwner = nullptr;
	FocusedPreviewTarget = {};
	bQueryDetails = true;
	++SelectionRevision;
	const uint64 MeshId = ResolveNavmesh(*Query);
	if (MeshId)
	{
		Model.PreferMesh(RewindDebugger::FObjectId(MeshId));
	}
	if (MeshId && Model.IsMeshEligible(MeshId))
	{
		Model.SelectMesh(RewindDebugger::FObjectId(MeshId));
	}

	IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	if (bSeek && Debugger)
	{
		FNavigationObjectResolver::SelectRecordedWorld(ResolveWorld(*Query));
		Debugger->SetScrubTime(Query->RecordingTime);
		Debugger->CenterViewOnTime(Query->RecordingTime);
	}

	return true;
}

void FNavigationPathfindingViewModel::ClearSelectedQuery()
{
	Model.SelectPathfindingQuery(0);
	SelectedQuery = {};
	SelectedItem = {};
	HoveredItem = {};
	PreviewOwner = nullptr;
	FocusedPreviewOwner = nullptr;
	FocusedPreviewTarget = {};
	bQueryDetails = false;
	++SelectionRevision;
}

FBox FNavigationPathfindingViewModel::GetFocusBounds(const UE::Navigation::FPathfindingRecord& Query)
{
	FBox Bounds(ForceInit);
	TArray<UE::Navigation::FPathfindingPoint> UnpackedPoints;
	const TConstArrayView<UE::Navigation::FPathfindingPoint> QueryPoints = Query.IsPointsPacked()
		? (UE::Navigation::UnpackPathfindingPoints(Query, UnpackedPoints), TConstArrayView<UE::Navigation::FPathfindingPoint>(UnpackedPoints))
		: TConstArrayView<UE::Navigation::FPathfindingPoint>(Query.Points);
	for (const UE::Navigation::FPathfindingPoint& Point : QueryPoints)
	{
		Bounds += Point.Location;
	}

	Bounds += Query.Start;
	Bounds += Query.End;
	if (Query.Diagnostics.bHasStartProjection)
	{
		Bounds += Query.Diagnostics.ProjectedStart;
	}

	if (Query.Diagnostics.bHasEndProjection)
	{
		Bounds += Query.Diagnostics.ProjectedEnd;
	}

	const FVector Extent = Query.Diagnostics.Extent;
	if (!Extent.IsNearlyZero() && Extent.GetMin() >= 0.)
	{
		if (Query.Diagnostics.Stage != ENavigationPathfindingStage::Unknown || Query.bStartNotNavigable)
		{
			Bounds += Query.Start - Extent;
			Bounds += Query.Start + Extent;
		}

		if (Query.Diagnostics.Stage != ENavigationPathfindingStage::Unknown || Query.bEndNotNavigable)
		{
			Bounds += Query.End - Extent;
			Bounds += Query.End + Extent;
		}
	}

	return Bounds.ExpandBy(50.);
}

bool FNavigationPathfindingViewModel::FocusQuery(FNavigationPathfindingQueryKey Key) const
{
	const FQueryPtr Query = FindQuery(Key);
	if (!Query)
	{
		return false;
	}

	FNavigationObjectResolver::Focus(Query->RecordingTime, GetFocusBounds(*Query), ResolveWorld(*Query));
	return true;
}

bool FNavigationPathfindingViewModel::PreviewItem(const FNavigationPathfindingTarget& Target, const void* Owner)
{
	if (!FindQuery(Target.Query))
	{
		return false;
	}

	if (HoveredItem != Target || PreviewOwner != Owner)
	{
		HoveredItem = Target;
		PreviewOwner = Owner;
		++HoverRevision;
	}

	return true;
}

void FNavigationPathfindingViewModel::SetFocusedPreview(const FNavigationPathfindingTarget& Target, const void* Owner)
{
	if (PreviewItem(Target, Owner))
	{
		FocusedPreviewTarget = Target;
		FocusedPreviewOwner = Owner;
	}
}

void FNavigationPathfindingViewModel::UpdatePreview(const FNavigationPathfindingTarget& Target, const void* Owner)
{
	if (Target.Query.QueryId && PreviewItem(Target, Owner))
	{
		return;
	}

	if (PreviewOwner == Owner)
	{
		ClearPreview(HoveredItem, Owner);
	}
}

void FNavigationPathfindingViewModel::ClearFocusedPreview(const FNavigationPathfindingTarget& Target, const void* Owner)
{
	if (FocusedPreviewTarget == Target && FocusedPreviewOwner == Owner)
	{
		FocusedPreviewTarget = {};
		FocusedPreviewOwner = nullptr;
	}
}

void FNavigationPathfindingViewModel::ClearPreview(const FNavigationPathfindingTarget& Target, const void* Owner)
{
	if (HoveredItem == Target && PreviewOwner == Owner)
	{
		HoveredItem = {};
		PreviewOwner = nullptr;
		++HoverRevision;
		if (FocusedPreviewOwner)
		{
			PreviewItem(FocusedPreviewTarget, FocusedPreviewOwner);
		}
	}
}

bool FNavigationPathfindingViewModel::FocusOwner(uint64 InGeneration, TOptional<uint64> OwnerId)
{
	if (InGeneration != Model.GetSessionGeneration())
	{
		return false;
	}

	FocusedOwner = OwnerId;
	FocusedOwners.Reset();
	if (OwnerId.IsSet())
	{
		FocusedOwners.Add(OwnerId.GetValue());
	}
	++SelectionRevision;
	return true;
}

bool FNavigationPathfindingViewModel::FocusOwners(uint64 InGeneration, TSet<uint64> OwnerIds)
{
	if (InGeneration != Model.GetSessionGeneration())
	{
		return false;
	}
	FocusedOwner = OwnerIds.Num() == 1 ? TOptional<uint64>(*OwnerIds.CreateConstIterator()) : TOptional<uint64>();
	FocusedOwners = MoveTemp(OwnerIds);
	++SelectionRevision;
	return true;
}

bool FNavigationPathfindingViewModel::InspectItem(const FNavigationPathfindingTarget& Target)
{
	if (Target.Query != SelectedQuery || Target.Query.SessionGeneration != Model.GetSessionGeneration()
		|| (!FindQuery(Target.Query) && Target.Kind != ENavigationPathfindingTargetKind::Query))
	{
		return false;
	}

	SelectedItem = Target;
	bQueryDetails = true;
	++SelectionRevision;
	return true;
}

FNavigationPathfindingViewModel::FQueryPtr FNavigationPathfindingViewModel::FindQuery(FNavigationPathfindingQueryKey Key) const
{
	if (Key.SessionGeneration != Model.GetSessionGeneration())
	{
		return nullptr;
	}

	return Model.PathfindingQueries.FindRef(Key.QueryId);
}

uint64 FNavigationPathfindingViewModel::ResolveWorld(const UE::Navigation::FPathfindingRecord& Query) const
{
	const UE::Navigation::FPathfindingIdentity* const Identity = Model.PathfindingIdentities.Find(Query.NavDataId);
	const UE::Navigation::FPathfindingIdentity* const Owner = Model.PathfindingIdentities.Find(Query.OwnerId);
	return Query.WorldId ? Query.WorldId : Identity && Identity->WorldId ? Identity->WorldId : Owner ? Owner->WorldId : 0;
}

uint64 FNavigationPathfindingViewModel::ResolveNavmesh(const UE::Navigation::FPathfindingRecord& Query) const
{
	return Model.ResolvePathfindNavmesh(Query.NavDataId);
}

bool FNavigationPathfindingViewModel::Matches(const UE::Navigation::FPathfindingRecord& Query,
	const FNavigationPathfindingScope& Scope) const
{
	const bool bMatchesMesh = !Scope.NavmeshObjectId || ResolveNavmesh(Query) == Scope.NavmeshObjectId;

	if (Query.RecordingTime < Scope.Begin || Query.RecordingTime > Scope.End
		|| (Scope.WorldId && ResolveWorld(Query) != Scope.WorldId)
		|| !bMatchesMesh
		|| (!Scope.OwnerIds.IsEmpty() && !Scope.OwnerIds.Contains(Query.OwnerId)))
	{
		return false;
	}

	const bool bFailed = Query.Result != static_cast<uint8>(ENavigationQueryResult::Success);
	return Scope.Result == ENavigationPathfindingResultFilter::All
		|| (Scope.Result == ENavigationPathfindingResultFilter::Failed && bFailed)
		|| (Scope.Result == ENavigationPathfindingResultFilter::Partial && Query.bPartial)
		|| (Scope.Result == ENavigationPathfindingResultFilter::Complete && !bFailed && !Query.bPartial);
}

void FNavigationPathfindingViewModel::ReadQueries(const FNavigationPathfindingScope& Scope, TArray<FQueryPtr>& OutQueries) const
{
	OutQueries.Reset();
	const TArray<FQueryPtr>& Index = GetQueryIndex(Scope);
	const int32 StartIndex = Scope.Begin > -DBL_MAX
		? Algo::LowerBoundBy(Index, Scope.Begin, [](const FQueryPtr& Query) { return Query->RecordingTime; })
		: 0;
	for (int32 IndexPos = StartIndex; IndexPos < Index.Num(); ++IndexPos)
	{
		const FQueryPtr& Query = Index[IndexPos];
		if (Query->RecordingTime > Scope.End)
		{
			break;
		}

		if (Matches(*Query, Scope))
		{
			OutQueries.Add(Query);
		}
	}
}

void FNavigationPathfindingViewModel::SummarizeBrowserScope(const FNavigationPathfindingScope& InRangeScope,
	const TSet<uint64>& OwnerFilter, ENavigationPathfindingResultFilter ResultFilter,
	FBrowserSummary& OutSummary) const
{
	OutSummary = FBrowserSummary();
	const TArray<FQueryPtr>& Index = GetQueryIndex(InRangeScope);
	if (Index.IsEmpty())
	{
		return;
	}

	const int32 StartIndex = InRangeScope.Begin > -DBL_MAX
		? Algo::LowerBoundBy(Index, InRangeScope.Begin, [](const FQueryPtr& Query) { return Query->RecordingTime; })
		: 0;
	const int32 EndIndex = InRangeScope.End < DBL_MAX
		? Algo::UpperBoundBy(Index, InRangeScope.End, [](const FQueryPtr& Query) { return Query->RecordingTime; })
		: Index.Num();
	OutSummary.StartIndex = StartIndex;
	OutSummary.EndIndex = EndIndex;
	if (StartIndex >= EndIndex)
	{
		return;
	}

	const int32 SliceCount = EndIndex - StartIndex;
	if (OwnerFilter.IsEmpty() && ResultFilter == ENavigationPathfindingResultFilter::All)
	{
		OutSummary.MatchingQueries.Reserve(SliceCount);
	}

	const bool bCheckWorld = InRangeScope.WorldId != 0;
	const bool bCheckMesh = InRangeScope.NavmeshObjectId != 0;
	const bool bFilterOwner = !OwnerFilter.IsEmpty();

	// Scan newest-first so MatchingQueries fills in display order and the first seen query per owner is the latest.
	for (int32 IndexPos = EndIndex - 1; IndexPos >= StartIndex; --IndexPos)
	{
		const FQueryPtr& QueryPtr = Index[IndexPos];
		const UE::Navigation::FPathfindingRecord& Query = *QueryPtr;
		if ((bCheckWorld && ResolveWorld(Query) != InRangeScope.WorldId)
			|| (bCheckMesh && ResolveNavmesh(Query) != InRangeScope.NavmeshObjectId))
		{
			continue;
		}

		++OutSummary.InRangeCount;
		int32& OwnerCount = OutSummary.OwnerCounts.FindOrAdd(Query.OwnerId);
		if (OwnerCount == 0)
		{
			OutSummary.LatestQueryByOwner.Add(Query.OwnerId, QueryPtr);
		}
		++OwnerCount;
		if (OutSummary.InRangeCount == 1)
		{
			OutSummary.LatestQueryByOwner.Add(MAX_uint64, QueryPtr);
		}

		if (bFilterOwner && !OwnerFilter.Contains(Query.OwnerId))
		{
			continue;
		}

		const bool bFailed = Query.Result != static_cast<uint8>(ENavigationQueryResult::Success);
		const bool bPartial = Query.bPartial;
		const bool bComplete = !bFailed && !bPartial;
		++OutSummary.ResultCounts[static_cast<int32>(ENavigationPathfindingResultFilter::All)];
		if (bComplete)
		{
			++OutSummary.ResultCounts[static_cast<int32>(ENavigationPathfindingResultFilter::Complete)];
		}
		if (bPartial)
		{
			++OutSummary.ResultCounts[static_cast<int32>(ENavigationPathfindingResultFilter::Partial)];
		}
		if (bFailed)
		{
			++OutSummary.ResultCounts[static_cast<int32>(ENavigationPathfindingResultFilter::Failed)];
		}

		const bool bMatchesResult = ResultFilter == ENavigationPathfindingResultFilter::All
			|| (ResultFilter == ENavigationPathfindingResultFilter::Failed && bFailed)
			|| (ResultFilter == ENavigationPathfindingResultFilter::Partial && bPartial)
			|| (ResultFilter == ENavigationPathfindingResultFilter::Complete && bComplete);
		if (!bMatchesResult)
		{
			continue;
		}

		++OutSummary.MatchingCount;
		OutSummary.MatchingQueries.Add(QueryPtr);
	}
}

int32 FNavigationPathfindingViewModel::SummarizeBrowserScopeDelta(const FNavigationPathfindingScope& InRangeScope,
	const TSet<uint64>& OwnerFilter, ENavigationPathfindingResultFilter ResultFilter,
	int32 FromIndex, FBrowserSummary& OutDelta) const
{
	OutDelta = FBrowserSummary();
	const TArray<FQueryPtr>& Index = GetQueryIndex(InRangeScope);
	const int32 BeginIndex = InRangeScope.Begin > -DBL_MAX
		? Algo::LowerBoundBy(Index, InRangeScope.Begin, [](const FQueryPtr& Query) { return Query->RecordingTime; })
		: 0;
	const int32 EndIndex = InRangeScope.End < DBL_MAX
		? Algo::UpperBoundBy(Index, InRangeScope.End, [](const FQueryPtr& Query) { return Query->RecordingTime; })
		: Index.Num();
	const int32 EffectiveFrom = FMath::Max(FromIndex, BeginIndex);
	OutDelta.StartIndex = EffectiveFrom;
	OutDelta.EndIndex = EndIndex;
	if (FromIndex < 0 || EffectiveFrom >= EndIndex)
	{
		return EndIndex;
	}

	const bool bCheckWorld = InRangeScope.WorldId != 0;
	const bool bCheckMesh = InRangeScope.NavmeshObjectId != 0;
	const bool bFilterOwner = !OwnerFilter.IsEmpty();

	OutDelta.MatchingQueries.Reserve(EndIndex - EffectiveFrom);
	for (int32 IndexPos = EndIndex - 1; IndexPos >= EffectiveFrom; --IndexPos)
	{
		const FQueryPtr& QueryPtr = Index[IndexPos];
		const UE::Navigation::FPathfindingRecord& Query = *QueryPtr;
		if ((bCheckWorld && ResolveWorld(Query) != InRangeScope.WorldId)
			|| (bCheckMesh && ResolveNavmesh(Query) != InRangeScope.NavmeshObjectId))
		{
			continue;
		}

		++OutDelta.InRangeCount;
		int32& OwnerCount = OutDelta.OwnerCounts.FindOrAdd(Query.OwnerId);
		if (OwnerCount == 0)
		{
			OutDelta.LatestQueryByOwner.Add(Query.OwnerId, QueryPtr);
		}
		++OwnerCount;
		if (OutDelta.InRangeCount == 1)
		{
			OutDelta.LatestQueryByOwner.Add(MAX_uint64, QueryPtr);
		}

		if (bFilterOwner && !OwnerFilter.Contains(Query.OwnerId))
		{
			continue;
		}

		const bool bFailed = Query.Result != static_cast<uint8>(ENavigationQueryResult::Success);
		const bool bPartial = Query.bPartial;
		const bool bComplete = !bFailed && !bPartial;
		++OutDelta.ResultCounts[static_cast<int32>(ENavigationPathfindingResultFilter::All)];
		if (bComplete)
		{
			++OutDelta.ResultCounts[static_cast<int32>(ENavigationPathfindingResultFilter::Complete)];
		}
		if (bPartial)
		{
			++OutDelta.ResultCounts[static_cast<int32>(ENavigationPathfindingResultFilter::Partial)];
		}
		if (bFailed)
		{
			++OutDelta.ResultCounts[static_cast<int32>(ENavigationPathfindingResultFilter::Failed)];
		}

		const bool bMatchesResult = ResultFilter == ENavigationPathfindingResultFilter::All
			|| (ResultFilter == ENavigationPathfindingResultFilter::Failed && bFailed)
			|| (ResultFilter == ENavigationPathfindingResultFilter::Partial && bPartial)
			|| (ResultFilter == ENavigationPathfindingResultFilter::Complete && bComplete);
		if (!bMatchesResult)
		{
			continue;
		}

		++OutDelta.MatchingCount;
		OutDelta.MatchingQueries.Add(QueryPtr);
	}

	return EndIndex;
}

void FNavigationPathfindingViewModel::ReadOwners(uint64 NavmeshObjectId, TArray<uint64>& OutOwnerIds) const
{
	OutOwnerIds = OwnersByMesh.FindRef(NavmeshObjectId);
	OutOwnerIds.Sort();
}

FNavigationPathfindingCounts FNavigationPathfindingViewModel::CountQueries(const FNavigationPathfindingScope& Scope) const
{
	FNavigationPathfindingCounts Counts;
	if (Scope.Begin == -DBL_MAX && Scope.OwnerIds.IsEmpty() && Scope.Result == ENavigationPathfindingResultFilter::All)
	{
		// The common whole-history count: keep running totals per matching query and look the end time up in them.
		const TArray<FQueryPtr>& Index = GetQueryIndex(Scope);
		FCountPrefix& Prefix = CountPrefixes.FindOrAdd(TPair<uint64, uint64>(Scope.WorldId, Scope.NavmeshObjectId));
		if (Prefix.Epoch != IndexEpoch || Prefix.bAllQueries != (&Index == &Queries) || Prefix.Scanned > Index.Num())
		{
			Prefix = FCountPrefix();
			Prefix.Epoch = IndexEpoch;
			Prefix.bAllQueries = &Index == &Queries;
		}

		FNavigationPathfindingScope AllTimes = Scope;
		AllTimes.End = DBL_MAX;
		for (; Prefix.Scanned < Index.Num(); ++Prefix.Scanned)
		{
			const UE::Navigation::FPathfindingRecord& Query = *Index[Prefix.Scanned];
			if (Matches(Query, AllTimes))
			{
				FNavigationPathfindingCounts Total = Prefix.Cumulative.IsEmpty() ? FNavigationPathfindingCounts() : Prefix.Cumulative.Last();
				++Total.Queries;
				Total.Failed += Query.Result != static_cast<uint8>(ENavigationQueryResult::Success);
				Total.Partial += Query.bPartial;
				Prefix.Times.Add(Query.RecordingTime);
				Prefix.Cumulative.Add(Total);
			}
		}

		const int32 Through = Algo::UpperBound(Prefix.Times, Scope.End);
		return Through > 0 ? Prefix.Cumulative[Through - 1] : Counts;
	}

	for (const FQueryPtr& Query : GetQueryIndex(Scope))
	{
		if (Query->RecordingTime > Scope.End)
		{
			break;
		}

		if (Matches(*Query, Scope))
		{
			++Counts.Queries;
			Counts.Failed += Query->Result != static_cast<uint8>(ENavigationQueryResult::Success);
			Counts.Partial += Query->bPartial;
		}
	}

	return Counts;
}

const TArray<FNavigationPathfindingViewModel::FQueryPtr>& FNavigationPathfindingViewModel::GetQueryIndex(
	const FNavigationPathfindingScope& Scope) const
{
	const TArray<FQueryPtr>* Index = &Queries;
	if (Scope.NavmeshObjectId)
	{
		static const TArray<FQueryPtr> NoQueries;
		const TArray<FQueryPtr>* const MeshIndex = QueriesByMesh.Find(Scope.NavmeshObjectId);
		Index = MeshIndex ? MeshIndex : &NoQueries;
	}

	if (Scope.OwnerIds.Num() == 1)
	{
		const TArray<FQueryPtr>* const OwnerIndex = QueriesByOwner.Find(*Scope.OwnerIds.CreateConstIterator());
		if (OwnerIndex && OwnerIndex->Num() < Index->Num())
		{
			Index = OwnerIndex;
		}
	}

	return *Index;
}

FText FNavigationPathfindingViewModel::GetOwnerLabel(uint64 OwnerId, uint64 WorldId) const
{
	if (!OwnerId)
	{
		return LOCTEXT("Unowned", "Unowned");
	}
	const UE::Navigation::FPathfindingIdentity* const Identity = Model.PathfindingIdentities.Find(OwnerId);
	const FString RecordedName = !Identity ? FString() : UE::Navigation::Rewind::GetReadablePathfindingOwnerName(
		!Identity->DisplayName.IsEmpty() ? Identity->DisplayName : Identity->Name);
	FText Name = RecordedName.IsEmpty() ? LOCTEXT("OwnerNameAbsent", "Owner name not recorded") : FText::FromString(RecordedName);
	if (!WorldId)
	{
		WorldId = Identity ? Identity->WorldId : 0;
		const TArray<FQueryPtr>* const OwnerQueries = QueriesByOwner.Find(OwnerId);
		if (!WorldId && OwnerQueries && !OwnerQueries->IsEmpty())
		{
			WorldId = ResolveWorld(*(*OwnerQueries)[0]);
		}
	}
	const TMap<FString, TArray<uint64>>* const Names = OwnerNamesByWorld.Find(WorldId);
	const TArray<uint64>* const DuplicateOwners = Names ? Names->Find(RecordedName) : nullptr;
	if (DuplicateOwners && DuplicateOwners->Num() > 1)
	{
		Name = FText::Format(LOCTEXT("OwnerDisambiguation", "{0} {1}"), Name,
			FText::AsNumber(DuplicateOwners->IndexOfByKey(OwnerId) + 1));
	}

	const FText* const WorldLabel = WorldLabels.Find(WorldId);
	if (WorldLabel)
	{
		return FText::Format(LOCTEXT("OwnerWorld", "{0} ({1})"), Name, *WorldLabel);
	}
	return Name;
}

FText FNavigationPathfindingViewModel::GetIdText(uint64 Id)
{
	return FText::AsNumber(Id, &FNumberFormattingOptions::DefaultNoGrouping());
}

FText FNavigationPathfindingViewModel::GetIdentityToolTip(const UE::Navigation::FPathfindingRecord& Query) const
{
	const UE::Navigation::FPathfindingIdentity* const Owner = Model.PathfindingIdentities.Find(Query.OwnerId);
	const UE::Navigation::FPathfindingIdentity* const NavData = Model.PathfindingIdentities.Find(Query.NavDataId);
	const FNavigationWorldCandidate* const World = Model.GetWorldMetadata().Find(ResolveWorld(Query));
	FText OwnerKind = LOCTEXT("KindAbsent", "Not recorded");
	if (Owner)
	{
		switch (Owner->Kind)
		{
			case UE::Navigation::EPathfindingOwnerKind::Actor: OwnerKind = LOCTEXT("ActorKind", "Actor"); break;
			case UE::Navigation::EPathfindingOwnerKind::Component: OwnerKind = LOCTEXT("ComponentKind", "Component"); break;
			case UE::Navigation::EPathfindingOwnerKind::Controller: OwnerKind = LOCTEXT("ControllerKind", "Controller"); break;
			case UE::Navigation::EPathfindingOwnerKind::VerseSubobject: OwnerKind = LOCTEXT("VerseKind", "Verse entity"); break;
			case UE::Navigation::EPathfindingOwnerKind::NavigationData: OwnerKind = LOCTEXT("NavDataKind", "Navigation data"); break;
			default: OwnerKind = LOCTEXT("ObjectKind", "Object"); break;
		}
	}
	const FText Role = World && World->Role == ENavigationRecordedWorldRole::Client ? LOCTEXT("Client", "Client") :
		World && (World->Role == ENavigationRecordedWorldRole::DedicatedServer || World->Role == ENavigationRecordedWorldRole::ListenServer) ?
		LOCTEXT("Server", "Server") : LOCTEXT("RecordedWorld", "Recorded world");
	return FText::Format(LOCTEXT("IdentityToolTip", "Owner: {0}\nOwner kind: {1}\nWorld role: {2}\nNavigation data: {3}\nRecorded at {4} s"),
		Owner ? FText::FromString(Owner->Name) : LOCTEXT("NoOwnerName", "Owner name not recorded"), OwnerKind, Role,
		NavData ? FText::FromString(NavData->DisplayName.IsEmpty() ? NavData->Name : NavData->DisplayName) : LOCTEXT("NoNavDataName", "Not recorded"),
		FText::AsNumber(Query.RecordingTime));
}

FBox FNavigationPathfindingViewModel::GetItemBounds(const FNavigationPathfindingTarget& Target) const
{
	using EKind = ENavigationPathfindingTargetKind;
	const FQueryPtr Query = FindQuery(Target.Query);
	FBox Bounds(ForceInit);
	if (!Query)
	{
		return Bounds;
	}

	if (Target.Kind == EKind::Query)
	{
		return GetFocusBounds(*Query);
	}

	if (Target.Kind == EKind::Point || Target.Kind == EKind::Segment)
	{
		FVector PointLocation;
		if (UE::Navigation::ReadPathfindingPointLocation(*Query, Target.Index, PointLocation))
		{
			Bounds += PointLocation;
			FVector NextLocation;
			if (Target.Kind == EKind::Segment && UE::Navigation::ReadPathfindingPointLocation(*Query, Target.Index + 1, NextLocation))
			{
				Bounds += NextLocation;
			}
		}
	}
	else if (Target.Kind == EKind::DestinationGap)
	{
		if (Query->bPartial && Query->HasPoints())
		{
			Bounds += Query->End;
			Bounds += Query->GetLastPointLocation();
		}
	}
	else if (Target.Kind == EKind::RequestedStart || Target.Kind == EKind::RequestedEnd)
	{
		Bounds += Target.Kind == EKind::RequestedStart ? Query->Start : Query->End;
	}
	else if (Target.Kind == EKind::ProjectedStart && Query->Diagnostics.bHasStartProjection)
	{
		Bounds += Query->Diagnostics.ProjectedStart;
	}
	else if (Target.Kind == EKind::ProjectedEnd && Query->Diagnostics.bHasEndProjection)
	{
		Bounds += Query->Diagnostics.ProjectedEnd;
	}
	else if ((Target.Kind == EKind::StartExtent || Target.Kind == EKind::EndExtent)
		&& Query->Diagnostics.Stage != ENavigationPathfindingStage::Unknown)
	{
		const FVector Extent = Query->Diagnostics.Extent;
		if (Extent.GetMin() >= 0. && !Extent.IsNearlyZero())
		{
			const FVector Center = Target.Kind == EKind::StartExtent ? Query->Start : Query->End;
			Bounds += Center - Extent;
			Bounds += Center + Extent;
		}
	}
	else if (Target.Kind == EKind::Polygon || Target.Kind == EKind::Link)
	{
		const TSharedRef<FNavigationPathfindingDrawData> Data = FNavigationPathfindingDrawData::Build(Model, Target.Query, 0.);
		if (Target.Kind == EKind::Link && Target.LinkInstance.IsSet())
		{
			for (const FNavigationRecordedLink& Link : Data->Links)
			{
				if (Target.MatchesLink(Link))
				{
					Bounds += Link.Start;
					Bounds += Link.End;
					if (Link.bSegment)
					{
						Bounds += Link.SecondaryStart;
						Bounds += Link.SecondaryEnd;
					}
				}
			}
		}
		for (const FNavigationPathfindingDrawLine& Line : Data->Lines)
		{
			if (Line.Target.Kind == Target.Kind && Line.Target.ItemId == Target.ItemId
				&& (Target.Kind != EKind::Link || (!Target.LinkInstance.IsSet()
					&& Target.Index != INDEX_NONE && Line.Target.Index == Target.Index)))
			{
				Bounds += Line.Start;
				Bounds += Line.End;
			}
		}
		if (!Bounds.IsValid)
		{
			FNavigationCursorState State;
			Model.StateModel.ReadAt(Query->RecordingTime, 1., State);
			const FNavigationCursorMesh* const Mesh = State.Meshes.Find(ResolveNavmesh(*Query));
			int32 Matches = 0;
			if (Mesh && !Mesh->bRemoved)
			{
				for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh->Tiles)
				{
					if (!Tile.Value.HasCurrentPolygons() || !Mesh->IsTileGeometryVisible(Tile.Key))
					{
						continue;
					}
					const FNavigationTilePolygons& Polygons = *Tile.Value.Polygons;
					if (Target.Kind == EKind::Polygon && Target.ItemId >= Polygons.PolyRefBase
						&& Target.ItemId - Polygons.PolyRefBase < static_cast<uint64>(Polygons.Areas.Num()))
					{
						++Matches;
						const int32 PolygonIndex = static_cast<int32>(Target.ItemId - Polygons.PolyRefBase);
						Bounds += Mesh->GetPolygonBounds(Tile.Key, PolygonIndex);
					}
					if (Target.Kind != EKind::Link)
					{
						continue;
					}
					for (const FNavigationRecordedLink& Link : Tile.Value.Polygons->Links)
					{
						if (Target.ItemId && Target.MatchesLink(Link))
						{
							++Matches;
							Bounds += Link.Start;
							Bounds += Link.End;
							if (Link.bSegment)
							{
								Bounds += Link.SecondaryStart;
								Bounds += Link.SecondaryEnd;
							}
						}
					}
				}
			}
			if (Matches > 1)
			{
				Bounds = FBox(ForceInit);
			}
		}
		if (!Bounds.IsValid)
		{
			if (HistoricalBounds.StateRevision != Model.StateModel.GetRevision()
				|| HistoricalBounds.StructureRevision != Model.PathfindingStructureRevision
				|| HistoricalBounds.RegistryRevision != Model.RegistryRevision
				|| HistoricalBounds.Entries.Num() >= 64)
			{
				HistoricalBounds.StateRevision = Model.StateModel.GetRevision();
				HistoricalBounds.StructureRevision = Model.PathfindingStructureRevision;
				HistoricalBounds.RegistryRevision = Model.RegistryRevision;
				HistoricalBounds.Entries.Reset();
			}
			if (const TPair<FNavigationPathfindingTarget, FBox>* const Cached = HistoricalBounds.Entries.FindByPredicate(
				[&Target](const TPair<FNavigationPathfindingTarget, FBox>& Entry) { return Entry.Key == Target; }))
			{
				return Cached->Value;
			}

			// Fall back to FindHistoricalGeometry when the direct loop found no match (for example, traversal-filtered links).
			++HistoricalBoundsLookups;
			const FHistoricalGeometryResult Geometry = UE::Navigation::Rewind::FindHistoricalGeometry(Model, *Query, Target);
			const FNavigationCursorMesh* const Mesh = Geometry.Reason == EHistoricalGeometryReason::Found ?
				Geometry.State.Meshes.Find(Geometry.NavDataId) : nullptr;
			const FNavigationCursorTile* const Tile = Mesh ? Mesh->Tiles.Find(Geometry.Tile) : nullptr;
			if (Tile && Tile->Polygons)
			{
				if (Geometry.PolygonIndex != INDEX_NONE)
				{
					Bounds += Mesh->GetPolygonBounds(Geometry.Tile, Geometry.PolygonIndex);
				}
				else if (Tile->Polygons->Links.IsValidIndex(Geometry.LinkIndex))
				{
					const FNavigationRecordedLink& Link = Tile->Polygons->Links[Geometry.LinkIndex];
					Bounds += Link.Start;
					Bounds += Link.End;
					if (Link.bSegment)
					{
						Bounds += Link.SecondaryStart;
						Bounds += Link.SecondaryEnd;
					}
				}
			}
			const FBox Expanded = Bounds.IsValid ? Bounds.ExpandBy(50.) : Bounds;
			HistoricalBounds.Entries.Emplace(Target, Expanded);
			return Expanded;
		}
	}

	return Bounds.IsValid ? Bounds.ExpandBy(50.) : Bounds;
}

FText FNavigationPathfindingViewModel::GetResultText(const UE::Navigation::FPathfindingRecord& Query)
{
	if (Query.Kind == UE::Navigation::EPathfindingRecordKind::RejectedAttempt)
	{
		return LOCTEXT("RejectedAttempt", "Rejected");
	}

	const bool bFailed = Query.Result != static_cast<uint8>(ENavigationQueryResult::Success);
	return Query.bPartial ? (bFailed ? LOCTEXT("FailedPartial", "Partial [Engine failed]") : LOCTEXT("Partial", "Partial")) :
		bFailed ? LOCTEXT("Failed", "Failed") : LOCTEXT("Complete", "Complete");
}

FText FNavigationPathfindingViewModel::GetFailureText(const UE::Navigation::FPathfindingRecord& Query)
{
	if (Query.Kind == UE::Navigation::EPathfindingRecordKind::RejectedAttempt)
	{
		FText Reason;
		switch (Query.RejectionReason)
		{
			case ENavigationPathfindingRejectionReason::InvalidContext:
				Reason = LOCTEXT("RejectedContext", "Rejected: invalid caller context. No engine pathfind ran.");
				break;
			case ENavigationPathfindingRejectionReason::NoWorld:
				Reason = LOCTEXT("RejectedWorld", "Rejected: no world. No engine pathfind ran.");
				break;
			case ENavigationPathfindingRejectionReason::NoNavigationProvider:
				Reason = LOCTEXT("RejectedProvider", "Rejected: no navigation provider. No engine pathfind ran.");
				break;
			case ENavigationPathfindingRejectionReason::NoNavigationSystem:
				Reason = LOCTEXT("RejectedSystem", "Rejected: no navigation system. No engine pathfind ran.");
				break;
			case ENavigationPathfindingRejectionReason::NoNavigationData:
				Reason = LOCTEXT("RejectedData", "Rejected: no navigation data. No engine pathfind ran.");
				break;
			default:
				Reason = LOCTEXT("RejectedUnknown", "Rejected before solving. Reason not recorded.");
				break;
		}

		return Reason;
	}

	if (Query.Diagnostics.Stage == ENavigationPathfindingStage::NoNavigationData)
	{
		return LOCTEXT("NoDataFailure", "No navigation data for this agent.");
	}

	if (Query.bStartNotNavigable || Query.Diagnostics.Stage == ENavigationPathfindingStage::StartProjection)
	{
		return LOCTEXT("StartFailure", "Start not on the navmesh within its search extent.");
	}

	if (Query.bEndNotNavigable || Query.Diagnostics.Stage == ENavigationPathfindingStage::EndProjection)
	{
		return LOCTEXT("EndFailure", "Destination not on the navmesh within its search extent.");
	}

	if ((Query.bPartial || Query.Result != static_cast<uint8>(ENavigationQueryResult::Success)) && HasRecordedNodeLimit(Query))
	{
		return LOCTEXT("NodesFailure", "Search limit reached.");
	}

	return Query.bPartial || Query.Result != static_cast<uint8>(ENavigationQueryResult::Success) ?
		LOCTEXT("UnknownFailure", "Destination not reached. Cause not recorded.") : FText::GetEmpty();
}

void FNavigationPathfindingViewModel::CollectDiagnostics(double Time, TArray<FString>& OutLines)
{
	FNavigationPathfindingScope Scope;
	Scope.WorldId = Model.SelectedWorldId;
	Scope.NavmeshObjectId = Model.SelectedObjectId.GetMainId();
	Scope.End = Time;
	const FNavigationPathfindingCounts Counts = CountQueries(Scope);
	OutLines.Add(FString::Printf(TEXT("NavigationPathfindUI generation=%llu world=%llu mesh=%llu cursor=%.6f selected=%llu retained=%d item=%d index=%d item_id=%llu focused=%d owner=%llu selection_revision=%llu index_builds=%llu pathfinds=%llu failed=%llu partial=%llu"),
		Generation, Scope.WorldId, Scope.NavmeshObjectId, Time, SelectedQuery.QueryId, FindQuery(SelectedQuery).IsValid(),
		static_cast<int32>(SelectedItem.Kind), SelectedItem.Index, SelectedItem.ItemId, FocusedOwner.IsSet(),
		FocusedOwner.Get(0), SelectionRevision, IndexBuilds, Counts.Queries, Counts.Failed, Counts.Partial));
	const TSharedPtr<const FNavigationPathfindingDrawData> Data = GetDrawData(Scope.WorldId,
		GetDefault<UNavigationRewindSettings>()->DrawZOffset);
	const FQueryPtr Query = FindQuery(SelectedQuery);
	const TCHAR* const Reason = !SelectedQuery.QueryId ? TEXT("not_selected") : !Query ? TEXT("pathfind_not_retained") :
		Scope.WorldId && ResolveWorld(*Query) != Scope.WorldId ?
		TEXT("different_world") : Data && Data->MissingPolygons ? TEXT("historical_snapshot_missing") : TEXT("available");
	OutLines.Add(FString::Printf(TEXT("NavigationPathfindGeometry available=%d reason=%s pathfind=%llu recording_time=%.6f points=%d segments=%d lines=%d triangles=%d corridor_valid=%d corridor_missing=%d links=%d extent_boxes=%d issue_builds=%llu dirty_join_builds=%llu"),
		Data.IsValid(), Reason, SelectedQuery.QueryId, Data ? Data->GeometryTime : 0., Data ? Data->Points.Num() : 0,
		Data ? Data->Segments.Num() : 0, Data ? Data->Lines.Num() : 0, Data ? Data->Triangles.Num() : 0,
		Data ? Data->CorridorPolygons : 0, Data ? Data->MissingPolygons : 0,
		Data ? Data->Links.Num() : 0, Data ? Data->ExtentBoxes : 0, IssueBuilds, DirtyJoinBuilds));
}

#undef LOCTEXT_NAMESPACE
