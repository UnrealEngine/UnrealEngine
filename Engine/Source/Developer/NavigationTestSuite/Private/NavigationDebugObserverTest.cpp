// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "AI/Navigation/NavigationDirtyArea.h"
#include "Engine/TargetPoint.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/ScopeExit.h"
#include "NavigationDebugObserver.h"
#include "NavigationSystem.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavMesh/NavMeshRenderingComponent.h"
#include "NavMesh/RecastNavMeshGenerator.h"
#include "NavMeshSuiteTestWorld.h"
#include "NavMeshTestWorld.h"
#include "UObject/ObjectKey.h"

namespace UE::Navigation::DebugObserverTest
{

using UE::Navigation::NavMeshTestUtils::ESuiteWorldRequest;
using UE::Navigation::NavMeshTestUtils::FNavMeshSuiteTestWorld;
using UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment;

FNavMeshSuiteTestWorld SuiteWorld(TEXT("System.Navigation.DebugObserver."));

enum class EEventType : uint8
{
	NavDataRegistered,
	NavDataRemoved,
	BeforeNavMeshReset,
	DirtyAreaMarked,
	InvokerTilesRequested,
	TileQueued,
	TileBuildStarted,
	TileBuildFinished,
	TileBuildCancelled,
	TileAdded,
	TileRemoved
};

struct FObservedEvent
{
	EEventType Type = EEventType::NavDataRegistered;
	/** A key, not a pointer: a navmesh that GC frees can leave its address to a new navmesh, such as when a fresh world replaces the suite world. */
	FObjectKey NavData;
	FIntPoint Tile = FIntPoint(INDEX_NONE, INDEX_NONE);
	int32 Layer = INDEX_NONE;
	FNavTileRef TileRef;
	FBox Bounds = FBox(ForceInit);
	TArray<FIntPoint> MarkedTiles;
	bool bHadReadableTiles = false;
	ENavigationDebugTileState State = ENavigationDebugTileState::Queued;
};

class FTileAddedObserver final : public INavigationDebugObserver
{
public:
	virtual void OnTileAdded(const ARecastNavMesh* NavMesh, const FNavTileRef& TileRef) override
	{
		++NumAdded;
	}

	int32 NumAdded = 0;
};

class FRecordingObserver final : public INavigationDebugObserver
{
public:
	TArray<FObservedEvent> Events;

	virtual void OnNavDataRegistered(ANavigationData* NavData) override
	{
		Add(EEventType::NavDataRegistered, NavData);
	}

	virtual void OnNavDataRemoved(ANavigationData* NavData) override
	{
		Add(EEventType::NavDataRemoved, NavData);
	}

	virtual void OnBeforeNavMeshReset(const ARecastNavMesh* NavMesh) override
	{
		TArray<FNavTileRef> Tiles;
		NavMesh->GetAllNavMeshTiles(Tiles);
		Add(EEventType::BeforeNavMeshReset, NavMesh).bHadReadableTiles = !Tiles.IsEmpty();
	}

	virtual void OnDirtyAreaMarked(const ARecastNavMesh* NavMesh, const FNavigationDirtyArea& Area, TConstArrayView<FIntPoint> MarkedTiles) override
	{
		FObservedEvent& Event = Add(EEventType::DirtyAreaMarked, NavMesh);
		Event.Bounds = Area.Bounds;
		Event.MarkedTiles = TArray<FIntPoint>(MarkedTiles);
	}

	virtual void OnInvokerTilesRequested(const ARecastNavMesh* NavMesh, TConstArrayView<FNavMeshDirtyTileElement> Tiles) override
	{
		FObservedEvent& Event = Add(EEventType::InvokerTilesRequested, NavMesh);
		for (const FNavMeshDirtyTileElement& Tile : Tiles)
		{
			Event.MarkedTiles.Add(Tile.Coordinates);
		}
	}

	virtual void OnTileQueued(const ARecastNavMesh* NavMesh, const FIntPoint& Tile) override
	{
		Add(EEventType::TileQueued, NavMesh).Tile = Tile;
	}

	virtual void OnTileBuildStarted(const ARecastNavMesh* NavMesh, const FIntPoint& Tile) override
	{
		Add(EEventType::TileBuildStarted, NavMesh).Tile = Tile;
	}

	virtual void OnTileBuildFinished(const ARecastNavMesh* NavMesh, const FIntPoint& Tile, double ActiveBuildSeconds) override
	{
		Add(EEventType::TileBuildFinished, NavMesh).Tile = Tile;
	}

	virtual void OnTileBuildCancelled(const ARecastNavMesh* NavMesh, const FIntPoint& Tile, ENavigationDebugTileState State) override
	{
		FObservedEvent& Event = Add(EEventType::TileBuildCancelled, NavMesh);
		Event.Tile = Tile;
		Event.State = State;
	}

	virtual void OnTileAdded(const ARecastNavMesh* NavMesh, const FNavTileRef& TileRef) override
	{
		Add(EEventType::TileAdded, NavMesh).TileRef = TileRef;
	}

	virtual void OnTileRemoved(const ARecastNavMesh* NavMesh, const FNavTileRef& TileRef) override
	{
		FObservedEvent& Event = Add(EEventType::TileRemoved, NavMesh);
		Event.TileRef = TileRef;
		Event.bHadReadableTiles = NavMesh->GetNavMeshTileXY(TileRef, Event.Tile.X, Event.Tile.Y, Event.Layer);
	}

	/** Events of Type for NavData, in arrival order. */
	TArray<FObservedEvent> Filter(EEventType Type, const ANavigationData* NavData) const
	{
		return Events.FilterByPredicate([Type, NavDataKey = FObjectKey(NavData)](const FObservedEvent& Event)
		{
			return Event.Type == Type && Event.NavData == NavDataKey;
		});
	}

	TArray<FIntPoint> Tiles(EEventType Type, const ANavigationData* NavData) const
	{
		TArray<FIntPoint> Result;
		for (const FObservedEvent& Event : Filter(Type, NavData))
		{
			Result.Add(Event.Tile);
		}
		return Result;
	}

	int32 FirstIndex(EEventType Type, const ANavigationData* NavData) const
	{
		return Events.IndexOfByPredicate([Type, NavDataKey = FObjectKey(NavData)](const FObservedEvent& Event)
		{
			return Event.Type == Type && Event.NavData == NavDataKey;
		});
	}

	int32 LastIndex(EEventType Type, const ANavigationData* NavData) const
	{
		const FObjectKey NavDataKey(NavData);
		for (int32 Index = Events.Num() - 1; Index >= 0; --Index)
		{
			if (Events[Index].Type == Type && Events[Index].NavData == NavDataKey)
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}

	int32 FirstTileIndex(EEventType Type, const ANavigationData* NavData, const FIntPoint& Tile) const
	{
		return Events.IndexOfByPredicate([Type, NavDataKey = FObjectKey(NavData), &Tile](const FObservedEvent& Event)
		{
			return Event.Type == Type && Event.NavData == NavDataKey && Event.Tile == Tile;
		});
	}

private:
	FObservedEvent& Add(EEventType Type, const ANavigationData* NavData)
	{
		check(IsInGameThread());
		FObservedEvent& Event = Events.AddDefaulted_GetRef();
		Event.Type = Type;
		Event.NavData = FObjectKey(NavData);
		return Event;
	}
};

/** Registers Observer for the scope; another active observer, such as a running recording, makes IsRegistered false. */
class FScopedDebugObserver
{
public:
	explicit FScopedDebugObserver(INavigationDebugObserver& InObserver)
		: Observer(InObserver)
		, bRegistered(GetNavigationDebugObserver() == nullptr && RegisterNavigationDebugObserver(InObserver))
	{
	}

	~FScopedDebugObserver()
	{
		if (bRegistered)
		{
			UnregisterNavigationDebugObserver(Observer);
		}
	}

	FScopedDebugObserver(const FScopedDebugObserver&) = delete;
	FScopedDebugObserver& operator=(const FScopedDebugObserver&) = delete;

	bool IsRegistered() const
	{
		return bRegistered;
	}

private:
	INavigationDebugObserver& Observer;
	bool bRegistered;
};

/** Tests skip instead of failing when another tool owns the observer, because they cannot replace it. */
bool CanRunWithObserver(FAutomationTestBase& Test, const FScopedDebugObserver& Registration)
{
	if (!Registration.IsRegistered())
	{
		Test.AddInfo(TEXT("Skipped: another navigation debug observer is registered."));
		return false;
	}
	return true;
}

FRecastNavMeshGenerator* GetGenerator(FAutomationTestBase& Test, const FNavMeshTestEnvironment& Environment)
{
	FRecastNavMeshGenerator* const Generator = static_cast<FRecastNavMeshGenerator*>(Environment.NavMesh->GetGenerator());
	Test.TestNotNull(TEXT("The test navmesh has a generator"), Generator);
	return Generator;
}

FIntPoint GetOriginTile(const FNavMeshTestEnvironment& Environment)
{
	FIntPoint Tile(INDEX_NONE, INDEX_NONE);
	Environment.NavMesh->GetNavMeshTileXY(Environment.NavMeshOrigin, Tile.X, Tile.Y);
	return Tile;
}

TArray<FNavMeshDirtyTileElement> MakeTileElements(TConstArrayView<FIntPoint> Tiles)
{
	TArray<FNavMeshDirtyTileElement> Elements;
	for (const FIntPoint& Tile : Tiles)
	{
		Elements.Add(FNavMeshDirtyTileElement{Tile, TNumericLimits<FVector::FReal>::Max(), ENavigationInvokerPriority::Default});
	}
	return Elements;
}

TSet<FIntPoint> ToSet(TConstArrayView<FIntPoint> Tiles)
{
	return TSet<FIntPoint>(Tiles);
}

} // namespace UE::Navigation::DebugObserverTest

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDebugObserver_RegistrationGate,
	"System.Navigation.DebugObserver.RegistrationGate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationDebugObserver_RegistrationGate::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;

	if (GetNavigationDebugObserver())
	{
		AddInfo(TEXT("Skipped: another navigation debug observer is registered."));
		return true;
	}

	INavigationDebugObserver Observer;
	const bool bRegistered = RegisterNavigationDebugObserver(Observer);
	ON_SCOPE_EXIT
	{
		UnregisterNavigationDebugObserver(Observer);
	};
#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
	TestTrue(TEXT("Registration succeeds with tracing enabled"), bRegistered);
	TestTrue(TEXT("The getter returns the registered observer"), GetNavigationDebugObserver() == &Observer);
#else
	TestFalse(TEXT("Registration fails with tracing disabled"), bRegistered);
	TestNull(TEXT("The getter returns no observer"), GetNavigationDebugObserver());
#endif
	return !HasAnyErrors();
}

#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDebugObserver_DirtyAreaHookOrder,
	"System.Navigation.DebugObserver.DirtyAreaHookOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationDebugObserver_DirtyAreaHookOrder::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::DebugObserverTest;

	// Leaves the suite world as it found it: the dirty area rebuilds unchanged geometry and the build completes.
	FNavMeshTestEnvironment* const Environment = SuiteWorld.Get(*this);
	if (!Environment)
	{
		return false;
	}

	FRecastNavMeshGenerator* const Generator = GetGenerator(*this, *Environment);
	if (!Generator)
	{
		return false;
	}

	Generator->EnsureBuildCompletion();

	FRecordingObserver Observer;
	const FScopedDebugObserver Registration(Observer);
	if (!CanRunWithObserver(*this, Registration))
	{
		return true;
	}

	const FBox DirtyBounds(FVector(-200.f, -200.f, -50.f), FVector(200.f, 200.f, 300.f));
	TArray<FNavigationDirtyArea> DirtyAreas;
	DirtyAreas.Emplace(DirtyBounds, ENavigationDirtyFlag::All);
	DirtyAreas.Emplace(DirtyBounds.ShiftBy(FVector(100000.f)), ENavigationDirtyFlag::All);
	Generator->RebuildDirtyAreas(DirtyAreas);
	Generator->EnsureBuildCompletion();

	const ARecastNavMesh* const NavMesh = Environment->NavMesh;
	const TArray<FObservedEvent> Marked = Observer.Filter(EEventType::DirtyAreaMarked, NavMesh);
	if (!TestEqual(TEXT("Only the dirty area inside navigation bounds is reported"), Marked.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("The event preserves the requested box"), Marked[0].Bounds == DirtyBounds);
	TestFalse(TEXT("The dirty area marks tiles"), Marked[0].MarkedTiles.IsEmpty());

	const TArray<FObservedEvent> QueuedEvents = Observer.Filter(EEventType::TileQueued, NavMesh);
	const TSet<FIntPoint> MarkedSet = ToSet(Marked[0].MarkedTiles);
	TSet<FIntPoint> QueuedSet;
	TestTrue(TEXT("Marked tiles are queued"), QueuedEvents.Num() > 0);
	TestTrue(TEXT("Tiles are queued after the dirty area is reported"),
		Observer.FirstIndex(EEventType::TileQueued, NavMesh) > Observer.FirstIndex(EEventType::DirtyAreaMarked, NavMesh));
	TestTrue(TEXT("A dirty area does not report invoker requests"), Observer.Filter(EEventType::InvokerTilesRequested, NavMesh).IsEmpty());
	for (const FObservedEvent& Queued : QueuedEvents)
	{
		TestTrue(TEXT("Only marked tiles are queued"), MarkedSet.Contains(Queued.Tile));
		bool bAlreadyQueued = false;
		QueuedSet.Add(Queued.Tile, &bAlreadyQueued);
		TestFalse(TEXT("Each tile is queued once"), bAlreadyQueued);
	}

	for (const FIntPoint& Tile : QueuedSet)
	{
		const TArray<FObservedEvent> Started = Observer.Filter(EEventType::TileBuildStarted, NavMesh).FilterByPredicate([&Tile](const FObservedEvent& Event) { return Event.Tile == Tile; });
		const TArray<FObservedEvent> Finished = Observer.Filter(EEventType::TileBuildFinished, NavMesh).FilterByPredicate([&Tile](const FObservedEvent& Event) { return Event.Tile == Tile; });
		TestEqual(FString::Printf(TEXT("Tile %d,%d starts building once"), Tile.X, Tile.Y), Started.Num(), 1);
		TestEqual(FString::Printf(TEXT("Tile %d,%d finishes building once"), Tile.X, Tile.Y), Finished.Num(), 1);

		const int32 QueuedIndex = Observer.FirstTileIndex(EEventType::TileQueued, NavMesh, Tile);
		const int32 StartedIndex = Observer.FirstTileIndex(EEventType::TileBuildStarted, NavMesh, Tile);
		const int32 FinishedIndex = Observer.FirstTileIndex(EEventType::TileBuildFinished, NavMesh, Tile);
		TestTrue(FString::Printf(TEXT("Tile %d,%d is queued, started and finished in order"), Tile.X, Tile.Y),
			QueuedIndex < StartedIndex && StartedIndex < FinishedIndex);
	}

	const int32 FirstStarted = Observer.FirstIndex(EEventType::TileBuildStarted, NavMesh);
	const int32 FirstAdded = Observer.FirstIndex(EEventType::TileAdded, NavMesh);
	TestTrue(TEXT("A built tile is added after its build starts"), FirstAdded != INDEX_NONE && FirstAdded > FirstStarted);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDebugObserver_TileQueueSources,
	"System.Navigation.DebugObserver.TileQueueSources",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationDebugObserver_TileQueueSources::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::DebugObserverTest;

	FNavMeshTestEnvironment* const Environment = SuiteWorld.Get(*this);
	if (!Environment)
	{
		return false;
	}

	// Rebuilds the tiles this test removes or leaves cancelled, after the observer below unregisters.
	ON_SCOPE_EXIT
	{
		Environment->NavSys->Build();
	};

	FRecastNavMeshGenerator* const Generator = GetGenerator(*this, *Environment);
	if (!Generator)
	{
		return false;
	}

	Generator->EnsureBuildCompletion();

	FRecordingObserver Observer;
	const FScopedDebugObserver Registration(Observer);
	if (!CanRunWithObserver(*this, Registration))
	{
		return true;
	}

	ARecastNavMesh* const NavMesh = Environment->NavMesh;
	const FIntPoint TileA = GetOriginTile(*Environment);
	const FIntPoint TileB = TileA + FIntPoint(1, 0);
	const FIntPoint TileC = TileA + FIntPoint(0, 1);
	const FIntPoint TileD = TileA + FIntPoint(1, 1);

	NavMesh->RebuildTile(MakeTileElements({TileA, TileB}));
	{
		const TArray<FObservedEvent> Queued = Observer.Filter(EEventType::TileQueued, NavMesh);
		TestEqual(TEXT("RebuildTile queues each new tile once"), Queued.Num(), 2);
		TestEqual(TEXT("RebuildTile queues the requested tiles"), ToSet(Observer.Tiles(EEventType::TileQueued, NavMesh)).Num(), 2);
		TestTrue(TEXT("RebuildTile does not report invoker requests"), Observer.Filter(EEventType::InvokerTilesRequested, NavMesh).IsEmpty());
	}

	Observer.Events.Reset();
	NavMesh->RebuildTile(MakeTileElements({TileA, TileC}));
	{
		const TArray<FObservedEvent> Queued = Observer.Filter(EEventType::TileQueued, NavMesh);
		TestEqual(TEXT("A tile that is already pending is not queued again"), Queued.Num(), 1);
		if (Queued.Num() == 1)
		{
			TestTrue(TEXT("Only the new tile is queued"), Queued[0].Tile == TileC);
		}
	}

	Observer.Events.Reset();
	Generator->ReAddTiles(MakeTileElements({TileD}));
	{
		const TArray<FObservedEvent> Queued = Observer.Filter(EEventType::TileQueued, NavMesh);
		TestEqual(TEXT("ReAddTiles queues the new tile once"), Queued.Num(), 1);
		if (Queued.Num() == 1)
		{
			TestTrue(TEXT("ReAddTiles queues the requested tile"), Queued[0].Tile == TileD);
		}
	}

	Observer.Events.Reset();
	const FBox Bounds(Environment->NavMeshOrigin - FVector(100.f), Environment->NavMeshOrigin + FVector(100.f));
	NavMesh->DirtyTilesInBounds(Bounds);
	{
		TSet<FIntPoint> Discarded;
		for (const FObservedEvent& Event : Observer.Filter(EEventType::TileBuildCancelled, NavMesh))
		{
			TestTrue(TEXT("Only pending tiles are cancelled"), Event.State == ENavigationDebugTileState::Queued);
			Discarded.Add(Event.Tile);
		}
		TestTrue(TEXT("Rebuilding from bounds cancels every pending tile"),
			Discarded.Num() == 4 && Discarded.Contains(TileA) && Discarded.Contains(TileB) && Discarded.Contains(TileC) && Discarded.Contains(TileD));

		const TArray<FObservedEvent> Queued = Observer.Filter(EEventType::TileQueued, NavMesh);
		TestTrue(TEXT("Rebuilding from bounds queues tiles"), Queued.Num() > 0);
		TestEqual(TEXT("Rebuilding from bounds queues each tile once"), ToSet(Observer.Tiles(EEventType::TileQueued, NavMesh)).Num(), Queued.Num());
		TestTrue(TEXT("Rebuilding from bounds queues the tile at the bounds"), Observer.FirstTileIndex(EEventType::TileQueued, NavMesh, TileA) != INDEX_NONE);
		TestTrue(TEXT("Tiles are queued after the old tiles are removed"),
			Observer.FirstIndex(EEventType::TileQueued, NavMesh) > Observer.LastIndex(EEventType::TileRemoved, NavMesh));
		TestTrue(TEXT("Rebuilding from bounds does not report invoker requests"), Observer.Filter(EEventType::InvokerTilesRequested, NavMesh).IsEmpty());
	}

	Generator->CancelBuild();

	ATargetPoint* const Invoker = Environment->World->SpawnActor<ATargetPoint>(Environment->NavMeshOrigin, FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("The test invoker exists"), Invoker))
	{
		return false;
	}

	Observer.Events.Reset();
	TSet<FIntPoint> PreviousActiveTiles = MoveTemp(NavMesh->GetActiveTileSet());
	UNavigationSystemV1* const NavSystem = Environment->NavSys;
	const bool bWasInvokerGenerationEnabled = NavSystem->IsActiveTilesGenerationEnabled();
	NavSystem->SetGenerateNavigationOnlyAroundNavigationInvokers(true);
	NavSystem->RegisterNavigationInvoker(Invoker, 100.f, 100.f);
	NavSystem->Tick(0.f);
	NavSystem->UnregisterNavigationInvoker(Invoker);
	NavSystem->SetGenerateNavigationOnlyAroundNavigationInvokers(bWasInvokerGenerationEnabled);
	Invoker->Destroy();
	const TArray<FObservedEvent> Requests = Observer.Filter(EEventType::InvokerTilesRequested, NavMesh);
	if (TestEqual(TEXT("The invoker reports one request batch"), Requests.Num(), 1))
	{
		TestTrue(TEXT("The request includes the invoker's origin tile"), Requests[0].MarkedTiles.Contains(TileA));
		TestTrue(TEXT("The request precedes the tile entering the queue"),
			Observer.FirstTileIndex(EEventType::TileQueued, NavMesh, TileA) > Observer.FirstIndex(EEventType::InvokerTilesRequested, NavMesh));
	}
	NavMesh->GetActiveTileSet() = MoveTemp(PreviousActiveTiles);
	Generator->CancelBuild();
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDebugObserver_TileRemoved,
	"System.Navigation.DebugObserver.TileRemoved",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationDebugObserver_TileRemoved::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::DebugObserverTest;

	FNavMeshTestEnvironment* const Environment = SuiteWorld.Get(*this);
	if (!Environment)
	{
		return false;
	}

	// Rebuilds the tiles this test removes or leaves cancelled, after the observer below unregisters.
	ON_SCOPE_EXIT
	{
		Environment->NavSys->Build();
	};

	FRecastNavMeshGenerator* const Generator = GetGenerator(*this, *Environment);
	if (!Generator)
	{
		return false;
	}

	Generator->EnsureBuildCompletion();

	FRecordingObserver Observer;
	const FScopedDebugObserver Registration(Observer);
	if (!CanRunWithObserver(*this, Registration))
	{
		return true;
	}

	ARecastNavMesh* const NavMesh = Environment->NavMesh;
	const FIntPoint BuiltTile = GetOriginTile(*Environment);
	NavMesh->RebuildTile(MakeTileElements({BuiltTile}));
	Generator->EnsureBuildCompletion();
	const TArray<FObservedEvent> Added = Observer.Filter(EEventType::TileAdded, NavMesh);
	Observer.Events.Reset();

	TArray<FNavTileRef> LayersBefore;
	NavMesh->GetNavMeshTilesAt(BuiltTile.X, BuiltTile.Y, LayersBefore);
	TestTrue(TEXT("The origin tile is built"), LayersBefore.Num() > 0);

	Generator->RemoveTiles({BuiltTile});

	TArray<FNavTileRef> LayersAfter;
	NavMesh->GetNavMeshTilesAt(BuiltTile.X, BuiltTile.Y, LayersAfter);
	TestEqual(TEXT("The origin tile is removed"), LayersAfter.Num(), 0);

	const TArray<FObservedEvent> Removed = Observer.Filter(EEventType::TileRemoved, NavMesh);
	TestEqual(TEXT("Each removed layer is reported once"), Removed.Num(), LayersBefore.Num());
	TSet<int32> RemovedLayers;
	for (const FObservedEvent& Event : Removed)
	{
		TestTrue(TEXT("The layer is readable during removal"), Event.bHadReadableTiles);
		TestTrue(TEXT("Removal reports the removed tile"), Event.Tile == BuiltTile);
		TestTrue(TEXT("Removal reports the same ref as add"), Added.ContainsByPredicate([&Event](const FObservedEvent& AddedEvent)
		{
			return AddedEvent.TileRef == Event.TileRef;
		}));
		TestTrue(TEXT("Removal reports a concrete layer"), Event.Layer >= 0);
		bool bAlreadyRemoved = false;
		RemovedLayers.Add(Event.Layer, &bAlreadyRemoved);
		TestFalse(TEXT("Each layer is removed once"), bAlreadyRemoved);
	}

	// A queued tile that is removed before it builds reports a cancelled build instead of a removal.
	Observer.Events.Reset();
	const FIntPoint QueuedTile = BuiltTile + FIntPoint(1, 0);
	NavMesh->RebuildTile(MakeTileElements({QueuedTile}));
	Generator->RemoveTiles({QueuedTile});
	const TArray<FObservedEvent> Cancelled = Observer.Filter(EEventType::TileBuildCancelled, NavMesh);
	TestEqual(TEXT("Removing a queued tile cancels its build once"), Cancelled.Num(), 1);
	if (Cancelled.Num() == 1)
	{
		TestTrue(TEXT("The cancelled build is the queued tile"), Cancelled[0].Tile == QueuedTile && Cancelled[0].State == ENavigationDebugTileState::Queued);
	}
	TestEqual(TEXT("The removed tile leaves nothing to build"), Generator->GetNumRemaningBuildTasks(), 0);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDebugObserver_ResetAndCancel,
	"System.Navigation.DebugObserver.ResetAndCancel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationDebugObserver_ResetAndCancel::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::DebugObserverTest;

	FNavMeshTestEnvironment* const Environment = SuiteWorld.Get(*this);
	if (!Environment)
	{
		return false;
	}

	// Rebuilds the tiles this test removes or leaves cancelled, after the observer below unregisters.
	ON_SCOPE_EXIT
	{
		Environment->NavSys->Build();
	};

	FRecastNavMeshGenerator* const Generator = GetGenerator(*this, *Environment);
	if (!Generator)
	{
		return false;
	}

	Generator->EnsureBuildCompletion();

	FRecordingObserver Observer;
	const FScopedDebugObserver Registration(Observer);
	if (!CanRunWithObserver(*this, Registration))
	{
		return true;
	}

	ARecastNavMesh* const NavMesh = Environment->NavMesh;
	TestTrue(TEXT("The navmesh rebuilds"), Generator->RebuildAll());
	const auto CheckReset = [this, &Observer, NavMesh]()
	{
		const TArray<FObservedEvent> Resets = Observer.Filter(EEventType::BeforeNavMeshReset, NavMesh);
		if (TestEqual(TEXT("The mesh reset is reported once"), Resets.Num(), 1))
		{
			TestTrue(TEXT("The old tiles are readable during reset"), Resets[0].bHadReadableTiles);
		}
	};
	CheckReset();
	Generator->EnsureBuildCompletion();

	TActorIterator<ANavMeshBoundsVolume> BoundsIterator(Environment->World);
	if (!BoundsIterator)
	{
		AddError(TEXT("The test world has no navigation bounds volume."));
		return false;
	}
	ANavMeshBoundsVolume* const BoundsVolume = *BoundsIterator;
	const FVector OriginalScale = BoundsVolume->GetActorScale3D();
	ON_SCOPE_EXIT
	{
		BoundsVolume->SetActorScale3D(OriginalScale);
		Environment->NavSys->OnNavigationBoundsUpdated(BoundsVolume);
		Environment->NavSys->Tick(0.f);
	};
	Observer.Events.Reset();
	BoundsVolume->SetActorScale3D(OriginalScale * FVector(4., 4., 1.));
	Environment->NavSys->OnNavigationBoundsUpdated(BoundsVolume);
	Environment->NavSys->Tick(0.f);
	CheckReset();
	Generator->EnsureBuildCompletion();

	// One tick submits builds, so a cancel can find tiles in both states. Builds complete only on the game thread,
	// so the event log tells exactly which tiles are running when the cancel happens.
	Observer.Events.Reset();
	const FIntPoint Origin = GetOriginTile(*Environment);
	const TArray<FIntPoint> Requested = {Origin, Origin + FIntPoint(1, 0), Origin + FIntPoint(0, 1), Origin + FIntPoint(1, 1)};
	NavMesh->RebuildTile(MakeTileElements(Requested));
	Generator->TickAsyncBuild(0.f);

	const TSet<FIntPoint> Started = ToSet(Observer.Tiles(EEventType::TileBuildStarted, NavMesh));
	const TSet<FIntPoint> Finished = ToSet(Observer.Tiles(EEventType::TileBuildFinished, NavMesh));
	const TSet<FIntPoint> Running = Started.Difference(Finished);
	const TSet<FIntPoint> Queued = ToSet(Requested).Difference(Started);
	if (Running.IsEmpty())
	{
		AddWarning(TEXT("Skipped the running-build cancel: no build was still running at the cancel, so only the queued case ran."));
	}

	const int32 CancelStart = Observer.Events.Num();
	Generator->CancelBuild();

	TSet<FIntPoint> CancelledQueued;
	TSet<FIntPoint> CancelledRunning;
	for (const FObservedEvent& Event : Observer.Filter(EEventType::TileBuildCancelled, NavMesh))
	{
		(Event.State == ENavigationDebugTileState::Queued ? CancelledQueued : CancelledRunning).Add(Event.Tile);
	}
	TestTrue(TEXT("The cancel reports each queued tile"), CancelledQueued.Num() == Queued.Num() && CancelledQueued.Includes(Queued));
	TestTrue(TEXT("The cancel reports each running tile"), CancelledRunning.Num() == Running.Num() && CancelledRunning.Includes(Running));
	TestEqual(TEXT("The cancel reports one tile event per unfinished tile"),
		Observer.Filter(EEventType::TileBuildCancelled, NavMesh).Num(), Queued.Num() + Running.Num());
	TestEqual(TEXT("The cancel only reports unfinished tiles"), Observer.Events.Num() - CancelStart, Queued.Num() + Running.Num());
	TestEqual(TEXT("The cancel leaves nothing to build"), Generator->GetNumRemaningBuildTasks(), 0);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDebugObserver_NavDataRegistration,
	"System.Navigation.DebugObserver.NavDataRegistration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationDebugObserver_NavDataRegistration::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::DebugObserverTest;

	FRecordingObserver Observer;
	const FScopedDebugObserver Registration(Observer);
	if (!CanRunWithObserver(*this, Registration))
	{
		return true;
	}

	// The observer must see the world being built, so this test cannot reuse an existing suite world. It leaves the
	// navmesh unregistered, so the next test of the suite builds a new world.
	FNavMeshTestEnvironment* const Environment = SuiteWorld.Get(*this, ESuiteWorldRequest::Fresh);
	if (!Environment)
	{
		return false;
	}

	ARecastNavMesh* const NavMesh = Environment->NavMesh;
	TestEqual(TEXT("Registering the navmesh reports it once"), Observer.Filter(EEventType::NavDataRegistered, NavMesh).Num(), 1);
	TestEqual(TEXT("A registered navmesh is not reported removed"), Observer.Filter(EEventType::NavDataRemoved, NavMesh).Num(), 0);
	const int32 FirstNavMeshEventIndex = Observer.Events.IndexOfByPredicate([NavMeshKey = FObjectKey(NavMesh)](const FObservedEvent& Event)
	{
		return Event.NavData == NavMeshKey;
	});
	TestEqual(TEXT("Registration is the first navmesh event"), FirstNavMeshEventIndex, Observer.FirstIndex(EEventType::NavDataRegistered, NavMesh));

	const ANavigationData* const AbstractNavData = Environment->NavSys->GetAbstractNavData();
	if (TestNotNull(TEXT("The navigation system has abstract data"), AbstractNavData))
	{
		TestEqual(TEXT("Abstract nav data registration is not observed"), Observer.Filter(EEventType::NavDataRegistered, AbstractNavData).Num(), 0);
		TestEqual(TEXT("Abstract nav data removal is not observed"), Observer.Filter(EEventType::NavDataRemoved, AbstractNavData).Num(), 0);
	}

	Environment->NavSys->RequestRegistrationDeferred(*NavMesh);
	Environment->NavSys->Tick(0.f);
	TestEqual(TEXT("Registering the same navmesh again reports no duplicate"), Observer.Filter(EEventType::NavDataRegistered, NavMesh).Num(), 1);

	// Stream-out takes the navmesh out of the set before calling UnregisterNavData.
	TestEqual(TEXT("The navmesh is detached from the set"), Environment->NavSys->NavDataSet.RemoveSingle(NavMesh), 1);
	Environment->NavSys->UnregisterNavData(NavMesh);
	TestEqual(TEXT("Unregistering the detached navmesh reports it once"), Observer.Filter(EEventType::NavDataRemoved, NavMesh).Num(), 1);
	TestTrue(TEXT("Removal follows registration"),
		Observer.FirstIndex(EEventType::NavDataRemoved, NavMesh) > Observer.FirstIndex(EEventType::NavDataRegistered, NavMesh));
	Environment->NavSys->UnregisterNavData(NavMesh);
	TestEqual(TEXT("Unregistering again does not report another removal"), Observer.Filter(EEventType::NavDataRemoved, NavMesh).Num(), 1);

	Environment->NavSys->RequestRegistrationDeferred(*NavMesh);
	Environment->NavSys->Tick(0.f);
	if (!TestTrue(TEXT("The navmesh registers again"), NavMesh->IsRegistered()))
	{
		return false;
	}
	TestTrue(TEXT("The registered navmesh is destroyed"), NavMesh->Destroy());
	TestEqual(TEXT("Destruction unregisters the navmesh once"), Observer.Filter(EEventType::NavDataRemoved, NavMesh).Num(), 2);

	if (ARecastNavMesh* const NeverRegistered = Environment->World->SpawnActor<ARecastNavMesh>())
	{
		TestFalse(TEXT("The new navmesh has not registered"), NeverRegistered->IsRegistered());
		Environment->NavSys->UnregisterNavData(NeverRegistered);
		TestEqual(TEXT("Unregistering unregistered data reports no removal"), Observer.Filter(EEventType::NavDataRemoved, NeverRegistered).Num(), 0);
		NeverRegistered->Destroy();
	}
	else
	{
		AddError(TEXT("Could not spawn an unregistered navmesh."));
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDebugObserver_NoEventsAfterRemoval,
	"System.Navigation.DebugObserver.NoEventsAfterRemoval",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationDebugObserver_NoEventsAfterRemoval::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::DebugObserverTest;

	FNavMeshTestEnvironment* const Environment = SuiteWorld.Get(*this, ESuiteWorldRequest::Fresh);
	if (!Environment)
	{
		return false;
	}

	FRecordingObserver Observer;
	const FScopedDebugObserver Registration(Observer);
	if (!CanRunWithObserver(*this, Registration))
	{
		return true;
	}

	ARecastNavMesh* const NavMesh = Environment->NavMesh;
	const FIntPoint Tile = GetOriginTile(*Environment);
	NavMesh->RebuildTile(MakeTileElements({Tile}));
	TestEqual(TEXT("The registered mesh queues the tile"), Observer.Filter(EEventType::TileQueued, NavMesh).Num(), 1);
	Observer.Events.Reset();
	TestTrue(TEXT("The navmesh is destroyed"), NavMesh->Destroy());
	TestEqual(TEXT("Destruction reports the removal once"), Observer.Filter(EEventType::NavDataRemoved, NavMesh).Num(), 1);
	TestEqual(TEXT("Cleanup sends no generator events after removal"), Observer.Events.Num(), 1);

	ARecastNavMesh* const NeverRegistered = Environment->World->SpawnActor<ARecastNavMesh>();
	if (!TestNotNull(TEXT("Spawned an unregistered navmesh"), NeverRegistered))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		NeverRegistered->Destroy();
	};
	TestFalse(TEXT("The new navmesh has not registered"), NeverRegistered->IsRegistered());
	NeverRegistered->ConditionalConstructGenerator();
	if (FNavDataGenerator* const Generator = NeverRegistered->GetGenerator())
	{
		const FBox Bounds(Environment->NavMeshOrigin - FVector(100.f), Environment->NavMeshOrigin + FVector(100.f));
		Generator->RebuildDirtyAreas({FNavigationDirtyArea(Bounds, ENavigationDirtyFlag::All)});
		TestTrue(TEXT("The unregistered navmesh has pending work"), Generator->GetNumRemaningBuildTasks() > 0);
	}
	else
	{
		AddError(TEXT("The unregistered navmesh has no generator."));
	}
	TestEqual(TEXT("Unregistered generator work reports no events"), Observer.Events.Num(), 1);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDebugObserver_DefaultBodies,
	"System.Navigation.DebugObserver.DefaultBodies",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationDebugObserver_DefaultBodies::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::DebugObserverTest;

	FNavMeshTestEnvironment* const Environment = SuiteWorld.Get(*this);
	if (!Environment)
	{
		return false;
	}
	FRecastNavMeshGenerator* const Generator = GetGenerator(*this, *Environment);
	if (!Generator)
	{
		return false;
	}
	Generator->EnsureBuildCompletion();

	FTileAddedObserver Observer;
	const FScopedDebugObserver Registration(Observer);
	if (!CanRunWithObserver(*this, Registration))
	{
		return true;
	}

	Environment->NavMesh->RebuildTile(MakeTileElements({GetOriginTile(*Environment)}));
	Generator->EnsureBuildCompletion();
	TestTrue(TEXT("An observer with one override receives its event"), Observer.NumAdded > 0); //-V547 OnTileAdded increments NumAdded through the registered observer.
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDebugObserver_BaselineTiles,
	"System.Navigation.DebugObserver.BaselineTiles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationDebugObserver_BaselineTiles::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::DebugObserverTest;

	FNavMeshTestEnvironment* const Environment = SuiteWorld.Get(*this);
	if (!Environment)
	{
		return false;
	}

	// Rebuilds the tiles this test removes or leaves cancelled, after the observer below unregisters.
	ON_SCOPE_EXIT
	{
		Environment->NavSys->Build();
	};

	FRecastNavMeshGenerator* const Generator = GetGenerator(*this, *Environment);
	if (!Generator)
	{
		return false;
	}

	Generator->EnsureBuildCompletion();

	FRecordingObserver Observer;
	const FScopedDebugObserver Registration(Observer);
	if (!CanRunWithObserver(*this, Registration))
	{
		return true;
	}

	ARecastNavMesh* const NavMesh = Environment->NavMesh;
	int32 NumVisited = 0;
	Generator->ForEachQueuedOrRunningTile([&NumVisited](const FIntPoint&, ENavigationDebugTileState)
	{
		++NumVisited;
	});
	TestEqual(TEXT("An idle generator has no queued or running tiles"), NumVisited, 0);

	const FIntPoint Origin = GetOriginTile(*Environment);
	const TArray<FIntPoint> Requested = {Origin, Origin + FIntPoint(1, 0), Origin + FIntPoint(0, 1), Origin + FIntPoint(1, 1)};
	NavMesh->RebuildTile(MakeTileElements(Requested));
	Generator->TickAsyncBuild(0.f);

	const TSet<FIntPoint> Started = ToSet(Observer.Tiles(EEventType::TileBuildStarted, NavMesh));
	const TSet<FIntPoint> Finished = ToSet(Observer.Tiles(EEventType::TileBuildFinished, NavMesh));
	const TSet<FIntPoint> ExpectedRunning = Started.Difference(Finished);
	const TSet<FIntPoint> ExpectedQueued = ToSet(Requested).Difference(Started);

	const int32 EventsBeforeVisit = Observer.Events.Num();
	TSet<FIntPoint> BaselineQueued;
	TSet<FIntPoint> BaselineRunning;
	Generator->ForEachQueuedOrRunningTile([this, &BaselineQueued, &BaselineRunning, &NumVisited](const FIntPoint& Tile, ENavigationDebugTileState State)
	{
		++NumVisited;
		bool bAlreadyVisited = false;
		(State == ENavigationDebugTileState::Queued ? BaselineQueued : BaselineRunning).Add(Tile, &bAlreadyVisited);
		TestFalse(TEXT("Each tile is visited once"), bAlreadyVisited);
	});

	TestEqual(TEXT("The visit reports only queued and running tiles"), NumVisited, ExpectedQueued.Num() + ExpectedRunning.Num());
	TestTrue(TEXT("The visit reports every queued tile as queued"), BaselineQueued.Num() == ExpectedQueued.Num() && BaselineQueued.Includes(ExpectedQueued));
	TestTrue(TEXT("The visit reports every running tile as running"), BaselineRunning.Num() == ExpectedRunning.Num() && BaselineRunning.Includes(ExpectedRunning));
	TestEqual(TEXT("The visit covers every remaining build"), NumVisited, Generator->GetNumRemaningBuildTasks());
	TestEqual(TEXT("The visit sends no observer callbacks"), Observer.Events.Num(), EventsBeforeVisit);

	Generator->CancelBuild();
	return !HasAnyErrors();
}

#endif // UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED

namespace UE::Navigation::DebugObserverTest
{

int32 DetailFlag(ENavMeshDetailFlags Flag)
{
	return 1 << static_cast<int32>(Flag);
}

TArray<FColor> MakeAreaColors()
{
	TArray<FColor> Colors;
	for (int32 AreaIndex = 0; AreaIndex < RECAST_MAX_AREAS; ++AreaIndex)
	{
		Colors.Add(FColor(static_cast<uint8>(AreaIndex), 100, 200, 255));
	}
	return Colors;
}

/** One triangle in areas 0 and 1, plus forbidden polys, a rebuilt tile, edges, one valid link and one forbidden link. */
FRecastDebugGeometry MakeGeometry(bool bMarkForbiddenPolys)
{
	FRecastDebugGeometry Geometry;
	Geometry.MeshVerts = {FVector(0.f, 0.f, 0.f), FVector(100.f, 0.f, 0.f), FVector(0.f, 100.f, 0.f)};
	Geometry.AreaIndices[0] = {0, 1, 2};
	Geometry.AreaIndices[1] = {0, 2, 1};
	Geometry.ForbiddenIndices = {0, 1, 2};
	Geometry.BuiltMeshIndices = {0, 1, 2};
	Geometry.PolyEdges = {FVector(0.f, 0.f, 0.f), FVector(100.f, 0.f, 0.f)};
	Geometry.NavMeshEdges = {FVector(0.f, 100.f, 0.f), FVector(100.f, 0.f, 0.f)};

	FRecastDebugGeometry::FOffMeshLink Link;
	Link.Left = FVector(0.f, 0.f, 0.f);
	Link.Right = FVector(0.f, 300.f, 0.f);
	Link.AreaID = 0;
	Link.Direction = 1;
	Link.ValidEnds = FRecastDebugGeometry::OMLE_Both;
	Link.bIsGenerated = false;
	Link.bIsDisabledByGenerator = false;
	Link.Radius = 10.f;
	Link.Height = 10.f;
	Link.Color = FColor::White;
	Geometry.OffMeshLinks.Add(Link);

	Link.Right = FVector(300.f, 0.f, 0.f);
	Geometry.ForbiddenLinks.Add(Link);
	Geometry.bMarkForbiddenPolys = bMarkForbiddenPolys;
	return Geometry;
}

} // namespace UE::Navigation::DebugObserverTest

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationDebugObserver_GatherFromGeometry,
	"System.Navigation.DebugObserver.GatherFromGeometry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationDebugObserver_GatherFromGeometry::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::DebugObserverTest;

	const TArray<FColor> Colors = MakeAreaColors();
	const int32 AllDetails = DetailFlag(ENavMeshDetailFlags::TriangleEdges) | DetailFlag(ENavMeshDetailFlags::PolyEdges)
		| DetailFlag(ENavMeshDetailFlags::BoundaryEdges) | DetailFlag(ENavMeshDetailFlags::FilledPolys) | DetailFlag(ENavMeshDetailFlags::NavLinks);

	FNavMeshSceneProxyData Data;
	Data.GatherFromGeometry(MakeGeometry(false), Colors, AllDetails, 50.);
	const FVector Offset = Data.NavMeshDrawOffset;

	TestEqual(TEXT("Each triangle adds three edge lines"), Data.ThickLineItems.Num(), 6);
	if (Data.ThickLineItems.Num() > 0)
	{
		TestTrue(TEXT("Edge lines are offset"), Data.ThickLineItems[0].Start.Equals(FVector(0.f, 0.f, 0.f) + Offset));
	}
	TestEqual(TEXT("Poly edges add one line per vertex pair"), Data.TileEdgeLines.Num(), 1);
	TestEqual(TEXT("Boundary edges add one line per vertex pair"), Data.NavMeshEdgeLines.Num(), 1);
	TestTrue(TEXT("The valid link adds lines"), Data.NavLinkLines.Num() > 0);

	// Areas first in area order, then forbidden polys, then the tile that is being rebuilt.
	TestEqual(TEXT("Filled polys and the rebuilt tile add one builder each"), Data.MeshBuilders.Num(), 4);
	if (Data.MeshBuilders.Num() == 4)
	{
		TestTrue(TEXT("Area 0 comes first in its color"), Data.MeshBuilders[0].ClusterColor == Colors[0]);
		TestTrue(TEXT("Area 1 comes second in its color"), Data.MeshBuilders[1].ClusterColor == Colors[1]);
		TestEqual(TEXT("Area builders hold every vertex"), Data.MeshBuilders[0].Vertices.Num(), 3);
		TestEqual(TEXT("The rebuilt tile builder holds its indices"), Data.MeshBuilders[3].Indices.Num(), 3);
		TestTrue(TEXT("The rebuilt tile builder differs from the forbidden one"), Data.MeshBuilders[2].ClusterColor != Data.MeshBuilders[3].ClusterColor);
	}

	// The forbidden links follow only the geometry flag, so the detail flags do not hide them.
	FNavMeshSceneProxyData NoDetails;
	NoDetails.GatherFromGeometry(MakeGeometry(false), Colors, 0, 50.);
	TestEqual(TEXT("No detail flags add no edge lines"), NoDetails.ThickLineItems.Num() + NoDetails.TileEdgeLines.Num() + NoDetails.NavMeshEdgeLines.Num(), 0);
	TestEqual(TEXT("No detail flags add no link lines"), NoDetails.NavLinkLines.Num(), 0);
	TestEqual(TEXT("The rebuilt tile is drawn without detail flags"), NoDetails.MeshBuilders.Num(), 1);

	FNavMeshSceneProxyData ForbiddenOnly;
	ForbiddenOnly.GatherFromGeometry(MakeGeometry(true), Colors, 0, 50.);
	TestTrue(TEXT("Forbidden links draw when the geometry marks them"), ForbiddenOnly.NavLinkLines.Num() > 0);

	return !HasAnyErrors();
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
