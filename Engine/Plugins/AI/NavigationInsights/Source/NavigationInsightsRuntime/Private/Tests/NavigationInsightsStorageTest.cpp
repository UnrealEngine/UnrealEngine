// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationInsightsRuntimePrivate.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Navigation/NavigationDirtyArea.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Engine/World.h"
#include "Engine/WorldInitializationValues.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"
#include "NavigationData.h"
#include "NavigationDebugObserver.h"
#include "NavigationPathfindingTrace.h"
#include "Tests/NavigationInsightsTestAccess.h"
#include "NavigationPolygonRecordingControl.h"
#include "NavigationSystem.h"
#include "NavigationDirtyAreasController.h"
#include "NavMesh/NavMeshDirtyDebug.h"
#include "NavMesh/NavMeshDirtyStats.h"
#include "NavMesh/NavigationDebugRecordQueue.h"
#include "NavMesh/NavigationTileDebug.h"
#include "ObjectTraceDefines.h"
#include "RHIShaderPlatform.h"
#include "Templates/UnrealTemplate.h"
#include "Trace/Trace.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

#if WITH_RECAST
#include "NavMesh/RecastNavMesh.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationInsightsOwnedStorageTest,
	"System.Navigation.Insights.DirtyStats.ObserverOwnedStorage",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationInsightsOwnedStorageTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || GetNavigationDebugObserver() || IsNavigationInsightsCollectionRequested()
		|| IsNavigationTileDebugEnabled() || IsNavigationEventsChannelEnabled() || IsNavigationPathfindingEnabled())
	{
		AddInfo(TEXT("An active collection request owns recording; the isolated storage test is skipped."));

		return true;
	}

	FNavigationPolygonRecordingExtension LocalControl;
	TestFalse(TEXT("An unused extension allocates no controller"), LocalControl.HasAllocatedControl());
	FNavigationPolygonRecordingRequestMessage Query;
	Query.RequestId = FGuid::NewGuid();
	Query.InstanceId = FApp::GetInstanceId();
	Query.SessionId = FApp::GetSessionId();
	Query.bSetEnabled = false;
	const FNavigationPolygonRecordingStatusMessage InitialStatus = LocalControl.ApplyLocalRequest(Query);
	const ENavigationPolygonRecordingResult ExpectedQueryResult = InitialStatus.bChannelAvailable ?
		ENavigationPolygonRecordingResult::Accepted : ENavigationPolygonRecordingResult::Unavailable;
	TestEqual(TEXT("The local query reflects trace support"), InitialStatus.Result, ExpectedQueryResult);
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	LocalControl.ReleaseIdleControl();
	TestFalse(TEXT("An idle pathfind releases its controller after publication"), LocalControl.HasAllocatedControl());
	FNavigationPolygonRecordingRequestMessage Enable = Query;
	Enable.RequestId = FGuid::NewGuid();
	Enable.SessionId = InitialStatus.SessionId;
	Enable.RuntimeId = InitialStatus.RuntimeId;
	Enable.bSetEnabled = true;
	Enable.bEnabled = true;
	Enable.ControlClientId = FGuid::NewGuid();
	Enable.MutationSequence = 1;
	const FNavigationPolygonRecordingStatusMessage Armed = LocalControl.ApplyLocalRequest(Enable);
	if (InitialStatus.bChannelAvailable)
	{
		TestTrue(TEXT("An accepted idle enable arms a preference"), Armed.bDesiredEnabled);
	}

	TestFalse(TEXT("An idle armed preference does not activate collection"), IsNavigationInsightsActive());
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	LocalControl.ReleaseIdleControl();
	TestFalse(TEXT("An idle armed preference owns no controller"), LocalControl.HasAllocatedControl());
	const FNavigationPolygonRecordingStatusMessage Restored = LocalControl.ApplyLocalRequest(Query);
	TestEqual(TEXT("The restored local query reflects trace support"), Restored.Result, ExpectedQueryResult);
	TestEqual(TEXT("Recreating control preserves the armed preference"), Restored.bDesiredEnabled, Armed.bDesiredEnabled);
	TestEqual(TEXT("Recreating control continues the request revision"), Restored.StateRevision, Armed.StateRevision + 1);
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	LocalControl.ReleaseIdleControl();
	LocalControl.Shutdown();
	LocalControl.ApplyLocalRequest(Query);
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	TestFalse(TEXT("A request rejected after shutdown retains no controller"), LocalControl.HasAllocatedControl());
	AddInfo(FString::Printf(TEXT("Navigation control bytes: state=%llu controller=%llu extension=%llu"),
		uint64(sizeof(FPolygonRecordingControlState)), uint64(sizeof(FNavigationPolygonRecordingControl)),
		uint64(sizeof(FNavigationPolygonRecordingExtension))));

	const UWorld::InitializationValues Initialization = UWorld::InitializationValues()
		.AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false)
		.CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
	UWorld* const World = UWorld::CreateWorld(
		EWorldType::Game, false, NAME_None, nullptr, true, SP_NumPlatforms, &Initialization);
	if (!TestNotNull(TEXT("An isolated world exists without project navigation configuration"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
	};
	UNavigationSystemV1* const NavigationSystem = NewObject<UNavigationSystemV1>(World);
	World->SetNavigationSystem(NavigationSystem);
	ARecastNavMesh* const NavMesh = World->SpawnActor<ARecastNavMesh>();
	if (!TestNotNull(TEXT("The fixture has a navmesh"), NavMesh))
	{
		return false;
	}
	NavigationSystem->NavDataSet.AddUnique(NavMesh);
	ON_SCOPE_EXIT
	{
		// Synthetic membership has no registration flag for world cleanup to discover.
		NavigationSystem->UnregisterNavData(NavMesh);
		NavMesh->CleanUp();
		TestFalse(TEXT("Fixture unregistration removes the synthetic navdata"),
			NavigationSystem->NavDataSet.Contains(NavMesh));
	};
	INavigationDebugObserver& Observer = GetNavigationInsightsObserver();
	const FBox Bounds(FVector::ZeroVector, FVector(100.));
	const FNavigationDirtyArea Area(Bounds, ENavigationDirtyFlag::All);
	const FIntPoint Tile(7, 8);
	const auto ExerciseHooks = [&Observer, NavigationSystem, NavMesh, &Area, &Bounds, &Tile]()
	{
		Observer.OnNavDataRegistered(NavMesh);
		Observer.OnDirtyAreaMarked(NavMesh, Area, {Tile});
		Observer.OnTileQueued(NavMesh, Tile);
		Observer.OnTileBuildStarted(NavMesh, Tile);
		Observer.OnTileBuildFinished(NavMesh, Tile, -1.);
		Observer.OnTileAdded(NavMesh, FNavTileRef(11));
		Observer.OnTileRemoved(NavMesh, FNavTileRef(11));
		AddNavigationInsightsBaselineDirtyArea(*NavMesh, Bounds, static_cast<int32>(ENavigationDirtyFlag::All));
		FNavigationInsightsTestAccess::SeedBaselineTile(*NavMesh, FIntPoint(9, 10), ENavigationDebugTileState::Running);
		Observer.OnTileQueued(NavMesh, Tile);
		FWorldDelegates::OnWorldTickEnd.Broadcast(NavigationSystem->GetWorld(), LEVELTICK_All, 0.1f);
	};
	const auto CheckDisabledStorage = [this, &ExerciseHooks]()
	{
		PollNavigationInsightsGates();
		TestTrue(TEXT("Disabled collection publishes no engine observer"), GetNavigationDebugObserver() == nullptr);
		TestFalse(TEXT("Disabled collection has no frame callback"), IsNavigationInsightsFrameRegistered());
		TestEqual(TEXT("Disabled collection retains no viewpoint map or entries"),
			GetNavigationEditorViewpointStorageBytes(), uint64(0));
		TestEqual(TEXT("Disabled collection has no recording allocation owners"),
			GetNavigationInsightsTestStorage().GetObservedBytes(), uint64(0));
		// A saved observer can receive late callbacks after unpublication.
		ExerciseHooks();
		TestEqual(TEXT("Late disabled callbacks retain no recording storage"),
			GetNavigationInsightsTestStorage().GetObservedBytes(), uint64(0));
	};
	CheckDisabledStorage();

#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
	IConsoleVariable* const Duration = IConsoleManager::Get().FindConsoleVariable(
		TEXT("ai.nav.RecentlyBuildTileDisplayTime"));
	if (!TestNotNull(TEXT("The recent-tile duration setting exists"), Duration))
	{
		return false;
	}
	const float OriginalDuration = Duration->GetFloat();
	IConsoleVariable* const Budget = IConsoleManager::Get().FindConsoleVariable(
		TEXT("ai.debug.nav.Recording.RecordsPerFrame"));
	if (!TestNotNull(TEXT("The production recording budget exists"), Budget))
	{
		return false;
	}

	const int32 OriginalBudget = Budget->GetInt();
	IConsoleVariable* const CollectionVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.DirtyStats"));
	if (!CollectionVariable)
	{
		AddInfo(TEXT("The development collection console variable is unavailable in this target."));

		return true;
	}

	const int32 PreviousCollectionValue = CollectionVariable->GetInt();
	const bool bWasCollectionActive = IsNavigationInsightsActive();
	const bool bWasCollectionRequested = IsNavigationInsightsCollectionRequested();
	const bool bWasTileTraceEnabled = IsNavigationTileDebugEnabled();
	const bool bWasEventsTraceEnabled = IsNavigationEventsChannelEnabled();
	INavigationDebugObserver* const PreviousObserver = GetNavigationDebugObserver();
	bool bStateRestored = false;
	const auto RestoreFixtureState = [this, CollectionVariable, PreviousCollectionValue, &bStateRestored, Duration, Budget,
		OriginalDuration, OriginalBudget, bWasCollectionActive, bWasCollectionRequested,
		bWasTileTraceEnabled, bWasEventsTraceEnabled, PreviousObserver]()
	{
		if (bStateRestored)
		{
			return;
		}
		bStateRestored = true;
		CollectionVariable->SetWithCurrentPriority(PreviousCollectionValue);
		UE::Trace::ToggleChannel(TEXT("NavigationTiles"), bWasTileTraceEnabled);
		ToggleNavigationEventsChannel(bWasEventsTraceEnabled);
		Duration->SetWithCurrentPriority(OriginalDuration);
		Budget->SetWithCurrentPriority(OriginalBudget);
		PollNavigationInsightsGates();
		TestEqual(TEXT("Cleanup restores the NavigationTiles channel"),
			IsNavigationTileDebugEnabled(), bWasTileTraceEnabled);
		TestEqual(TEXT("Cleanup restores the NavigationEvents channel"),
			IsNavigationEventsChannelEnabled(), bWasEventsTraceEnabled);
		TestEqual(TEXT("Cleanup restores collection demand after releasing the viewer"),
			IsNavigationInsightsCollectionRequested(), bWasCollectionRequested);
		TestEqual(TEXT("Cleanup restores collection activity"), IsNavigationInsightsActive(), bWasCollectionActive);
		TestTrue(TEXT("Cleanup restores the published observer"), GetNavigationDebugObserver() == PreviousObserver);
		TestEqual(TEXT("Cleanup restores the recent-tile duration"), Duration->GetFloat(), OriginalDuration);
		TestEqual(TEXT("Cleanup restores the recording budget"), Budget->GetInt(), OriginalBudget);
	};
	ON_SCOPE_EXIT
	{
		RestoreFixtureState();
	};
	Budget->SetWithCurrentPriority(1024);
	Duration->SetWithCurrentPriority(10.f);
	CollectionVariable->SetWithCurrentPriority(1);
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	TestTrue(TEXT("A viewer transition registers active frame work without polling"),
		IsNavigationInsightsFrameRegistered());
	if (!TestTrue(TEXT("The real viewer gate publishes the production observer"), GetNavigationDebugObserver() == &Observer))
	{
		return false;
	}
	ExerciseHooks();
	NavigationSystem->AddDirtyArea(Bounds, ENavigationDirtyFlag::All);
	const double LaterSnapshotTime = FPlatformTime::Seconds() + FNavMeshDirtyStats::RecentSeconds + 1.;
	const auto IsBaselineArea = [&Bounds](const FNavMeshDirtyDebugBox& Box)
	{
		return Box.Kind == ENavMeshDirtyDebugBoxKind::DirtyArea && Box.Time < 0. && Box.Bounds.Equals(Bounds);
	};
	TestTrue(TEXT("An unprocessed baseline remains visible after the recent-history interval"),
		GetNavMeshDirtyDebugSnapshot(*NavMesh, LaterSnapshotTime).Boxes.ContainsByPredicate(IsBaselineArea));
	const_cast<FNavigationDirtyAreasController&>(NavigationSystem->GetDefaultDirtyAreasController()).Reset();
	TestFalse(TEXT("A baseline disappears when its authoritative pending area is cleared"),
		GetNavMeshDirtyDebugSnapshot(*NavMesh, LaterSnapshotTime).Boxes.ContainsByPredicate(IsBaselineArea));
	const FNavigationInsightsTestStorage Active = GetNavigationInsightsTestStorage();
	TestTrue(TEXT("Active collection owns its state allocation"), Active.Collection > 0);
	TestTrue(TEXT("Navdata side table owns allocated capacity"), Active.NavData > 0);
	TestTrue(TEXT("Navigation-system recorder table owns allocated capacity"), Active.Recorders > 0);
	TestTrue(TEXT("Pending tile timing table owns allocated capacity"), Active.PendingTiles > 0);
	TestTrue(TEXT("Running tile timing table owns allocated capacity"), Active.RunningTiles > 0);
	TestTrue(TEXT("Recent tile table owns allocated capacity"), Active.RecentTiles > 0);
	TestTrue(TEXT("Baseline area history owns allocated capacity"), Active.BaselineAreas > 0);
	TestTrue(TEXT("Source and completed tile history own allocated capacity"), Active.Stats > 0);
	TestEqual(TEXT("Collection without a sink owns no recording allocation"), Active.Recording, uint64(0));
	TestTrue(TEXT("The active collection owns its lifetime token"), Active.CollectionLifetime.IsValid());
	TestFalse(TEXT("Collection without a sink owns no recording lifetime token"),
		Active.RecordingLifetime.IsValid());

#if OBJECT_TRACE_ENABLED
	ToggleNavigationEventsChannel(true);
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	if (!TestTrue(TEXT("The production trace gate enables recording"), IsNavigationEventsChannelEnabled()))
	{
		return false;
	}
	if (!TestTrue(TEXT("Enabling a sink during collection creates recording before the next navigation tick"),
		GetNavigationInsightsTestStorage().Recording > 0))
	{
		return false;
	}

	UE::Trace::ToggleChannel(TEXT("NavigationTiles"), true);
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	TestTrue(TEXT("Polygon recording accepts an editor viewpoint"),
		SetNavigationEditorViewpoint(FGuid::NewGuid(), FVector::ZeroVector, 60., FPlatformTime::Seconds()));
	TestTrue(TEXT("An active viewpoint owns its map and entry storage"),
		GetNavigationEditorViewpointStorageBytes() > 0);
	UE::Trace::ToggleChannel(TEXT("NavigationTiles"), false);
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	TestEqual(TEXT("Direct polygon channel disable frees viewpoint storage while event recording continues"),
		GetNavigationEditorViewpointStorageBytes(), uint64(0));
	TestTrue(TEXT("Polygon disable preserves the independent event recording channel"), IsNavigationEventsChannelEnabled());
	FWorldDelegates::OnWorldTickEnd.Broadcast(NavigationSystem->GetWorld(), LEVELTICK_All, 0.1f);
	QueueNavMeshDirtyDebugText(*NavMesh, TEXT("Frame: pending=1 running=1 completed=1 build_ms=0.000"));
	const FNavigationInsightsTestStorage Recording = GetNavigationInsightsTestStorage();
	TestTrue(TEXT("An active recording sink owns its recording allocation"), Recording.Recording > 0);
	TestTrue(TEXT("An active recording sink owns its lifetime token"), Recording.RecordingLifetime.IsValid());
	TestTrue(TEXT("The production text queue owns retained capacity"), Recording.Backlog > 0);
	TestTrue(TEXT("The production recorder owns copied navigation history"), Recording.RecorderHistory > 0);
	ToggleNavigationEventsChannel(false);
	PollNavigationInsightsGates();
	const FNavigationInsightsTestStorage CollectionOnly = GetNavigationInsightsTestStorage();
	TestTrue(TEXT("The viewer preserves collection after its recording sink stops"),
		IsNavigationInsightsActive());
	TestEqual(TEXT("Stopping recording releases its allocation with collection still active"),
		CollectionOnly.Recording, uint64(0));
	TestEqual(TEXT("Stopping recording releases the copied backlog"), CollectionOnly.Backlog, uint64(0));
	TestEqual(TEXT("Stopping recording releases copied recorder history"),
		CollectionOnly.RecorderHistory, uint64(0));
	TestFalse(TEXT("Stopping recording destroys the prior recording owner"),
		Recording.RecordingLifetime.IsValid());
#endif
	CollectionVariable->SetWithCurrentPriority(PreviousCollectionValue);
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	TestFalse(TEXT("Stopping the last recording request deactivates collection"), IsNavigationInsightsActive());
	TestFalse(TEXT("Stop destroys the collection owner and its nested side tables"), Active.CollectionLifetime.IsValid());
	TestFalse(TEXT("Stopped collection retains no recording owner"),
		GetNavigationInsightsTestStorage().RecordingLifetime.IsValid());
	CheckDisabledStorage();
	PollNavigationInsightsGates();
	TestEqual(TEXT("Repeated disabled polls retain no recording storage"),
		GetNavigationInsightsTestStorage().GetObservedBytes(), uint64(0));
	RestoreFixtureState();
#else
	TestFalse(TEXT("Trace-off builds cannot create recording owners"), StartNavigationInsightsCollection());
	CheckDisabledStorage();
#endif

	return !HasAnyErrors();
}
#endif


#if WITH_RECAST
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationRecordingFiveMeshBurstTest,
	"System.Navigation.Insights.DirtyStats.RecordingThroughput.FiveMeshBurst",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationRecordingFiveMeshBurstTest::RunTest(const FString& Parameters)
{
	const UWorld::InitializationValues Values = UWorld::InitializationValues()
		.AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false)
		.CreateAISystem(false).ShouldSimulatePhysics(false).CreateFXSystem(false);
	UWorld* const World = UWorld::CreateWorld(
		EWorldType::Game, false, NAME_None, nullptr, true, SP_NumPlatforms, &Values);
	if (!TestNotNull(TEXT("The isolated world is created without navigation configuration"), World))
	{
		return false;
	}

	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
	};

	constexpr int32 MeshCount = 5;
	constexpr int32 TilesPerMesh = 4096;
	constexpr int32 StateCount = 3;
	constexpr int32 RecordCount = MeshCount * TilesPerMesh * StateCount;
	ARecastNavMesh* Meshes[MeshCount] = {};
	for (ARecastNavMesh*& Mesh : Meshes)
	{
		Mesh = World->SpawnActor<ARecastNavMesh>();
		if (!TestNotNull(TEXT("Each mesh has a distinct queue owner"), Mesh))
		{
			return false;
		}
	}

	FNavigationDebugRecordQueue Queue;
	const TCHAR* States[StateCount] = {TEXT("Queued"), TEXT("Running"), TEXT("Rebuilt")};
	int32 Sequence = 0;
	for (int32 StateIndex = 0; StateIndex < StateCount; ++StateIndex)
	{
		for (int32 MeshIndex = 0; MeshIndex < MeshCount; ++MeshIndex)
		{
			for (int32 TileIndex = 0; TileIndex < TilesPerMesh; ++TileIndex)
			{
				FNavigationDebugRecord Record;
				Record.Owner = Meshes[MeshIndex];
				Record.TimeStamp = Sequence * 0.001;
				Record.Text = FString::Printf(TEXT("Tiles: x=%d y=0 layer=0 state=%s"),
					TileIndex, States[StateIndex]);
				if (!Queue.Enqueue(MoveTemp(Record), 100.))
				{
					AddError(FString::Printf(TEXT("The five-mesh burst rejected record %d."), Sequence));

					return false;
				}

				++Sequence;
			}
		}
	}

	TestEqual(TEXT("All transitions fit before a frame budget is consumed"), Queue.Num(), RecordCount);
	int32 CompletedPerMesh[MeshCount] = {};
	Sequence = 0;
	int32 FrameIndex = 0;
	while (Queue.Num() > 0)
	{
		// Five frames per second exercises postponement beyond the former three-second age.
		const double Now = 100. + FrameIndex * 0.2;
		for (int32 FrameRecord = 0; FrameRecord < 1024 && Queue.Num() > 0; ++FrameRecord)
		{
			FNavigationDebugRecord Record;
			if (!Queue.Dequeue(Record, Now))
			{
				AddError(TEXT("A postponed transition expired before delivery."));

				return false;
			}

			const int32 StateIndex = Sequence / (MeshCount * TilesPerMesh);
			const int32 MeshIndex = (Sequence / TilesPerMesh) % MeshCount;
			const int32 TileIndex = Sequence % TilesPerMesh;
			if (Record.Owner.Get() != Meshes[MeshIndex]
				|| Record.TimeStamp != Sequence * 0.001
				|| Record.Text != FString::Printf(TEXT("Tiles: x=%d y=0 layer=0 state=%s"),
					TileIndex, States[StateIndex]))
			{
				AddError(FString::Printf(TEXT("FIFO order, state or capture clocks changed at record %d."), Sequence));

				return false;
			}

			CompletedPerMesh[MeshIndex] += StateIndex == StateCount - 1 ? 1 : 0;
			++Sequence;
		}

		if (FrameIndex == 0)
		{
			TestEqual(TEXT("The first allowance leaves the remaining records queued"),
				Queue.Num(), RecordCount - 1024);
			TestEqual(TEXT("Budget postponement is not a producer drop"),
				Queue.GetDroppedRecords(nullptr), uint64(0));
		}

		++FrameIndex;
	}

	TestEqual(TEXT("Every transition is delivered"), Sequence, RecordCount);
	TestTrue(TEXT("Delivery crosses the former backlog age"), FrameIndex * 0.2 > 3.);
	for (int32 MeshIndex = 0; MeshIndex < MeshCount; ++MeshIndex)
	{
		TestEqual(TEXT("Every tile receives its final completion"), CompletedPerMesh[MeshIndex], TilesPerMesh);
		TestEqual(TEXT("No mesh loses records"), Queue.GetDroppedRecords(Meshes[MeshIndex]), uint64(0));
	}

	return true;
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationRecordingDropReasonsTest,
	"System.Navigation.Insights.DirtyStats.RecordingThroughput.DropReasonsAndHardLimits",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationRecordingDropReasonsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active recording owns window-tile counters; the isolated hard-limit test is skipped."));
		return true;
	}

	const FNavigationWindowTileStats BeforeStats = GetNavigationWindowTileStats();
	ON_SCOPE_EXIT
	{
		const FNavigationWindowTileStats AfterStats = GetNavigationWindowTileStats();
		RecordNavigationQueuePolygonDroppedOverflow(BeforeStats.QueuePolygonsDroppedOverflow - AfterStats.QueuePolygonsDroppedOverflow);
		RecordNavigationQueuePolygonDroppedAge(BeforeStats.QueuePolygonsDroppedAge - AfterStats.QueuePolygonsDroppedAge);
	};
	const ANavigationData* const Owner = GetDefault<ANavigationData>();
	FNavigationDebugRecordQueue Queue;
	const auto MakeRecord = [Owner]()
	{
		FNavigationDebugRecord Record;
		Record.Owner = Owner;
		Record.TimeStamp = 1.;
		Record.Kind = ENavigationDebugRecordKind::Polygon;
		Record.Polygon.Kind = ENavigationTileDebugRecordKind::TileSnapshot;

		return Record;
	};
	Queue.SetLimits(3., 1, FNavigationDebugRecordQueue::MaximumBytes);
	TestTrue(TEXT("The first record fits"), Queue.Enqueue(MakeRecord(), 10.));
	TestFalse(TEXT("Record overflow rejects the new record"), Queue.Enqueue(MakeRecord(), 10.));
	TestTrue(TEXT("Age is inclusive at its limit"), Queue.Peek(13.) != nullptr);
	TestTrue(TEXT("Age overflow expires the queued record"), Queue.Peek(13.001) == nullptr);
	Queue.SetLimits(3., 1, 1);
	TestFalse(TEXT("An oversized record is rejected"), Queue.Enqueue(MakeRecord(), 14.));
	TestEqual(TEXT("Every rejected record remains visible in the owner total"),
		Queue.GetDroppedRecords(Owner), uint64(3));

	Queue.Reset();
	TestEqual(TEXT("Stop cleanup clears recording losses"), Queue.GetDroppedRecords(nullptr), uint64(0));

	Queue.SetLimits(120., 131072, 128 * 1024 * 1024);
	for (int32 RecordIndex = 0; RecordIndex < FNavigationDebugRecordQueue::MaximumRecords; ++RecordIndex)
	{
		if (!Queue.Enqueue(MakeRecord(), 20.))
		{
			AddError(FString::Printf(TEXT("The maximum record capacity rejected record %d."), RecordIndex));

			return false;
		}
	}

	TestFalse(TEXT("A larger requested limit cannot exceed the record hard cap"),
		Queue.Enqueue(MakeRecord(), 20.));
	TestTrue(TEXT("The sixty-second hard age is inclusive"), Queue.Peek(80.) != nullptr);
	TestTrue(TEXT("A larger requested age cannot retain records beyond sixty seconds"), Queue.Peek(80.001) == nullptr);
	TestEqual(TEXT("One expiry inspection disposes at most one record"),
		Queue.Num(), FNavigationDebugRecordQueue::MaximumRecords - 1);
	for (int32 ExpiredIndex = 1; ExpiredIndex < FNavigationDebugRecordQueue::MaximumRecords; ++ExpiredIndex)
	{
		if (Queue.Peek(80.001) != nullptr)
		{
			AddError(TEXT("An expired transition became eligible for delivery."));

			return false;
		}
	}

	TestEqual(TEXT("Bounded inspections eventually dispose the entire expired backlog"), Queue.Num(), 0);

	return true;
}

#if WITH_RECAST && (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationRecordingDisposalBudgetTest,
	"System.Navigation.Insights.DirtyStats.RecordingThroughput.DisposalBudget",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationRecordingDisposalBudgetTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationInsightsCollectionRequested()
		|| IsNavigationTileDebugEnabled() || IsNavigationEventsChannelEnabled() || IsNavigationPathfindingEnabled())
	{
		AddInfo(TEXT("Active navigation collection owns the recording queue; the isolated test is skipped."));

		return true;
	}

	IConsoleVariable* const Allowance = IConsoleManager::Get().FindConsoleVariable(
		TEXT("ai.debug.nav.Recording.RecordsPerFrame"));
	if (!TestNotNull(TEXT("The production frame allowance exists"), Allowance))
	{
		return false;
	}

	const int32 PreviousAllowance = Allowance->GetInt();
	ON_SCOPE_EXIT
	{
		StopNavigationDirtyDebugRecording();
		UE::Trace::ToggleChannel(TEXT("NavigationTiles"), false);
		Allowance->SetWithCurrentPriority(PreviousAllowance);
	};
	Allowance->SetWithCurrentPriority(3);
	if (!TestTrue(TEXT("The real polygon channel enables the recording owner"),
		UE::Trace::ToggleChannel(TEXT("NavigationTiles"), true)))
	{
		return false;
	}

	StartNavigationDirtyDebugRecording();
	const UWorld::InitializationValues Values = UWorld::InitializationValues()
		.AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false)
		.CreateAISystem(false).ShouldSimulatePhysics(false).CreateFXSystem(false);
	UWorld* const World = UWorld::CreateWorld(
		EWorldType::Game, false, NAME_None, nullptr, true, SP_NumPlatforms, &Values);
	if (!TestNotNull(TEXT("The disposal fixture has an isolated owner world"), World))
	{
		return false;
	}

	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
	};
	ARecastNavMesh* const Owner = World->SpawnActor<ARecastNavMesh>();
	if (!TestNotNull(TEXT("Records begin with a live navigation owner"), Owner))
	{
		return false;
	}

	FNavigationDebugRecordQueue OwnerDrops;
	OwnerDrops.RecordOverflow(Owner, 2);
	OwnerDrops.RecordOverflow(Owner, 1);
	TestEqual(TEXT("Repeated losses share one live-owner counter"),
		FNavigationInsightsTestAccess::GetDroppedOwnerCount(OwnerDrops), 1);
	TestEqual(TEXT("Live-owner losses accumulate"), OwnerDrops.GetDroppedRecords(Owner), uint64(3));

	for (int32 RecordIndex = 0; RecordIndex < 7; ++RecordIndex)
	{
		FNavigationDebugRecord Record;
		Record.Owner = Owner;
		TestTrue(TEXT("A copied live-owner record enters the production backlog"),
			FNavigationRecordingTestAccess::Enqueue(MoveTemp(Record), 100.));
	}

	const TWeakObjectPtr<ARecastNavMesh> WeakOwner(Owner);
	TestTrue(TEXT("The queued owner is destroyed before delivery"), Owner->Destroy());
	TestFalse(TEXT("The copied weak owner is invalid at disposal"), WeakOwner.IsValid());
	const ANavigationData* const LiveOwner = GetDefault<ANavigationData>();
	OwnerDrops.RecordOverflow(LiveOwner, 4);
	TestEqual(TEXT("A new owner prunes the destroyed owner's counter"),
		FNavigationInsightsTestAccess::GetDroppedOwnerCount(OwnerDrops), 1);
	OwnerDrops.RecordOverflow(LiveOwner, 1);
	TestEqual(TEXT("The surviving owner keeps its cumulative counter"), OwnerDrops.GetDroppedRecords(LiveOwner), uint64(5));
	TestEqual(TEXT("Pruning keeps losses from destroyed owners in the recording total"),
		OwnerDrops.GetDroppedRecords(nullptr), uint64(8));

	FNavigationRecordingTestAccess::Flush(100.);
	FNavigationRecordingTestState State = FNavigationRecordingTestAccess::GetState();
	TestEqual(TEXT("Invalid owners consume the exact frame allowance"), State.FrameRecords, 3);
	TestEqual(TEXT("The remaining invalid owners stay queued"), State.QueuedRecords, 4);
	TestEqual(TEXT("Invalid owners contribute to recording loss"), State.DroppedRecords, uint64(3));
	TestEqual(TEXT("Invalid owners do not allocate per-owner drop entries"), State.OwnerDropEntries, 0);
	FNavigationRecordingTestAccess::Flush(100.);
	TestEqual(TEXT("A second flush shares the exhausted allowance"),
		FNavigationRecordingTestAccess::GetState().QueuedRecords, 4);

	StopNavigationDirtyDebugRecording();
	StartNavigationDirtyDebugRecording();
	for (int32 RecordIndex = 0; RecordIndex < 7; ++RecordIndex)
	{
		FNavigationDebugRecord Record;
		Record.Owner = GetDefault<ANavigationData>();
		Record.Kind = ENavigationDebugRecordKind::Polygon;
		Record.Polygon.Kind = ENavigationTileDebugRecordKind::TileSnapshot;
		TestTrue(TEXT("A valid-owner polygon enters the production backlog"),
			FNavigationRecordingTestAccess::Enqueue(MoveTemp(Record), 0.));
	}

	FNavigationRecordingTestAccess::Flush(61.);
	State = FNavigationRecordingTestAccess::GetState();
	TestEqual(TEXT("Expired polygon records consume the exact frame allowance"), State.FrameRecords, 3);
	TestEqual(TEXT("Expired backlog disposal is bounded per frame"), State.QueuedRecords, 4);
	TestEqual(TEXT("Expired polygon records contribute to recording loss"), State.DroppedRecords, uint64(3));
	FNavigationDebugRecord FreshRecord;
	FreshRecord.Owner = GetDefault<ANavigationData>();
	TestTrue(TEXT("A fresh text record can queue behind expired polygons"),
		FNavigationRecordingTestAccess::Enqueue(MoveTemp(FreshRecord), 61.));
	TestEqual(TEXT("Enqueue never performs hidden expiration work"),
		FNavigationRecordingTestAccess::GetState().QueuedRecords, 5);
	FNavigationRecordingTestAccess::Flush(61.);
	TestEqual(TEXT("Repeated flushes cannot expire additional records in the same frame"),
		FNavigationRecordingTestAccess::GetState().QueuedRecords, 5);
	TestEqual(TEXT("Expired polygon records are kept for their recorder's tile rollback"),
		FNavigationRecordingTestAccess::GetState().ExpiredPolygons, 3);

	StopNavigationDirtyDebugRecording();
	StartNavigationDirtyDebugRecording();
	FNavigationDebugRecord TextRecord;
	TextRecord.Owner = GetDefault<ANavigationData>();
	TextRecord.Kind = ENavigationDebugRecordKind::Text;
	TextRecord.Text = TEXT("Frame: kept=1");
	TestTrue(TEXT("A text record enters the production backlog"),
		FNavigationRecordingTestAccess::Enqueue(MoveTemp(TextRecord), 0.));
	FNavigationRecordingTestAccess::Flush(61.);
	State = FNavigationRecordingTestAccess::GetState();
	TestEqual(TEXT("An old text record is delivered rather than dropped by age"), State.DroppedRecords, uint64(0));
	TestEqual(TEXT("The old text record drained from the backlog"), State.QueuedRecords, 0);
	TestEqual(TEXT("The old text record was processed"), State.FrameRecords, 1);
	TestEqual(TEXT("Text records need no tile rollback"), State.ExpiredPolygons, 0);

	return !HasAnyErrors();
}
#endif

#endif
