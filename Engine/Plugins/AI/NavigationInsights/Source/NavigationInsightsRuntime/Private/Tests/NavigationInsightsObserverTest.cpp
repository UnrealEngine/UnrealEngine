// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationInsightsRuntimePrivate.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Navigation/NavigationDirtyArea.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "NavigationDebugObserver.h"
#include "NavigationPathfindingTrace.h"
#include "Tests/NavigationInsightsTestAccess.h"
#include "NavMesh/NavMeshDirtyDebug.h"
#include "NavMesh/NavMeshDirtyStats.h"
#include "NavMesh/NavigationTileDebug.h"
#include "Trace/Trace.h"
#include "UObject/Class.h"

#if WITH_RECAST
#include "NavMesh/RecastNavMesh.h"
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationInsightsObserverLifecycleTest,
	"System.Navigation.Insights.DirtyStats.ObserverLifecycle",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationInsightsObserverLifecycleTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || GetNavigationDebugObserver() || IsNavigationInsightsCollectionRequested()
		|| IsNavigationTileDebugEnabled() || IsNavigationEventsChannelEnabled() || IsNavigationPathfindingEnabled())
	{
		AddInfo(TEXT("A collection request owns recording; the isolated lifecycle test is skipped."));

		return true;
	}

#if (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && WITH_RECAST
	INavigationDebugObserver& Observer = GetNavigationInsightsObserver();
	IConsoleVariable* const CollectionVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.DirtyStats"));
	if (!CollectionVariable)
	{
		AddInfo(TEXT("The development collection console variable is unavailable in this target."));

		return true;
	}

	const int32 PreviousCollectionValue = CollectionVariable->GetInt();
	CollectionVariable->SetWithCurrentPriority(1);
	PollNavigationInsightsGates();
	ON_SCOPE_EXIT
	{
		CollectionVariable->SetWithCurrentPriority(PreviousCollectionValue);
		PollNavigationInsightsGates();
	};

	if (!TestTrue(TEXT("The collection console variable publishes the stable observer"), GetNavigationDebugObserver() == &Observer))
	{
		return false;
	}

	ARecastNavMesh* const NavMesh = GetMutableDefault<ARecastNavMesh>();
	Observer.OnNavDataRegistered(NavMesh);
	const FBox Bounds(FVector::ZeroVector, FVector(100.));
	const FNavigationDirtyArea Area(Bounds, ENavigationDirtyFlag::All);
	const FIntPoint Tile(7, 8);
	for (int32 RequestIndex = 0; RequestIndex < 10; ++RequestIndex)
	{
		Observer.OnDirtyAreaMarked(NavMesh, Area, {});
	}

	const FNavMeshDirtyStatsSnapshot EmptySnapshot = GetNavMeshDirtyStatsSnapshot(
		*NavMesh, FPlatformTime::Seconds(), 5);
	TestTrue(TEXT("An unmarked request creates no source activity"), EmptySnapshot.Last60Seconds.Sources.IsEmpty());
	TestTrue(TEXT("An unmarked request creates no dirty geometry"),
		GetNavMeshDirtyDebugSnapshot(*NavMesh, FPlatformTime::Seconds()).Boxes.IsEmpty());
	Observer.OnDirtyAreaMarked(NavMesh, Area, {Tile, Tile});
	FNavMeshDirtyStatsSnapshot Snapshot = GetNavMeshDirtyStatsSnapshot(
		*NavMesh, FPlatformTime::Seconds(), 5);
	FNavigationInsightsTestAccess::SeedBaselineTile(*NavMesh, Tile, ENavigationDebugTileState::Running);
	Observer.OnTileBuildFinished(NavMesh, Tile, -1.);
	const FNavMeshDirtyDebugSnapshot Debug = GetNavMeshDirtyDebugSnapshot(*NavMesh, FPlatformTime::Seconds());
	bool bFoundDirtyArea = false;
	for (const FNavMeshDirtyDebugBox& Box : Debug.Boxes)
	{
		if (Box.Kind == ENavMeshDirtyDebugBoxKind::DirtyArea)
		{
			bFoundDirtyArea = true;
			TestTrue(TEXT("The dirty event preserves the requested bounds"), Box.Bounds.Equals(Bounds));
			TestEqual(TEXT("Repeated marks retain one coordinate"), Box.MarkedTiles.Num(), 1);
			TestEqual(TEXT("Repeated marks do not imply omitted coordinates"), Box.TileMarks, uint32(Box.MarkedTiles.Num()));
		}
	}
	TestTrue(TEXT("The marked transaction emits dirty-area geometry"), bFoundDirtyArea);
	bool bFoundRebuiltTile = false;
	for (const FNavMeshDirtyDebugBox& Box : Debug.Boxes)
	{
		if (Box.Kind == ENavMeshDirtyDebugBoxKind::RebuiltTile)
		{
			bFoundRebuiltTile = true;
			TestEqual(TEXT("A pre-start build has no inferred duration"), Box.BuildMilliseconds, -1.);
			TestEqual(TEXT("A pre-start build has unknown wait"), Box.WaitMilliseconds, -1.);
		}
	}
	TestTrue(TEXT("The pre-start build emits rebuilt-tile geometry"), bFoundRebuiltTile);

	Observer.OnTileQueued(NavMesh, Tile);
	Observer.OnTileQueued(NavMesh, Tile);
	TestEqual(TEXT("Requeue notification is idempotent"),
		GetNavMeshDirtyStatsSnapshot(*NavMesh, FPlatformTime::Seconds()).PendingTiles, 1);
	Observer.OnDirtyAreaMarked(NavMesh, Area, {Tile, Tile});
	Observer.OnTileBuildStarted(NavMesh, Tile);
	Observer.OnTileQueued(NavMesh, Tile);
	Observer.OnTileBuildFinished(NavMesh, Tile, 0.01);
	const FNavMeshDirtyDebugSnapshot TimedDebug = GetNavMeshDirtyDebugSnapshot(*NavMesh, FPlatformTime::Seconds());
	TestTrue(TEXT("Time-sliced completion records active processing time"), TimedDebug.Boxes.ContainsByPredicate(
		[Tile](const FNavMeshDirtyDebugBox& Box)
		{
			return Box.Kind == ENavMeshDirtyDebugBoxKind::RebuiltTile && Box.Tile == Tile && Box.BuildMilliseconds == 10.;
		}));
	TestEqual(TEXT("Completion preserves a subsequent queued request"),
		GetNavMeshDirtyStatsSnapshot(*NavMesh, FPlatformTime::Seconds()).PendingTiles, 1);
	Observer.OnTileBuildStarted(NavMesh, Tile);
	Observer.OnTileQueued(NavMesh, Tile);
	Observer.OnTileBuildCancelled(NavMesh, Tile, ENavigationDebugTileState::Queued);
	Snapshot = GetNavMeshDirtyStatsSnapshot(*NavMesh, FPlatformTime::Seconds());
	TestEqual(TEXT("Queued cancellation removes only pending work"), Snapshot.PendingTiles, 0);
	TestEqual(TEXT("Queued cancellation preserves running work"), Snapshot.RunningTiles, 1);
	Observer.OnTileQueued(NavMesh, Tile);
	Observer.OnTileBuildCancelled(NavMesh, Tile, ENavigationDebugTileState::Running);
	Snapshot = GetNavMeshDirtyStatsSnapshot(*NavMesh, FPlatformTime::Seconds());
	TestEqual(TEXT("Running cancellation preserves pending work"), Snapshot.PendingTiles, 1);
	TestEqual(TEXT("Running cancellation removes only running work"), Snapshot.RunningTiles, 0);
	Snapshot = GetNavMeshDirtyStatsSnapshot(*NavMesh, FPlatformTime::Seconds(), 5);
	const FIntPoint RunningTile(8, 8);
	Observer.OnTileQueued(NavMesh, RunningTile);
	Observer.OnTileBuildStarted(NavMesh, RunningTile);
	Observer.OnBeforeNavMeshReset(NavMesh);
	Snapshot = GetNavMeshDirtyStatsSnapshot(*NavMesh, FPlatformTime::Seconds(), 5);
	TestEqual(TEXT("Bounds reset preserves pending work"), Snapshot.PendingTiles, 1);
	TestEqual(TEXT("Bounds reset preserves running work"), Snapshot.RunningTiles, 1);
	int32 RetainedQueuedBoxes = 0;
	int32 RetainedRunningBoxes = 0;
	for (const FNavMeshDirtyDebugBox& Box : GetNavMeshDirtyDebugSnapshot(*NavMesh, FPlatformTime::Seconds()).Boxes)
	{
		RetainedQueuedBoxes += Box.Kind == ENavMeshDirtyDebugBoxKind::QueuedTile ? 1 : 0;
		RetainedRunningBoxes += Box.Kind == ENavMeshDirtyDebugBoxKind::RunningTile ? 1 : 0;
		TestTrue(TEXT("Reset removes dirty and completed geometry while retaining work"),
			Box.Kind == ENavMeshDirtyDebugBoxKind::QueuedTile || Box.Kind == ENavMeshDirtyDebugBoxKind::RunningTile);
	}
	TestEqual(TEXT("Reset retains queued-tile geometry"), RetainedQueuedBoxes, 1);
	TestEqual(TEXT("Reset retains running-tile geometry"), RetainedRunningBoxes, 1);

	Observer.OnTileBuildFinished(NavMesh, RunningTile, -1.);
	Observer.OnTileBuildStarted(NavMesh, Tile);
	Observer.OnTileBuildFinished(NavMesh, Tile, -1.);
	int32 TimedCompletions = 0;
	for (const FNavMeshDirtyDebugBox& Box : GetNavMeshDirtyDebugSnapshot(*NavMesh, FPlatformTime::Seconds()).Boxes)
	{
		if (Box.Kind == ENavMeshDirtyDebugBoxKind::RebuiltTile)
		{
			++TimedCompletions;
			TestTrue(TEXT("Work continued after reset retains its build timing"), Box.BuildMilliseconds >= 0.);
			TestTrue(TEXT("Work continued after reset retains its queue timing"), Box.WaitMilliseconds >= 0.);
		}
	}

	TestEqual(TEXT("Both retained tasks finish with timing"), TimedCompletions, 2);
	Observer.OnBeforeNavMeshReset(NavMesh);
	TestTrue(TEXT("Reset after completion removes all transient geometry"),
		GetNavMeshDirtyDebugSnapshot(*NavMesh, FPlatformTime::Seconds()).Boxes.IsEmpty());
	const FIntPoint DirtyTile(9, 8);
	const FIntPoint StaleTile(10, 8);
	const FIntPoint ResetTile(11, 8);
	const FIntPoint ReplacedTile(12, 8);
	FNavigationInsightsTestAccess::SeedBaselineTile(*NavMesh, StaleTile, ENavigationDebugTileState::Queued);
	Observer.OnInvokerTilesRequested(NavMesh, {FNavMeshDirtyTileElement{ReplacedTile}});
	Observer.OnInvokerTilesRequested(NavMesh, {FNavMeshDirtyTileElement{Tile}, FNavMeshDirtyTileElement{DirtyTile},
		FNavMeshDirtyTileElement{StaleTile}});
	Observer.OnTileQueued(NavMesh, Tile);
	Observer.OnDirtyAreaMarked(NavMesh, Area, {DirtyTile});
	Observer.OnTileQueued(NavMesh, DirtyTile);
	Observer.OnTileBuildStarted(NavMesh, StaleTile);
	Observer.OnTileQueued(NavMesh, StaleTile);
	Observer.OnTileQueued(NavMesh, ReplacedTile);
	Observer.OnInvokerTilesRequested(NavMesh, {FNavMeshDirtyTileElement{ResetTile}});
	Observer.OnBeforeNavMeshReset(NavMesh);
	Observer.OnTileQueued(NavMesh, ResetTile);
	int32 QueuedBoxes = 0;
	for (const FNavMeshDirtyDebugBox& Box : GetNavMeshDirtyDebugSnapshot(*NavMesh, FPlatformTime::Seconds()).Boxes)
	{
		if (Box.Kind == ENavMeshDirtyDebugBoxKind::QueuedTile)
		{
			++QueuedBoxes;
			TestEqual(TEXT("Only a tile queued without a dirty mark is labeled as invoker work"),
				Box.bQueuedByInvoker, Box.Tile == Tile);
		}
	}

	TestEqual(TEXT("All queued tiles are in the snapshot"), QueuedBoxes, 5);
	Observer.OnBeforeNavMeshReset(NavMesh);
	CollectionVariable->SetWithCurrentPriority(PreviousCollectionValue);
	PollNavigationInsightsGates();
	TestFalse(TEXT("Stop releases collection state"), IsNavigationInsightsActive());
	TestTrue(TEXT("Stop unpublishes before releasing state"), GetNavigationDebugObserver() == nullptr);
	Observer.OnInvokerTilesRequested(NavMesh, {FNavMeshDirtyTileElement{Tile}});
	Observer.OnTileQueued(NavMesh, Tile);
	TestFalse(TEXT("Late callbacks create no collection state"), IsNavigationInsightsActive());
	CollectionVariable->SetWithCurrentPriority(1);
	PollNavigationInsightsGates();
	Observer.OnNavDataRegistered(NavMesh);
	Snapshot = GetNavMeshDirtyStatsSnapshot(*NavMesh, FPlatformTime::Seconds(), 5);
	TestEqual(TEXT("New collection drops late work from the prior session"), Snapshot.PendingTiles, 0);
	TArray<FIntPoint> MarkedTiles;
	for (int32 TileIndex = 0; TileIndex < FNavMeshDirtyStats::MaxMarkedTilesPerEvent; ++TileIndex)
	{
		MarkedTiles.Emplace(TileIndex, 0);
	}
	MarkedTiles.Add(FIntPoint::ZeroValue);
	Observer.OnDirtyAreaMarked(NavMesh, Area, MarkedTiles);
	bool bFoundFullDirtyArea = false;
	for (const FNavMeshDirtyDebugBox& Box : GetNavMeshDirtyDebugSnapshot(*NavMesh, FPlatformTime::Seconds()).Boxes)
	{
		if (Box.Kind == ENavMeshDirtyDebugBoxKind::DirtyArea)
		{
			bFoundFullDirtyArea = true;
			TestEqual(TEXT("A full list with repeated stored coordinates is complete"), Box.TileMarks, uint32(Box.MarkedTiles.Num()));
		}
	}
	TestTrue(TEXT("The full-list transaction emits dirty-area geometry"), bFoundFullDirtyArea);

	MarkedTiles.Reset();
	for (int32 TileIndex = 0; TileIndex <= FNavMeshDirtyStats::MaxMarkedTilesPerEvent; ++TileIndex)
	{
		MarkedTiles.Emplace(TileIndex, 1);
	}
	Observer.OnDirtyAreaMarked(NavMesh, Area, MarkedTiles);
	TestTrue(TEXT("An omitted coordinate makes the capped-list comparison true"),
		GetNavMeshDirtyDebugSnapshot(*NavMesh, FPlatformTime::Seconds()).Boxes.ContainsByPredicate([](const FNavMeshDirtyDebugBox& Box)
		{
			return Box.Kind == ENavMeshDirtyDebugBoxKind::DirtyArea && Box.TileMarks > uint64(Box.MarkedTiles.Num());
		}));
#elif !(UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED)
	TestFalse(TEXT("Trace-off builds cannot allocate collection state"), StartNavigationInsightsCollection());
	TestFalse(TEXT("Trace-off collection stays inactive"), IsNavigationInsightsActive());
	TestTrue(TEXT("Trace-off collection leaves the observer null"), GetNavigationDebugObserver() == nullptr);
#else
	AddInfo(TEXT("Recast-disabled targets cannot run the navmesh observer assertions."));
#endif

	return true;
}

#endif
