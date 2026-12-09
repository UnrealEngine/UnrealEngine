// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationPathfindingAnalysis.h"

#include "Algo/BinarySearch.h"
#include "Algo/Sort.h"

#include "Math/IntVector.h"

#include "AI/Navigation/NavigationTypes.h"
#include "Common/ProviderLock.h"
#include "Containers/UnrealString.h"
#include "Containers/Set.h"
#include "Detour/DetourNavMeshQuery.h"
#include "NavMesh/NavMeshPath.h"
#include "NavigationEventReadModel.h"
#include "NavigationPathfindingViewModel.h"
#include "NavigationPathfindingDrawData.h"
#include "NavigationTilesTrace.h"
#include "TraceServices/Model/AnalysisSession.h"

namespace UE::Navigation::Rewind
{
	using FQueryPtr = TSharedPtr<const FPathfindingRecord, ESPMode::ThreadSafe>;

	static bool QueryPrecedes(const FQueryPtr& Left, const FQueryPtr& Right)
	{
		return Left->RecordingTime != Right->RecordingTime ?
			Left->RecordingTime < Right->RecordingTime : Left->Id < Right->Id;
	}

	static void AddIssue(
		TArray<FNavigationPathfindingIssue>& Issues,
		ENavigationPathfindingIssueRule Rule,
		uint64 OwnerId,
		TArray<uint64> QueryIds,
		FString Reason,
		FString Advice,
		ENavigationPathfindingIssueSeverity Severity = ENavigationPathfindingIssueSeverity::Warning)
	{
		Issues.Add({Rule, Severity, OwnerId, MoveTemp(QueryIds), MoveTemp(Reason), MoveTemp(Advice)});
	}

	class FPathfindingEndpointIndex
	{
	public:
		explicit FPathfindingEndpointIndex(TArray<const FPathfindingRecord*>&& InRecords)
			: Records(MoveTemp(InRecords))
		{
			Nodes.Reserve(Records.Num() * 2);
			if (!Records.IsEmpty())
			{
				Build(0, Records.Num());
			}
		}

		bool HasMatch(const FPathfindingRecord& Query, uint64* OutVisits) const
		{
			return !Nodes.IsEmpty() && HasMatch(0, Query, OutVisits);
		}

		int32 Num() const
		{
			return Records.Num();
		}

		const TArray<const FPathfindingRecord*>& GetRecords() const
		{
			return Records;
		}

		double LatestCompatibleTime(const FPathfindingRecord& Candidate, uint64* OutVisits) const
		{
			double LatestTime = -DBL_MAX;
			if (!Nodes.IsEmpty())
			{
				FindLatestCompatible(0, Candidate, LatestTime, OutVisits);
			}

			return LatestTime;
		}

	private:
		struct FNode
		{
			FBox StartBounds = FBox(ForceInit);
			FBox EndBounds = FBox(ForceInit);
			const FPathfindingRecord* Earliest = nullptr;
			const FPathfindingRecord* Latest = nullptr;
			int32 First = 0;
			int32 Count = 0;
			int32 Left = INDEX_NONE;
			int32 Right = INDEX_NONE;
		};

		static bool Precedes(const FPathfindingRecord& Left, const FPathfindingRecord& Right)
		{
			return Left.RecordingTime != Right.RecordingTime ?
				Left.RecordingTime < Right.RecordingTime : Left.Id < Right.Id;
		}

		int32 Build(int32 First, int32 Count)
		{
			FNode Node;
			Node.First = First;
			Node.Count = Count;
			for (int32 RecordIndex = First; RecordIndex < First + Count; ++RecordIndex)
			{
				const FPathfindingRecord* const Record = Records[RecordIndex];
				Node.StartBounds += Record->Start;
				Node.EndBounds += Record->End;
				if (!Node.Earliest || Precedes(*Record, *Node.Earliest))
				{
					Node.Earliest = Record;
				}

				if (!Node.Latest || Precedes(*Node.Latest, *Record))
				{
					Node.Latest = Record;
				}
			}

			const int32 NodeIndex = Nodes.Add(Node);
			if (Count > 8)
			{
				int32 Axis = 0;
				double LargestExtent = -1.;
				for (int32 CandidateAxis = 0; CandidateAxis < 6; ++CandidateAxis)
				{
					const FBox& Bounds = CandidateAxis < 3 ? Node.StartBounds : Node.EndBounds;
					const int32 Coordinate = CandidateAxis % 3;
					const double Extent = Bounds.Max[Coordinate] - Bounds.Min[Coordinate];
					if (Extent > LargestExtent)
					{
						LargestExtent = Extent;
						Axis = CandidateAxis;
					}
				}

				Algo::Sort(MakeArrayView(Records).Slice(First, Count),
					[Axis](const FPathfindingRecord* Left, const FPathfindingRecord* Right)
					{
						const double LeftCoordinate = Axis < 3 ? Left->Start[Axis] : Left->End[Axis - 3];
						const double RightCoordinate = Axis < 3 ? Right->Start[Axis] : Right->End[Axis - 3];
						return LeftCoordinate != RightCoordinate ? LeftCoordinate < RightCoordinate : Precedes(*Left, *Right);
					});
				const int32 LeftCount = Count / 2;
				Nodes[NodeIndex].Left = Build(First, LeftCount);
				Nodes[NodeIndex].Right = Build(First + LeftCount, Count - LeftCount);
			}

			return NodeIndex;
		}

		static double GetFarthestDistanceSquared(const FBox& Bounds, const FVector& Position)
		{
			FVector Distance;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				Distance[Axis] = FMath::Max(FMath::Abs(Bounds.Min[Axis] - Position[Axis]),
					FMath::Abs(Bounds.Max[Axis] - Position[Axis]));
			}

			return Distance.SizeSquared();
		}

		bool HasMatch(int32 NodeIndex, const FPathfindingRecord& Query, uint64* OutVisits) const
		{
			if (OutVisits)
			{
				++*OutVisits;
			}

			const FNode& Node = Nodes[NodeIndex];
			const double BeginTime = Query.RecordingTime - FNavigationPathfindingThresholds::RepeatedFailureWindow;
			const double ToleranceSquared = FMath::Square(FNavigationPathfindingThresholds::EndpointTolerance);
			if (Node.Latest->RecordingTime < BeginTime || Precedes(Query, *Node.Earliest)
				|| FVector::DistSquared(Query.Start, Node.StartBounds.GetClosestPointTo(Query.Start)) > ToleranceSquared
				|| FVector::DistSquared(Query.End, Node.EndBounds.GetClosestPointTo(Query.End)) > ToleranceSquared)
			{
				return false;
			}

			if (Node.Earliest->RecordingTime >= BeginTime && !Precedes(Query, *Node.Latest)
				&& GetFarthestDistanceSquared(Node.StartBounds, Query.Start) <= ToleranceSquared
				&& GetFarthestDistanceSquared(Node.EndBounds, Query.End) <= ToleranceSquared)
			{
				return true;
			}

			if (Node.Left != INDEX_NONE)
			{
				return HasMatch(Node.Left, Query, OutVisits) || HasMatch(Node.Right, Query, OutVisits);
			}

			for (int32 RecordIndex = Node.First; RecordIndex < Node.First + Node.Count; ++RecordIndex)
			{
				if (OutVisits)
				{
					++*OutVisits;
				}

				const FPathfindingRecord& Record = *Records[RecordIndex];
				if (Record.RecordingTime >= BeginTime && !Precedes(Query, Record)
					&& FVector::DistSquared(Record.Start, Query.Start) <= ToleranceSquared
					&& FVector::DistSquared(Record.End, Query.End) <= ToleranceSquared)
				{
					return true;
				}
			}

			return false;
		}

		void FindLatestCompatible(int32 NodeIndex, const FPathfindingRecord& Candidate,
			double& LatestTime, uint64* OutVisits) const
		{
			if (OutVisits)
			{
				++*OutVisits;
			}

			constexpr double StartToleranceSquared = 100. * 100.;
			constexpr double GoalToleranceSquared = 25. * 25.;
			const FNode& Node = Nodes[NodeIndex];
			if (Node.Latest->RecordingTime <= LatestTime
				|| FVector::DistSquared(Candidate.Start, Node.StartBounds.GetClosestPointTo(Candidate.Start)) > StartToleranceSquared
				|| FVector::DistSquared(Candidate.End, Node.EndBounds.GetClosestPointTo(Candidate.End)) > GoalToleranceSquared)
			{
				return;
			}

			if (Node.Left != INDEX_NONE)
			{
				const bool bLeftLater = Nodes[Node.Left].Latest->RecordingTime >= Nodes[Node.Right].Latest->RecordingTime;
				FindLatestCompatible(bLeftLater ? Node.Left : Node.Right, Candidate, LatestTime, OutVisits);
				FindLatestCompatible(bLeftLater ? Node.Right : Node.Left, Candidate, LatestTime, OutVisits);
				return;
			}

			for (int32 RecordIndex = Node.First; RecordIndex < Node.First + Node.Count; ++RecordIndex)
			{
				if (OutVisits)
				{
					++*OutVisits;
				}

				const FPathfindingRecord& Record = *Records[RecordIndex];
				if (Record.Id != Candidate.Id && Record.RecordingTime > LatestTime
					&& FVector::DistSquared(Record.Start, Candidate.Start) <= StartToleranceSquared
					&& FVector::DistSquared(Record.End, Candidate.End) <= GoalToleranceSquared)
				{
					LatestTime = Record.RecordingTime;
				}
			}
		}

		TArray<const FPathfindingRecord*> Records;
		TArray<FNode> Nodes;
	};

	/**
	 * Endpoint indexes that grow by appending: each level is an immutable index, and a new batch merges the levels that
	 * are not larger than it, so appending costs a logarithmic number of rebuilds per record.
	 */
	class FPathfindingEndpointIndexSet
	{
	public:
		void Append(TArray<const FPathfindingRecord*>&& Added)
		{
			while (!Levels.IsEmpty() && Levels.Last().Num() <= Added.Num())
			{
				Added.Append(Levels.Last().GetRecords());
				Levels.Pop();
			}

			Levels.Emplace(MoveTemp(Added));
		}

		bool HasMatch(const FPathfindingRecord& Query, uint64* OutVisits) const
		{
			for (const FPathfindingEndpointIndex& Level : Levels)
			{
				if (Level.HasMatch(Query, OutVisits))
				{
					return true;
				}
			}

			return false;
		}

	private:
		TArray<FPathfindingEndpointIndex> Levels;
	};

	struct FRepeatedIssue
	{
		const FPathfindingRecord* Query = nullptr;
		bool bInformation = false;
	};

	struct FRecentFailures
	{
		TArray<const FPathfindingRecord*> Records;
		int32 First = 0;
		TArray<FRepeatedIssue> Issues;
	};

	using FEndCellFailures = TMap<FIntVector, FRecentFailures>;
	using FStartCellFailures = TMap<FIntVector, FEndCellFailures>;
}

struct FNavigationPathfindingIssueAnalysis::FState
{
	bool bValid = false;
	uint64 WorldId = 0;
	uint64 NavmeshObjectId = 0;
	uint64 StructureRevision = 0;
	/** The latest analyzed pathfind, which everything appended must follow. */
	double LastTime = -DBL_MAX;
	uint64 LastId = 0;
	int32 AnalyzedQueries = 0;
	/** How many of the read model's arrived pathfinds the analysis has looked at, whether or not the filter matched them. */
	int32 ArrivalsConsumed = 0;
	/** The read model's pathfind count at the last update. */
	int32 QueriesCounted = 0;
	TMap<uint64, UE::Navigation::Rewind::FStartCellFailures> Failures;
	TMap<uint64, UE::Navigation::Rewind::FPathfindingEndpointIndexSet> HardFailureIndexes;
	TMap<uint64, TSet<TPair<FVector, FVector>>> NegativeHardFailureProbes;
	TArray<FNavigationPathfindingIssue> Issues;
	uint64 FullUpdates = 0;
	uint64 AppendUpdates = 0;

	void Reset()
	{
		bValid = false;
		LastTime = -DBL_MAX;
		LastId = 0;
		AnalyzedQueries = 0;
		ArrivalsConsumed = 0;
		Failures.Reset();
		HardFailureIndexes.Reset();
		NegativeHardFailureProbes.Reset();
		Issues.Reset();
	}
};

FNavigationPathfindingIssueAnalysis::FNavigationPathfindingIssueAnalysis() = default;
FNavigationPathfindingIssueAnalysis::~FNavigationPathfindingIssueAnalysis() = default;

const TArray<FNavigationPathfindingIssue>& FNavigationPathfindingIssueAnalysis::GetIssues() const
{
	static const TArray<FNavigationPathfindingIssue> NoIssues;
	return State ? State->Issues : NoIssues;
}

int32 FNavigationPathfindingIssueAnalysis::GetAnalyzedQueryCount() const
{
	return State ? State->AnalyzedQueries : 0;
}

uint64 FNavigationPathfindingIssueAnalysis::GetFullUpdates() const
{
	return State ? State->FullUpdates : 0;
}

uint64 FNavigationPathfindingIssueAnalysis::GetAppendUpdates() const
{
	return State ? State->AppendUpdates : 0;
}

void FNavigationEventReadModel::GetPathfindingQueriesAtOrBefore(const TSet<uint64>& OwnerIds,
	double Time, TArray<TSharedPtr<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>>& OutQueries) const
{
	OutQueries.Reset();
	for (const TPair<uint64, UE::Navigation::Rewind::FQueryPtr>& Query : PathfindingQueries)
	{
		if (Query.Value->RecordingTime <= Time && (OwnerIds.IsEmpty() || OwnerIds.Contains(Query.Value->OwnerId)))
		{
			OutQueries.Add(Query.Value);
		}
	}

	OutQueries.Sort(UE::Navigation::Rewind::QueryPrecedes);
}

bool FNavigationPathfindingViewModel::HasRecordedNodeLimit(const UE::Navigation::FPathfindingRecord& Query)
{
	const UE::Navigation::FPathfindingRecordedDiagnostics& Diagnostics = Query.Diagnostics;
	const bool bSearchRecorded = Diagnostics.Stage == ENavigationPathfindingStage::Search ||
		Diagnostics.Stage == ENavigationPathfindingStage::Complete;
	return Query.Kind == UE::Navigation::EPathfindingRecordKind::EngineQuery && bSearchRecorded &&
		Diagnostics.bOutOfNodes &&
		dtStatusDetail(Diagnostics.Status, DT_OUT_OF_NODES);
}

const UE::Navigation::FPathfindingRecord* FNavigationEventReadModel::FindCurrentPathfindingQuery(
	uint64 OwnerId, double Time) const
{
	const UE::Navigation::FPathfindingRecord* Current = nullptr;
	const TArray<uint64>* const QueryIds = PathfindingQueriesByOwner.Find(OwnerId);
	if (!QueryIds)
	{
		return nullptr;
	}

	for (const uint64 QueryId : *QueryIds)
	{
		const UE::Navigation::Rewind::FQueryPtr* const Query = PathfindingQueries.Find(QueryId);
		if (Query && (*Query)->RecordingTime <= Time
			&& (!Current || (*Query)->RecordingTime > Current->RecordingTime
				|| ((*Query)->RecordingTime == Current->RecordingTime && (*Query)->Id > Current->Id)))
		{
			Current = Query->Get();
		}
	}

	return Current;
}

void FNavigationEventReadModel::GetPathfindingRepathChain(uint64 QueryId,
	TArray<TSharedPtr<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>>& OutQueries) const
{
	OutQueries.Reset();
	const UE::Navigation::Rewind::FQueryPtr* const Selected = PathfindingQueries.Find(QueryId);
	if (!Selected)
	{
		return;
	}
	const auto ResolveWorldId = [this](const UE::Navigation::FPathfindingRecord& Query)
	{
		const UE::Navigation::FPathfindingIdentity* const NavData = PathfindingIdentities.Find(Query.NavDataId);
		const UE::Navigation::FPathfindingIdentity* const Owner = PathfindingIdentities.Find(Query.OwnerId);
		return Query.WorldId ? Query.WorldId : NavData && NavData->WorldId ?
			NavData->WorldId : Owner ? Owner->WorldId : 0;
	};
	const uint64 SelectedQueryWorldId = ResolveWorldId(**Selected);

	for (const TPair<uint64, UE::Navigation::Rewind::FQueryPtr>& Query : PathfindingQueries)
	{
		if (Query.Key == QueryId || ((*Selected)->PathId && Query.Value->PathId == (*Selected)->PathId
			&& Query.Value->OwnerId == (*Selected)->OwnerId && ResolveWorldId(*Query.Value) == SelectedQueryWorldId
			&& Query.Value->NavDataId == (*Selected)->NavDataId
			&& Query.Value->Revision <= (*Selected)->Revision
			&& Query.Value->RecordingTime <= (*Selected)->RecordingTime))
		{
			OutQueries.Add(Query.Value);
		}
	}

	OutQueries.Sort(UE::Navigation::Rewind::QueryPrecedes);
}

TSharedPtr<const UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>
FNavigationEventReadModel::FindInferredPathfindingPreviousQuery(uint64 QueryId, uint64* OutCandidateVisits) const
{
	using namespace UE::Navigation;
	using namespace UE::Navigation::Rewind;
	if (OutCandidateVisits)
	{
		*OutCandidateVisits = 0;
	}

	const FQueryPtr* const Selected = PathfindingQueries.Find(QueryId);
	if (!Selected || (*Selected)->Kind != EPathfindingRecordKind::EngineQuery
		|| (*Selected)->RepathReason != MAX_uint8 || (*Selected)->Revision != 1
		|| !(*Selected)->OwnerId || !(*Selected)->WorldId || !(*Selected)->NavDataId || !(*Selected)->PathId)
	{
		return nullptr;
	}

	const FPathfindingRecord& Query = **Selected;
	const TArray<uint64>* const OwnerQueries = PathfindingQueriesByOwner.Find(Query.OwnerId);
	if (!OwnerQueries)
	{
		return nullptr;
	}

	// Short time and distance limits reduce accidental matches between independent requests.
	constexpr double MaximumDelay = 5.;
	constexpr double StartToleranceSquared = 100. * 100.;
	constexpr double GoalToleranceSquared = 25. * 25.;
	const auto HasCompatibleEndpoints = [](const FPathfindingRecord& Left, const FPathfindingRecord& Right)
	{
		return FVector::DistSquared(Left.Start, Right.Start) <= StartToleranceSquared
			&& FVector::DistSquared(Left.End, Right.End) <= GoalToleranceSquared;
	};
	TMap<uint64, TArray<const FPathfindingInvalidation*>> InvalidationsByPath;
	for (const TSharedPtr<const FPathfindingInvalidation, ESPMode::ThreadSafe>& Invalidation : PathfindingInvalidations)
	{
		if (Invalidation->NavDataId == Query.NavDataId && Invalidation->RecordingTime < Query.RecordingTime &&
			Query.RecordingTime - Invalidation->RecordingTime <= MaximumDelay)
		{
			InvalidationsByPath.FindOrAdd(Invalidation->PathId).Add(Invalidation.Get());
		}
	}

	TMap<uint64, uint32> LatestRevisions;
	TArray<const FPathfindingRecord*> CompetingRecords;
	for (const uint64 OtherId : *OwnerQueries)
	{
		const FQueryPtr* const Other = PathfindingQueries.Find(OtherId);
		if (Other && OtherId != QueryId && (*Other)->WorldId == Query.WorldId
			&& (*Other)->NavDataId == Query.NavDataId && (*Other)->Kind == EPathfindingRecordKind::EngineQuery
			&& (*Other)->RecordingTime <= Query.RecordingTime)
		{
			uint32& LatestPathRevision = LatestRevisions.FindOrAdd((*Other)->PathId);
			LatestPathRevision = FMath::Max(LatestPathRevision, (*Other)->Revision);
			CompetingRecords.Add(Other->Get());
		}
	}
	const FPathfindingEndpointIndex CompetingIndex(MoveTemp(CompetingRecords));
	FQueryPtr Previous;
	for (const uint64 CandidateId : *OwnerQueries)
	{
		const FQueryPtr* const Candidate = PathfindingQueries.Find(CandidateId);
		if (!Candidate || (*Candidate)->Kind != EPathfindingRecordKind::EngineQuery || !(*Candidate)->PathId
			|| (*Candidate)->PathId == Query.PathId || (*Candidate)->WorldId != Query.WorldId
			|| (*Candidate)->NavDataId != Query.NavDataId || (*Candidate)->RecordingTime >= Query.RecordingTime
			|| !HasCompatibleEndpoints(**Candidate, Query))
		{
			continue;
		}

		const TArray<const FPathfindingInvalidation*>* const Invalidations = InvalidationsByPath.Find((*Candidate)->PathId);
		if (!Invalidations)
		{
			continue;
		}
		if (LatestRevisions.FindRef((*Candidate)->PathId) > (*Candidate)->Revision)
		{
			continue;
		}
		const double LatestCompetingTime = CompetingIndex.LatestCompatibleTime(**Candidate, OutCandidateVisits);

		for (const FPathfindingInvalidation* const Invalidation : *Invalidations)
		{
			if (Invalidation->PathId != (*Candidate)->PathId || Invalidation->Revision != (*Candidate)->Revision
				|| Invalidation->NavDataId != Query.NavDataId || Invalidation->RecordingTime < (*Candidate)->RecordingTime
				|| Invalidation->RecordingTime >= Query.RecordingTime
				|| Query.RecordingTime - Invalidation->RecordingTime > MaximumDelay)
			{
				continue;
			}

			if (LatestCompetingTime < Invalidation->RecordingTime)
			{
				if (Previous && Previous->Id != CandidateId)
				{
					return nullptr;
				}

				Previous = *Candidate;
			}
		}
	}

	return Previous;
}

bool FNavigationEventReadModel::SelectPathfindingQuery(uint64 QueryId)
{
	if (QueryId && !PathfindingQueries.Contains(QueryId))
	{
		return false;
	}

	SelectedPathfindingQueryId = QueryId;
	++Revision;
	return true;
}

const UE::Navigation::FPathfindingRecord* FNavigationEventReadModel::GetSelectedPathfindingQuery(
	uint64 WorldId) const
{
	const UE::Navigation::Rewind::FQueryPtr* const Query = PathfindingQueries.Find(SelectedPathfindingQueryId);
	if (!Query)
	{
		return nullptr;
	}

	const UE::Navigation::FPathfindingIdentity* const Identity = PathfindingIdentities.Find((*Query)->NavDataId);
	const UE::Navigation::FPathfindingIdentity* const Owner = PathfindingIdentities.Find((*Query)->OwnerId);
	const uint64 QueryWorldId = (*Query)->WorldId ? (*Query)->WorldId : Identity && Identity->WorldId ?
		Identity->WorldId : Owner ? Owner->WorldId : 0;
	return !WorldId || QueryWorldId == WorldId ? Query->Get() : nullptr;
}

void FNavigationEventReadModel::GetPathfindingIssues(TArray<FNavigationPathfindingIssue>& OutIssues, double Time,
	uint64 WorldId, uint64 NavmeshObjectId, uint64* OutCandidateVisits) const
{
	FNavigationPathfindingIssueAnalysis Analysis;
	UpdatePathfindingIssues(Analysis, WorldId, NavmeshObjectId, OutCandidateVisits);
	OutIssues = Analysis.GetIssues();
	OutIssues.RemoveAll([Time](const FNavigationPathfindingIssue& Issue)
	{
		return Issue.DetectionTime > Time;
	});
}

const TArray<FNavigationPathfindingIssue>& FNavigationEventReadModel::UpdatePathfindingIssues(
	FNavigationPathfindingIssueAnalysis& Analysis, uint64 WorldId, uint64 NavmeshObjectId, uint64* OutCandidateVisits) const
{
	using namespace UE::Navigation;
	using namespace UE::Navigation::Rewind;
	using FRule = ENavigationPathfindingIssueRule;
	using FThresholds = FNavigationPathfindingThresholds;
	if (OutCandidateVisits)
	{
		*OutCandidateVisits = 0;
	}

	if (!Analysis.State)
	{
		Analysis.State = MakeUnique<FNavigationPathfindingIssueAnalysis::FState>();
	}

	FNavigationPathfindingIssueAnalysis::FState& State = *Analysis.State;
	const int32 ArrivalCount = GetPathfindingArrivalCount();
	// Every pathfind must have come through the arrival log; one added any other way makes the counts disagree.
	const bool bSameInputs = State.bValid && State.WorldId == WorldId && State.NavmeshObjectId == NavmeshObjectId
		&& State.StructureRevision == PathfindingStructureRevision && State.ArrivalsConsumed <= ArrivalCount
		&& PathfindingQueries.Num() == State.QueriesCounted + (ArrivalCount - State.ArrivalsConsumed);
	if (bSameInputs && State.ArrivalsConsumed == ArrivalCount)
	{
		return State.Issues;
	}

	const auto Matches = [this, WorldId, NavmeshObjectId](const FQueryPtr& Query)
	{
		const FPathfindingIdentity* const NavData = PathfindingIdentities.Find(Query->NavDataId);
		const FPathfindingIdentity* const Owner = PathfindingIdentities.Find(Query->OwnerId);
		const uint64 QueryWorldId = Query->WorldId ? Query->WorldId : NavData && NavData->WorldId ? NavData->WorldId :
			Owner ? Owner->WorldId : 0;
		bool bMatchesMesh = !NavmeshObjectId || (NavData && NavData->ObjectId == NavmeshObjectId);
		if (!bMatchesMesh && Query->Kind == EPathfindingRecordKind::RejectedAttempt)
		{
			const FNavigationRecordedMesh* const Mesh = FindMesh(RewindDebugger::FObjectId(NavmeshObjectId));
			bMatchesMesh = Mesh && Mesh->WorldId && QueryWorldId == Mesh->WorldId;
		}

		return (!WorldId || WorldId == QueryWorldId) && bMatchesMesh;
	};
	// Only pathfinds that arrived since the last update and follow the last analyzed one can be appended. One that
	// lands before it makes the analysis start over, as does any other structural change of the pathfinds.
	TArray<FQueryPtr> Queries;
	bool bAppend = bSameInputs;
	if (bAppend)
	{
		for (int32 ArrivalIndex = State.ArrivalsConsumed; ArrivalIndex < ArrivalCount; ++ArrivalIndex)
		{
			const FQueryPtr& Arrival = PathfindingArrivals[ArrivalIndex];
			if (!Matches(Arrival))
			{
				continue;
			}

			if (Arrival->RecordingTime < State.LastTime
				|| (Arrival->RecordingTime == State.LastTime && Arrival->Id < State.LastId))
			{
				bAppend = false;
				break;
			}

			Queries.Add(Arrival);
		}
	}

	if (bAppend)
	{
		++State.AppendUpdates;
	}
	else
	{
		State.Reset();
		++State.FullUpdates;
		Queries.Reset();
		for (const TPair<uint64, FQueryPtr>& Entry : PathfindingQueries)
		{
			if (Matches(Entry.Value))
			{
				Queries.Add(Entry.Value);
			}
		}
	}

	State.bValid = true;
	State.WorldId = WorldId;
	State.NavmeshObjectId = NavmeshObjectId;
	State.StructureRevision = PathfindingStructureRevision;
	State.ArrivalsConsumed = ArrivalCount;
	State.QueriesCounted = PathfindingQueries.Num();
	Queries.Sort(QueryPrecedes);
	if (Queries.IsEmpty())
	{
		return State.Issues;
	}

	State.AnalyzedQueries += Queries.Num();
	State.LastTime = Queries.Last()->RecordingTime;
	State.LastId = Queries.Last()->Id;
	TArray<FNavigationPathfindingIssue>& OutIssues = State.Issues;
	TMap<uint64, FStartCellFailures>& Failures = State.Failures;
	TMap<uint64, FPathfindingEndpointIndexSet>& HardFailureIndexes = State.HardFailureIndexes;
	TMap<uint64, TSet<TPair<FVector, FVector>>>& NegativeHardFailureProbes = State.NegativeHardFailureProbes;
	// The whole batch is indexed first: a match must precede the probe in time, so later records never match.
	TMap<uint64, TArray<const FPathfindingRecord*>> HardFailures;
	for (const FQueryPtr& Query : Queries)
	{
		if (Query->OwnerId && (Query->bPartial || Query->Result != static_cast<uint8>(ENavigationQueryResult::Success))
			&& (!Query->bPartial || !Query->bAllowPartial || Query->Result != static_cast<uint8>(ENavigationQueryResult::Success)))
		{
			HardFailures.FindOrAdd(Query->OwnerId).Add(Query.Get());
		}
	}

	for (TPair<uint64, TArray<const FPathfindingRecord*>>& Owner : HardFailures)
	{
		HardFailureIndexes.FindOrAdd(Owner.Key).Append(MoveTemp(Owner.Value));
	}
	const auto GetEndpointCell = [](const FVector& Position)
	{
		const auto Coordinate = [](double Value)
		{
			return FMath::FloorToInt(FMath::Clamp(Value / FThresholds::EndpointTolerance, -2147483646., 2147483646.));
		};
		return FIntVector(Coordinate(Position.X), Coordinate(Position.Y), Coordinate(Position.Z));
	};
	for (const FQueryPtr& Query : Queries)
	{
		const int32 FirstIssue = OutIssues.Num();
		if (Query->OwnerId && (Query->bPartial || Query->Result != static_cast<uint8>(ENavigationQueryResult::Success))
			&& (!Query->bPartial || !Query->bAllowPartial || Query->Result != static_cast<uint8>(ENavigationQueryResult::Success)))
		{
			NegativeHardFailureProbes.Remove(Query->OwnerId);
		}

		const FPathfindingRecordedDiagnostics& Diagnostics = Query->Diagnostics;
		if (Query->bStartNotNavigable || Query->bEndNotNavigable
			|| Diagnostics.Stage == ENavigationPathfindingStage::StartProjection
			|| Diagnostics.Stage == ENavigationPathfindingStage::EndProjection)
		{
			const bool bStart = Query->bStartNotNavigable || Diagnostics.Stage == ENavigationPathfindingStage::StartProjection;
			const TCHAR* const Endpoint = bStart ? TEXT("Start") : TEXT("Destination");
			const uint64 Polygon = bStart ? Diagnostics.StartPoly : Diagnostics.EndPoly;
			AddIssue(OutIssues, FRule::EndpointNotNavigable, Query->OwnerId, {Query->Id},
				FString::Printf(TEXT("%s: No acceptable navmesh within extent (%.1f, %.1f, %.1f); projected polygon=%llu."),
					Endpoint, Diagnostics.Extent.X, Diagnostics.Extent.Y, Diagnostics.Extent.Z, Polygon),
				FString());
			OutIssues.Last().bStartEndpoint = bStart;
			OutIssues.Last().bEndEndpoint = Query->bEndNotNavigable ||
				Diagnostics.Stage == ENavigationPathfindingStage::EndProjection;
		}

		if (Diagnostics.Stage == ENavigationPathfindingStage::NoNavigationData
			|| Query->RejectionReason == ENavigationPathfindingRejectionReason::NoNavigationData)
		{
			AddIssue(OutIssues, FRule::NoNavigationData, Query->OwnerId, {Query->Id},
				FString::Printf(TEXT("No navigation data for agent radius=%.1f height=%.1f."), Query->AgentRadius, Query->AgentHeight),
				TEXT("Check the agent configuration and navigation data registration in this world."),
				ENavigationPathfindingIssueSeverity::Error);
		}

		if (FNavigationPathfindingViewModel::HasRecordedNodeLimit(*Query))
		{
			const TSharedPtr<const UE::Navigation::FPathfindingFilterSnapshot, ESPMode::ThreadSafe>* const Filter =
				PathfindingFilters.Find(Query->FilterId);
			const uint32 Budget = Filter && *Filter ? (*Filter)->MaxSearchNodes : 0;
			const FString Reason = Budget ? FString::Printf(TEXT("The search reached its node budget=%u."), Budget) :
				FString(TEXT("The recorded search status reports that the node limit was reached."));
			AddIssue(OutIssues, FRule::OutOfNodes, Query->OwnerId, {Query->Id}, Reason, FString());
		}

		if (Query->OwnerId && (Query->bPartial || Query->Result != static_cast<uint8>(ENavigationQueryResult::Success)))
		{
			const FIntVector StartCell = GetEndpointCell(Query->Start);
			const FIntVector EndCell = GetEndpointCell(Query->End);
			FStartCellFailures& OwnerFailures = Failures.FindOrAdd(Query->OwnerId);
			FRecentFailures& Current = OwnerFailures.FindOrAdd(StartCell).FindOrAdd(EndCell);
			Current.Records.Add(Query.Get());

			TArray<FRecentFailures*> Candidates;
			TArray<const FPathfindingRecord*> RepeatedRecords;
			bool bWarningCoolingDown = false;
			bool bInformationCoolingDown = false;
			const auto HasMatchingEndpoints = [&Query, OutCandidateVisits](const FPathfindingRecord& Previous)
			{
				if (OutCandidateVisits)
				{
					++*OutCandidateVisits;
				}

				return FVector::DistSquared(Previous.Start, Query->Start) <= FMath::Square(FThresholds::EndpointTolerance)
					&& FVector::DistSquared(Previous.End, Query->End) <= FMath::Square(FThresholds::EndpointTolerance);
			};
			for (int32 StartX = -1; StartX <= 1; ++StartX)
			{
				for (int32 StartY = -1; StartY <= 1; ++StartY)
				{
					for (int32 StartZ = -1; StartZ <= 1; ++StartZ)
					{
						FEndCellFailures* const EndCells = OwnerFailures.Find(StartCell + FIntVector(StartX, StartY, StartZ));
						if (!EndCells)
						{
							continue;
						}
						for (int32 EndX = -1; EndX <= 1; ++EndX)
						{
							for (int32 EndY = -1; EndY <= 1; ++EndY)
							{
								for (int32 EndZ = -1; EndZ <= 1; ++EndZ)
								{
									FRecentFailures* const Recent = EndCells->Find(EndCell + FIntVector(EndX, EndY, EndZ));
									if (!Recent)
									{
										continue;
									}
									while (Recent->First < Recent->Records.Num()
										&& Query->RecordingTime - Recent->Records[Recent->First]->RecordingTime > FThresholds::RepeatedFailureWindow)
									{
										++Recent->First;
									}

									Recent->Issues.RemoveAll([&Query](const FRepeatedIssue& Previous)
									{
										return Query->RecordingTime - Previous.Query->RecordingTime > FThresholds::RepeatedFailureWindow;
									});
									for (const FRepeatedIssue& Previous : Recent->Issues)
									{
										if (HasMatchingEndpoints(*Previous.Query))
										{
											bWarningCoolingDown |= !Previous.bInformation;
											bInformationCoolingDown |= Previous.bInformation;
										}
									}

									Candidates.Add(Recent);
								}
							}
						}
					}
				}
			}
			bool bNeedsRecords = !bWarningCoolingDown;
			if (bNeedsRecords && bInformationCoolingDown)
			{
				TSet<TPair<FVector, FVector>>& NegativeProbes = NegativeHardFailureProbes.FindOrAdd(Query->OwnerId);
				const TPair<FVector, FVector> Endpoints(Query->Start, Query->End);
				bNeedsRecords = !NegativeProbes.Contains(Endpoints);
				if (bNeedsRecords)
				{
					const FPathfindingEndpointIndexSet* const Index = HardFailureIndexes.Find(Query->OwnerId);
					bNeedsRecords = Index && Index->HasMatch(*Query, OutCandidateVisits);
					if (!bNeedsRecords)
					{
						// Chronological probes stay negative until another hard failure becomes eligible.
						NegativeProbes.Add(Endpoints);
					}
				}
			}

			if (bNeedsRecords)
			{
				for (const FRecentFailures* Recent : Candidates)
				{
					for (int32 Index = Recent->First; Index < Recent->Records.Num(); ++Index)
					{
						if (HasMatchingEndpoints(*Recent->Records[Index]))
						{
							RepeatedRecords.Add(Recent->Records[Index]);
						}
					}
				}

				RepeatedRecords.Sort([](const FPathfindingRecord& Left, const FPathfindingRecord& Right)
				{
					return Left.RecordingTime != Right.RecordingTime ? Left.RecordingTime < Right.RecordingTime : Left.Id < Right.Id;
				});
				TArray<uint64> Repeated;
				bool bOnlyAllowedPartial = true;
				for (const FPathfindingRecord* Previous : RepeatedRecords)
				{
					Repeated.Add(Previous->Id);
					bOnlyAllowedPartial &= Previous->bPartial && Previous->bAllowPartial
						&& Previous->Result == static_cast<uint8>(ENavigationQueryResult::Success);
				}
				if ((!bOnlyAllowedPartial || !bInformationCoolingDown) && Repeated.Num() >= FThresholds::RepeatedFailureCount)
				{
					AddIssue(OutIssues, FRule::RepeatedFailure, Query->OwnerId, MoveTemp(Repeated),
						FString::Printf(TEXT("This owner repeats failing pathfinds with endpoints within %.1f cm in %.1f seconds."),
							FThresholds::EndpointTolerance, FThresholds::RepeatedFailureWindow),
						FString());
					Current.Issues.Add({Query.Get(), bOnlyAllowedPartial});
					OutIssues.Last().Severity = ENavigationPathfindingIssueSeverity::Information;
				}
			}
		}

		for (int32 IssueIndex = FirstIssue; IssueIndex < OutIssues.Num(); ++IssueIndex)
		{
			OutIssues[IssueIndex].DetectionTime = FMath::Max(OutIssues[IssueIndex].DetectionTime, Query->RecordingTime);
		}
	}

	return State.Issues;
}

void FNavigationEventReadModel::BuildPathfindingSegments(uint64 QueryId,
	TArray<FNavigationPathfindingSegment>& OutSegments) const
{
	using namespace UE::Navigation;
	OutSegments.Reset();
	const Rewind::FQueryPtr* const Found = PathfindingQueries.Find(QueryId);
	if (!Found)
	{
		return;
	}

	const FPathfindingRecord& Query = **Found;
	const FPathfindingRecordedDiagnostics& Diagnostics = Query.Diagnostics;
	TArray<FPathfindingPoint> UnpackedPoints;
	const TConstArrayView<FPathfindingPoint> Points = Query.IsPointsPacked()
		? (UnpackPathfindingPoints(Query, UnpackedPoints), TConstArrayView<FPathfindingPoint>(UnpackedPoints))
		: TConstArrayView<FPathfindingPoint>(Query.Points);
	FUnpackedPathfindingCorridor UnpackedCorridor;
	if (Diagnostics.IsCorridorPacked())
	{
		UnpackPathfindingCorridor(Diagnostics, UnpackedCorridor);
	}
	const TArray<uint64>& Corridor = Diagnostics.IsCorridorPacked() ? UnpackedCorridor.Corridor : Diagnostics.Corridor;
	const TArray<double>& CorridorCosts = Diagnostics.IsCorridorPacked() ? UnpackedCorridor.CorridorCosts : Diagnostics.CorridorCosts;
	int32 PreviousCorridorIndex = 0;
	for (int32 PointIndex = 0; PointIndex + 1 < Points.Num(); ++PointIndex)
	{
		const FPathfindingPoint& Start = Points[PointIndex];
		const FPathfindingPoint& End = Points[PointIndex + 1];
		FNavigationPathfindingSegment& Segment = OutSegments.AddDefaulted_GetRef();
		Segment.Index = PointIndex;
		Segment.Start = Start.Location;
		Segment.End = End.Location;
		Segment.Length = FVector::Dist(Start.Location, End.Location);
		Segment.LinkId = Start.Link;
		Segment.bIsNavLink = Start.Link != 0 || FNavMeshNodeFlags(Start.Flags).IsNavLink();
		int32 First = INDEX_NONE;
		int32 Last = INDEX_NONE;
		for (int32 CorridorIndex = PreviousCorridorIndex; CorridorIndex < Corridor.Num(); ++CorridorIndex)
		{
			if (First == INDEX_NONE && Corridor[CorridorIndex] == Start.Polygon)
			{
				First = CorridorIndex;
			}

			if (First != INDEX_NONE && Corridor[CorridorIndex] == End.Polygon)
			{
				Last = CorridorIndex;
				break;
			}
		}

		if (First != INDEX_NONE && Last == INDEX_NONE && End.Polygon == 0 && PointIndex + 2 == Points.Num())
		{
			Last = Corridor.Num() - 1;
		}

		if (First != INDEX_NONE && Last >= First)
		{
			for (int32 CorridorIndex = First; CorridorIndex <= Last; ++CorridorIndex)
			{
				Segment.CrossedPolygons.Add(Corridor[CorridorIndex]);
			}

			if (CorridorCosts.Num() == Corridor.Num())
			{
				double Cost = 0.;
				const int32 CostFirst = PointIndex == 0 ? First : FMath::Max(First, PreviousCorridorIndex + 1);
				for (int32 CorridorIndex = CostFirst; CorridorIndex <= Last; ++CorridorIndex)
				{
					Cost += CorridorCosts[CorridorIndex];
				}

				Segment.LegCost = Cost;
			}

			PreviousCorridorIndex = Last;
		}
	}
}

void FNavigationEventReadModel::BuildPathfindingItemContext(uint64 QueryId, FNavigationPathfindingItemContext& OutContext)
{
	OutContext = {};
	const UE::Navigation::Rewind::FQueryPtr* const Found = PathfindingQueries.Find(QueryId);
	if (!Found)
	{
		return;
	}
	const UE::Navigation::FPathfindingRecord& Query = **Found;
	StateModel.ReadAt(Query.RecordingTime, 1., OutContext.State);
	UE::Navigation::FUnpackedPathfindingCorridor UnpackedCorridor;
	if (Query.Diagnostics.IsCorridorPacked())
	{
		UE::Navigation::UnpackPathfindingCorridor(Query.Diagnostics, UnpackedCorridor);
	}
	const TArray<uint64>& Corridor = Query.Diagnostics.IsCorridorPacked() ? UnpackedCorridor.Corridor : Query.Diagnostics.Corridor;
	for (int32 Index = 0; Index < Corridor.Num(); ++Index)
	{
		OutContext.CorridorIndices.FindOrAdd(Corridor[Index], Index);
	}
	TArray<UE::Navigation::FPathfindingPoint> UnpackedPoints;
	const TConstArrayView<UE::Navigation::FPathfindingPoint> Points = Query.IsPointsPacked()
		? (UE::Navigation::UnpackPathfindingPoints(Query, UnpackedPoints), TConstArrayView<UE::Navigation::FPathfindingPoint>(UnpackedPoints))
		: TConstArrayView<UE::Navigation::FPathfindingPoint>(Query.Points);
	for (const UE::Navigation::FPathfindingPoint& Point : Points)
	{
		if (Point.Link || FNavMeshNodeFlags(Point.Flags).IsNavLink())
		{
			OutContext.LinkPreviousPolygons.Add(Point.Polygon);
		}
	}
	const UE::Navigation::FPathfindingIdentity* const NavData = PathfindingIdentities.Find(Query.NavDataId);
	const FNavigationCursorMesh* const Mesh = NavData ? OutContext.State.Meshes.Find(NavData->ObjectId) : nullptr;
	if (Mesh && !Mesh->bRemoved)
	{
		for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh->Tiles)
		{
			if (!Tile.Value.HasCurrentPolygons() || !Mesh->IsTileGeometryVisible(Tile.Key))
			{
				continue;
			}
			const FNavigationTilePolygons& Polygons = *Tile.Value.Polygons;
			for (int32 Index = 0; Index < Polygons.Areas.Num(); ++Index)
			{
				OutContext.PolygonTiles.Add(Polygons.PolyRefBase + Index, &Polygons);
			}
		}
	}
}

TArray<FNavigationEventReadModel::FPathTileCoverage> FNavigationEventReadModel::GetPathTileCoverage(int32 MaxQueries)
{
	TArray<FPathTileCoverage> Result;
	TArray<TPair<double, uint64>> Newest;
	for (const TPair<uint64, UE::Navigation::Rewind::FQueryPtr>& Query : PathfindingQueries)
	{
		Newest.Add({Query.Value->RecordingTime, Query.Key});
	}
	Newest.Sort([](const TPair<double, uint64>& Left, const TPair<double, uint64>& Right)
	{
		return Left.Key > Right.Key;
	});
	for (const TPair<double, uint64>& Entry : Newest)
	{
		if (Result.Num() >= MaxQueries)
		{
			break;
		}

		FNavigationPathfindingItemContext Context;
		BuildPathfindingItemContext(Entry.Value, Context);
		Result.Add(GetPathTileCoverage(Entry.Value, Context));
	}

	return Result;
}

FNavigationEventReadModel::FPathTileCoverage FNavigationEventReadModel::GetPathTileCoverage(uint64 QueryId,
	const FNavigationPathfindingItemContext& Context) const
{
	FPathTileCoverage Coverage;
	const UE::Navigation::Rewind::FQueryPtr* const Found = PathfindingQueries.Find(QueryId);
	if (!Found)
	{
		return Coverage;
	}

	const UE::Navigation::FPathfindingRecord& Query = **Found;
	Coverage.QueryId = QueryId;
	Coverage.RecordingTime = Query.RecordingTime;
	// A drop covers the pathfinds that requested the tile between its first and its last request.
	const UE::Navigation::FPathfindingIdentity* const NavData = PathfindingIdentities.Find(Query.NavDataId);
	TArray<const FNavigationPathTileDrop*> Drops;
	for (const TSharedPtr<const FNavigationPathTileDrop>& Drop : PathTileDrops)
	{
		if (NavData && Drop->NavDataId == NavData->ObjectId && Drop->FirstRequestTime <= Query.RecordingTime
			&& Query.RecordingTime <= Drop->LastRequestTime)
		{
			Drops.Add(Drop.Get());
		}
	}

	// Snapshots hold ground polygons only; a link polygon counts as recorded when a recorded link matches its traversal,
	// as in the drawn corridor.
	TSet<const FNavigationTilePolygons*> RecordedTiles;
	for (const TPair<uint64, const FNavigationTilePolygons*>& Polygon : Context.PolygonTiles)
	{
		RecordedTiles.Add(Polygon.Value);
	}

	TMap<uint64, const FNavigationTilePolygons*> RecordedLinkPolygons;
	TArray<UE::Navigation::FPathfindingPoint> UnpackedPoints;
	const TConstArrayView<UE::Navigation::FPathfindingPoint> Points = Query.IsPointsPacked()
		? (UE::Navigation::UnpackPathfindingPoints(Query, UnpackedPoints), TConstArrayView<UE::Navigation::FPathfindingPoint>(UnpackedPoints))
		: TConstArrayView<UE::Navigation::FPathfindingPoint>(Query.Points);
	for (const FNavigationTilePolygons* const Polygons : RecordedTiles)
	{
		for (const FNavigationRecordedLink& Link : Polygons->Links)
		{
			for (int32 PointIndex = 0; PointIndex + 1 < Points.Num(); ++PointIndex)
			{
				const UE::Navigation::FPathfindingPoint& Point = Points[PointIndex];
				if ((Point.Link || FNavMeshNodeFlags(Point.Flags).IsNavLink()) && Context.CorridorIndices.Contains(Point.Polygon)
					&& FNavigationPathfindingDrawData::IsLinkTraversal(Link, Point.Link, Point.Location,
						Points[PointIndex + 1].Location))
				{
					RecordedLinkPolygons.FindOrAdd(Point.Polygon, Polygons);
				}
			}
		}
	}

	TSet<const FNavigationTilePolygons*> Tiles;
	for (const TPair<uint64, int32>& Polygon : Context.CorridorIndices)
	{
		++Coverage.CorridorPolygons;
		if (const FNavigationTilePolygons* const* const Tile = Context.PolygonTiles.Find(Polygon.Key))
		{
			++Coverage.CoveredPolygons;
			Tiles.Add(*Tile);
			continue;
		}

		if (const FNavigationTilePolygons* const* Tile = RecordedLinkPolygons.Find(Polygon.Key))
		{
			++Coverage.CoveredPolygons;
			Tiles.Add(*Tile);
			continue;
		}

		for (const FNavigationPathTileDrop* const Drop : Drops)
		{
			if (Drop->TileRefs.Contains(Polygon.Key & ~Drop->PolyRefMask))
			{
				++Coverage.DroppedPolygons;
				Coverage.MaxWaitSeconds = FMath::Max(Coverage.MaxWaitSeconds, Drop->MaxWaitSeconds);
				break;
			}
		}
	}

	Coverage.CoveredTiles = Tiles.Num();

	return Coverage;
}

FNavigationPathfindingItemExplanation FNavigationEventReadModel::ExplainPathfindingItem(
	uint64 QueryId, uint64 ItemId, ENavigationPathfindingItemKind Kind, int32 LinkIndex,
	const FNavigationPathfindingItemContext* Context, const FNavigationPathfindingTarget* Target)
{
	using namespace UE::Navigation;
	FNavigationPathfindingItemExplanation Explanation;
	const Rewind::FQueryPtr* const Found = PathfindingQueries.Find(QueryId);
	if (!Found)
	{
		Explanation.Reason = TEXT("Pathfind is not in retained history.");
		return Explanation;
	}

	Explanation.bQueryFound = true;
	const FPathfindingRecord& Query = **Found;
	const FPathfindingIdentity* const NavData = PathfindingIdentities.Find(Query.NavDataId);
	FNavigationCursorState LocalState;
	if (!Context)
	{
		StateModel.ReadAt(Query.RecordingTime, 1., LocalState);
	}
	const FNavigationCursorState& State = Context ? Context->State : LocalState;
	const FNavigationCursorMesh* const Mesh = NavData ? State.Meshes.Find(NavData->ObjectId) : nullptr;
	TSharedPtr<const FNavigationPathfindingDrawData> DrawData;
	if (Kind == ENavigationPathfindingItemKind::Link && LinkIndex != INDEX_NONE)
	{
		DrawData = FNavigationPathfindingDrawData::Build(*this, {GetSessionGeneration(), QueryId}, 0.);
	}
	const FNavigationRecordedLink* LinkGeometry = Kind == ENavigationPathfindingItemKind::Link
		&& DrawData && DrawData->Links.IsValidIndex(LinkIndex) && DrawData->Links[LinkIndex].Id == ItemId
		&& (!Target || Target->MatchesLink(DrawData->Links[LinkIndex])) ?
		&DrawData->Links[LinkIndex] : nullptr;
	const bool bIndexedGeometry = LinkGeometry != nullptr;
	if (Kind == ENavigationPathfindingItemKind::Link && Mesh && !Mesh->bRemoved)
	{
		int32 LinkInstances = 0;
		for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh->Tiles)
		{
			if (Tile.Value.HasCurrentPolygons() && Mesh->IsTileGeometryVisible(Tile.Key))
			{
				for (const FNavigationRecordedLink& Link : Tile.Value.Polygons->Links)
				{
					if ((ItemId || (Target && Target->LinkInstance.IsSet())) && Link.Id == ItemId
						&& (!Target || Target->MatchesLink(Link)))
					{
						++LinkInstances;
						if ((LinkIndex == INDEX_NONE || (Target && Target->LinkInstance.IsSet())) && LinkInstances == 1)
						{
							LinkGeometry = &Link;
						}
					}
				}
			}
		}
		if (LinkInstances > 1 && !bIndexedGeometry)
		{
			Explanation.Reason = TEXT("Several recorded links share this id; the link instance is unknown.");
			return Explanation;
		}
	}
	uint64 PolygonRef = Kind == ENavigationPathfindingItemKind::Polygon ? ItemId : 0;
	if (Kind == ENavigationPathfindingItemKind::Link && Target && Target->LinkInstance.IsSet() && !LinkGeometry)
	{
		Explanation.Reason = TEXT("The selected link instance has no available recorded geometry.");
		return Explanation;
	}
	TArray<FPathfindingPoint> UnpackedPoints;
	const TConstArrayView<FPathfindingPoint> Points = Query.IsPointsPacked()
		? (UnpackPathfindingPoints(Query, UnpackedPoints), TConstArrayView<FPathfindingPoint>(UnpackedPoints))
		: TConstArrayView<FPathfindingPoint>(Query.Points);
	FUnpackedPathfindingCorridor UnpackedCorridor;
	if (Query.Diagnostics.IsCorridorPacked())
	{
		UnpackPathfindingCorridor(Query.Diagnostics, UnpackedCorridor);
	}
	const TArray<uint64>& Corridor = Query.Diagnostics.IsCorridorPacked() ? UnpackedCorridor.Corridor : Query.Diagnostics.Corridor;
	const TArray<uint8>& CorridorAreas = Query.Diagnostics.IsCorridorPacked() ? UnpackedCorridor.CorridorAreas : Query.Diagnostics.CorridorAreas;
	const TArray<uint16>& CorridorFlags = Query.Diagnostics.IsCorridorPacked() ? UnpackedCorridor.CorridorFlags : Query.Diagnostics.CorridorFlags;
	if (Kind == ENavigationPathfindingItemKind::Link)
	{
		int32 MatchingPoint = INDEX_NONE;
		const int32 SelectedPoint = Target ? Target->TraversalPointIndex : INDEX_NONE;
		for (int32 PointIndex = 0; PointIndex < Points.Num(); ++PointIndex)
		{
			const FPathfindingPoint& Point = Points[PointIndex];
			const bool bHasLinkEvidence = Point.Link || (FNavMeshNodeFlags(Point.Flags).IsNavLink()
				&& (LinkGeometry || SelectedPoint != INDEX_NONE));
			if (bHasLinkEvidence && (SelectedPoint == INDEX_NONE || SelectedPoint == PointIndex)
				&& Point.Link == ItemId && (!LinkGeometry || (Points.IsValidIndex(PointIndex + 1)
				&& FNavigationPathfindingDrawData::IsLinkTraversal(*LinkGeometry, ItemId, Point.Location, Points[PointIndex + 1].Location))))
			{
				if (MatchingPoint != INDEX_NONE)
				{
					Explanation.Reason = TEXT("Several path traversals share this link; the selected traversal is unknown.");
					return Explanation;
				}

				MatchingPoint = PointIndex;
			}
		}

		if (MatchingPoint != INDEX_NONE)
		{
			PolygonRef = Points[MatchingPoint].Polygon;
			Explanation.bInCorridor = true;
			Explanation.EnteredThroughLink = true;
		}
	}

	const int32* const CachedIndex = Context ? Context->CorridorIndices.Find(PolygonRef) : nullptr;
	Explanation.CorridorIndex = PolygonRef ? Context ? CachedIndex ? *CachedIndex : INDEX_NONE :
		Corridor.Find(PolygonRef) : INDEX_NONE;
	Explanation.bInCorridor |= Explanation.CorridorIndex != INDEX_NONE;
	Explanation.bCorridorMembershipKnown = Explanation.bInCorridor
		|| (!Corridor.IsEmpty()
			&& (Kind == ENavigationPathfindingItemKind::Polygon || LinkGeometry));
	if (CorridorAreas.IsValidIndex(Explanation.CorridorIndex))
	{
		Explanation.Area = CorridorAreas[Explanation.CorridorIndex];
	}

	if (Explanation.CorridorIndex != INDEX_NONE && !Explanation.EnteredThroughLink.IsSet())
	{
		bool bThroughLink = Context && Explanation.CorridorIndex > 0
			&& Context->LinkPreviousPolygons.Contains(Corridor[Explanation.CorridorIndex - 1]);
		if (!Context)
		{
			for (int32 PointIndex = 0; PointIndex < Points.Num(); ++PointIndex)
			{
				const FPathfindingPoint& Point = Points[PointIndex];
				if ((Point.Link || FNavMeshNodeFlags(Point.Flags).IsNavLink())
					&& Explanation.CorridorIndex > 0
					&& Point.Polygon == Corridor[Explanation.CorridorIndex - 1])
				{
					bThroughLink = true;
				}
			}

		}
		Explanation.EnteredThroughLink = bThroughLink;
	}

	TOptional<uint16> PolygonFlags;
	if (Query.Diagnostics.bHasCorridorFlags && CorridorFlags.IsValidIndex(Explanation.CorridorIndex))
	{
		PolygonFlags = CorridorFlags[Explanation.CorridorIndex];
	}

	const bool bReadPolygonSnapshot = !Explanation.bInCorridor;
	if (Context && Kind == ENavigationPathfindingItemKind::Polygon)
	{
		if (const FNavigationTilePolygons* const* Tile = bReadPolygonSnapshot ? Context->PolygonTiles.Find(PolygonRef) : nullptr)
		{
			const int32 PolygonIndex = static_cast<int32>(PolygonRef - (*Tile)->PolyRefBase);
			Explanation.Area = (*Tile)->Areas[PolygonIndex];
			if ((*Tile)->Flags.IsValidIndex(PolygonIndex))
			{
				PolygonFlags = (*Tile)->Flags[PolygonIndex];
			}
		}
	}
	else if (Mesh && !Mesh->bRemoved)
	{
		for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh->Tiles)
		{
			const TSharedPtr<const FNavigationTilePolygons>& Polygons = Tile.Value.Polygons;
			if (!Polygons || !Mesh->IsTileGeometryVisible(Tile.Key)
				|| Tile.Value.PolygonTime < Tile.Value.LastRebuilt || Tile.Value.State == ENavigationTileState::Removed)
			{
				continue;
			}

			if (bReadPolygonSnapshot && PolygonRef >= Polygons->PolyRefBase
				&& PolygonRef - Polygons->PolyRefBase < static_cast<uint64>(Polygons->Areas.Num()))
			{
				const int32 PolygonIndex = static_cast<int32>(PolygonRef - Polygons->PolyRefBase);
				Explanation.Area = Polygons->Areas[PolygonIndex];
				if (Polygons->Flags.IsValidIndex(PolygonIndex))
				{
					PolygonFlags = Polygons->Flags[PolygonIndex];
				}
			}

			if (bReadPolygonSnapshot && Kind == ENavigationPathfindingItemKind::Link && !Explanation.Area.IsSet())
			{
				for (const FNavigationRecordedLink& Link : Polygons->Links)
				{
					if (ItemId && Link.Id == ItemId && (!LinkGeometry || Link == *LinkGeometry))
					{
						Explanation.Area = Link.Area;
					}
				}
			}
		}
	}

	const TSharedPtr<const UE::Navigation::FPathfindingFilterSnapshot, ESPMode::ThreadSafe>* const Filter = PathfindingFilters.Find(Query.FilterId);
	if (Explanation.Area.IsSet() && Filter && Explanation.Area.GetValue() < UE_ARRAY_COUNT((*Filter)->AreaCosts))
	{
		const uint8 Area = Explanation.Area.GetValue();
		Explanation.AreaCost = (*Filter)->AreaCosts[Area];
		Explanation.EnteringCost = (*Filter)->EnteringCosts[Area];
		if ((*Filter)->bHasRecastFilter && !(*Filter)->bIsVirtualFilter)
		{
			const bool bExcludedByCost = Explanation.AreaCost.GetValue() >= DT_UNWALKABLE_POLY_COST
				|| Explanation.EnteringCost.GetValue() >= DT_UNWALKABLE_POLY_COST;
			if (bExcludedByCost || PolygonFlags.IsSet())
			{
				Explanation.ExcludedByFilter = bExcludedByCost
					|| !(PolygonFlags.GetValue() & (*Filter)->IncludeFlags)
					|| (PolygonFlags.GetValue() & (*Filter)->ExcludeFlags) != 0;
			}
		}
	}

	if (Explanation.bInCorridor && !Explanation.ExcludedByFilter.IsSet())
	{
		Explanation.ExcludedByFilter = false;
	}

	Explanation.Reason = Explanation.ExcludedByFilter.IsSet() ?
		TEXT("Uses pathfind-time corridor, filter values and matching historical polygon references.") :
		TEXT("Exclusion is unknown: matching historical geometry or a complete non-virtual filter snapshot was not recorded.");
	return Explanation;
}

void FNavigationEventReadModel::FindPathfindingDirtyRelationships(uint64 QueryId,
	TArray<FNavigationPathfindingDirtyRelationship>& OutRelationships) const
{
	OutRelationships.Reset();
	const TSharedPtr<const TraceServices::IAnalysisSession> Session = AnalysisSession.Pin();
	const FNavigationTilesProvider* Provider = nullptr;
	if (Session)
	{
		TraceServices::FAnalysisSessionReadScope SessionRead(*Session);
		Provider = Session->ReadProvider<FNavigationTilesProvider>("NavigationTilesProvider");
	}
	if (Provider)
	{
		TraceServices::FProviderReadScopeLock Scope(*Provider);
		Provider->FindPathfindingDirtyRelationships(QueryId, OutRelationships);
	}
}

void FNavigationEventReadModel::FindDirtyPathfindingRelationships(uint64 DirtyEventIndex,
	TArray<FNavigationPathfindingDirtyRelationship>& OutRelationships) const
{
	OutRelationships.Reset();
	const TSharedPtr<const TraceServices::IAnalysisSession> Session = AnalysisSession.Pin();
	const FNavigationTilesProvider* Provider = nullptr;
	if (Session)
	{
		TraceServices::FAnalysisSessionReadScope SessionRead(*Session);
		Provider = Session->ReadProvider<FNavigationTilesProvider>("NavigationTilesProvider");
	}
	if (Provider)
	{
		TraceServices::FProviderReadScopeLock Scope(*Provider);
		Provider->FindDirtyPathfindingRelationships(DirtyEventIndex, OutRelationships);
	}
}

void FNavigationEventReadModel::CollectPathfindingDump(double Time, TArray<FString>& OutLines) const
{
	using namespace UE::Navigation::Rewind;
	OutLines.Add(FString::Printf(TEXT("PathfindSummary pathfinds=%llu failed=%llu partial=%llu selected=%llu retained=%d"),
		PathfindingTotals.Queries, PathfindingTotals.Failed, PathfindingTotals.Partial,
		SelectedPathfindingQueryId, PathfindingQueries.Num()));
	TArray<uint64> Owners;
	PathfindingCountsByOwner.GetKeys(Owners);
	Owners.Sort();
	for (const uint64 OwnerId : Owners)
	{
		const FNavigationPathfindingCounts& Counts = PathfindingCountsByOwner[OwnerId];
		const UE::Navigation::FPathfindingIdentity* const Identity = PathfindingIdentities.Find(OwnerId);
		const FString DisplayName = Identity ? Identity->DisplayName : FString(TEXT("Unowned or unresolved"));
		const UE::Navigation::FPathfindingRecord* const Current = FindCurrentPathfindingQuery(OwnerId, Time);
		TArray<FQueryPtr> Chain;
		if (Current)
		{
			GetPathfindingRepathChain(Current->Id, Chain);
		}

		OutLines.Add(FString::Printf(TEXT("PathfindOwner owner=%llu name=\"%s\" pathfinds=%llu failed=%llu partial=%llu time=%.6f current=%llu chain=%d"),
			OwnerId, *DisplayName, Counts.Queries, Counts.Failed, Counts.Partial, Time, Current ? Current->Id : 0, Chain.Num()));
	}

	TArray<FNavigationPathfindingIssue> Issues;
	GetPathfindingIssues(Issues, Time);
	for (const FNavigationPathfindingIssue& Issue : Issues)
	{
		TArray<FString> QueryIds;
		for (const uint64 QueryId : Issue.QueryIds)
		{
			QueryIds.Add(LexToString(QueryId));
		}
		OutLines.Add(FString::Printf(TEXT("PathfindIssue rule=%u severity=%u owner=%llu pathfinds=%d pathfind_ids=[%s] reason=\"%s\" advice=\"%s\""),
			static_cast<uint8>(Issue.Rule), static_cast<uint8>(Issue.Severity), Issue.OwnerId,
			Issue.QueryIds.Num(), *FString::Join(QueryIds, TEXT(",")), *Issue.Reason, *Issue.Advice));
	}

	TArray<FNavigationPathfindingSegment> Segments;
	const FQueryPtr Selected = PathfindingQueries.FindRef(SelectedPathfindingQueryId);
	if (Selected && Selected->RecordingTime <= Time)
	{
		BuildPathfindingSegments(SelectedPathfindingQueryId, Segments);
		OutLines.Add(FString::Printf(TEXT("PathfindRecord id=%llu kind=%d owner=%llu no_solve=%d reason=%d caller_result=\"%s\" start=%s end=%s"),
			Selected->Id, static_cast<int32>(Selected->Kind), Selected->OwnerId,
			Selected->Kind == UE::Navigation::EPathfindingRecordKind::RejectedAttempt,
			static_cast<int32>(Selected->RejectionReason), *Selected->GetCallerResultLabel(),
			*Selected->Start.ToCompactString(), *Selected->End.ToCompactString()));
		TArray<UE::Navigation::FPathfindingPoint> UnpackedPoints;
		const TConstArrayView<UE::Navigation::FPathfindingPoint> SelectedPoints = Selected->IsPointsPacked()
			? (UE::Navigation::UnpackPathfindingPoints(*Selected, UnpackedPoints), TConstArrayView<UE::Navigation::FPathfindingPoint>(UnpackedPoints))
			: TConstArrayView<UE::Navigation::FPathfindingPoint>(Selected->Points);
		constexpr int32 PointLimit = 16;
		for (int32 PointIndex = 0; PointIndex < SelectedPoints.Num(); ++PointIndex)
		{
			if (PointIndex >= PointLimit && PointIndex + 1 != SelectedPoints.Num())
			{
				continue;
			}

			const UE::Navigation::FPathfindingPoint& Point = SelectedPoints[PointIndex];
			OutLines.Add(FString::Printf(
				TEXT("PathfindPoint pathfind=%llu index=%d position=%s polygon=%llu link=%llu flags=%u"),
				Selected->Id, PointIndex, *Point.Location.ToCompactString(), Point.Polygon, Point.Link, Point.Flags));
		}
		OutLines.Add(FString::Printf(TEXT("PathfindPointSamples pathfind=%llu total=%d first_limit=%d includes_last=1"),
			Selected->Id, SelectedPoints.Num(), PointLimit));
	}
	for (const FNavigationPathfindingSegment& Segment : Segments)
	{
		OutLines.Add(FString::Printf(TEXT("PathfindSegment pathfind=%llu segment=%d length=%.3f leg_cost_known=%d leg_cost=%.3f polygons=%d link=%llu is_link=%d"),
			SelectedPathfindingQueryId, Segment.Index, Segment.Length, Segment.LegCost.IsSet(),
			Segment.LegCost.Get(0.), Segment.CrossedPolygons.Num(), Segment.LinkId, Segment.bIsNavLink));
	}

	TArray<FNavigationPathfindingDirtyRelationship> Relationships;
	FindPathfindingDirtyRelationships(SelectedPathfindingQueryId, Relationships);
	for (const FNavigationPathfindingDirtyRelationship& Relationship : Relationships)
	{
		if (!Selected || Selected->RecordingTime > Time || Relationship.DirtyTime > Time
			|| (Relationship.InvalidationTime.IsSet() && Relationship.InvalidationTime.GetValue() > Time))
		{
			continue;
		}

		OutLines.Add(FString::Printf(TEXT("PathfindDirty pathfind=%llu dirty=%llu kind=%u invalidated_at=%.6f"),
			Relationship.QueryId, Relationship.DirtyEventIndex,
			static_cast<uint8>(Relationship.Kind), Relationship.InvalidationTime.Get(-1.)));
	}
}
