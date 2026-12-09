// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationPathfindingViewModel.h"

#include "AI/Navigation/NavigationTypes.h"
#include "Algo/StableSort.h"
#include "NavigationEventReadModel.h"
#include "NavigationObjectResolver.h"
#include "NavigationPathfindingPresentation.h"
#include "SNavigationDetails.h"

#define LOCTEXT_NAMESPACE "NavigationPathfindingEvidence"

FNavigationPathfindingAsyncTiming FNavigationPathfindingViewModel::ReadAsyncTiming(
	FNavigationPathfindingQueryKey Key, double Time) const
{
	FNavigationPathfindingAsyncTiming Timing;
	const FQueryPtr Query = FindQuery(Key);
	return Query ? Model.ReadPathfindingAsyncTiming(*Query, Time) : Timing;
}

bool FNavigationEventReadModel::IsSamePathfindingOwner(uint64 FirstOwnerId, uint64 SecondOwnerId) const
{
	if (FirstOwnerId == SecondOwnerId)
	{
		return true;
	}

	const UE::Navigation::FPathfindingIdentity* const First = PathfindingIdentities.Find(FirstOwnerId);
	const UE::Navigation::FPathfindingIdentity* const Second = PathfindingIdentities.Find(SecondOwnerId);

	return First && Second && First->ObjectId != 0 && First->ObjectId == Second->ObjectId
		&& First->WorldId != 0 && First->WorldId == Second->WorldId;
}

FNavigationPathfindingAsyncTiming FNavigationEventReadModel::ReadPathfindingAsyncTiming(
	const UE::Navigation::FPathfindingRecord& Record, double Time) const
{
	FNavigationPathfindingAsyncTiming Timing;
	const UE::Navigation::FPathfindingRecord* const Query = &Record;
	const TArray<TSharedPtr<const UE::Navigation::FPathfindingAsyncEvent, ESPMode::ThreadSafe>>* const AsyncEvents =
		Query->AsyncId ? PathfindingAsyncEvents.Find(Query->AsyncId) : nullptr;
	if (!AsyncEvents)
	{
		return Timing;
	}

	for (const TSharedPtr<const UE::Navigation::FPathfindingAsyncEvent, ESPMode::ThreadSafe>& Event : *AsyncEvents)
	{
		if (!IsSamePathfindingOwner(Event->OwnerId, Query->OwnerId) || Event->NavDataId != Query->NavDataId
			|| Event->RecordingTime > Time)
		{
			continue;
		}

		if (Event->Stage == ENavigationPathfindingAsyncStage::Solve && Event->RecordingTime <= Query->RecordingTime &&
			(!Timing.Solve.IsSet() || Event->RecordingTime > Timing.Solve.GetValue()))
		{
			Timing.Solve = Event->RecordingTime;
		}
		if (Event->Stage == ENavigationPathfindingAsyncStage::Queued && Event->RecordingTime <= Query->RecordingTime
			&& (!Timing.Queued.IsSet() || Event->RecordingTime > Timing.Queued.GetValue()))
		{
			Timing.Queued = Event->RecordingTime;
		}
	}
	if (Timing.Solve.IsSet() && Timing.Queued.IsSet() && Timing.Queued.GetValue() > Timing.Solve.GetValue())
	{
		Timing.Solve.Reset();
	}
	double NextQueueTime = DBL_MAX;
	for (const TSharedPtr<const UE::Navigation::FPathfindingAsyncEvent, ESPMode::ThreadSafe>& Event : *AsyncEvents)
	{
		if (Timing.Solve.IsSet() && IsSamePathfindingOwner(Event->OwnerId, Query->OwnerId) && Event->NavDataId == Query->NavDataId &&
			Event->Stage == ENavigationPathfindingAsyncStage::Queued && Event->RecordingTime > Timing.Solve.GetValue())
		{
			NextQueueTime = FMath::Min(NextQueueTime, Event->RecordingTime);
		}
	}

	for (const TSharedPtr<const UE::Navigation::FPathfindingAsyncEvent, ESPMode::ThreadSafe>& Event : *AsyncEvents)
	{
		if (!IsSamePathfindingOwner(Event->OwnerId, Query->OwnerId) || Event->NavDataId != Query->NavDataId
			|| Event->RecordingTime > Time)
		{
			continue;
		}

		if (Event->Stage == ENavigationPathfindingAsyncStage::Queued &&
			Event->RecordingTime <= Timing.Solve.Get(Query->RecordingTime) &&
			(!Timing.Queued.IsSet() || Event->RecordingTime > Timing.Queued.GetValue()))
		{
			Timing.Queued = Event->RecordingTime;
		}
		else if (Timing.Solve.IsSet() && Event->RecordingTime >= Query->RecordingTime && Event->RecordingTime < NextQueueTime)
		{
			if (Event->Stage == ENavigationPathfindingAsyncStage::Delivery &&
				(!Timing.Delivery.IsSet() || Event->RecordingTime < Timing.Delivery.GetValue()))
			{
				Timing.Delivery = Event->RecordingTime;
			}
			else if (Event->Stage == ENavigationPathfindingAsyncStage::Cancelled &&
				(!Timing.Cancelled.IsSet() || Event->RecordingTime < Timing.Cancelled.GetValue()))
			{
				Timing.Cancelled = Event->RecordingTime;
			}
		}
	}

	return Timing;
}

void FNavigationPathfindingViewModel::ReadRepathRows(FNavigationPathfindingQueryKey Key, double Time,
	TArray<FNavigationPathfindingRepathRow>& OutRows)
{
	OutRows.Reset();
	const FQueryPtr Query = FindQuery(Key);
	if (!Query || Query->RecordingTime > Time)
	{
		return;
	}
	if (const TArray<FNavigationPathfindingRepathRow>* const Cached = RepathRowsByQuery.Find(Key.QueryId))
	{
		OutRows = *Cached;
		return;
	}

	TArray<FQueryPtr> Chain;
	Model.GetPathfindingRepathChain(Key.QueryId, Chain);
	FQueryPtr Previous;
	for (const FQueryPtr& Candidate : Chain)
	{
		if (Candidate->Id != Query->Id && Candidate->Revision < Query->Revision
			&& (!Previous || Candidate->Revision > Previous->Revision))
		{
			Previous = Candidate;
		}
	}

	if (!Previous && Query->RepathReason == MAX_uint8)
	{
		const FQueryPtr InferredPrevious = Model.FindInferredPathfindingPreviousQuery(Key.QueryId);
		if (InferredPrevious)
		{
			OutRows.Add({ENavigationPathfindingRepathRowKind::InferredPreviousQuery, Query->RecordingTime,
				FText::Format(LOCTEXT("InferredPreviousQuery", "Likely repath of path #{0} (inferred: same owner, requested again after invalidation)"),
					GetIdText(InferredPrevious->PathId)), MakeKey(InferredPrevious->Id)});
		}
		RepathRowsByQuery.Add(Key.QueryId, OutRows);
		return;
	}

	if (Previous)
	{
		OutRows.Add({ENavigationPathfindingRepathRowKind::PreviousQuery, Previous->RecordingTime,
			FText::Format(LOCTEXT("PreviousQuery", "Previous recorded pathfind #{0}, path #{1}, revision {2}"),
				FNavigationPathfindingViewModel::GetIdText(Previous->Id), FNavigationPathfindingViewModel::GetIdText(Previous->PathId),
				FText::AsNumber(Previous->Revision)),
			MakeKey(Previous->Id)});
		for (const TSharedPtr<const UE::Navigation::FPathfindingInvalidation, ESPMode::ThreadSafe>& Invalidation :
			Model.PathfindingInvalidations)
		{
			if (Invalidation->PathId == Previous->PathId && Invalidation->Revision == Previous->Revision
				&& Invalidation->NavDataId == Previous->NavDataId
				&& Invalidation->RecordingTime >= Previous->RecordingTime
				&& Invalidation->RecordingTime <= Query->RecordingTime)
			{
				OutRows.Add({ENavigationPathfindingRepathRowKind::Invalidation, Invalidation->RecordingTime,
					FText::Format(LOCTEXT("RecordedInvalidation", "Recorded invalidation of path #{0}, revision {1}"),
						FNavigationPathfindingViewModel::GetIdText(Invalidation->PathId), FText::AsNumber(Invalidation->Revision)),
						MakeKey(Previous->Id)});
			}
		}
	}

	if (Query->RepathReason != MAX_uint8)
	{
		const FText Reason = Query->RepathReason == ENavPathUpdateType::GoalMoved ? LOCTEXT("GoalMoved", "Goal moved") :
			Query->RepathReason == ENavPathUpdateType::NavigationChanged ? LOCTEXT("NavigationChanged", "Navigation changed") :
			Query->RepathReason == ENavPathUpdateType::MetaPathUpdate ? LOCTEXT("MetaPathUpdate", "Meta path update") :
			Query->RepathReason == ENavPathUpdateType::Custom ? LOCTEXT("CustomRepath", "Custom") : LOCTEXT("OtherRepath", "Other");
		OutRows.Add({ENavigationPathfindingRepathRowKind::RecordedReason, Query->RecordingTime,
			FText::Format(LOCTEXT("RecordedRepathReason", "Recorded RepathReason: {0}"), Reason), Key});
	}

	TArray<FNavigationPathfindingDirtyRelationship> Relationships;
	if (Previous)
	{
		ReadQueryDirty(MakeKey(Previous->Id), FMath::Min(Time, Query->RecordingTime), Relationships);
	}

	TArray<FNavigationPathfindingDirtyRelationship> CurrentRelationships;
	ReadQueryDirty(Key, FMath::Min(Time, Query->RecordingTime), CurrentRelationships);
	Relationships.Append(CurrentRelationships);
	TSet<TPair<uint64, uint8>> AddedDirty;
	for (const FNavigationPathfindingDirtyRelationship& Relationship : Relationships)
	{
		const TPair<uint64, uint8> Identity(Relationship.DirtyEventIndex, static_cast<uint8>(Relationship.Kind));
		if (AddedDirty.Contains(Identity))
		{
			continue;
		}

		AddedDirty.Add(Identity);
		OutRows.Add({ENavigationPathfindingRepathRowKind::Dirty, Relationship.DirtyTime,
			FText::Format(LOCTEXT("RepathDirty", "Dirty request #{0}: {1} - {2}"),
				FNavigationPathfindingViewModel::GetIdText(Relationship.DirtyEventIndex), FText::FromString(Relationship.Source),
				GetRelationshipText(Relationship.Kind)), MakeKey(Relationship.QueryId), Relationship.DirtyEventIndex});
	}

	OutRows.StableSort([](const FNavigationPathfindingRepathRow& Left, const FNavigationPathfindingRepathRow& Right)
	{
		return Left.Time < Right.Time;
	});
	RepathRowsByQuery.Add(Key.QueryId, OutRows);
}

const TArray<FNavigationPathfindingIssue>& FNavigationPathfindingViewModel::GetIssueCache(
	uint64 WorldId, uint64 NavmeshObjectId)
{
	TUniquePtr<FIssueCache>& Slot = IssuesByWorldAndMesh.FindOrAdd(WorldId).FindOrAdd(NavmeshObjectId);
	if (!Slot)
	{
		Slot = MakeUnique<FIssueCache>();
	}

	FIssueCache& Cache = *Slot;
	if (Cache.IndexRevision == CachedRevision)
	{
		return Cache.Newest;
	}

	Cache.IndexRevision = CachedRevision;
	++IssueBuilds;
	const TArray<FNavigationPathfindingIssue>& Issues = Model.UpdatePathfindingIssues(Cache.Analysis, WorldId, NavmeshObjectId);
	const auto NewerFirst = [](const FNavigationPathfindingIssue& Left, const FNavigationPathfindingIssue& Right)
	{
		return Left.DetectionTime > Right.DetectionTime;
	};
	if (Cache.FullUpdates != Cache.Analysis.GetFullUpdates() || Issues.Num() < Cache.GroupedIssues)
	{
		Cache.ByQuery.Reset();
		Cache.GroupedIssues = 0;
	}

	for (; Cache.GroupedIssues < Issues.Num(); ++Cache.GroupedIssues)
	{
		const FNavigationPathfindingIssue& Issue = Issues[Cache.GroupedIssues];
		for (int32 QueryIndex = 0; QueryIndex < Issue.QueryIds.Num(); ++QueryIndex)
		{
			// An issue that names a pathfind twice is grouped once.
			if (Issue.QueryIds.Find(Issue.QueryIds[QueryIndex]) == QueryIndex)
			{
				Cache.ByQuery.FindOrAdd(Issue.QueryIds[QueryIndex]).Add(Issue);
			}
		}
	}

	if (Cache.FullUpdates != Cache.Analysis.GetFullUpdates() || Issues.Num() < Cache.Merged
		|| (Issues.Num() > Cache.Merged && Cache.Merged > 0 && Issues[Cache.Merged].DetectionTime < Issues[Cache.Merged - 1].DetectionTime))
	{
		// A fresh analysis, or one whose new issues are not later than the old ones: sort everything again.
		Cache.FullUpdates = Cache.Analysis.GetFullUpdates();
		Cache.Newest = Issues;
		Algo::StableSort(Cache.Newest, NewerFirst);
		Cache.Merged = Issues.Num();
		return Cache.Newest;
	}

	if (Issues.Num() > Cache.Merged)
	{
		// Appended issues arrive in detection order. A stable newest-first sort keeps equal times in analysis order, so
		// the appended issues go before the older ones, except that older issues with the same time stay ahead of them.
		TArray<FNavigationPathfindingIssue> Added;
		Added.Append(Issues.GetData() + Cache.Merged, Issues.Num() - Cache.Merged);
		Algo::StableSort(Added, NewerFirst);
		const double OldestAddedTime = Added.Last().DetectionTime;
		int32 Equal = 0;
		while (Equal < Added.Num() && Added[Added.Num() - 1 - Equal].DetectionTime == OldestAddedTime)
		{
			++Equal;
		}

		int32 OlderTies = 0;
		while (OlderTies < Cache.Newest.Num() && Cache.Newest[OlderTies].DetectionTime == OldestAddedTime)
		{
			++OlderTies;
		}

		// Added is newest first, so its trailing run is the part that ties with the oldest time.
		Cache.Newest.Insert(Added.GetData() + (Added.Num() - Equal), Equal, OlderTies);
		Cache.Newest.Insert(Added.GetData(), Added.Num() - Equal, 0);
		Cache.Merged = Issues.Num();
	}

	return Cache.Newest;
}

void FNavigationPathfindingViewModel::ReadIssues(const FNavigationPathfindingScope& Scope,
	TArray<FNavigationPathfindingIssue>& OutIssues)
{
	const TArray<FNavigationPathfindingIssue>* const CachedIssues = &GetIssueCache(Scope.WorldId, Scope.NavmeshObjectId);
	OutIssues.Reset();
	// The cache is newest first, so binary search to the first issue at or before the scope end and stop at the begin.
	int32 First = 0;
	for (int32 Count = CachedIssues->Num(); Count > 0;)
	{
		const int32 Step = Count / 2;
		if ((*CachedIssues)[First + Step].DetectionTime > Scope.End)
		{
			First += Step + 1;
			Count -= Step + 1;
		}
		else
		{
			Count = Step;
		}
	}

	for (int32 Index = First; Index < CachedIssues->Num(); ++Index)
	{
		const FNavigationPathfindingIssue& Issue = (*CachedIssues)[Index];
		if (Issue.DetectionTime < Scope.Begin)
		{
			break;
		}

		if (Issue.QueryIds.IsEmpty())
		{
			continue;
		}

		const FQueryPtr Query = FindQuery(MakeKey(Issue.QueryIds.Last()));
		FNavigationPathfindingScope QueryScope = Scope;
		QueryScope.Begin = -DBL_MAX;
		if (Query && Matches(*Query, QueryScope))
		{
			OutIssues.Add(Issue);
		}
	}
}

void FNavigationPathfindingViewModel::ReadQueryIssues(uint64 QueryId, double Time, TArray<FNavigationPathfindingIssue>& OutIssues)
{
	OutIssues.Reset();
	// Refreshes the unfiltered cache, then reads only this pathfind's own group of it.
	GetIssueCache(0, 0);
	const TUniquePtr<FIssueCache>* const Slot = IssuesByWorldAndMesh.FindOrAdd(0).Find(0);
	const TArray<FNavigationPathfindingIssue>* const Grouped = Slot && *Slot ? (*Slot)->ByQuery.Find(QueryId) : nullptr;
	if (!Grouped)
	{
		return;
	}

	for (const FNavigationPathfindingIssue& Issue : *Grouped)
	{
		if (Issue.DetectionTime <= Time && !Issue.QueryIds.IsEmpty() && FindQuery(MakeKey(Issue.QueryIds.Last())))
		{
			OutIssues.Add(Issue);
		}
	}

	Algo::StableSort(OutIssues, [](const FNavigationPathfindingIssue& Left, const FNavigationPathfindingIssue& Right)
	{
		return Left.DetectionTime > Right.DetectionTime;
	});
}

void FNavigationPathfindingViewModel::ReadQueryDirty(FNavigationPathfindingQueryKey Key, double Time,
	TArray<FNavigationPathfindingDirtyRelationship>& OutRelationships)
{
	OutRelationships.Reset();
	if (!FindQuery(Key))
	{
		return;
	}

	TArray<FNavigationPathfindingDirtyRelationship>* Cached = QueryDirty.Find(Key.QueryId);
	if (!Cached)
	{
		Cached = &QueryDirty.Add(Key.QueryId);
		Model.FindPathfindingDirtyRelationships(Key.QueryId, *Cached);
		++DirtyJoinBuilds;
	}

	for (const FNavigationPathfindingDirtyRelationship& Relationship : *Cached)
	{
		if (Relationship.DirtyTime <= Time && (!Relationship.InvalidationTime.IsSet() || Relationship.InvalidationTime.GetValue() <= Time))
		{
			OutRelationships.Add(Relationship);
		}
	}
}

double FNavigationPathfindingViewModel::GetNextEvidenceTime(FNavigationPathfindingQueryKey Key, double Time)
{
	const TArray<FNavigationPathfindingDirtyRelationship>* const Relationships = QueryDirty.Find(Key.QueryId);
	const TMap<uint64, TUniquePtr<FIssueCache>>* const IssuesByMesh = IssuesByWorldAndMesh.Find(0);
	const TUniquePtr<FIssueCache>* const IssueCache = IssuesByMesh ? IssuesByMesh->Find(0) : nullptr;
	const TArray<FNavigationPathfindingIssue>* const Issues = IssueCache && *IssueCache ? &(*IssueCache)->Newest : nullptr;
	if (!Relationships || !Issues)
	{
		return Time;
	}

	double NextTime = DBL_MAX;
	for (const FNavigationPathfindingDirtyRelationship& Relationship : *Relationships)
	{
		if (Relationship.DirtyTime > Time)
		{
			NextTime = FMath::Min(NextTime, Relationship.DirtyTime);
		}

		if (Relationship.InvalidationTime.IsSet() && Relationship.InvalidationTime.GetValue() > Time)
		{
			NextTime = FMath::Min(NextTime, Relationship.InvalidationTime.GetValue());
		}
	}

	for (const FNavigationPathfindingIssue& Issue : *Issues)
	{
		// The cache is newest first, so everything after the first issue at or before Time is older.
		if (Issue.DetectionTime <= Time)
		{
			break;
		}

		if (Issue.QueryIds.Contains(Key.QueryId))
		{
			NextTime = FMath::Min(NextTime, Issue.DetectionTime);
		}
	}

	return NextTime;
}

void FNavigationPathfindingViewModel::ReadDirtyQueries(uint64 DirtyEventIndex, double Time,
	TArray<FNavigationPathfindingDirtyRelationship>& OutRelationships)
{
	TArray<FNavigationPathfindingDirtyRelationship>* Cached = DirtyQueries.Find(DirtyEventIndex);
	if (!Cached)
	{
		Cached = &DirtyQueries.Add(DirtyEventIndex);
		Model.FindDirtyPathfindingRelationships(DirtyEventIndex, *Cached);
		++DirtyJoinBuilds;
	}

	OutRelationships.Reset();
	for (const FNavigationPathfindingDirtyRelationship& Relationship : *Cached)
	{
		const FQueryPtr Query = FindQuery(MakeKey(Relationship.QueryId));
		if (Query && Query->RecordingTime <= Time && Relationship.DirtyTime <= Time
			&& (!Relationship.InvalidationTime.IsSet() || Relationship.InvalidationTime.GetValue() <= Time))
		{
			OutRelationships.Add(Relationship);
		}
	}
}

bool FNavigationPathfindingViewModel::OpenRelatedDirty(uint64 ExpectedGeneration, uint64 DirtyEventIndex, bool bFocus)
{
	if (ExpectedGeneration != Model.GetSessionGeneration())
	{
		return false;
	}

	const TSharedPtr<FNavigationEventRow>* const Row = Model.GetEvents().FindByPredicate([DirtyEventIndex](const TSharedPtr<FNavigationEventRow>& Candidate)
	{
		return Candidate->Kind == ENavigationRecordKind::Dirty && Candidate->ProviderEventIndex == DirtyEventIndex;
	});
	if (!Row || (*Row)->SessionGeneration != ExpectedGeneration)
	{
		return false;
	}

	FNavigationCursorState State;
	Model.StateModel.ReadAt((*Row)->RecordingTime, 1., State);
	const FNavigationEventFocus Focus = SNavigationDetails::GetEventFocus(**Row, State);
	if (bFocus)
	{
		const FNavigationRecordedMesh* const Mesh = Model.FindMesh((*Row)->ObjectId);
		const uint64 WorldId = Mesh ? Mesh->WorldId : (*Row)->WorldId;
		if (!WorldId)
		{
			return false;
		}

		FNavigationObjectResolver::Focus(TOptional<double>((*Row)->RecordingTime), Focus.Bounds, WorldId);
	}
	if (Focus.bTile)
	{
		Model.RequestPin(Focus.NavDataId, Focus.Tile);
	}

	return true;
}

FText FNavigationPathfindingViewModel::GetIssueTitle(ENavigationPathfindingIssueRule Rule)
{
	switch (Rule)
	{
		case ENavigationPathfindingIssueRule::EndpointNotNavigable:
			return LOCTEXT("Endpoint", "Endpoint not navigable");
		case ENavigationPathfindingIssueRule::NoNavigationData:
			return LOCTEXT("NoData", "No navigation data for this agent");
		case ENavigationPathfindingIssueRule::OutOfNodes:
			return LOCTEXT("Nodes", "Search limit reached");
		case ENavigationPathfindingIssueRule::RepeatedFailure:
			return LOCTEXT("Repeated", "Repeated incomplete pathfinds");
	}

	return FText::GetEmpty();
}

FText FNavigationPathfindingViewModel::GetIssueTitle(const FNavigationPathfindingIssue& Issue) const
{
	if (Issue.Rule == ENavigationPathfindingIssueRule::EndpointNotNavigable)
	{
		return Issue.bStartEndpoint && Issue.bEndEndpoint ? LOCTEXT("BothEndpoints", "Endpoints not on navigable ground") :
			Issue.bStartEndpoint ? LOCTEXT("StartEndpoint", "Start not on navigable ground") :
			LOCTEXT("EndEndpoint", "Destination not on navigable ground");
	}

	return GetIssueTitle(Issue.Rule);
}

FText FNavigationPathfindingViewModel::GetRelationshipText(ENavigationPathfindingDirtyRelationship Kind)
{
	return Kind == ENavigationPathfindingDirtyRelationship::InvalidatedByTileUpdate ?
		LOCTEXT("Invalidated", "Invalidated path") :
		LOCTEXT("Overlap", "Nearby change");
}

FText FNavigationPathfindingViewModel::GetIssueReason(const FNavigationPathfindingIssue& Issue) const
{
	using FRule = ENavigationPathfindingIssueRule;
	using FThresholds = FNavigationPathfindingThresholds;
	const FQueryPtr Query = Issue.QueryIds.IsEmpty() ? nullptr : FindQuery(MakeKey(Issue.QueryIds.Last()));
	if (!Query)
	{
		return LOCTEXT("IssueMissingQuery", "The issue's pathfind is no longer retained.");
	}

	switch (Issue.Rule)
	{
		case FRule::EndpointNotNavigable:
			return GetFailureText(*Query);
		case FRule::NoNavigationData:
			if (Query->Kind == UE::Navigation::EPathfindingRecordKind::RejectedAttempt)
			{
				return LOCTEXT("NoDataAttemptEvidence", "No navigation data was available; agent dimensions were not recorded.");
			}
			return FText::Format(LOCTEXT("NoDataEvidence", "No navigation data was available for agent radius {0} cm, height {1} cm."),
				FText::AsNumber(Query->AgentRadius), FText::AsNumber(Query->AgentHeight));
		case FRule::OutOfNodes:
		{
			const TSharedPtr<const UE::Navigation::FPathfindingFilterSnapshot, ESPMode::ThreadSafe>* const RecordedFilter =
				Model.PathfindingFilters.Find(Query->FilterId);
			const uint32 Budget = RecordedFilter && *RecordedFilter ? (*RecordedFilter)->MaxSearchNodes : 0;
			if (Query->Diagnostics.NodePoolCount == 0)
			{
				return Budget ? FText::Format(
					LOCTEXT("NodesBudgetWithoutCount", "The search reached its {0}-node budget; nodes used were not recorded."),
					FText::AsNumber(Budget)) :
					LOCTEXT("NodesWithoutCount", "The search reached its node limit; the configured budget and nodes used were not recorded.");
			}

			if (Budget)
			{
				return FText::Format(LOCTEXT("NodesBudgetEvidence", "The search reached its {0}-node budget after recording {1} nodes."),
					FText::AsNumber(Budget), FText::AsNumber(Query->Diagnostics.NodePoolCount));
			}
			return FText::Format(LOCTEXT("NodesEvidence", "The search reached its node limit after recording {0} nodes; the configured budget was not recorded."),
				FText::AsNumber(Query->Diagnostics.NodePoolCount));
		}
		case FRule::RepeatedFailure:
			return FText::Format(LOCTEXT("RepeatedEvidence", "This owner made {0} pathfinds without reaching the destination, with endpoints within {1} cm in {2} seconds."),
				FText::AsNumber(Issue.QueryIds.Num()), FText::AsNumber(FThresholds::EndpointTolerance),
				FText::AsNumber(FThresholds::RepeatedFailureWindow));
	}

	return FText::GetEmpty();
}

FText FNavigationPathfindingViewModel::GetIssueAdvice(ENavigationPathfindingIssueRule Rule)
{
	return Rule == ENavigationPathfindingIssueRule::NoNavigationData ?
		LOCTEXT("NoDataAdvice", "Check that navigation is enabled for this agent in the recorded world.") : FText::GetEmpty();
}

#undef LOCTEXT_NAMESPACE
