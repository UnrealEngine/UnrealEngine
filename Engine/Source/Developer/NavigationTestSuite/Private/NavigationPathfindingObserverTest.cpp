// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "NavigationPathfindingObserver.h"

namespace UE::Navigation::PathfindingObserverTest
{

class FRegistrationGateObserver final : public INavigationPathfindingObserver
{
public:
	virtual void OnQueryFinished(const FNavigationPathfindingObservation&, const FPathFindingResult&) override
	{
	}
};

}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingObserver_RegistrationGate,
	"System.Navigation.PathfindingObserver.RegistrationGate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingObserver_RegistrationGate::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsPathfindingObserved())
	{
		AddInfo(TEXT("Skipped: another pathfinding observer is registered."));
		return true;
	}

	PathfindingObserverTest::FRegistrationGateObserver Observer;
	const bool bRegistered = RegisterPathfindingObserver(Observer);
#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
	TestTrue(TEXT("Registration succeeds with tracing enabled"), bRegistered);
	TestTrue(TEXT("The observer gate is open"), IsPathfindingObserved());
#else
	TestFalse(TEXT("Registration fails with tracing disabled"), bRegistered);
	TestFalse(TEXT("The observer gate stays closed"), IsPathfindingObserved());
#endif
	UnregisterPathfindingObserver(Observer);
	return !HasAnyErrors();
}

#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED

#include "Async/Async.h"
#include "HAL/CriticalSection.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "NavigationDebugObserver.h"
#include "NavAreas/NavArea_Default.h"
#include "NavAreas/NavArea_Null.h"
#include "NavMesh/NavMeshPath.h"
#include "NavMesh/RecastNavMeshGenerator.h"
#include "NavMeshSuiteTestWorld.h"
#include "NavMeshTestWorld.h"

#include <atomic>

using UE::Navigation::NavMeshTestUtils::FNavMeshSuiteTestWorld;
using UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment;

namespace UE::Navigation::PathfindingObserverTest
{

constexpr double WaitSeconds = 10.;

FNavMeshSuiteTestWorld SuiteWorld(TEXT("System.Navigation.PathfindingObserver."));

struct FFinishedQuery
{
	uint32 AsyncId = 0;
	TOptional<ENavPathUpdateType::Type> RepathReason;
	ENavigationPathfindingPurpose Purpose = ENavigationPathfindingPurpose::Path;
	ENavigationQueryResult::Type Result = ENavigationQueryResult::Invalid;
};

struct FAsyncStage
{
	uint32 QueryId = 0;
	ENavigationPathfindingAsyncStage Stage = ENavigationPathfindingAsyncStage::Queued;
};

class FCorridorRecordingObserver final : public INavigationPathfindingObserver
{
public:
	virtual bool ShouldCaptureCorridorMetadata() const override
	{
		return bCapture;
	}

	virtual void OnQueryFinished(const FNavigationPathfindingObservation& Observation, const FPathFindingResult&) override
	{
		Metadata = Observation.CorridorMetadata;
	}

	TArray<FNavigationPathfindingCorridorMetadata> Metadata;
	bool bCapture = false;
};

/** Async solves call it from a worker thread, so every record takes the lock. */
class FRecordingPathfindingObserver : public INavigationPathfindingObserver
{
public:
	virtual void OnEpochInvalidated() override
	{
		++NumEpochInvalidations;
	}

	virtual void OnQueryStarted(FNavigationPathfindingObservation& Observation) override
	{
		++NumStarted;
	}

	virtual void OnQueryFinished(const FNavigationPathfindingObservation& Observation, const FPathFindingResult& Result) override
	{
		{
			UE::TScopeLock Lock(Mutex);
			Finished.Add({Observation.AsyncId, Observation.RepathReason, Observation.Purpose, Result.Result});
		}
		OnFinished();
	}

	virtual void OnAttemptRejected(uint64 Id, uint64 Cycle, const FNavigationPathfindingRejectedAttempt& Attempt) override
	{
		++NumRejected;
	}

	virtual void OnAsyncQuery(const FAsyncPathFindingQuery& Query, ENavigationPathfindingAsyncStage Stage, uint64 Cycle) override
	{
		UE::TScopeLock Lock(Mutex);
		AsyncStages.Add({Query.QueryID, Stage});
	}

	TArray<FFinishedQuery> GetFinished() const
	{
		UE::TScopeLock Lock(Mutex);
		return Finished;
	}

	TArray<FAsyncStage> GetAsyncStages() const
	{
		UE::TScopeLock Lock(Mutex);
		return AsyncStages;
	}

	void Reset()
	{
		UE::TScopeLock Lock(Mutex);
		Finished.Reset();
		AsyncStages.Reset();
		NumStarted = 0;
		NumRejected = 0;
		NumEpochInvalidations = 0;
	}

	std::atomic<int32> NumStarted{0};
	std::atomic<int32> NumRejected{0};
	std::atomic<int32> NumEpochInvalidations{0};

protected:
	virtual void OnFinished()
	{
	}

private:
	mutable FCriticalSection Mutex;
	TArray<FFinishedQuery> Finished;
	TArray<FAsyncStage> AsyncStages;
};

/** Holds every finished callback until Release, so a drain has a reader to wait for. */
class FBlockingPathfindingObserver final : public FRecordingPathfindingObserver
{
public:
	FBlockingPathfindingObserver()
		: ReleaseEvent(FPlatformProcess::GetSynchEventFromPool(true))
	{
	}

	virtual ~FBlockingPathfindingObserver() override
	{
		FPlatformProcess::ReturnSynchEventToPool(ReleaseEvent);
	}

	void Release()
	{
		ReleaseEvent->Trigger();
	}

	std::atomic<bool> bInCallback{false};

protected:
	virtual void OnFinished() override
	{
		bInCallback = true;
		ReleaseEvent->Wait();
	}

private:
	FEvent* ReleaseEvent;
};

/** Registers Observer for the scope; another active observer, such as a running recording, makes IsRegistered false. */
class FScopedPathfindingObserver
{
public:
	explicit FScopedPathfindingObserver(INavigationPathfindingObserver& InObserver)
		: Observer(InObserver)
		, bRegistered(!IsPathfindingObserved() && RegisterPathfindingObserver(InObserver))
	{
	}

	~FScopedPathfindingObserver()
	{
		if (bRegistered)
		{
			UnregisterPathfindingObserver(Observer);
		}
	}

	FScopedPathfindingObserver(const FScopedPathfindingObserver&) = delete;
	FScopedPathfindingObserver& operator=(const FScopedPathfindingObserver&) = delete;

	bool IsRegistered() const
	{
		return bRegistered;
	}

private:
	INavigationPathfindingObserver& Observer;
	bool bRegistered;
};

/** Tests skip instead of failing when another tool owns the observer, because they cannot replace it. */
bool IsObserverFree(FAutomationTestBase& Test)
{
	if (IsPathfindingObserved())
	{
		Test.AddInfo(TEXT("Skipped: another pathfinding observer is registered."));
		return false;
	}
	return true;
}

FPathFindingResult SolveNothing()
{
	return FPathFindingResult(ENavigationQueryResult::Success);
}

/** A commit handler cannot capture, so the test points it at its own list for the scope. */
thread_local TArray<TFunction<void()>>* DeferredCallbacks = nullptr;

void DeferCallback(TFunction<void()>&& Callback)
{
	if (DeferredCallbacks)
	{
		DeferredCallbacks->Add(MoveTemp(Callback));
	}
}

bool WaitUntil(TFunctionRef<bool()> Condition)
{
	const double Deadline = FPlatformTime::Seconds() + WaitSeconds;
	while (!Condition())
	{
		if (FPlatformTime::Seconds() > Deadline)
		{
			return false;
		}
		FPlatformProcess::Sleep(0.001f);
	}
	return true;
}

struct FAsyncOutcome
{
	bool bDone = false;
	ENavigationQueryResult::Type Result = ENavigationQueryResult::Invalid;
	FNavPathSharedPtr Path;
};

/** Ticks the navigation system until the async query delivers; a stalled solve fails the wait instead of hanging. */
bool RunAsyncQuery(UNavigationSystemV1& NavSys, const ARecastNavMesh& NavMesh, const FPathFindingQuery& Query, uint32& OutQueryId, FAsyncOutcome& OutOutcome)
{
	const TSharedRef<FAsyncOutcome> Outcome = MakeShared<FAsyncOutcome>();
	OutQueryId = NavSys.FindPathAsync(NavMesh.GetConfig(), Query, FNavPathQueryDelegate::CreateLambda(
		[Outcome](uint32 QueryId, ENavigationQueryResult::Type Result, FNavPathSharedPtr Path)
		{
			Outcome->bDone = true;
			Outcome->Result = Result;
			Outcome->Path = Path;
		}));

	const bool bDelivered = WaitUntil([&NavSys, &Outcome]()
	{
		NavSys.Tick(0.f);
		return Outcome->bDone;
	});
	OutOutcome = *Outcome;
	return bDelivered;
}

struct FPathSummary
{
	ENavigationQueryResult::Type Result = ENavigationQueryResult::Invalid;
	TArray<FVector> Points;
	double Length = 0.;
	double Cost = 0.;
};

FPathSummary Summarize(ENavigationQueryResult::Type Result, const FNavPathSharedPtr& Path)
{
	FPathSummary Summary;
	Summary.Result = Result;
	if (Path)
	{
		for (const FNavPathPoint& Point : Path->GetPathPoints())
		{
			Summary.Points.Add(Point.Location);
		}
		Summary.Length = Path->GetLength();
		Summary.Cost = Path->GetCost();
	}
	return Summary;
}

bool IsSamePath(const FPathSummary& A, const FPathSummary& B)
{
	return A.Result == B.Result && A.Points == B.Points && A.Length == B.Length && A.Cost == B.Cost;
}

constexpr int32 InitialVisitedNodes = 42;

struct FMeasuredQueries
{
	FPathSummary Sync;
	FPathSummary Async;
	bool bTestPath = false;
	int32 VisitedNodes = InitialVisitedNodes;
	int32 SameLocationVisitedNodes = InitialVisitedNodes;
	ENavigationQueryResult::Type CalcResult = ENavigationQueryResult::Invalid;
	FVector::FReal CalcLength = 0.;
	FVector::FReal CalcCost = 0.;
};

bool MeasureQueries(const FNavMeshTestEnvironment& Environment, FMeasuredQueries& OutMeasured)
{
	const FVector Start = Environment.NavMeshOrigin + FVector(500.f, 0.f, 0.f);
	const FVector End = Environment.NavMeshOrigin - FVector(500.f, 0.f, 0.f);
	const FPathFindingQuery Query(nullptr, *Environment.NavMesh, Start, End);

	const FPathFindingResult SyncResult = Environment.NavSys->FindPathSync(Query);
	OutMeasured.Sync = Summarize(SyncResult.Result, SyncResult.Path);
	OutMeasured.bTestPath = Environment.NavSys->TestPathSync(Query, EPathFindingMode::Regular, &OutMeasured.VisitedNodes);
	const FPathFindingQuery SameLocationQuery(nullptr, *Environment.NavMesh, Start, Start);
	Environment.NavSys->TestPathSync(SameLocationQuery, EPathFindingMode::Regular, &OutMeasured.SameLocationVisitedNodes);
	OutMeasured.CalcResult = Environment.NavMesh->CalcPathLengthAndCost(Start, End, OutMeasured.CalcLength, OutMeasured.CalcCost, nullptr, nullptr);

	uint32 QueryId = 0;
	FAsyncOutcome Outcome;
	const bool bDelivered = RunAsyncQuery(*Environment.NavSys, *Environment.NavMesh, Query, QueryId, Outcome);
	OutMeasured.Async = Summarize(Outcome.Result, Outcome.Path);
	return bDelivered;
}

/** Counts callbacks, to show that a rebuild really ran with the debug observer registered. */
class FCountingDebugObserver final : public INavigationDebugObserver
{
public:
	int32 NumCallbacks = 0;

	virtual void OnTileQueued(const ARecastNavMesh* NavMesh, const FIntPoint& Tile) override
	{
		++NumCallbacks;
	}
};

/** Rebuilds the origin tile and returns the path across it afterward. */
FPathSummary RebuildOriginTile(const FNavMeshTestEnvironment& Environment, int32& OutNumLayers)
{
	FIntPoint Tile(INDEX_NONE, INDEX_NONE);
	Environment.NavMesh->GetNavMeshTileXY(Environment.NavMeshOrigin, Tile.X, Tile.Y);
	Environment.NavMesh->RebuildTile({FNavMeshDirtyTileElement{Tile, TNumericLimits<FVector::FReal>::Max(), ENavigationInvokerPriority::Default}});
	if (FNavDataGenerator* const Generator = Environment.NavMesh->GetGenerator())
	{
		Generator->EnsureBuildCompletion();
	}

	TArray<FNavTileRef> Layers;
	Environment.NavMesh->GetNavMeshTilesAt(Tile.X, Tile.Y, Layers);
	OutNumLayers = Layers.Num();

	const FPathFindingQuery Query(nullptr, *Environment.NavMesh,
		Environment.NavMeshOrigin + FVector(500.f, 0.f, 0.f), Environment.NavMeshOrigin - FVector(500.f, 0.f, 0.f));
	const FPathFindingResult Result = Environment.NavSys->FindPathSync(Query);
	return Summarize(Result.Result, Result.Path);
}

} // namespace UE::Navigation::PathfindingObserverTest

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingObserver_Registration,
	"System.Navigation.PathfindingObserver.Registration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingObserver_Registration::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	using namespace UE::Navigation::PathfindingObserverTest;

	if (!IsObserverFree(*this))
	{
		return true;
	}

	const FNavAgentProperties Agent;
	const FPathFindingQuery Query;
	FRecordingPathfindingObserver First;
	FRecordingPathfindingObserver Second;
	{
		const FScopedPathfindingObserver Registration(First);
		TestTrue(TEXT("The first observer registers"), Registration.IsRegistered());
		TestTrue(TEXT("The owner can register again"), RegisterPathfindingObserver(First));
		TestFalse(TEXT("Another observer cannot replace the owner"), RegisterPathfindingObserver(Second));
		TestTrue(TEXT("The gate reports an observer"), IsPathfindingObserved());

		ObservePathfindingCallback(Agent, Query, []() { return SolveNothing(); });
		TestEqual(TEXT("The owner sees the query start"), First.NumStarted.load(), 1);
		TestEqual(TEXT("The owner sees the query finish"), First.GetFinished().Num(), 1);
		TestEqual(TEXT("The rejected observer sees nothing"), Second.GetFinished().Num() + Second.NumStarted.load(), 0);

		UnregisterPathfindingObserver(Second);
		TestTrue(TEXT("Only the owner can unregister"), IsPathfindingObserved());
	}

	UnregisterPathfindingObserver(Second);
	TestFalse(TEXT("The gate is closed after unregister"), IsPathfindingObserved());
	ObservePathfindingCallback(Agent, Query, []() { return SolveNothing(); });
	TestEqual(TEXT("An unregistered observer receives nothing"), First.GetFinished().Num(), 1);
	TestEqual(TEXT("An unregistered observer sees no start"), First.NumStarted.load(), 1);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingObserver_UnregisterDrain,
	"System.Navigation.PathfindingObserver.UnregisterDrain",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingObserver_UnregisterDrain::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	using namespace UE::Navigation::PathfindingObserverTest;

	if (!IsObserverFree(*this))
	{
		return true;
	}

	// The tasks share ownership, so a task stuck in a broken drain keeps the observer alive after the test fails.
	struct FDrainState
	{
		FBlockingPathfindingObserver Observer;
		std::atomic<bool> bUnregistered{false};
	};
	const TSharedRef<FDrainState> State = MakeShared<FDrainState>();
	if (!RegisterPathfindingObserver(State->Observer))
	{
		AddError(TEXT("The observer does not register"));
		return false;
	}

	TFuture<void> QueryTask = Async(EAsyncExecution::Thread, [State]()
	{
		const FNavAgentProperties Agent;
		const FPathFindingQuery Query;
		ObservePathfindingCallback(Agent, Query, []() { return SolveNothing(); });
	});

	const bool bInCallback = WaitUntil([&State]() { return State->Observer.bInCallback.load(); });
	TestTrue(TEXT("The query reaches its callback"), bInCallback);

	TFuture<void> UnregisterTask = Async(EAsyncExecution::Thread, [State]()
	{
		UnregisterPathfindingObserver(State->Observer);
		State->bUnregistered = true;
	});

	if (bInCallback)
	{
		// A slow machine can only make this pass without contention; it cannot make a correct drain fail.
		FPlatformProcess::Sleep(0.2f);
		TestFalse(TEXT("Unregister cannot finish during an in-flight callback"), State->bUnregistered.load());
	}

	State->Observer.Release();
	const bool bQueryFinished = QueryTask.WaitFor(FTimespan::FromSeconds(WaitSeconds));
	const bool bUnregisterFinished = UnregisterTask.WaitFor(FTimespan::FromSeconds(WaitSeconds));
	TestTrue(TEXT("The query finishes after the release"), bQueryFinished);
	TestTrue(TEXT("Unregister finishes after the callback"), bUnregisterFinished);
	if (!bQueryFinished || !bUnregisterFinished)
	{
		return false;
	}

	TestTrue(TEXT("Unregister completes"), State->bUnregistered.load());
	TestFalse(TEXT("The gate is closed after the drain"), IsPathfindingObserved());

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingObserver_EpochInvalidation,
	"System.Navigation.PathfindingObserver.EpochInvalidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingObserver_EpochInvalidation::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	using namespace UE::Navigation::PathfindingObserverTest;

	if (!IsObserverFree(*this))
	{
		return true;
	}

	FRecordingPathfindingObserver Observer;
	const FScopedPathfindingObserver Registration(Observer);
	TestTrue(TEXT("The observer registers"), Registration.IsRegistered());

	const FNavAgentProperties Agent;
	const FPathFindingQuery Query;
	TArray<TFunction<void()>> Deferred;
	const auto RunDeferredQuery = [&Agent, &Query, &Deferred]()
	{
		TGuardValue<TArray<TFunction<void()>>*> DeferredGuard(DeferredCallbacks, &Deferred);
		const FPathfindingCommitScope CommitScope(&DeferCallback);
		ObservePathfindingCallback(Agent, Query, []() { return SolveNothing(); });
	};

	RunDeferredQuery();
	TestEqual(TEXT("A commit scope defers the callback"), Deferred.Num(), 1);
	TestEqual(TEXT("Nothing reaches the observer before the commit"), Observer.GetFinished().Num() + Observer.NumStarted.load(), 0);
	TFunction<void()> StaleRejection = MakePathfindingRejectedAttemptCallback(FNavigationPathfindingRejectedAttempt());

	InvalidatePathfindingObserverEpoch(Observer);
	TestEqual(TEXT("The owner hears the invalidation once"), Observer.NumEpochInvalidations.load(), 1);
	for (const TFunction<void()>& Callback : Deferred)
	{
		Callback();
	}
	StaleRejection();
	TestEqual(TEXT("A query from the old epoch is dropped"), Observer.GetFinished().Num(), 0);
	TestEqual(TEXT("A rejection from the old epoch is dropped"), Observer.NumRejected.load(), 0);

	Deferred.Reset();
	RunDeferredQuery();
	for (const TFunction<void()>& Callback : Deferred)
	{
		Callback();
	}
	MakePathfindingRejectedAttemptCallback(FNavigationPathfindingRejectedAttempt())();
	TestEqual(TEXT("A query from the new epoch is delivered"), Observer.GetFinished().Num(), 1);
	TestEqual(TEXT("A delivered deferred query also reports its start"), Observer.NumStarted.load(), 1);
	TestEqual(TEXT("A rejection from the new epoch is delivered"), Observer.NumRejected.load(), 1);

	FRecordingPathfindingObserver Other;
	InvalidatePathfindingObserverEpoch(Other);
	TestEqual(TEXT("Only the owner can invalidate the epoch"), Observer.NumEpochInvalidations.load() + Other.NumEpochInvalidations.load(), 1);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingObserver_CorridorFlags,
	"System.Navigation.PathfindingObserver.CorridorFlags",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingObserver_CorridorFlags::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	using namespace UE::Navigation::PathfindingObserverTest;

	if (!IsObserverFree(*this))
	{
		return true;
	}
	const FNavMeshTestEnvironment* const Environment = SuiteWorld.Get(*this);
	if (!Environment)
	{
		return false;
	}

	FCorridorRecordingObserver Observer;
	const FScopedPathfindingObserver Registration(Observer);
	if (!TestTrue(TEXT("The observer registers"), Registration.IsRegistered()))
	{
		return false;
	}

	ARecastNavMesh& NavMesh = *Environment->NavMesh;
	const FPathFindingQuery Query(nullptr, NavMesh,
		Environment->NavMeshOrigin + FVector(500., 0., 0.), Environment->NavMeshOrigin - FVector(500., 0., 0.));
	const FPathFindingResult Baseline = Environment->NavSys->FindPathSync(Query);
	const FNavMeshPath* const Path = Baseline.Path ? Baseline.Path->CastPath<FNavMeshPath>() : nullptr;
	if (Path == nullptr || Path->PathCorridor.IsEmpty())
	{
		AddError(TEXT("The query has a corridor"));
		return false;
	}
	TestTrue(TEXT("A query without corridor capture has no metadata"), Observer.Metadata.IsEmpty());

	const NavNodeRef Poly = Path->PathCorridor.Last();
	ON_SCOPE_EXIT
	{
		NavMesh.SetPolyArea(Poly, UNavArea_Default::StaticClass());
	};
	TestTrue(TEXT("The polygon can be edited in place"), NavMesh.SetPolyArea(Poly, UNavArea_Null::StaticClass()));
	TestTrue(TEXT("The polygon can be made walkable again"), NavMesh.SetPolyArea(Poly, UNavArea_Default::StaticClass()));
	const uint16 SolveFlags = GetDefault<UNavArea_Default>()->GetAreaFlags();

	Observer.bCapture = true;
	const auto CheckFlags = [this, &Observer, Poly, SolveFlags](const FPathFindingResult& Result)
	{
		const FNavMeshPath* const ObservedPath = Result.Path ? Result.Path->CastPath<FNavMeshPath>() : nullptr;
		if (ObservedPath == nullptr)
		{
			AddError(TEXT("The query returns a navmesh path"));
			return;
		}
		const int32 Index = ObservedPath->PathCorridor.IndexOfByKey(Poly);
		if (TestTrue(TEXT("The edited polygon is in the observed corridor"), Observer.Metadata.IsValidIndex(Index)))
		{
			TestEqual(TEXT("The observer records the polygon flags at solve time"), Observer.Metadata[Index].Flags, SolveFlags);
		}
	};
	CheckFlags(Environment->NavSys->FindPathSync(Query));

	Observer.Metadata.Reset();
	TArray<TFunction<void()>> Deferred;
	FPathFindingResult DeferredResult;
	{
		TGuardValue<TArray<TFunction<void()>>*> DeferredGuard(DeferredCallbacks, &Deferred);
		const FPathfindingCommitScope CommitScope(&DeferCallback);
		DeferredResult = Environment->NavSys->FindPathSync(Query);
	}
	TestEqual(TEXT("The solve defers its observation until commit"), Deferred.Num(), 1);
	TestTrue(TEXT("The capture is pending before the commit"), Observer.Metadata.IsEmpty());
	TestTrue(TEXT("The polygon flags change after the solve"), NavMesh.SetPolyArea(Poly, UNavArea_Null::StaticClass()));
	for (const TFunction<void()>& Callback : Deferred)
	{
		Callback();
	}
	CheckFlags(DeferredResult);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingObserver_RequestScope,
	"System.Navigation.PathfindingObserver.RequestScope",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingObserver_RequestScope::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::PathfindingObserverTest;

	if (!IsObserverFree(*this))
	{
		return true;
	}

	// Leaves the suite world as it found it: it only runs queries and a repath.
	FNavMeshTestEnvironment* const Environment = SuiteWorld.Get(*this);
	if (!Environment)
	{
		return false;
	}

	FRecordingPathfindingObserver Observer;
	const FScopedPathfindingObserver Registration(Observer);
	TestTrue(TEXT("The observer registers"), Registration.IsRegistered());

	ARecastNavMesh* const NavMesh = Environment->NavMesh;
	const FPathFindingQuery Query(nullptr, *NavMesh,
		Environment->NavMeshOrigin + FVector(500.f, 0.f, 0.f), Environment->NavMeshOrigin - FVector(500.f, 0.f, 0.f));

	const FPathFindingResult SyncResult = Environment->NavSys->FindPathSync(Query);
	TestTrue(TEXT("The sync query succeeds"), SyncResult.IsSuccessful());
	{
		const TArray<FFinishedQuery> Finished = Observer.GetFinished();
		TestEqual(TEXT("The sync query is observed once"), Finished.Num(), 1);
		if (Finished.Num() == 1)
		{
			TestTrue(TEXT("A sync query has no async id"), Finished[0].AsyncId == 0);
			TestFalse(TEXT("A sync query has no repath reason"), Finished[0].RepathReason.IsSet());
		}
	}

	Observer.Reset();
	uint32 QueryId = 0;
	FAsyncOutcome Outcome;
	TestTrue(TEXT("The async query delivers"), RunAsyncQuery(*Environment->NavSys, *NavMesh, Query, QueryId, Outcome));
	{
		const TArray<FFinishedQuery> Finished = Observer.GetFinished();
		TestEqual(TEXT("The async solve is observed once"), Finished.Num(), 1);
		if (Finished.Num() == 1)
		{
			TestTrue(TEXT("The async solve carries its query id"), Finished[0].AsyncId == QueryId && QueryId != INVALID_NAVQUERYID);
			TestFalse(TEXT("An async solve has no repath reason"), Finished[0].RepathReason.IsSet());
		}

		TArray<ENavigationPathfindingAsyncStage> Stages;
		for (const FAsyncStage& Stage : Observer.GetAsyncStages())
		{
			if (Stage.QueryId == QueryId)
			{
				Stages.Add(Stage.Stage);
			}
		}
		const TArray<ENavigationPathfindingAsyncStage> ExpectedStages = {ENavigationPathfindingAsyncStage::Queued,
			ENavigationPathfindingAsyncStage::Solve, ENavigationPathfindingAsyncStage::Delivery};
		TestTrue(TEXT("The async query reports queued, solve and delivery in order"), Stages == ExpectedStages);
	}

	Observer.Reset();
	if (SyncResult.Path.IsValid())
	{
		NavMesh->RequestRePath(SyncResult.Path, ENavPathUpdateType::NavigationChanged);
		NavMesh->TickActor(0.f, LEVELTICK_All, NavMesh->PrimaryActorTick);
	}
	{
		const TArray<FFinishedQuery> Finished = Observer.GetFinished();
		TestEqual(TEXT("The repath is observed once"), Finished.Num(), 1);
		if (Finished.Num() == 1)
		{
			TestTrue(TEXT("The repath carries its reason"),
				Finished[0].RepathReason.IsSet() && Finished[0].RepathReason.GetValue() == ENavPathUpdateType::NavigationChanged);
			TestTrue(TEXT("A repath has no async id"), Finished[0].AsyncId == 0);
		}
	}

	Observer.Reset();
	Environment->NavSys->FindPathSync(Query);
	{
		const TArray<FFinishedQuery> Finished = Observer.GetFinished();
		TestTrue(TEXT("The request scopes do not leak into a later query"),
			Finished.Num() == 1 && Finished[0].AsyncId == 0 && !Finished[0].RepathReason.IsSet());
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingObserver_SameResultsWhenObserved,
	"System.Navigation.PathfindingObserver.SameResultsWhenObserved",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingObserver_SameResultsWhenObserved::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	using namespace UE::Navigation::PathfindingObserverTest;

	if (!IsObserverFree(*this))
	{
		return true;
	}

	if (GetNavigationDebugObserver() != nullptr)
	{
		AddInfo(TEXT("Skipped: another navigation debug observer is registered."));
		return true;
	}

	// Leaves the suite world as it found it: it runs queries and rebuilds one tile from unchanged geometry.
	FNavMeshTestEnvironment* const Environment = SuiteWorld.Get(*this);
	if (!Environment)
	{
		return false;
	}

	FMeasuredQueries Unobserved;
	TestTrue(TEXT("The unobserved async query delivers"), MeasureQueries(*Environment, Unobserved));
	TestTrue(TEXT("The unobserved path succeeds"), Unobserved.Sync.Result == ENavigationQueryResult::Success);

	FRecordingPathfindingObserver Observer;
	FMeasuredQueries Observed;
	{
		const FScopedPathfindingObserver Registration(Observer);
		TestTrue(TEXT("The observer registers"), Registration.IsRegistered());
		TestTrue(TEXT("The observed async query delivers"), MeasureQueries(*Environment, Observed));
	}

	TestTrue(TEXT("FindPath gives the same path"), IsSamePath(Unobserved.Sync, Observed.Sync));
	TestTrue(TEXT("The async query gives the same path"), IsSamePath(Unobserved.Async, Observed.Async));
	TestTrue(TEXT("TestPath gives the same answer"), Observed.bTestPath == Unobserved.bTestPath);
	TestEqual(TEXT("TestPath reports the same visited-node count"), Observed.VisitedNodes, Unobserved.VisitedNodes);
	TestEqual(TEXT("An unobserved same-location test preserves the initial count"), Unobserved.SameLocationVisitedNodes, InitialVisitedNodes);
	TestEqual(TEXT("An observed same-location test preserves the same count"), Observed.SameLocationVisitedNodes, Unobserved.SameLocationVisitedNodes);
	TestTrue(TEXT("CalcPathLengthAndCost gives the same result"), Observed.CalcResult == Unobserved.CalcResult
		&& Observed.CalcLength == Unobserved.CalcLength && Observed.CalcCost == Unobserved.CalcCost);

	TArray<ENavigationPathfindingPurpose> Purposes;
	for (const FFinishedQuery& Finished : Observer.GetFinished())
	{
		Purposes.Add(Finished.Purpose);
	}
	TestTrue(TEXT("The observer sees FindPath"), Purposes.Contains(ENavigationPathfindingPurpose::Path));
	TestTrue(TEXT("The observer sees TestPath"), Purposes.Contains(ENavigationPathfindingPurpose::Test));
	TestTrue(TEXT("The observer sees CalcPathLengthAndCost as a backend fallback"), Purposes.Contains(ENavigationPathfindingPurpose::BackendFallback));

	int32 UnobservedLayers = 0;
	const FPathSummary UnobservedRebuild = RebuildOriginTile(*Environment, UnobservedLayers);
	FCountingDebugObserver DebugObserver;
	int32 ObservedLayers = 0;
	FPathSummary ObservedRebuild;
	if (RegisterNavigationDebugObserver(DebugObserver))
	{
		ON_SCOPE_EXIT
		{
			UnregisterNavigationDebugObserver(DebugObserver);
		};
		ObservedRebuild = RebuildOriginTile(*Environment, ObservedLayers);
	}
	TestTrue(TEXT("The debug observer sees the rebuild"), DebugObserver.NumCallbacks > 0);
	TestEqual(TEXT("A rebuild gives the same tile layers"), ObservedLayers, UnobservedLayers);
	TestTrue(TEXT("A rebuild gives the same path"), IsSamePath(UnobservedRebuild, ObservedRebuild));

	return !HasAnyErrors();
}

#endif // UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
#endif // WITH_DEV_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
