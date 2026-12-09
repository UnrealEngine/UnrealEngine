// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationPathfindingTrace.h"

#include "ObjectTraceDefines.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_RECAST && (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED

#include "AI/Navigation/NavQueryFilter.h"
#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "AutoRTFM.h"
#include "Detour/DetourAlloc.h"
#include "Detour/DetourNavMesh.h"
#include "Detour/DetourNavMeshBuilder.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/WorldInitializationValues.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/CriticalSection.h"
#include "HAL/Event.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "Misc/ScopeLock.h"
#include "NavigationData.h"
#include "NavigationInsightsRuntimePrivate.h"
#include "NavigationSystem.h"
#include "Tests/NavigationPathfindingTestNavigationSystem.h"
#include "NavMesh/NavigationTileDebug.h"
#include "NavMesh/NavMeshPath.h"
#include "NavMesh/RecastHelpers.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavMesh/RecastNavMeshGenerator.h"
#include "NavMesh/RecastQueryFilter.h"
#include "ObjectTrace.h"
#include "RHIShaderPlatform.h"
#include "UObject/Class.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/UObjectGlobals.h"

#include <atomic>

namespace UE::Navigation::PathfindingTests
{
	static bool PrepareIsolatedRecording()
	{
		if (IsNavigationPathfindingEnabled() || IsPathfindingObserved())
		{
			return false;
		}

		ToggleNavigationPathfindingChannel(false);
		PollNavigationInsightsGates();

		return true;
	}

	class FGenerator : public FRecastNavMeshGenerator
	{
	public:
		explicit FGenerator(ARecastNavMesh& NavMesh) : FRecastNavMeshGenerator(NavMesh)
		{
		}
		using FRecastNavMeshGenerator::ConstructTiledNavMesh;
		using FRecastNavMeshGenerator::Init;
	};

	class FWorld
	{
	public:
		bool Initialize()
		{
			const UWorld::InitializationValues Values = UWorld::InitializationValues()
				.AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false)
				.CreateAISystem(false).ShouldSimulatePhysics(false).CreateFXSystem(false);
			World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, SP_NumPlatforms, &Values);
			if (!World)
			{
				return false;
			}

			if (GEngine)
			{
				GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
			}
			Navigation = NewObject<UNavigationPathfindingTestNavigationSystem>(World);
			World->SetNavigationSystem(Navigation);
			NavMesh = World->SpawnActor<ARecastNavMesh>();
			if (!NavMesh)
			{
				return false;
			}

			Navigation->NavDataSet.AddUnique(NavMesh);
			NavMesh->bFixedTilePoolSize = true;
			NavMesh->TilePoolSize = 16;
			NavMesh->TileNumberHardLimit = 16;
			NavMesh->bEnableProgressiveBuild = false;
			NavMesh->NavMeshOriginOffset = FVector::ZeroVector;
			FGenerator Generator(*NavMesh);
			Generator.Init();
			if (!Generator.ConstructTiledNavMesh())
			{
				return false;
			}

			Mesh = NavMesh->GetRecastMesh();
			if (!Mesh || !AddStrip(0, Tile))
			{
				return false;
			}

			Start = Position(5., 5.);
			End = Position(315., 5.);
			Island = Position(5., 35.);
			return true;
		}

		~FWorld()
		{
			if (Navigation && NavMesh)
			{
				Navigation->UnregisterNavData(NavMesh);
				NavMesh->CleanUp();
			}

			if (World)
			{
				if (GEngine)
				{
					GEngine->DestroyWorldContext(World);
				}
				World->DestroyWorld(false);
			}
		}

		bool AddStrip(int32 Layer, dtTileRef& OutTile, FIntPoint Coordinates = FIntPoint::ZeroValue)
		{
			constexpr int32 StripPolygons = 32;
			TArray<unsigned short> Vertices;
			for (int32 Index = 0; Index <= StripPolygons; ++Index)
			{
				Vertices.Append({static_cast<unsigned short>(Index * 10), 0, 0,
					static_cast<unsigned short>(Index * 10), 0, 10});
			}

			const unsigned short IslandFirst = static_cast<unsigned short>(Vertices.Num() / 3);
			Vertices.Append({0, 0, 30, 10, 0, 30, 10, 0, 40, 0, 0, 40});
			TArray<unsigned short> Polygons;
			for (int32 Index = 0; Index < StripPolygons; ++Index)
			{
				Polygons.Append({static_cast<unsigned short>(Index * 2), static_cast<unsigned short>((Index + 1) * 2),
					static_cast<unsigned short>((Index + 1) * 2 + 1), static_cast<unsigned short>(Index * 2 + 1),
					0xffff, static_cast<unsigned short>(Index + 1 < StripPolygons ? Index + 1 : 0xffff),
					0xffff, static_cast<unsigned short>(Index > 0 ? Index - 1 : 0xffff)});
			}

			Polygons.Append({IslandFirst, static_cast<unsigned short>(IslandFirst + 1),
				static_cast<unsigned short>(IslandFirst + 2), static_cast<unsigned short>(IslandFirst + 3),
				0xffff, 0xffff, 0xffff, 0xffff});
			TArray<unsigned short> Flags;
			TArray<unsigned char> Areas;
			Flags.Init(1, StripPolygons + 1);
			Areas.Init(RECAST_DEFAULT_AREA, StripPolygons + 1);
			dtNavMeshCreateParams Params = {};
			Params.verts = Vertices.GetData();
			Params.vertCount = Vertices.Num() / 3;
			Params.polys = Polygons.GetData();
			Params.polyFlags = Flags.GetData();
			Params.polyAreas = Areas.GetData();
			Params.polyCount = Flags.Num();
			Params.nvp = 4;
#if WITH_NAVMESH_CLUSTER_LINKS
			TArray<unsigned short> Clusters;
			if (bBuildClusters)
			{
				Clusters.Init(0, Flags.Num());
				Clusters.Last() = 1;
				Params.polyClusters = Clusters.GetData();
				Params.clusterCount = 2;
			}
#endif

			Params.tileX = Coordinates.X;
			Params.tileY = Coordinates.Y;
			Params.tileLayer = Layer;
			Params.cs = Mesh->m_params.tileWidth / 320.;
			Params.ch = 1.;
			Params.walkableHeight = 2.;
			Params.walkableRadius = 1.;
			Params.walkableClimb = 1.;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				Params.bmin[Axis] = Mesh->m_params.orig[Axis];
				Params.bmax[Axis] = Params.bmin[Axis] + Mesh->m_params.tileWidth;
			}

			Params.bmin[1] += Layer * 20.;
			unsigned char* Data = nullptr;
			int DataSize = 0;
			if (!dtCreateNavMeshData(&Params, &Data, &DataSize))
			{
				return false;
			}

			if (dtStatusFailed(Mesh->addTile(Data, DataSize, DT_TILE_FREE_DATA, 0, &OutTile)))
			{
				dtFree(Data, DT_ALLOC_PERM_TILE_DATA);
				return false;
			}

			return true;
		}

		FVector Position(double X, double Z) const
		{
			const double Cell = Mesh->m_params.tileWidth / 320.;
			const FVector RecastPosition(Mesh->m_params.orig[0] + X * Cell,
				Mesh->m_params.orig[1], Mesh->m_params.orig[2] + Z * Cell);
			return Recast2UnrealPoint(RecastPosition);
		}

		FPathFindingQuery Query() const
		{
			FPathFindingQuery Result(NavMesh, *NavMesh, Start, End);
			Result.SetNavAgentProperties(NavMesh->GetConfig());
			Result.SetDefaultQueryFilterIfUnset();
			return Result;
		}

		UWorld* World = nullptr;
		UNavigationSystemV1* Navigation = nullptr;
		ARecastNavMesh* NavMesh = nullptr;
		dtNavMesh* Mesh = nullptr;
		dtTileRef Tile = 0;
		FVector Start = FVector::ZeroVector;
		FVector End = FVector::ZeroVector;
		FVector Island = FVector::ZeroVector;
		bool bBuildClusters = false;
	};

	struct FObserverSnapshot
	{
		TArray<FNavigationPathfindingObservation> Observations;
		TArray<FPathFindingResult> Results;
		TArray<ENavigationPathfindingAsyncStage> AsyncStages;
		TArray<uint32> AsyncIds;
		TArray<FNavTileRef> InvalidatedTiles;
		TArray<uint64> RejectedIds;
		TArray<FNavigationPathfindingRejectedAttempt> RejectedAttempts;
	};

	class FObserver final : public INavigationPathfindingObserver
	{
	public:
		bool bCaptureCorridor = false;
		TOptional<double> AttemptTime;
		virtual bool ShouldCaptureCorridorMetadata() const override
		{
			return bCaptureCorridor;
		}

		virtual TOptional<double> CaptureRejectedAttemptTime() const override
		{
			return AttemptTime;
		}

		FObserverSnapshot Snapshot()
		{
			FScopeLock Lock(&Mutex);
			return {Observations, Results, AsyncStages, AsyncIds, InvalidatedTiles, RejectedIds, RejectedAttempts};
		}

		virtual void OnQueryFinished(const FNavigationPathfindingObservation& Observation,
			const FPathFindingResult& Result) override
		{
			FScopeLock Lock(&Mutex);
			Observations.Add(Observation);
			Results.Add(Result);
		}

		virtual void OnAsyncQuery(const FAsyncPathFindingQuery& Query,
			ENavigationPathfindingAsyncStage Stage, uint64 Cycle) override
		{
			FScopeLock Lock(&Mutex);
			AsyncStages.Add(Stage);
			AsyncIds.Add(Query.QueryID);
		}

		virtual void OnAttemptRejected(uint64 Id, uint64 Cycle,
			const FNavigationPathfindingRejectedAttempt& Attempt) override
		{
			FScopeLock Lock(&Mutex);
			RejectedIds.Add(Id);
			RejectedAttempts.Add(Attempt);
		}

		virtual void OnPathInvalidated(const ANavigationData& NavData, const FNavigationPath& Path,
			TConstArrayView<FNavTileRef> ChangedTiles) override
		{
			FScopeLock Lock(&Mutex);
			InvalidatedTiles.Append(ChangedTiles.GetData(), ChangedTiles.Num());
		}

		FCriticalSection Mutex;
		TArray<FNavigationPathfindingObservation> Observations;
		TArray<FPathFindingResult> Results;
		TArray<ENavigationPathfindingAsyncStage> AsyncStages;
		TArray<uint32> AsyncIds;
		TArray<FNavTileRef> InvalidatedTiles;
		TArray<uint64> RejectedIds;
		TArray<FNavigationPathfindingRejectedAttempt> RejectedAttempts;
	};

	class FBlockingObserver final : public INavigationPathfindingObserver
	{
	public:
		FEvent* Entered = nullptr;
		FEvent* Release = nullptr;
		std::atomic<bool> bUnregisterStarted{false};
		std::atomic<bool> bHeldDuringUnregister{false};
		virtual void OnQueryFinished(const FNavigationPathfindingObservation& Observation,
			const FPathFindingResult& Result) override
		{
			Entered->Trigger();
			Release->Wait();
			bHeldDuringUnregister.store(bUnregisterStarted.load(std::memory_order_acquire), std::memory_order_release);
		}
	};

	/** A commit handler cannot capture, so a test points it at its own list for the scope. */
	static thread_local TArray<TFunction<void()>>* DeferredCallbacks = nullptr;

	static void DeferCallback(TFunction<void()>&& Callback)
	{
		if (DeferredCallbacks)
		{
			DeferredCallbacks->Add(MoveTemp(Callback));
		}
	}
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNavigationPathfindingBackboneTest,
	"System.Navigation.Insights.Pathfinding.Backbone",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

void FNavigationPathfindingBackboneTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	const TCHAR* Cases[] = {TEXT("Complete"), TEXT("PartialUnreachable"), TEXT("PartialOutOfNodes"),
		TEXT("StartNotNavigable"), TEXT("EndNotNavigable"), TEXT("NoNavigationData"), TEXT("Async"),
		TEXT("RepathInvalidation"), TEXT("FilterDedup"), TEXT("Disabled"), TEXT("BackendFallback"),
		TEXT("TestDispatcher"), TEXT("Benchmark"), TEXT("OwnerMetadata"), TEXT("RejectedAttempt"), TEXT("AttemptRecording"),
		TEXT("WorkerFirstIdentity"), TEXT("ActiveRecordingGuard"),
		TEXT("HierarchicalDispatcher"), TEXT("HierarchicalDisconnected"), TEXT("HierarchicalProjection"),
		TEXT("DeferredCommit"), TEXT("DeferredDiscard"), TEXT("DeferredReusedPath"), TEXT("DeferredNoCorridor"),
		TEXT("DeferredCorridor"), TEXT("ReadyPartialPoints")};
	for (const TCHAR* Case : Cases)
	{
		OutBeautifiedNames.Add(Case);
		OutTestCommands.Add(Case);
	}
}

bool FNavigationPathfindingBackboneTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	using namespace UE::Navigation::PathfindingTests;
	if (Parameters == TEXT("WorkerFirstIdentity") && FTraceAuxiliary::IsConnected())
	{
		AddInfo(TEXT("An active trace owns Object identities; isolated worker identity is skipped."));

		return true;
	}

	const bool bWasEnabled = IsNavigationPathfindingEnabled();
	if (!PrepareIsolatedRecording())
	{
		AddInfo(TEXT("Active pathfinding recording owns the observer; the isolated backbone test is skipped."));

		return true;
	}

	ON_SCOPE_EXIT
	{
		ToggleNavigationPathfindingChannel(bWasEnabled);
		PollNavigationInsightsGates();
	};
	if (!TestFalse(TEXT("The isolated test owns the observer slot"), IsPathfindingObserved()))
	{
		return false;
	}

	FWorld Fixture;
	Fixture.bBuildClusters = Parameters.StartsWith(TEXT("Hierarchical"));
	if (!TestTrue(TEXT("The fixture builds a real connected strip and a disconnected island"), Fixture.Initialize()))
	{
		return false;
	}

	if (Parameters == TEXT("ActiveRecordingGuard"))
	{
		ToggleNavigationPathfindingChannel(true);
		PollNavigationInsightsGates();
		const FPathFindingQuery Query = Fixture.Query();
		Fixture.Navigation->FindPathSync(Query.NavAgentProperties, Query);
		const uint64 RecordedQueries = GetPathfindingRecordedQueries();
		TestTrue(TEXT("The guard fixture retains a recorded solve"), RecordedQueries > 0);
		TestFalse(TEXT("An active recording cannot be acquired by an isolated test"), PrepareIsolatedRecording());
		TestTrue(TEXT("The declined setup leaves the pathfinding channel enabled"), IsNavigationPathfindingEnabled());
		TestTrue(TEXT("The declined setup retains the installed observer"), IsPathfindingObserved());
		TestEqual(TEXT("The declined setup preserves collected pathfinds"), GetPathfindingRecordedQueries(), RecordedQueries);

		return !HasAnyErrors();
	}

	if (Parameters == TEXT("WorkerFirstIdentity"))
	{
		ToggleNavigationPathfindingChannel(true);
		PollNavigationInsightsGates();
		ARecastNavMesh* const LateNavData = Fixture.World->SpawnActor<ARecastNavMesh>();
		if (!TestNotNull(TEXT("Navigation data can appear after recording starts"), LateNavData))
		{
			return false;
		}
		FPathFindingQuery Query = Fixture.Query();
		Query.NavData = LateNavData;
		const double Before = FObjectTrace::GetObjectWorldElapsedTime(LateNavData);
		TFuture<void> Callback = Async(EAsyncExecution::Thread, [Query]()
		{
			ObservePathfindingRejection(FNavAgentProperties(), Query);
		});
		Callback.Get();
		TestEqual(TEXT("A worker-first pathfind waits for a game-thread world clock"), GetPathfindingRecordedQueries(), uint64(0));
		FWorldDelegates::OnWorldTickStart.Broadcast(Fixture.World, LEVELTICK_All, 0.25f);
		FWorldDelegates::OnWorldPreActorTick.Broadcast(Fixture.World, LEVELTICK_All, 0.25f);
		TestEqual(TEXT("Metadata is published after the world advances"),
			FObjectTrace::GetWorldElapsedTime(Fixture.World), Before + 0.25);
		PollNavigationPathfindingIdentities();
		TestEqual(TEXT("Identity polling publishes the deferred pathfind once"), GetPathfindingRecordedQueries(), uint64(1));
		double Time = 0.;
		uint64 WorldId = 0;
		if (TestTrue(TEXT("The published pathfind exposes its clock"), GetPathfindingLastQueryClock(Time, WorldId)))
		{
			TestEqual(TEXT("Worker-first pathfinds retain the recorded world"), WorldId, FObjectTrace::GetObjectId(Fixture.World));
			TestEqual(TEXT("Late metadata retains the query's original frame clock"), Time, Before);
		}
		PollNavigationPathfindingIdentities();
		TestEqual(TEXT("Repeated polling never republishes the deferred pathfind"), GetPathfindingRecordedQueries(), uint64(1));
		const double BeforeTick = FObjectTrace::GetWorldElapsedTime(Fixture.World);
		FWorldDelegates::OnWorldTickStart.Broadcast(Fixture.World, LEVELTICK_All, 0.25f);
		const double TickTime = FObjectTrace::GetWorldElapsedTime(Fixture.World);
		TestEqual(TEXT("The fixture's world clock advances at tick start"), TickTime, BeforeTick + 0.25);
		Async(EAsyncExecution::Thread, [Query]()
		{
			ObservePathfindingRejection(FNavAgentProperties(), Query);
		}).Get();
		TestTrue(TEXT("A worker solve sees the current clock before actor tick"), GetPathfindingLastQueryClock(Time, WorldId));
		TestEqual(TEXT("The published worker clock matches this tick"), Time, TickTime);
		TGuardValue<TEnumAsByte<EWorldType::Type>> PausedWorldType(Fixture.World->WorldType, EWorldType::PIE);
		const bool bPreviousPauseExecution = Fixture.World->bDebugPauseExecution;
		ON_SCOPE_EXIT
		{
			Fixture.World->bDebugPauseExecution = bPreviousPauseExecution;
		};
		Fixture.World->bDebugPauseExecution = true;
		TestTrue(TEXT("The worker clock control is a paused world"), Fixture.World->IsPaused());
		FWorldDelegates::OnWorldTickStart.Broadcast(Fixture.World, LEVELTICK_All, 0.25f);
		PollNavigationPathfindingIdentities();
		Async(EAsyncExecution::Thread, [Query]()
		{
			ObservePathfindingRejection(FNavAgentProperties(), Query);
		}).Get();
		TestEqual(TEXT("The paused worker records a distinct third pathfind"), GetPathfindingRecordedQueries(), uint64(3));
		if (TestTrue(TEXT("The paused worker pathfind exposes its clock"), GetPathfindingLastQueryClock(Time, WorldId)))
		{
			TestEqual(TEXT("A worker pathfind does not advance the published paused world clock"),
				Time, FObjectTrace::GetObjectWorldElapsedTime(LateNavData));
		}
		AActor* const TransientOwner = Fixture.World->SpawnActor<AActor>();
		if (!TestNotNull(TEXT("The worker-first owner is created"), TransientOwner))
		{
			return false;
		}
		Query.Owner = TransientOwner;
		Async(EAsyncExecution::Thread, [Query]()
		{
			ObservePathfindingRejection(FNavAgentProperties(), Query);
		}).Get();
		TestEqual(TEXT("A known clock still waits for worker-first owner metadata"), GetPathfindingRecordedQueries(), uint64(3));
		TransientOwner->Destroy();
		TestFalse(TEXT("The owner expires before metadata polling"), Query.Owner.IsValid());
		PollNavigationPathfindingIdentities();
		TestEqual(TEXT("Destroyed-owner metadata permits the deferred query"), GetPathfindingRecordedQueries(), uint64(4));
		TestTrue(TEXT("The destroyed-owner query preserves its clock"), GetPathfindingLastQueryClock(Time, WorldId));
		TestEqual(TEXT("Owner destruction does not invent a new world clock"), Time, TickTime);
		UObject* const WorldlessOwner = NewObject<UObjectRedirector>();
		Query.Owner = WorldlessOwner;
		Query.NavData = nullptr;
		Async(EAsyncExecution::Thread, [Query]()
		{
			ObservePathfindingRejection(FNavAgentProperties(), Query);
		}).Get();
		TestEqual(TEXT("Worldless worker-first metadata remains deferred until the game thread publishes it"),
			GetPathfindingRecordedQueries(), uint64(4));
		PollNavigationPathfindingIdentities();
		TestEqual(TEXT("A live worldless owner publishes its deferred record"), GetPathfindingRecordedQueries(), uint64(5));
		if (TestTrue(TEXT("The worldless record exposes its explicit clock"), GetPathfindingLastQueryClock(Time, WorldId)))
		{
			TestEqual(TEXT("The worldless record has no world ID"), WorldId, uint64(0));
			TestEqual(TEXT("The worldless record does not invent elapsed world time"), Time, 0.);
		}
		PollNavigationPathfindingIdentities();
		TestEqual(TEXT("Worldless records publish once"), GetPathfindingRecordedQueries(), uint64(5));
		Fixture.World->bDebugPauseExecution = bPreviousPauseExecution;
		const double BeforeReset = FObjectTrace::GetWorldElapsedTime(Fixture.World);
		FObjectTrace::Reset();
		NotifyNavigationPathfindingConnectionForTests();
		const FPathFindingQuery ResetQuery = Fixture.Query();
		Async(EAsyncExecution::Thread, [ResetQuery]()
		{
			ObservePathfindingRejection(FNavAgentProperties(), ResetQuery);
		}).Get();
		PollNavigationPathfindingIdentities();
		TestEqual(TEXT("A query immediately after connection reset publishes once"),
			GetPathfindingRecordedQueries(), uint64(1));
		if (TestTrue(TEXT("Connection reset preserves a clock preceding the worker capture"),
			GetPathfindingLastQueryClock(Time, WorldId)))
		{
			TestEqual(TEXT("A running world's nonzero clock survives connection reset"), Time, BeforeReset);
		}

		return !HasAnyErrors();
	}
	if (Parameters == TEXT("OwnerMetadata"))
	{
		UObject* const FirstOuter = NewObject<UObjectRedirector>(Fixture.World);
		UObject* const SecondOuter = NewObject<UObjectRedirector>(Fixture.World);
		UObject* const FirstOwner = NewObject<UObjectRedirector>(FirstOuter, "SameOwner");
		UObject* const SecondOwner = NewObject<UObjectRedirector>(SecondOuter, "SameOwner");
		TArray<FPathfindingIdentity> Identities;
		CopyPathfindingRecordedIdentities(Identities);
		TestTrue(TEXT("An off recorder captures no owner metadata"), Identities.IsEmpty());
		ToggleNavigationPathfindingChannel(true);
		PollNavigationInsightsGates();
		FPathFindingQuery Query = Fixture.Query();
		Query.Owner = FirstOwner;
		Fixture.Navigation->FindPathSync(Query);
		Query.Owner = SecondOwner;
		Fixture.Navigation->FindPathSync(Query);
		CopyPathfindingRecordedIdentities(Identities);
		const uint64 FirstObjectId = FObjectTrace::GetObjectId(FirstOwner);
		const uint64 SecondObjectId = FObjectTrace::GetObjectId(SecondOwner);
		const FPathfindingIdentity* const First = Identities.FindByPredicate([FirstObjectId](const FPathfindingIdentity& Identity)
		{
			return Identity.ObjectId == FirstObjectId;
		});
		const FPathfindingIdentity* const Second = Identities.FindByPredicate([SecondObjectId](const FPathfindingIdentity& Identity)
		{
			return Identity.ObjectId == SecondObjectId;
		});
		if (TestNotNull(TEXT("A non-actor pathfind owner publishes identity metadata"), First)
			&& TestNotNull(TEXT("A second same-name owner remains separately addressable"), Second))
		{
			TestTrue(TEXT("Same names under different outers have distinct recorder IDs"), First->Id != Second->Id);
			TestEqual(TEXT("Generic UObject owners retain their typed owner kind"), First->Kind, EPathfindingOwnerKind::Object);
			TestEqual(TEXT("Class identity is captured on the game thread"), First->ClassPath, UObjectRedirector::StaticClass()->GetPathName());
			TestEqual(TEXT("Generic owners have a retained display name"), First->DisplayName, FirstOwner->GetName());
			TestEqual(TEXT("Names are descriptive metadata, not identity keys"), First->Name, Second->Name);
		}

		Query.Owner = FirstOwner;
		Fixture.Navigation->FindPathSync(Query);
		FPathfindingRecord BeforeReparent;
		TestTrue(TEXT("The query before reparenting is recorded"), GetPathfindingLastRecord(BeforeReparent));
		const uint64 BeforeObjectId = FObjectTrace::GetObjectId(FirstOwner);
		TestTrue(TEXT("The owner can move to another outer in the same world"),
			FirstOwner->Rename(TEXT("ReparentedOwner"), SecondOuter, REN_DontCreateRedirectors | REN_NonTransactional));
		const uint64 AfterObjectId = FObjectTrace::GetObjectId(FirstOwner);
		TestTrue(TEXT("Reparenting changes the object trace identity"), BeforeObjectId != AfterObjectId);
		Fixture.Navigation->FindPathSync(Query);
		FPathfindingRecord AfterReparent;
		TestTrue(TEXT("The query after reparenting is recorded"), GetPathfindingLastRecord(AfterReparent));
		TestTrue(TEXT("The recorder rotates the owner identity after reparenting"), BeforeReparent.OwnerId != AfterReparent.OwnerId);
		CopyPathfindingRecordedIdentities(Identities);
		TestTrue(TEXT("The new recorder identity publishes the new object trace ID"),
			Identities.ContainsByPredicate([AfterObjectId, &AfterReparent](const FPathfindingIdentity& Identity)
			{
				return Identity.Id == AfterReparent.OwnerId && Identity.ObjectId == AfterObjectId;
			}));
		ToggleNavigationPathfindingChannel(false);
		PollNavigationInsightsGates();
		CopyPathfindingRecordedIdentities(Identities);
		TestTrue(TEXT("Stopping releases retained owner metadata"), Identities.IsEmpty());
		ToggleNavigationPathfindingChannel(true);
		PollNavigationInsightsGates();
		Query.Owner = FirstOwner;
		Fixture.Navigation->FindPathSync(Query);
		FirstOwner->MarkAsGarbage();
		PollNavigationPathfindingIdentities();
		CopyPathfindingRecordedIdentities(Identities);
		TestFalse(TEXT("Expired owner metadata is removed during identity polling"),
			Identities.ContainsByPredicate([AfterObjectId](const FPathfindingIdentity& Identity)
			{
				return Identity.ObjectId == AfterObjectId;
			}));

		APlayerController* const Controller = Fixture.World->SpawnActor<APlayerController>();
		APawn* const FirstPawn = Fixture.World->SpawnActor<APawn>();
		APawn* const SecondPawn = Fixture.World->SpawnActor<APawn>();
		if (!TestNotNull(TEXT("The identity fixture creates a controller"), Controller)
			|| !TestNotNull(TEXT("The identity fixture creates its first pawn"), FirstPawn)
			|| !TestNotNull(TEXT("The identity fixture creates its second pawn"), SecondPawn))
		{
			return false;
		}
		Controller->Possess(FirstPawn);
		Query.Owner = Controller;
		Fixture.Navigation->FindPathSync(Query);
		CopyPathfindingRecordedIdentities(Identities);
		const uint64 ControllerObjectId = FObjectTrace::GetObjectId(Controller);
		uint64 FirstIdentityId = 0;
		for (const FPathfindingIdentity& Identity : Identities)
		{
			if (Identity.ObjectId == ControllerObjectId)
			{
				FirstIdentityId = Identity.Id;
				TestEqual(TEXT("The first controller identity targets its first pawn"), Identity.AliasObjectId, FObjectTrace::GetObjectId(FirstPawn));
			}
		}
		Controller->Possess(SecondPawn);
		Async(EAsyncExecution::Thread, [Query]()
		{
			ObservePathfindingRejection(FNavAgentProperties(), Query);
		}).Get();
		FPathfindingRecord WorkerRecord;
		TestTrue(TEXT("A worker query after possession is recorded"), GetPathfindingLastRecord(WorkerRecord));
		CopyPathfindingRecordedIdentities(Identities);
		const FPathfindingIdentity* const WorkerOwner = Identities.FindByPredicate([&WorkerRecord](const FPathfindingIdentity& Identity)
		{
			return Identity.Id == WorkerRecord.OwnerId;
		});
		if (TestNotNull(TEXT("The worker owner identity is published"), WorkerOwner))
		{
			TestEqual(TEXT("Worker queries retain their exact controller object"), WorkerOwner->ObjectId, ControllerObjectId);
			TestEqual(TEXT("Worker queries omit an uncertain pawn alias"), WorkerOwner->AliasObjectId, uint64(0));
		}
		PollNavigationPathfindingIdentities();
		CopyPathfindingRecordedIdentities(Identities);
		bool bFoundChangedAlias = false;
		for (const FPathfindingIdentity& Identity : Identities)
		{
			if (Identity.ObjectId == ControllerObjectId && Identity.Id != WorkerRecord.OwnerId)
			{
				bFoundChangedAlias = true;
				TestTrue(TEXT("A changed alias uses a distinct recorder identity"), FirstIdentityId != 0 && Identity.Id != FirstIdentityId);
				TestEqual(TEXT("Polling publishes the newly possessed pawn"), Identity.AliasObjectId, FObjectTrace::GetObjectId(SecondPawn));
			}
		}
		TestTrue(TEXT("The controller remains addressable after possession changes"), bFoundChangedAlias);
		return !HasAnyErrors();
	}

	if (Parameters == TEXT("FilterDedup") || Parameters == TEXT("Disabled") || Parameters == TEXT("Benchmark"))
	{
		if (Parameters == TEXT("Disabled"))
		{
			TestFalse(TEXT("An off channel owns no collection storage"), HasPathfindingCollectionState());
			const uint64 AllocationsBefore = GetPathfindingCollectionAllocations();
			const uint64 EventsBefore = GetPathfindingTotalQueryEvents();
			for (int32 Index = 0; Index < 10000; ++Index)
			{
				Fixture.Navigation->FindPathSync(Fixture.Query());
			}

			TestFalse(TEXT("Disabled solves allocate no recorder state"), HasPathfindingCollectionState());
			TestEqual(TEXT("Disabled solves never enter the collection allocation path"), GetPathfindingCollectionAllocations(), AllocationsBefore);
			TestEqual(TEXT("Disabled solves emit no pathfind events"), GetPathfindingTotalQueryEvents(), EventsBefore);
			TestEqual(TEXT("Disabled solves record no pathfind events"), GetPathfindingRecordedQueries(), uint64(0));
			TestFalse(TEXT("Disabled solves never install an observer"), IsPathfindingObserved());
			return !HasAnyErrors();
		}

		if (Parameters == TEXT("FilterDedup"))
		{
			ToggleNavigationPathfindingChannel(true);
			PollNavigationInsightsGates();
			Fixture.Navigation->FindPathSync(Fixture.Query());
			Fixture.Navigation->FindPathSync(Fixture.Query());
			TestEqual(TEXT("Two real solves produce two pathfind events"), GetPathfindingRecordedQueries(), uint64(2));
			TestEqual(TEXT("Identical effective filters share one snapshot"), GetPathfindingFilterCount(), uint64(1));
			FPathFindingQuery Changed = Fixture.Query();
			FSharedNavQueryFilter Filter = Fixture.NavMesh->GetDefaultQueryFilter()->GetCopy();
			Filter->SetAreaCost(RECAST_DEFAULT_AREA, 2.f);
			Changed.QueryFilter = Filter;
			Fixture.Navigation->FindPathSync(Changed);
			TestEqual(TEXT("An effective area-cost change records a distinct filter"), GetPathfindingFilterCount(), uint64(2));
			ToggleNavigationPathfindingChannel(false);
			ToggleNavigationPathfindingChannel(true);
			TestEqual(TEXT("A restart before gate polling clears retained filters"), GetPathfindingFilterCount(), uint64(0));
			TestEqual(TEXT("A rapid restart drops previous pathfind contexts and results"), GetPathfindingRecordedQueries(), uint64(0));
			TestEqual(TEXT("A rapid restart drops previous path identities"), GetPathfindingRecordedPaths(), uint64(0));
			TArray<FPathfindingIdentity> RestartIdentities;
			CopyPathfindingRecordedIdentities(RestartIdentities);
			TestTrue(TEXT("A rapid restart clears published identities"), RestartIdentities.IsEmpty());
			Fixture.Navigation->FindPathSync(Fixture.Query());
			TestEqual(TEXT("The next solve republishes its effective filter"), GetPathfindingFilterCount(), uint64(1));
			ToggleNavigationPathfindingChannel(true);
			TestEqual(TEXT("Enabling an already enabled channel preserves this session"), GetPathfindingFilterCount(), uint64(1));
			CopyPathfindingRecordedIdentities(RestartIdentities);
			TestFalse(TEXT("The next solve republishes its identities"), RestartIdentities.IsEmpty());
			ToggleNavigationPathfindingChannel(false);
			PollNavigationInsightsGates();
			TestFalse(TEXT("Stopping frees filter and pathfind maps"), HasPathfindingCollectionState());
			return !HasAnyErrors();
		}

		ON_SCOPE_EXIT
		{
			ToggleNavigationPathfindingChannel(false);
			PollNavigationInsightsGates();
		};
		FPathFindingQuery Query = Fixture.Query();
		for (int32 Index = 0; Index < 1000; ++Index)
		{
			Fixture.Navigation->FindPathSync(Query);
		}

		// The engine hooks are always compiled in, so this build cannot measure a query without them.
		// ChannelOff is the idle cost: each hook loads one atomic and branches.
		for (const bool bChannelOn : { false, true })
		{
			ToggleNavigationPathfindingChannel(bChannelOn);
			PollNavigationInsightsGates();

			constexpr int32 Count = 10000;
			const uint64 Start = FPlatformTime::Cycles64();
			for (int32 Index = 0; Index < Count; ++Index)
			{
				Fixture.Navigation->FindPathSync(Query);
			}

			const double Nanoseconds = static_cast<double>(FPlatformTime::Cycles64() - Start)
				* FPlatformTime::GetSecondsPerCycle64() * 1.e9 / Count;
			AddInfo(FString::Printf(TEXT("PathfindingBenchmark mode=%s count=%d ns_per_query=%.3f observer=%d pathfinds=%llu filters=%llu"),
				bChannelOn ? TEXT("ChannelOn") : TEXT("ChannelOff"), Count, Nanoseconds, IsPathfindingObserved(), GetPathfindingRecordedQueries(), GetPathfindingFilterCount()));
		}

		return !HasAnyErrors();
	}

	if (Parameters == TEXT("AttemptRecording"))
	{
		UObject* const Owner = NewObject<UObjectRedirector>(Fixture.World);
		ToggleNavigationPathfindingChannel(true);
		PollNavigationInsightsGates();
		const FNavigationPathfindingRejectedAttempt Attempt{Owner, Fixture.Start, Fixture.End,
			ENavigationPathfindingRejectionReason::InvalidContext, TEXT("Invalid instigator"), 12.};
		if (IsPathfindingObserved())
		{
			MakePathfindingRejectedAttemptCallback(Attempt)();
		}

		TestEqual(TEXT("One rejected caller attempt produces one recorded result"), GetPathfindingRecordedQueries(), uint64(1));
		TArray<FPathfindingIdentity> Identities;
		CopyPathfindingRecordedIdentities(Identities);
		TestTrue(TEXT("The existing recording-scoped identity captures the attempt owner"), Identities.ContainsByPredicate(
			[Owner](const FPathfindingIdentity& Identity) { return Identity.Name == Owner->GetName(); }));
		ToggleNavigationPathfindingChannel(false);
		PollNavigationInsightsGates();
		const uint64 Events = GetPathfindingTotalQueryEvents();
		const uint64 Allocations = GetPathfindingCollectionAllocations();
		if (IsPathfindingObserved())
		{
			MakePathfindingRejectedAttemptCallback(Attempt)();
		}

		TestEqual(TEXT("The disabled gate emits no event"), GetPathfindingTotalQueryEvents(), Events);
		TestEqual(TEXT("The disabled gate allocates no recording state"), GetPathfindingCollectionAllocations(), Allocations);
		return !HasAnyErrors();
	}

	FObserver Observer;
	FObserverSnapshot Observed;
	if (!TestTrue(TEXT("The test observer registers"), RegisterPathfindingObserver(Observer)))
	{
		return false;
	}

	ON_SCOPE_EXIT
	{
		UnregisterPathfindingObserver(Observer);
	};
	FPathFindingQuery Query = Fixture.Query();
	if (Parameters == TEXT("ReadyPartialPoints"))
	{
		TArray<TFunction<void()>> Callbacks;
		const FNavPathSharedPtr Path = MakeShared<FNavMeshPath, ESPMode::ThreadSafe>();
		Path->CastPath<FNavMeshPath>()->PathCorridor = {71};

		Path->GetPathPoints() = {FNavPathPoint(Fixture.Start, 71), FNavPathPoint(Fixture.End, 71)};
		Path->SetIsPartial(true);
		Path->MarkReady();
		TestFalse(TEXT("The partial mesh path has not been string pulled"), Path->CastPath<FNavMeshPath>()->IsStringPulled());

		{
			TGuardValue<TArray<TFunction<void()>>*> DeferredGuard(DeferredCallbacks, &Callbacks);
			FPathfindingCommitScope CommitScope(&DeferCallback);
			ObservePathfindingCallback(FNavAgentProperties(), Query, [Path]()
			{
				FPathFindingResult Result(ENavigationQueryResult::Success);
				Result.Path = Path;

				return Result;
			});
			{
				const FNavPathSharedPtr Placeholder = MakeShared<FNavMeshPath, ESPMode::ThreadSafe>();
				Placeholder->GetPathPoints() = Path->GetPathPoints();
				Placeholder->CastPath<FNavMeshPath>()->PathCorridor = {71, 72};
				Placeholder->MarkReady();
				ObservePathfindingCallback(FNavAgentProperties(), Query, [Placeholder]()
				{
					FPathFindingResult Result(ENavigationQueryResult::Fail);
					Result.Path = Placeholder;

					return Result;
				});
			}
		}
		Path->GetPathPoints().Reset();
		if (!TestEqual(TEXT("Each solve queues one deferred observation"), Callbacks.Num(), 2))
		{
			return false;
		}

		Callbacks[0]();
		Observed = Observer.Snapshot();
		if (!TestEqual(TEXT("The ready path commits one observation"), Observed.Observations.Num(), 1)
			|| !Observed.Observations[0].PathSnapshot.IsSet())
		{
			return false;
		}

		TestEqual(TEXT("Ready partial route points survive deferred path reuse"), Observed.Observations[0].PathSnapshot->Points.Num(), 2);
		TestTrue(TEXT("Ready partial points do not require a string-pulled path"), Observed.Observations[0].PathSnapshot->bHasRoutePoints);
		Callbacks[1]();
		Observed = Observer.Snapshot();
		if (TestEqual(TEXT("The ready path and unready placeholder both commit"), Observed.Observations.Num(), 2)
			&& TestTrue(TEXT("The placeholder observation contains its path snapshot"), Observed.Observations[1].PathSnapshot.IsSet()))
		{
			TestFalse(TEXT("Ready unsmoothed placeholder points are not authoritative route points"), Observed.Observations[1].PathSnapshot->bHasRoutePoints);
		}

		return !HasAnyErrors();
	}
	if (Parameters == TEXT("DeferredCommit") || Parameters == TEXT("DeferredDiscard")
		|| Parameters == TEXT("DeferredReusedPath") || Parameters == TEXT("DeferredNoCorridor")
		|| Parameters == TEXT("DeferredCorridor"))
	{
		const bool bDeferredCorridor = Parameters == TEXT("DeferredCorridor");
		Observer.bCaptureCorridor = bDeferredCorridor;
		FNavigationPathfindingCorridorMetadata ExpectedMetadata;
		const bool bReusedPath = Parameters == TEXT("DeferredReusedPath");
		const bool bNoCorridor = Parameters == TEXT("DeferredNoCorridor");
		if (bReusedPath)
		{
			Query.PathInstanceToFill = Fixture.NavMesh->CreatePathInstance<FNavMeshPath>(Query);
		}
		if (bNoCorridor)
		{
			Query.NavDataFlags = ERecastPathFlags::SkipStringPulling;
		}
		FVector CapturedEnd = FVector::ZeroVector;
		double CapturedLength = 0.;
		TArray<TFunction<void()>> Callbacks;
		{
			TGuardValue<TArray<TFunction<void()>>*> DeferredGuard(DeferredCallbacks, &Callbacks);
			FPathfindingCommitScope CommitScope(&DeferCallback);
			const FPathFindingResult Result = Fixture.Navigation->FindPathSync(Query);
			TestTrue(TEXT("Deferring observation preserves a successful solve"), Result.IsSuccessful());
			if (!Result.Path || Result.Path->GetPathPoints().IsEmpty())
			{
				return false;
			}
			CapturedEnd = Result.Path->GetPathPoints().Last().Location;
			CapturedLength = Result.Path->GetLength();
			if (bDeferredCorridor)
			{
				const FNavMeshPath* const MeshPath = Result.Path->CastPath<FNavMeshPath>();
				dtNavMesh* const Mesh = Fixture.NavMesh->GetRecastMesh();
				if (!TestTrue(TEXT("The solved path has a corridor"), Mesh && MeshPath && !MeshPath->PathCorridor.IsEmpty()))
				{
					return false;
				}

				const dtMeshTile* Tile = nullptr;
				const dtPoly* Polygon = nullptr;
				if (!TestTrue(TEXT("The solved polygon exists before commit"),
					dtStatusSucceed(Mesh->getTileAndPolyByRef(MeshPath->PathCorridor[0], &Tile, &Polygon))
					&& Tile && Tile->header && Polygon))
				{
					return false;
				}

				ExpectedMetadata.TileRef = Mesh->getTileRef(Tile);
				ExpectedMetadata.Coordinates = FIntPoint(Tile->header->x, Tile->header->y);
				ExpectedMetadata.Area = Polygon->getArea();
				TestTrue(TEXT("The solve tile is removed before commit delivery"),
					dtStatusSucceed(Mesh->removeTile(ExpectedMetadata.TileRef, nullptr, nullptr)));
			}
			if (bNoCorridor)
			{
				TestTrue(TEXT("The unsmoothed path has nonzero point length"), CapturedLength > 0.);
				TestEqual(TEXT("The fixture has no generated corridor length"), Result.Path->CastPath<FNavMeshPath>()->GetTotalPathLength(), 0.);
			}
			if (bReusedPath)
			{
				Query.EndLocation = FMath::Lerp(Fixture.Start, Fixture.End, 0.5);
				const FPathFindingResult Second = Fixture.Navigation->FindPathSync(Query);
				TestTrue(TEXT("A second solve reuses the same path identity"), Second.IsSuccessful() && Second.Path == Result.Path);
				if (!Second.Path || Second.Path->GetPathPoints().IsEmpty())
				{
					return false;
				}
				TestFalse(TEXT("The second solve overwrites the first endpoint"), Second.Path->GetPathPoints().Last().Location.Equals(CapturedEnd));
			}
		}
		Observed = Observer.Snapshot();
		TestTrue(TEXT("No observer receives uncommitted path data"), Observed.Observations.IsEmpty());
		const int32 ExpectedCallbacks = bReusedPath ? 2 : 1;
		if (!TestEqual(TEXT("Each solve queues one commit callback"), Callbacks.Num(), ExpectedCallbacks))
		{
			return false;
		}
		if (Parameters != TEXT("DeferredDiscard"))
		{
			Callbacks[0]();
			Observed = Observer.Snapshot();
			if (TestEqual(TEXT("Commit delivers one observed solve"), Observed.Observations.Num(), 1))
			{
				if (!TestTrue(TEXT("Commit retains the transaction-owned path snapshot"), Observed.Observations[0].PathSnapshot.IsSet()
					&& !Observed.Observations[0].PathSnapshot->Points.IsEmpty()))
				{
					return false;
				}
				TestEqual(TEXT("The snapshot retains the first solve's endpoint"), Observed.Observations[0].PathSnapshot->Points.Last().Location, CapturedEnd);
				if (bDeferredCorridor)
				{
					const TArray<FNavigationPathfindingCorridorMetadata>& Metadata = Observed.Observations[0].CorridorMetadata;
					if (!TestTrue(TEXT("Commit retains immutable corridor metadata"), !Metadata.IsEmpty()))
					{
						return false;
					}

					TestTrue(TEXT("Removed storage retains solve-time coordinates"), Metadata[0].bHasCoordinates);
					TestEqual(TEXT("Commit retains the removed tile identity"), Metadata[0].TileRef, ExpectedMetadata.TileRef);
					TestEqual(TEXT("Commit retains the removed tile coordinates"), Metadata[0].Coordinates, ExpectedMetadata.Coordinates);
					TestEqual(TEXT("Commit retains the removed polygon area"), Metadata[0].Area, ExpectedMetadata.Area);
				}
				if (bNoCorridor)
				{
					TestEqual(TEXT("Missing corridor edges preserve the captured point length"), Observed.Observations[0].PathSnapshot->Length, CapturedLength);
				}
			}
			if (bReusedPath)
			{
				Callbacks[1]();
				Observed = Observer.Snapshot();
				if (!TestEqual(TEXT("Both immutable snapshots are delivered"), Observed.Observations.Num(), 2)
					|| !TestEqual(TEXT("Both solve results are delivered"), Observed.Results.Num(), 2)
					|| !TestTrue(TEXT("Both snapshots retain solve points"),
						Observed.Observations[0].PathSnapshot.IsSet() && Observed.Observations[1].PathSnapshot.IsSet()
						&& !Observed.Observations[0].PathSnapshot->Points.IsEmpty()
						&& !Observed.Observations[1].PathSnapshot->Points.IsEmpty()))
				{
					return false;
				}
				TestTrue(TEXT("Results retain the common logical path identity"), Observed.Results[0].Path == Observed.Results[1].Path);
				TestFalse(TEXT("Snapshots retain distinct solve endpoints"), Observed.Observations[0].PathSnapshot->Points.Last().Location.Equals(
					Observed.Observations[1].PathSnapshot->Points.Last().Location));
			}
		}
		Callbacks.Reset();
		if (Parameters == TEXT("DeferredDiscard"))
		{
			Observed = Observer.Snapshot();
			TestTrue(TEXT("Discarding a transaction emits no observed solve"), Observed.Observations.IsEmpty());
		}
		return !HasAnyErrors();
	}

	if (Parameters == TEXT("RejectedAttempt"))
	{
		for (uint8 Reason = 1; Reason <= static_cast<uint8>(ENavigationPathfindingRejectionReason::NoNavigationData); ++Reason)
		{
			MakePathfindingRejectedAttemptCallback({Fixture.World, Fixture.Start, Fixture.End,
				static_cast<ENavigationPathfindingRejectionReason>(Reason), TEXT("Invalid instigator"), 12.})();
		}

		Observed = Observer.Snapshot();
		TestEqual(TEXT("Each rejection produces exactly one observer callback"), Observed.RejectedAttempts.Num(), 5);
		TestTrue(TEXT("No rejected attempt dispatches an engine pathfind"), Observed.Observations.IsEmpty());
		for (int32 Index = 0; Index < Observed.RejectedAttempts.Num(); ++Index)
		{
			const FNavigationPathfindingRejectedAttempt& Attempt = Observed.RejectedAttempts[Index];
			TestEqual(TEXT("Every exact rejection reason reaches the observer"), static_cast<uint8>(Attempt.Reason), static_cast<uint8>(Index + 1));
			TestEqual(TEXT("The observer retains caller game time"), Attempt.GameTime, 12.);
			TestEqual(TEXT("The observer retains requested endpoints"), Attempt.End, Fixture.End);
			TestTrue(TEXT("Attempt identities are nonzero and distinct"), Observed.RejectedIds[Index] != 0
				&& (Index == 0 || Observed.RejectedIds[Index] != Observed.RejectedIds[Index - 1]));
		}

		Observer.AttemptTime = 3.25;
		FNavigationPathfindingRejectedAttempt WorldlessAttempt;
		WorldlessAttempt.Reason = ENavigationPathfindingRejectionReason::NoNavigationData;
		TFunction<void()> DelayedAttempt = MakePathfindingRejectedAttemptCallback(WorldlessAttempt);
		Observer.AttemptTime = 30.;
		DelayedAttempt();
		Observed = Observer.Snapshot();
		if (TestFalse(TEXT("The deferred rejection is delivered"), Observed.RejectedAttempts.IsEmpty()))
		{
			TestEqual(TEXT("Deferred rejection preserves its captured recording clock"),
				Observed.RejectedAttempts.Last().RecordingTime.Get(-1.), 3.25);
		}

		return !HasAnyErrors();
	}

	if (Parameters == TEXT("NoNavigationData"))
	{
		UNavigationSystemV1* const EmptyNavigation = NewObject<UNavigationSystemV1>(Fixture.World);
		const FPathFindingResult Result = EmptyNavigation->FindPathSync(FPathFindingQuery());
		TestEqual(TEXT("A missing nav data request returns Error"), Result.Result, ENavigationQueryResult::Error);
		Observed = Observer.Snapshot();
		if (!TestEqual(TEXT("A rejected sync request is observed once"), Observed.Observations.Num(), 1))
		{
			return false;
		}

		TestEqual(TEXT("The rejection names the missing-data stage"), Observed.Observations[0].Diagnostics.Stage,
			ENavigationPathfindingStage::NoNavigationData);
		EmptyNavigation->FindPathAsync(Query.NavAgentProperties, FPathFindingQuery(), FNavPathQueryDelegate());
		Observed = Observer.Snapshot();
		TestEqual(TEXT("A rejected async request is also observed"), Observed.Observations.Num(), 2);
		return !HasAnyErrors();
	}

	if (Parameters == TEXT("StartNotNavigable"))
	{
		Query.StartLocation += FVector(1.e7, 1.e7, 1.e7);
	}
	else if (Parameters == TEXT("EndNotNavigable"))
	{
		Query.EndLocation += FVector(1.e7, 1.e7, 1.e7);
	}
	else if (Parameters == TEXT("PartialUnreachable"))
	{
		Query.EndLocation = Fixture.Island;
	}
	else if (Parameters == TEXT("PartialOutOfNodes"))
	{
		FSharedNavQueryFilter Filter = Fixture.NavMesh->GetDefaultQueryFilter()->GetCopy();
		Filter->SetMaxSearchNodes(8);
		Query.QueryFilter = Filter;
	}
	else if (Parameters == TEXT("Async"))
	{
		bool bDelivered = false;
		const uint32 Id = Fixture.Navigation->FindPathAsync(Query.NavAgentProperties, Query,
			FNavPathQueryDelegate::CreateLambda([this, &bDelivered](uint32 QueryId,
				ENavigationQueryResult::Type Result, FNavPathSharedPtr Path)
			{
				TestEqual(TEXT("The async result succeeds"), Result, ENavigationQueryResult::Success);
				bDelivered = true;
			}));
		const double Timeout = FPlatformTime::Seconds() + 10.;
		while (!bDelivered && FPlatformTime::Seconds() < Timeout)
		{
			CastChecked<UNavigationPathfindingTestNavigationSystem>(Fixture.Navigation)->WaitForAsyncQueriesForTests();
			Fixture.Navigation->Tick(0.01f);
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			FPlatformProcess::SleepNoStats(0.001f);
		}

		CastChecked<UNavigationPathfindingTestNavigationSystem>(Fixture.Navigation)->WaitForAsyncQueriesForTests();
		Fixture.Navigation->AbortAsyncFindPathRequest(Id);
		Fixture.Navigation->Tick(0.01f);
		Observed = Observer.Snapshot();
		TestTrue(TEXT("The engine delivers the async pathfind"), bDelivered);
		if (bDelivered && TestEqual(TEXT("The async solve is recorded once"), Observed.Observations.Num(), 1))
		{
			TestEqual(TEXT("The solve retains its queue request ID"), Observed.Observations[0].AsyncId, Id);
			TestEqual(TEXT("Queue, solve and delivery stages are recorded"), Observed.AsyncStages.Num(), 3);
			TestTrue(TEXT("Queue precedes solve and delivery"), Observed.AsyncStages == TArray<ENavigationPathfindingAsyncStage>{
				ENavigationPathfindingAsyncStage::Queued, ENavigationPathfindingAsyncStage::Solve, ENavigationPathfindingAsyncStage::Delivery});
		}

		return !HasAnyErrors();
	}
	else if (Parameters == TEXT("BackendFallback"))
	{
		double Length = 0.;
		double Cost = 0.;
		Fixture.NavMesh->CalcPathLengthAndCost(Query.StartLocation, Query.EndLocation, Length, Cost);
		Observed = Observer.Snapshot();
		if (!TestEqual(TEXT("A direct length/cost solve is recorded once"), Observed.Observations.Num(), 1))
		{
			return false;
		}

		TestEqual(TEXT("The solve is identified as a backend fallback"), Observed.Observations[0].Purpose,
			ENavigationPathfindingPurpose::BackendFallback);
		return !HasAnyErrors();
	}
	else if (Parameters.StartsWith(TEXT("Hierarchical")))
	{
#if WITH_NAVMESH_CLUSTER_LINKS
		Query.EndLocation = Parameters == TEXT("HierarchicalDisconnected") ? Fixture.Island : Fixture.End;
		if (Parameters == TEXT("HierarchicalProjection"))
		{
			Query.StartLocation = Fixture.Start + FVector(0., 0., 100000.);
		}

		int32 Visited = 0;
		const ANavigationData* const NavigationData = Fixture.NavMesh;
		TestEqual(TEXT("Hierarchical reachability distinguishes connected and rejected endpoints"),
			NavigationData->TestHierarchicalPath(Query.NavAgentProperties, Query, &Visited),
			Parameters == TEXT("HierarchicalDispatcher"));
		Observed = Observer.Snapshot();
		if (!TestEqual(TEXT("Hierarchical reachability records one outer observation"), Observed.Observations.Num(), 1))
		{
			return false;
		}

		const FNavigationPathfindingDiagnostics& Diagnostics = Observed.Observations[0].Diagnostics;
		TestEqual(TEXT("Completed cluster tests do not retain a failed projection stage"), Diagnostics.Stage,
			Parameters == TEXT("HierarchicalProjection") ? ENavigationPathfindingStage::StartProjection :
				ENavigationPathfindingStage::Complete);
		if (Parameters != TEXT("HierarchicalProjection"))
		{
			TestTrue(TEXT("Both endpoints actually projected"), Diagnostics.bHasStartProjection && Diagnostics.bHasEndProjection);
			TestTrue(TEXT("The cluster search records its raw Detour status"), Diagnostics.Status != 0);
			TestEqual(TEXT("Cluster diagnostics retain the measured visited count"), Diagnostics.NodePoolCount, Visited);
		}
#endif

		return !HasAnyErrors();
	}
	else if (Parameters == TEXT("TestDispatcher"))
	{
		int32 Visited = 0;
		const ANavigationData* const NavigationData = Fixture.NavMesh;
		TestTrue(TEXT("The reachability dispatcher succeeds"), NavigationData->TestPath(Query.NavAgentProperties, Query, &Visited));
		Observed = Observer.Snapshot();
		if (!TestEqual(TEXT("The reachability pathfind is recorded once"), Observed.Observations.Num(), 1))
		{
			return false;
		}

		TestEqual(TEXT("Reachability has its own purpose"), Observed.Observations[0].Purpose, ENavigationPathfindingPurpose::Test);
		TestFalse(TEXT("Reachability invents no returned path"), Observed.Results[0].Path.IsValid());
		return !HasAnyErrors();
	}

	const FPathFindingResult Result = Fixture.Navigation->FindPathSync(Query);
	Observed = Observer.Snapshot();
	if (!TestEqual(TEXT("One generic solve produces one observation"), Observed.Observations.Num(), 1))
	{
		return false;
	}

	const FNavigationPathfindingDiagnostics& Diagnostics = Observed.Observations[0].Diagnostics;
	TestTrue(TEXT("The query has measured start/end cycles"), Observed.Observations[0].EndCycle >= Observed.Observations[0].StartCycle);
	if (Parameters == TEXT("StartNotNavigable") || Parameters == TEXT("EndNotNavigable"))
	{
		const bool bStart = Parameters == TEXT("StartNotNavigable");
		TestEqual(TEXT("The diagnostic identifies the failed projection"), Diagnostics.Stage,
			bStart ? ENavigationPathfindingStage::StartProjection : ENavigationPathfindingStage::EndProjection);
		TestTrue(TEXT("Actual half-extents were captured"), Diagnostics.Extent.X > 0. && Diagnostics.Extent.Z > 0.);
		TestEqual(TEXT("A failed projection has no projected polygon"), bStart ? Diagnostics.StartPoly : Diagnostics.EndPoly, uint64(0));
	}
	else
	{
		TestTrue(TEXT("The real pathfind returns a path"), Result.Path.IsValid());
		if (Result.Path)
		{
			const bool bPartial = Parameters == TEXT("PartialUnreachable") || Parameters == TEXT("PartialOutOfNodes");
			TestEqual(TEXT("The path preserves complete versus partial"), Result.Path->IsPartial(), bPartial);
			TestFalse(TEXT("The returned points are retained"), Result.Path->GetPathPoints().IsEmpty());
			TestEqual(TEXT("Node exhaustion is distinct from disconnected topology"), Diagnostics.bOutOfNodes,
				Parameters == TEXT("PartialOutOfNodes"));
			TestTrue(TEXT("The completed solve records a raw Detour status"), Diagnostics.Status != 0);
		}
	}

	if (Parameters == TEXT("RepathInvalidation") && Result.Path)
	{
		Result.Path->EnableRecalculationOnInvalidation(true);
		dtTileRef OtherTile = 0;
		TestTrue(TEXT("A second changed tile layer exists"), Fixture.AddStrip(1, OtherTile));
		FNavMeshPath* const MeshPath = Result.Path->CastPath<FNavMeshPath>();
		MeshPath->PathCorridor.Add(Fixture.Mesh->getPolyRefBase(Fixture.Mesh->getTileByRef(OtherTile)));
		Fixture.NavMesh->OnNavMeshTilesUpdated({FNavTileRef(Fixture.Tile), FNavTileRef(OtherTile)});
		Observed = Observer.Snapshot();
		TestEqual(TEXT("Invalidation records every matching changed layer"), Observed.InvalidatedTiles.Num(), 2);
		bool bListenerSolveSucceeded = false;
		const FDelegateHandle Listener = Result.Path->AddObserver(
			FNavigationPath::FPathObserverDelegate::FDelegate::CreateLambda(
				[&Fixture, &bListenerSolveSucceeded, Query] AUTORTFM_ENABLE (FNavigationPath*, ENavPathEvent::Type Event)
				{
					if (Event == ENavPathEvent::UpdatedDueToNavigationChanged)
					{
						bListenerSolveSucceeded = Fixture.Navigation->FindPathSync(Query).IsSuccessful();
					}
				}));
		Fixture.NavMesh->RequestRePath(Result.Path, ENavPathUpdateType::NavigationChanged);
		Fixture.NavMesh->TickActor(0.1f, LEVELTICK_All, Fixture.NavMesh->PrimaryActorTick);
		Result.Path->RemoveObserver(Listener);
		Observed = Observer.Snapshot();
		TestTrue(TEXT("The path update listener completes an independent solve"), bListenerSolveSucceeded);
		if (TestEqual(TEXT("The repath and listener solve are each recorded once"), Observed.Observations.Num(), 3))
		{
			TestTrue(TEXT("The repath keeps its navigation-change reason"),
				Observed.Observations[1].RepathReason == ENavPathUpdateType::NavigationChanged);
			TestFalse(TEXT("An independent listener solve inherits no repath reason"),
				Observed.Observations[2].RepathReason.IsSet());
		}
	}

	return !HasAnyErrors();
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNavigationPathfindingTransactionTest,
	"System.Navigation.Insights.Pathfinding.Transactions",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

void FNavigationPathfindingTransactionTest::GetTests(
	TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	const TCHAR* Cases[] = {TEXT("FindPathCommit"), TEXT("FindPathAbort"),
		TEXT("RejectedAttemptCommit"), TEXT("RejectedAttemptAbort")};
	for (const TCHAR* Case : Cases)
	{
		OutBeautifiedNames.Add(Case);
		OutTestCommands.Add(Case);
	}
}

bool FNavigationPathfindingTransactionTest::RunTest(const FString& Parameters)
{
#if UE_AUTORTFM
	if (!AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
	{
		AddInfo(TEXT("The AutoRTFM runtime is disabled; transaction recording coverage is skipped."));
		return true;
	}

	using namespace UE::Navigation;
	using namespace UE::Navigation::PathfindingTests;
	const bool bWasEnabled = IsNavigationPathfindingEnabled();
	if (!PrepareIsolatedRecording())
	{
		AddInfo(TEXT("Active pathfinding recording owns the observer; the isolated transaction test is skipped."));

		return true;
	}

	ON_SCOPE_EXIT
	{
		ToggleNavigationPathfindingChannel(false);
		PollNavigationInsightsGates();
		ToggleNavigationPathfindingChannel(bWasEnabled);
		PollNavigationInsightsGates();
	};
	if (!TestFalse(TEXT("The transaction test owns the observer slot"), IsPathfindingObserved()))
	{
		return false;
	}

	FWorld Fixture;
	if (!TestTrue(TEXT("The fixture builds a real navmesh"), Fixture.Initialize()))
	{
		return false;
	}

	ToggleNavigationPathfindingChannel(true);
	PollNavigationInsightsGates();
	if (!TestTrue(TEXT("Recording installs the observer"), IsPathfindingObserved()))
	{
		return false;
	}

	const bool bAbort = Parameters == TEXT("FindPathAbort") || Parameters == TEXT("RejectedAttemptAbort");
	const bool bRejectedAttempt = Parameters == TEXT("RejectedAttemptCommit")
		|| Parameters == TEXT("RejectedAttemptAbort");
	const FPathFindingQuery Query = Fixture.Query();
	FNavPathSharedPtr Path;
	uint64 RecordsBeforeCommit = MAX_uint64;
	uint64 PathsBeforeCommit = MAX_uint64;
	bool bAttemptExecuted = false;
	const uint64 EventsBefore = GetPathfindingTotalQueryEvents();
	const AutoRTFM::ETransactionResult TransactionResult = AutoRTFM::Transact(
		[&Fixture, &Query, &Path, &RecordsBeforeCommit, &PathsBeforeCommit,
			&bAttemptExecuted, bAbort, bRejectedAttempt]
		{
			bool bSucceeded = true;
			if (bRejectedAttempt)
			{
				const FNavigationPathfindingRejectedAttempt Attempt{Fixture.World, Fixture.Start, Fixture.End,
					ENavigationPathfindingRejectionReason::NoNavigationSystem, TEXT("Unavailable"), 0.};
				AutoRTFM::OnCommit(MakePathfindingRejectedAttemptCallback(Attempt));
			}
			else
			{
				const FPathFindingResult Result = Fixture.Navigation->FindPathSync(Query);
				Path = Result.Path;
				bSucceeded = Result.IsSuccessful();
			}

			AutoRTFM::Open([&RecordsBeforeCommit, &PathsBeforeCommit, &bAttemptExecuted, bSucceeded]
			{
				RecordsBeforeCommit = GetPathfindingRecordedQueries();
				PathsBeforeCommit = GetPathfindingRecordedPaths();
				bAttemptExecuted = bSucceeded;
			});
			if (bAbort)
			{
				AutoRTFM::AbortTransaction();
			}
		});
	TestTrue(TEXT("The transaction executes the requested attempt successfully"), bAttemptExecuted);
	TestEqual(TEXT("No pathfind record is visible before commit"), RecordsBeforeCommit, uint64(0));
	TestEqual(TEXT("The recorder retains no path before commit"), PathsBeforeCommit, uint64(0));
	TestEqual(TEXT("The transaction reaches the requested outcome"), TransactionResult,
		bAbort ? AutoRTFM::ETransactionResult::AbortedByRequest : AutoRTFM::ETransactionResult::Committed);
	const uint64 ExpectedRecords = bAbort ? 0 : 1;
	TestEqual(TEXT("Only committed attempts produce a record"), GetPathfindingRecordedQueries(), ExpectedRecords);
	TestEqual(TEXT("Only committed attempts emit an event"),
		GetPathfindingTotalQueryEvents() - EventsBefore, ExpectedRecords);
	const uint64 ExpectedPaths = !bAbort && !bRejectedAttempt ? 1 : 0;
	TestEqual(TEXT("Only committed solves retain a path entry"), GetPathfindingRecordedPaths(), ExpectedPaths);
	TestEqual(TEXT("Only committed solves retain a filter"), GetPathfindingFilterCount(), ExpectedPaths);
	TestEqual(TEXT("Only committed solves return a retained path"), Path.IsValid(), ExpectedPaths != 0);
	Path.Reset();
	PollNavigationPathfindingIdentities();
	TestEqual(TEXT("Expired paths leave no retained recorder entries"), GetPathfindingRecordedPaths(), uint64(0));
	return !HasAnyErrors();
#else
	AddInfo(TEXT("AutoRTFM is not compiled; transaction recording coverage is skipped."));
	return true;
#endif
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingObserverDrainTest,
	"System.Navigation.Insights.Pathfinding.ObserverDrain",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingObserverDrainTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsPathfindingObserved())
	{
		AddInfo(TEXT("An active recorder owns the slot; this isolated teardown test is skipped."));
		return true;
	}

	PathfindingTests::FBlockingObserver Observer;
	Observer.Entered = FPlatformProcess::GetSynchEventFromPool(true);
	Observer.Release = FPlatformProcess::GetSynchEventFromPool(true);
	ON_SCOPE_EXIT
	{
		FPlatformProcess::ReturnSynchEventToPool(Observer.Entered);
		FPlatformProcess::ReturnSynchEventToPool(Observer.Release);
	};
	if (!TestTrue(TEXT("The blocking observer registers"), RegisterPathfindingObserver(Observer)))
	{
		return false;
	}

	TFuture<void> Callback = Async(EAsyncExecution::Thread, []()
	{
		ObservePathfindingRejection(FNavAgentProperties(), FPathFindingQuery());
	});
	const bool bEntered = Observer.Entered->Wait(5000);
	TestTrue(TEXT("The worker entered a callback"), bEntered);
	std::atomic<bool> bUnregistered{false};
	TFuture<void> Unregister = Async(EAsyncExecution::Thread, [&Observer, &bUnregistered]()
	{
		Observer.bUnregisterStarted.store(true, std::memory_order_release);
		UnregisterPathfindingObserver(Observer);
		bUnregistered.store(true, std::memory_order_release);
	});
	const double StartDeadline = FPlatformTime::Seconds() + 5.;
	while (!Observer.bUnregisterStarted.load(std::memory_order_acquire) && FPlatformTime::Seconds() < StartDeadline)
	{
		FPlatformProcess::SleepNoStats(0.001f);
	}

	// A slow machine can only make this pass without contention; it cannot make a correct drain fail.
	const double DrainDeadline = FPlatformTime::Seconds() + 0.2;
	while (!bUnregistered.load(std::memory_order_acquire) && FPlatformTime::Seconds() < DrainDeadline)
	{
		FPlatformProcess::SleepNoStats(0.001f);
	}
	TestFalse(TEXT("Unregister cannot finish during an in-flight callback"), bUnregistered.load(std::memory_order_acquire));
	Observer.Release->Trigger();
	Callback.Wait();
	Unregister.Wait();
	TestTrue(TEXT("Unregister encountered the callback's held read lock"), Observer.bHeldDuringUnregister.load(std::memory_order_acquire));
	TestTrue(TEXT("Unregister completes after draining the callback"), bUnregistered.load(std::memory_order_acquire));
	TestFalse(TEXT("The observer gate is clear after draining"), IsPathfindingObserved());
	return !HasAnyErrors();
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNavigationPathfindingPlacementTest,
	"System.Navigation.Insights.Pathfinding.Placement",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

void FNavigationPathfindingPlacementTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	const TCHAR* Cases[] = {TEXT("CompleteCorridor"), TEXT("PartialCorridor"), TEXT("LengthAndCostCorridor"),
		TEXT("InvalidationIdentity"), TEXT("UnknownIdentity"), TEXT("RevisionIdentity"),
		TEXT("GameWorldTick"), TEXT("EditorWorldTick"), TEXT("PausedWorldTick")};
	for (const TCHAR* Case : Cases)
	{
		OutBeautifiedNames.Add(Case);
		OutTestCommands.Add(Case);
	}
}

bool FNavigationPathfindingPlacementTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	using namespace UE::Navigation::PathfindingTests;
	if (IsNavigationInsightsActive() || IsNavigationInsightsCollectionRequested()
		|| IsNavigationPathfindingEnabled() || IsPathfindingObserved()
		|| IsNavigationEventsChannelEnabled() || IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active navigation recording owns the fixture; the isolated placement test is skipped."));

		return true;
	}

	FWorld Fixture;
	if (!TestTrue(TEXT("The placement fixture builds a real navmesh"), Fixture.Initialize()))
	{
		return false;
	}

	ON_SCOPE_EXIT
	{
		ToggleNavigationPathfindingChannel(false);
		ToggleNavigationEventsChannel(false);
		PollNavigationInsightsGates();
	};

	if (Parameters.EndsWith(TEXT("WorldTick")))
	{
		if (Parameters == TEXT("EditorWorldTick"))
		{
			Fixture.World->WorldType = EWorldType::Editor;
		}
		else if (Parameters == TEXT("PausedWorldTick"))
		{
			Fixture.World->WorldType = EWorldType::PIE;
			Fixture.World->bDebugPauseExecution = true;
			TestTrue(TEXT("The paused positive control is authoritative"), Fixture.World->IsPaused());
		}

		ToggleNavigationEventsChannel(true);
		PollNavigationInsightsGates();
		TestTrue(TEXT("Active collection registers the world-tick callback"), IsNavigationInsightsWorldTickRegistered());
		TestFalse(TEXT("This world has no history before its first tick"),
			FNavigationInsightsTestAccess::HasRecorderHistory(*Fixture.Navigation));
		Fixture.World->Tick(LEVELTICK_All, 0.1f);
		TestTrue(TEXT("A real world tick samples navigation, including paused and editor worlds"),
			FNavigationInsightsTestAccess::HasRecorderHistory(*Fixture.Navigation));
		ToggleNavigationEventsChannel(false);
		PollNavigationInsightsGates();
		TestFalse(TEXT("Stopping collection removes the world-tick callback"), IsNavigationInsightsWorldTickRegistered());
		TestEqual(TEXT("Stopping collection releases all owned history"), GetNavigationInsightsTestStorage().GetObservedBytes(), uint64(0));
		Fixture.World->Tick(LEVELTICK_All, 0.1f);
		TestFalse(TEXT("An idle world tick cannot recreate recorder history"),
			FNavigationInsightsTestAccess::HasRecorderHistory(*Fixture.Navigation));
		TestFalse(TEXT("An idle world tick leaves collection inactive"), IsNavigationInsightsActive());

		return !HasAnyErrors();
	}

	ToggleNavigationPathfindingChannel(true);
	PollNavigationInsightsGates();
	FPathFindingQuery Query = Fixture.Query();
	FPathFindingResult Result;
	const dtTileRef OriginalTile = Fixture.Tile;
	if (Parameters == TEXT("LengthAndCostCorridor"))
	{
		FVector::FReal Length = 0.;
		FVector::FReal Cost = 0.;
		TestEqual(TEXT("The direct length/cost backend succeeds"),
			Fixture.NavMesh->CalcPathLengthAndCost(Fixture.Start, Fixture.End, Length, Cost), ENavigationQueryResult::Success);
		FPathfindingRecord Record;
		if (TestTrue(TEXT("Length/cost dispatch produces a recorder result"), GetPathfindingLastRecord(Record)))
		{
			TestFalse(TEXT("Length/cost dispatch preserves its corridor"), Record.Diagnostics.Corridor.IsEmpty());
			TestEqual(TEXT("Length/cost dispatch retains its direct-backend purpose"),
				Record.Purpose, static_cast<uint8>(ENavigationPathfindingPurpose::BackendFallback));
			TestEqual(TEXT("The recorder preserves exact backend length"), Record.Length, static_cast<double>(Length));
			TestEqual(TEXT("The recorder preserves exact backend cost"), Record.Cost, static_cast<double>(Cost));
			TestTrue(TEXT("Endpoint chords from length/cost queries are not recorded as route points"), Record.Points.IsEmpty());
		}

		return !HasAnyErrors();
	}

	if (Parameters == TEXT("PartialCorridor"))
	{
		Query.EndLocation = Fixture.Island;
	}

	if (Parameters == TEXT("UnknownIdentity"))
	{
		const dtPolyRef StalePolygon = Fixture.Mesh->getPolyRefBase(Fixture.Mesh->getTileByRef(OriginalTile));
		TestTrue(TEXT("The identity fixture physically removes the old tile"),
			dtStatusSucceed(Fixture.Mesh->removeTile(OriginalTile, nullptr, nullptr)));
		FNavMeshPath* const MeshPath = new FNavMeshPath();
		Result.Path = MakeShareable(MeshPath);
		MeshPath->PathCorridor = {StalePolygon};
		MeshPath->PathCorridorCost = {12.};
		Result.Result = ENavigationQueryResult::Fail;
		Result = ObservePathfindingCallback(Query.NavAgentProperties, Query, [&Result]()
		{
			return Result;
		});
	}
	else
	{
		Result = Fixture.Navigation->FindPathSync(Query);
	}

	FPathfindingRecord Record;
	const ENavigationQueryResult::Type ExpectedResult = Parameters == TEXT("UnknownIdentity") ?
		ENavigationQueryResult::Fail : ENavigationQueryResult::Success;
	if (!TestEqual(TEXT("The solve preserves the fixture's expected result"), Result.Result, ExpectedResult)
		|| !TestTrue(TEXT("The actual recorder publishes the query result"), GetPathfindingLastRecord(Record))
		|| !TestTrue(TEXT("The solve returns its path"), Result.Path.IsValid()))
	{
		return false;
	}

	TestEqual(TEXT("The recorder preserves the actual solve result"), Record.Result, static_cast<uint8>(ExpectedResult));

	const FNavMeshPath* const MeshPath = Result.Path->CastPath<FNavMeshPath>();
	if (!TestNotNull(TEXT("The result exposes its corridor"), MeshPath))
	{
		return false;
	}

	const int32 PolygonCount = MeshPath->PathCorridor.Num();
	if ((Parameters == TEXT("CompleteCorridor") || Parameters == TEXT("PartialCorridor"))
		&& !TestTrue(TEXT("The complete or partial solve contains corridor polygons"), PolygonCount > 0))
	{
		return false;
	}

	if (!TestEqual(TEXT("Every result polygon is captured outside the engine backend"), Record.Diagnostics.Corridor.Num(), PolygonCount)
		|| !TestEqual(TEXT("Every polygon has a recorded cost"), Record.Diagnostics.CorridorCosts.Num(), PolygonCount)
		|| !TestEqual(TEXT("Every polygon has a recorded area"), Record.Diagnostics.CorridorAreas.Num(), PolygonCount)
		|| !TestEqual(TEXT("Every polygon has recorded flags"), Record.Diagnostics.CorridorFlags.Num(), PolygonCount)
		|| !TestEqual(TEXT("Every result polygon has a backend cost"), MeshPath->PathCorridorCost.Num(), PolygonCount))
	{
		return false;
	}

	for (int32 Index = 0; Index < MeshPath->PathCorridor.Num(); ++Index)
	{
		TestEqual(TEXT("Corridor references preserve result order"), Record.Diagnostics.Corridor[Index], static_cast<uint64>(MeshPath->PathCorridor[Index]));
		TestEqual(TEXT("Corridor costs preserve the result value"), Record.Diagnostics.CorridorCosts[Index], static_cast<double>(MeshPath->PathCorridorCost[Index]));
		if (Parameters != TEXT("UnknownIdentity"))
		{
			TestEqual(TEXT("Corridor areas derive from validated result polygons"), Record.Diagnostics.CorridorAreas[Index], static_cast<uint8>(RECAST_DEFAULT_AREA));
		}
	}

	if (Parameters == TEXT("CompleteCorridor") || Parameters == TEXT("PartialCorridor"))
	{
		TestEqual(TEXT("Recorder preserves complete versus partial"), Record.bPartial, Parameters == TEXT("PartialCorridor"));

		return !HasAnyErrors();
	}

	dtTileRef Replacement = 0;
	if (Parameters != TEXT("UnknownIdentity"))
	{
		TestTrue(TEXT("The installed tile is removed before its slot is reused"),
			dtStatusSucceed(Fixture.Mesh->removeTile(OriginalTile, nullptr, nullptr)));
	}

	const FIntPoint ReplacementCoordinates = Parameters == TEXT("RevisionIdentity") ? FIntPoint::ZeroValue : FIntPoint(11, 22);
	if (!TestTrue(TEXT("A replacement reuses the removed tile slot"), Fixture.AddStrip(0, Replacement, ReplacementCoordinates)))
	{
		return false;
	}

	TestEqual(TEXT("The negative control reuses the same slot"), Fixture.Mesh->decodePolyIdTile(Replacement), Fixture.Mesh->decodePolyIdTile(OriginalTile));
	TestTrue(TEXT("The replacement has a different salted identity"), Replacement != OriginalTile);
	TestNull(TEXT("The original identity cannot resolve to the replacement"), Fixture.Mesh->getTileByRef(OriginalTile));
	if (Parameters == TEXT("RevisionIdentity"))
	{
		Query.SetPathInstanceToUpdate(Result.Path);
		Result = Fixture.Navigation->FindPathSync(Query);
		FPathfindingRecord Revision;
		if (!TestTrue(TEXT("The updated path revision is recorded"), GetPathfindingLastRecord(Revision)))
		{
			return false;
		}

		TestEqual(TEXT("Repath retains the path identity"), Revision.PathId, Record.PathId);
		TestEqual(TEXT("Repath advances the recorded revision"), Revision.Revision, Record.Revision + 1);
		const TArray<FNavTileRef> Changed{FNavTileRef(OriginalTile), FNavTileRef(Replacement)};
		ObservePathInvalidation(*Fixture.NavMesh, *Result.Path, Changed);
	}
	else if (Parameters == TEXT("InvalidationIdentity"))
	{
		Result.Path->EnableRecalculationOnInvalidation(true);
		Fixture.NavMesh->OnNavMeshTilesUpdated({FNavTileRef(OriginalTile), FNavTileRef(Replacement)});
	}
	else
	{
		const TArray<FNavTileRef> Changed{FNavTileRef(OriginalTile), FNavTileRef(Replacement)};
		ObservePathInvalidation(*Fixture.NavMesh, *Result.Path, Changed);
	}

	FPathfindingInvalidation Invalidation;
	if (TestTrue(TEXT("Invalidation reaches the recorder"), GetPathfindingLastInvalidation(Invalidation))
		&& TestEqual(TEXT("Only a tile in the recorded revision is retained"), Invalidation.Tiles.Num(), 1))
	{
		const bool bRevision = Parameters == TEXT("RevisionIdentity");
		TestEqual(TEXT("Invalidation preserves its path identity"), Invalidation.PathId, Record.PathId);
		TestEqual(TEXT("Invalidation uses the latest recorded revision"), Invalidation.Revision, Record.Revision + (bRevision ? 1 : 0));
		TestEqual(TEXT("Coordinates are known only when validated at revision capture"), Invalidation.Tiles[0].bHasCoordinates, Parameters != TEXT("UnknownIdentity"));
		if (Invalidation.Tiles[0].bHasCoordinates)
		{
			TestEqual(TEXT("A reused slot cannot replace recorded coordinates"), Invalidation.Tiles[0].Coordinates, FIntPoint::ZeroValue);
		}
	}

	return !HasAnyErrors();
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNavigationPathfindingEpochTest,
	"System.Navigation.Insights.Pathfinding.Placement.ObserverEpoch",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

void FNavigationPathfindingEpochTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	const TCHAR* Cases[] = {TEXT("RejectedSameObserver"), TEXT("RejectedReplacementObserver"),
		TEXT("AsyncSameObserver"), TEXT("AsyncReplacementObserver"),
		TEXT("InvalidationSameObserver"), TEXT("InvalidationReplacementObserver"),
		TEXT("RejectedInvalidatedEpoch"), TEXT("AsyncInvalidatedEpoch"), TEXT("InvalidationInvalidatedEpoch")};
	for (const TCHAR* Case : Cases)
	{
		OutBeautifiedNames.Add(Case);
		OutTestCommands.Add(Case);
	}
}

bool FNavigationPathfindingEpochTest::RunTest(const FString& Parameters)
{
#if UE_AUTORTFM
	using namespace UE::Navigation;
	using namespace UE::Navigation::PathfindingTests;
	if (!AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
	{
		AddInfo(TEXT("The AutoRTFM runtime is disabled; observer-epoch coverage is skipped."));

		return true;
	}

	if (IsPathfindingObserved())
	{
		AddInfo(TEXT("An active observer owns the slot; the isolated epoch test is skipped."));

		return true;
	}

	FWorld Fixture;
	if (!TestTrue(TEXT("The epoch fixture creates valid navigation owners"), Fixture.Initialize()))
	{
		return false;
	}

	FObserver Original;
	FObserver Replacement;
	if (!TestTrue(TEXT("The original observer registers"), RegisterPathfindingObserver(Original)))
	{
		return false;
	}

	ON_SCOPE_EXIT
	{
		UnregisterPathfindingObserver(Original);
		UnregisterPathfindingObserver(Replacement);
	};

	const bool bReplace = Parameters.Contains(TEXT("Replacement"));
	const bool bInvalidate = Parameters.Contains(TEXT("InvalidatedEpoch"));
	const bool bRejected = Parameters.StartsWith(TEXT("Rejected"));
	const bool bAsync = Parameters.StartsWith(TEXT("Async"));
	const FPathFindingQuery Query = Fixture.Query();
	const FAsyncPathFindingQuery AsyncQuery(Query, FNavPathQueryDelegate(), EPathFindingMode::Regular);
	const FNavPathSharedPtr Path = MakeShared<FNavMeshPath, ESPMode::ThreadSafe>();
	const TArray<FNavTileRef> ChangedTiles{FNavTileRef(Fixture.Tile)};
	const FNavigationPathfindingRejectedAttempt Attempt{Fixture.World, Fixture.Start, Fixture.End,
		ENavigationPathfindingRejectionReason::NoNavigationData, TEXT("Unavailable"), 0.};
	bool bReplacementRegistered = false;
	const AutoRTFM::ETransactionResult Transaction = AutoRTFM::Transact(
		[&Fixture, &Original, &Replacement, &AsyncQuery, &Path, &ChangedTiles, &Attempt,
			&bReplacementRegistered, bRejected, bAsync, bReplace, bInvalidate]
		{
			if (bRejected)
			{
				AutoRTFM::OnCommit(MakePathfindingRejectedAttemptCallback(Attempt));
			}
			else if (bAsync)
			{
				ObserveAsyncPathfinding(AsyncQuery, ENavigationPathfindingAsyncStage::Queued);
			}
			else
			{
				ObservePathInvalidation(*Fixture.NavMesh, *Path, ChangedTiles);
			}

			if (bInvalidate)
			{
				AutoRTFM::Open([&Original]() { InvalidatePathfindingObserverEpoch(Original); });
			}
			if (bReplace)
			{
				AutoRTFM::Open([&Original, &Replacement, &bReplacementRegistered]
				{
					UnregisterPathfindingObserver(Original);
					bReplacementRegistered = RegisterPathfindingObserver(Replacement);
				});
			}
		});
	TestEqual(TEXT("The deferred attempt commits"), Transaction, AutoRTFM::ETransactionResult::Committed);
	TestEqual(TEXT("The replacement control changes observer registration"), bReplacementRegistered, bReplace);
	const int32 OriginalEvents = Original.RejectedAttempts.Num() + Original.AsyncStages.Num() + Original.InvalidatedTiles.Num();
	const int32 ReplacementEvents = Replacement.RejectedAttempts.Num() + Replacement.AsyncStages.Num() + Replacement.InvalidatedTiles.Num();
	TestEqual(TEXT("A matching epoch delivers once and a stale epoch delivers nothing"), OriginalEvents, bReplace || bInvalidate ? 0 : 1);
	TestEqual(TEXT("A replacement observer never receives the previous epoch's event"), ReplacementEvents, 0);
#else
	AddInfo(TEXT("AutoRTFM is not compiled in this target; observer-epoch coverage is skipped."));
#endif

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingCorridorFlagsTraceTest,
	"System.Navigation.Insights.Pathfinding.CorridorFlagsTrace",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingCorridorFlagsTraceTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;

	FPathfindingRecord Record;
	Record.Diagnostics.Corridor = {101, 202};
	Record.Diagnostics.CorridorAreas = {3, 5};
	Record.Diagnostics.CorridorFlags = {0x8001, 0x0100};
	Record.Diagnostics.CorridorCosts = {1.25, 2.5};

	TArray<uint8> Bytes;
	EncodePathfindingRecord(Record, Bytes);
	FPathfindingRecord Decoded;
	if (!TestTrue(TEXT("The pathfinding record decodes"), DecodePathfindingRecord(Bytes, Decoded)))
	{
		return false;
	}
	TestTrue(TEXT("The wire record preserves all polygon flags"), Decoded.Diagnostics.CorridorFlags == Record.Diagnostics.CorridorFlags);
	TestTrue(TEXT("The wire record preserves corresponding polygon areas"), Decoded.Diagnostics.CorridorAreas == Record.Diagnostics.CorridorAreas);
	TestTrue(TEXT("The wire record preserves corresponding polygon costs"), Decoded.Diagnostics.CorridorCosts == Record.Diagnostics.CorridorCosts);
	return !HasAnyErrors();
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_RECAST && (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
