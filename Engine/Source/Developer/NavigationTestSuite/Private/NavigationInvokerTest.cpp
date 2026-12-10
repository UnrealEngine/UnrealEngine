// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "AI/Navigation/NavAgentSelector.h"
#include "AI/Navigation/NavigationInvokerPriority.h"
#include "Components/SceneComponent.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Math/IntPoint.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "NavAreas/NavArea_Default.h"
#include "NavigationSystem.h"
#include "NavigationSystemTypes.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavMeshTestWorld.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Navigation::InvokerTest
{
using UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment;

/** Returns a rooted object to own a raw set, so a garbage collection during the test cannot drop the set early.
 *  UNavArea_Default is a concrete class with nothing to construct; NewObject refuses the abstract UObject itself. */
static TStrongObjectPtr<UObject> MakeOwner()
{
	return TStrongObjectPtr<UObject>(NewObject<UNavArea_Default>(GetTransientPackage()));
}

/** Returns a record a tile and a half from the navmesh origin, so the activated tiles leave the origin tile. */
static FNavigationInvokerRaw MakeOffOriginInvoker(const FNavMeshTestEnvironment& Environment, ENavigationInvokerPriority Priority)
{
	const float TileSize = Environment.NavMesh->GetTileSizeUU();
	const FVector Location = Environment.NavMeshOrigin + FVector(1.5f * TileSize, -1.5f * TileSize, 0.f);
	return FNavigationInvokerRaw(Location, 2.f * TileSize, 3.f * TileSize, FNavAgentSelector(), Priority);
}

//----------------------------------------------------------------------//
// A raw set reaches InvokerLocations unchanged and activates the tiles around it
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationInvoker_RawSetReachesActiveTiles,
	"System.Navigation.Invoker.RawSetReachesActiveTiles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationInvoker_RawSetReachesActiveTiles::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	Environment.EnableInvokerMode();

	const TStrongObjectPtr<UObject> Owner = MakeOwner();
	const FNavigationInvokerRaw Expected = MakeOffOriginInvoker(Environment, ENavigationInvokerPriority::High);
	const TArray<FNavigationInvokerRaw> RawInvokers = { Expected };
	Environment.NavSys->SetRawInvokers(Owner.Get(), RawInvokers);
	Environment.TickPastActiveTilesUpdateInterval();

	const TArray<FNavigationInvokerRaw>& Cached = Environment.NavSys->GetInvokerLocations();
	if (!TestEqual(TEXT("One cached invoker"), Cached.Num(), 1))
	{
		return false;
	}

	TestTrue(TEXT("Location is kept"), Cached[0].Location.Equals(Expected.Location));
	TestEqual(TEXT("Generation radius is kept"), Cached[0].RadiusMin, Expected.RadiusMin);
	TestEqual(TEXT("Removal radius is kept"), Cached[0].RadiusMax, Expected.RadiusMax);
	TestEqual(TEXT("Priority is kept"), Cached[0].Priority, Expected.Priority);
	TestEqual(TEXT("Agent bits are kept"), Cached[0].SupportedAgents.GetAgentBits(), Expected.SupportedAgents.GetAgentBits());
	TestTrue(TEXT("Agents are marked initialized, as RegisterInvoker does"), Cached[0].SupportedAgents.IsInitialized());

	int32 InvokerX = 0;
	int32 InvokerY = 0;
	TestTrue(TEXT("The invoker location maps to a tile"), Environment.NavMesh->GetNavMeshTileXY(Expected.Location, InvokerX, InvokerY));
	const TSet<FIntPoint>& ActiveTiles = Environment.NavMesh->GetActiveTileSet();
	TestTrue(TEXT("The invoker activated tiles"), ActiveTiles.Num() > 0);
	TestTrue(TEXT("The invoker's own tile is active"), ActiveTiles.Contains(FIntPoint(InvokerX, InvokerY)));

	Environment.NavSys->RemoveRawInvokers(Owner.Get());
	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// A second call replaces the owner's set, and RemoveRawInvokers drops it
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationInvoker_RawSetIsReplacedAndRemoved,
	"System.Navigation.Invoker.RawSetIsReplacedAndRemoved",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationInvoker_RawSetIsReplacedAndRemoved::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	Environment.EnableInvokerMode();

	const TStrongObjectPtr<UObject> Owner = MakeOwner();
	const FNavigationInvokerRaw Invoker = MakeOffOriginInvoker(Environment, ENavigationInvokerPriority::Default);
	const TArray<FNavigationInvokerRaw> TwoInvokers = { Invoker, Invoker };
	Environment.NavSys->SetRawInvokers(Owner.Get(), TwoInvokers);
	Environment.TickPastActiveTilesUpdateInterval();
	TestEqual(TEXT("Two records cached"), Environment.NavSys->GetInvokerLocations().Num(), 2);

	const TArray<FNavigationInvokerRaw> OneInvoker = { Invoker };
	Environment.NavSys->SetRawInvokers(Owner.Get(), OneInvoker);
	Environment.TickPastActiveTilesUpdateInterval();
	TestEqual(TEXT("The second call replaced the set instead of appending"), Environment.NavSys->GetInvokerLocations().Num(), 1);

	Environment.NavSys->RemoveRawInvokers(Owner.Get());
	Environment.TickPastActiveTilesUpdateInterval();
	TestEqual(TEXT("No record cached after removal"), Environment.NavSys->GetInvokerLocations().Num(), 0);
	TestEqual(TEXT("No tile active after removal"), Environment.NavMesh->GetActiveTileSet().Num(), 0);

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// Radii are clamped the way RegisterInvoker clamps them
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationInvoker_RawRadiiAreClamped,
	"System.Navigation.Invoker.RawRadiiAreClamped",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationInvoker_RawRadiiAreClamped::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	Environment.EnableInvokerMode();

	const TStrongObjectPtr<UObject> Owner = MakeOwner();
	const TArray<FNavigationInvokerRaw> RawInvokers =
	{
		FNavigationInvokerRaw(Environment.NavMeshOrigin, -100.f, 50.f, FNavAgentSelector(), ENavigationInvokerPriority::Default)
		, FNavigationInvokerRaw(Environment.NavMeshOrigin, 500.f, 100.f, FNavAgentSelector(), ENavigationInvokerPriority::Default)
	};

	Environment.NavSys->SetRawInvokers(Owner.Get(), RawInvokers);
	Environment.TickPastActiveTilesUpdateInterval();

	const TArray<FNavigationInvokerRaw>& Cached = Environment.NavSys->GetInvokerLocations();
	if (!TestEqual(TEXT("Two cached invokers"), Cached.Num(), 2))
	{
		return false;
	}

	TestEqual(TEXT("A negative generation radius is raised to zero"), Cached[0].RadiusMin, 0.f);
	TestEqual(TEXT("A removal radius above the generation radius is kept"), Cached[0].RadiusMax, 50.f);
	TestEqual(TEXT("A positive generation radius is kept"), Cached[1].RadiusMin, 500.f);
	TestEqual(TEXT("A removal radius below the generation radius is raised to it"), Cached[1].RadiusMax, 500.f);

	Environment.NavSys->RemoveRawInvokers(Owner.Get());
	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// A set whose owner is garbage is dropped at the next update
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationInvoker_DeadOwnerIsPurged,
	"System.Navigation.Invoker.DeadOwnerIsPurged",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationInvoker_DeadOwnerIsPurged::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	Environment.EnableInvokerMode();

	// Unrooted on purpose: this owner is meant to die.
	UObject* Owner = NewObject<UNavArea_Default>(GetTransientPackage());
	const TArray<FNavigationInvokerRaw> RawInvokers = { MakeOffOriginInvoker(Environment, ENavigationInvokerPriority::Default) };
	Environment.NavSys->SetRawInvokers(Owner, RawInvokers);
	Environment.TickPastActiveTilesUpdateInterval();
	TestEqual(TEXT("One record cached while the owner lives"), Environment.NavSys->GetInvokerLocations().Num(), 1);

	Owner->MarkAsGarbage();
	Environment.TickPastActiveTilesUpdateInterval();
	TestEqual(TEXT("No record cached once the owner is garbage"), Environment.NavSys->GetInvokerLocations().Num(), 0);

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// A raw set and an actor invoker are cached together
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationInvoker_RawSetMergesWithActorInvoker,
	"System.Navigation.Invoker.RawSetMergesWithActorInvoker",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationInvoker_RawSetMergesWithActorInvoker::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	Environment.EnableInvokerMode();

	// A root component so SetActorLocation moves the actor; it stays on the origin tile while the raw record sits a tile and a half away.
	AActor* ActorInvoker = Environment.World->SpawnActor<AActor>();
	USceneComponent* ActorInvokerRoot = NewObject<USceneComponent>(ActorInvoker, TEXT("Root"));
	ActorInvoker->SetRootComponent(ActorInvokerRoot);
	ActorInvokerRoot->RegisterComponent();
	ActorInvoker->SetActorLocation(Environment.NavMeshOrigin);
	const float TileSize = Environment.NavMesh->GetTileSizeUU();
	UNavigationSystemV1::RegisterNavigationInvoker(*ActorInvoker, TileSize, 2.f * TileSize);

	const TStrongObjectPtr<UObject> Owner = MakeOwner();
	const TArray<FNavigationInvokerRaw> RawInvokers = { MakeOffOriginInvoker(Environment, ENavigationInvokerPriority::Default) };
	Environment.NavSys->SetRawInvokers(Owner.Get(), RawInvokers);
	Environment.TickPastActiveTilesUpdateInterval();
	TestEqual(TEXT("The actor invoker and the raw record are both cached"), Environment.NavSys->GetInvokerLocations().Num(), 2);

	Environment.NavSys->RemoveRawInvokers(Owner.Get());
	Environment.TickPastActiveTilesUpdateInterval();
	TestEqual(TEXT("The actor invoker stays cached after the raw set is removed"), Environment.NavSys->GetInvokerLocations().Num(), 1);

	UNavigationSystemV1::UnregisterNavigationInvoker(*ActorInvoker);
	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// A radius beyond what TileNumberHardLimit can hold activates at most a square of that many tiles
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationInvoker_HugeRadiusIsCapped, "System.Navigation.Invoker.HugeRadiusIsCapped"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationInvoker_HugeRadiusIsCapped::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	Environment.EnableInvokerMode();

	// A small limit keeps the capped disc to a few hundred tiles. Only the active-tiles update reads the limit from here on; the Detour pool
	// was sized at Setup and is not rebuilt. A config override would not reach a navmesh spawned from the class default object.
	constexpr int32 SmallTileNumberHardLimit = 1 << 10;
	Environment.NavMesh->TileNumberHardLimit = SmallTileNumberHardLimit;
	AddExpectedError(TEXT("more tiles than TileNumberHardLimit"), EAutomationExpectedErrorFlags::Contains, 1);

	// The invoker only supports the agent of the test navmesh: the other navigation data of the world (e.g. from the project settings) keep
	// their own limit, so they would log their own clamp and could take long to update.
	const int32 AgentIndex = Environment.NavSys->GetSupportedAgentIndex(Environment.NavMesh);
	if (!TestTrue(TEXT("The test navmesh has a supported agent"), AgentIndex != INDEX_NONE))
	{
		return false;
	}
	FNavAgentSelector TestNavMeshAgent(0);
	TestNavMeshAgent.Set(AgentIndex);

	// Without the cap this radius spans millions of tiles per axis and the tile working sets assert while growing (FORT-1179638).
	constexpr float HugeRadius = 1.e9f;
	const TStrongObjectPtr<UObject> Owner = MakeOwner();
	const TArray<FNavigationInvokerRaw> RawInvokers =
	{
		FNavigationInvokerRaw(Environment.NavMeshOrigin, HugeRadius, HugeRadius, TestNavMeshAgent, ENavigationInvokerPriority::Default)
	};

	Environment.NavSys->SetRawInvokers(Owner.Get(), RawInvokers);
	Environment.TickPastActiveTilesUpdateInterval();
	// The second update clamps the same invoker again; the expected-error count of one checks that it stays silent.
	Environment.TickPastActiveTilesUpdateInterval();

	const int32 TileNumberHardLimit = Environment.NavMesh->GetTileNumberHardLimit();
	TestEqual(TEXT("The small limit is in effect"), TileNumberHardLimit, SmallTileNumberHardLimit);
	const TSet<FIntPoint>& ActiveTiles = Environment.NavMesh->GetActiveTileSet();
	TestTrue(TEXT("The invoker activated tiles"), ActiveTiles.Num() > 0);
	TestTrue(TEXT("No more tiles than TileNumberHardLimit are active"), ActiveTiles.Num() <= TileNumberHardLimit);

	FIntPoint MinTile(TNumericLimits<int32>::Max());
	FIntPoint MaxTile(TNumericLimits<int32>::Min());
	for (const FIntPoint& Tile : ActiveTiles)
	{
		MinTile = MinTile.ComponentMin(Tile);
		MaxTile = MaxTile.ComponentMax(Tile);
	}

	// The cap allows a square of sqrt(TileNumberHardLimit) tiles per axis and keeps CapSlackInTiles of them for the loop's floor, ceil and
	// inclusive end, so the disc spans the rest through its center; the circle trims only the corners.
	constexpr int32 CapSlackInTiles = 3;
	const int32 MaxTilesPerAxis = FMath::FloorToInt32(FMath::Sqrt(static_cast<double>(TileNumberHardLimit)));
	const int32 MinSpanInTiles = MaxTilesPerAxis - CapSlackInTiles;
	const FIntPoint Span = MaxTile - MinTile + FIntPoint(1, 1);
	TestTrue(TEXT("Active tiles span at most sqrt(TileNumberHardLimit) tiles in X"), Span.X <= MaxTilesPerAxis);
	TestTrue(TEXT("Active tiles span at most sqrt(TileNumberHardLimit) tiles in Y"), Span.Y <= MaxTilesPerAxis);
	TestTrue(TEXT("The disc keeps all but the cap's slack of the allowed width in X"), Span.X >= MinSpanInTiles);
	TestTrue(TEXT("The disc keeps all but the cap's slack of the allowed width in Y"), Span.Y >= MinSpanInTiles);

	Environment.NavSys->RemoveRawInvokers(Owner.Get());
	return !HasAnyErrors();
}

} // namespace UE::Navigation::InvokerTest

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
