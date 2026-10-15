// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "AI/Navigation/NavigationInvokerPriority.h"
#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"
#include "NavigationSystem.h"
#include "NavMesh/NavMeshTileDebugOverview.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavMeshTestWorld.h"
#include "UObject/UObjectIterator.h"

namespace UE::Navigation::TileOverviewTest
{
using UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment;

constexpr float TickDeltaSeconds = 0.01f;

bool HasFlag(const FNavMeshTileDebugOverview& Overview, int32 Index, ENavMeshTileDebugOverviewFlags Flag)
{
	return (Overview.Flags[Index] & static_cast<uint8>(Flag)) != 0;
}

/** Sets bEnableProgressiveBuild on the class defaults of ARecastNavMesh and every loaded subclass for the struct's lifetime: the spawned
 *  navmesh copies the project's NavDataClass default, and the generator reads the flag once at initialization, so a config write misses it. */
struct FScopedProgressiveBuildDefault
{
	explicit FScopedProgressiveBuildDefault(bool bEnable)
	{
		for (TObjectIterator<UClass> It; It; ++It)
		{
			const bool bConcreteNavMeshClass = It->IsChildOf(ARecastNavMesh::StaticClass())
				&& !It->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists);
			if (bConcreteNavMeshClass)
			{
				ARecastNavMesh* Default = It->GetDefaultObject<ARecastNavMesh>();
				Previous.Emplace(Default, Default->bEnableProgressiveBuild != 0);
				Default->bEnableProgressiveBuild = bEnable;
			}
		}
	}

	~FScopedProgressiveBuildDefault()
	{
		for (const TPair<ARecastNavMesh*, bool>& Entry : Previous)
		{
			Entry.Key->bEnableProgressiveBuild = Entry.Value;
		}
	}

	TArray<TPair<ARecastNavMesh*, bool>> Previous;
};

int32 FirstIndexWithLayers(const FNavMeshTileDebugOverview& Overview)
{
	for (int32 Index = 0; Index < Overview.Flags.Num(); ++Index)
	{
		if (HasFlag(Overview, Index, ENavMeshTileDebugOverviewFlags::HasLayers))
		{
			return Index;
		}
	}

	return INDEX_NONE;
}

//----------------------------------------------------------------------//
// Every built tile reads Built and HasLayers, no cell inside the grid reads OutOfExtent, nothing is in flight after a synchronous build
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshTileDebugOverview_BuiltTilesHaveLayers,
	"System.Navigation.TileDebugOverview.BuiltTilesHaveLayers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshTileDebugOverview_BuiltTilesHaveLayers::RunTest(const FString& Parameters)
{
	FScopedProgressiveBuildDefault ProgressiveBuild(true);
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	const FNavMeshTileGridExtent& Extent = Environment.NavMesh->GetTileGridExtent();
	TestTrue(TEXT("The grid extent is set"), Extent.Num() > 0);

	FNavMeshTileDebugOverview Overview;
	Environment.NavMesh->GatherTileDebugOverview(Extent, Overview);
	TestTrue(TEXT("Build states are present"), Overview.bHasBuildStates);
	TestEqual(TEXT("Flags cover the window"), Overview.Flags.Num(), Extent.Num());
	TestTrue(TEXT("The overview carries the window it was asked for"), Overview.Window == Extent);

	int32 NumWithLayers = 0;
	for (int32 Index = 0; Index < Overview.Flags.Num(); ++Index)
	{
		const FIntPoint Coord = Overview.Window.ToCoord(Index);
		TArray<FNavTileRef> Layers;
		Environment.NavMesh->GetNavMeshTilesAt(Coord.X, Coord.Y, Layers);
		const bool bHasLayers = Layers.Num() > 0;
		NumWithLayers += bHasLayers ? 1 : 0;

		if (HasFlag(Overview, Index, ENavMeshTileDebugOverviewFlags::HasLayers) != bHasLayers)
		{
			AddError(FString::Printf(TEXT("HasLayers at (%d, %d) reads %d, the mesh holds %d layers"), Coord.X, Coord.Y
				, HasFlag(Overview, Index, ENavMeshTileDebugOverviewFlags::HasLayers) ? 1 : 0, Layers.Num()));
		}

		if (HasFlag(Overview, Index, ENavMeshTileDebugOverviewFlags::OutOfExtent))
		{
			AddError(FString::Printf(TEXT("Tile (%d, %d) inside the grid reads OutOfExtent"), Coord.X, Coord.Y));
		}

		if (bHasLayers && !HasFlag(Overview, Index, ENavMeshTileDebugOverviewFlags::Built))
		{
			AddError(FString::Printf(TEXT("Tile (%d, %d) has layers but is not Built"), Coord.X, Coord.Y));
		}

		if (HasFlag(Overview, Index, ENavMeshTileDebugOverviewFlags::Pending) || HasFlag(Overview, Index, ENavMeshTileDebugOverviewFlags::Running))
		{
			AddError(FString::Printf(TEXT("Tile (%d, %d) is in flight after a synchronous build"), Coord.X, Coord.Y));
		}
	}

	TestTrue(TEXT("Some tiles have layers"), NumWithLayers > 0);
	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// A window hanging past the grid's corner marks the outside cells and keeps the extent's index mapping
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshTileDebugOverview_WindowStraddlesExtentCorner,
	"System.Navigation.TileDebugOverview.WindowStraddlesExtentCorner",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshTileDebugOverview_WindowStraddlesExtentCorner::RunTest(const FString& Parameters)
{
	FScopedProgressiveBuildDefault ProgressiveBuild(true);
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	// An asymmetric corner offset tells a row-major index from a column-major one.
	constexpr int32 WindowSide = 4;
	const FIntPoint CornerOffset(1, 2);
	const FNavMeshTileGridExtent& Extent = Environment.NavMesh->GetTileGridExtent();
	FNavMeshTileDebugOverview Overview;
	Environment.NavMesh->GatherTileDebugOverview(FNavMeshTileGridExtent{ Extent.Origin - CornerOffset, WindowSide, WindowSide }, Overview);

	TestEqual(TEXT("Window is 4 x 4"), Overview.Flags.Num(), WindowSide * WindowSide);
	TestEqual(TEXT("The grid corner sits at local (1, 2) of a row-major window"), Overview.Window.ToIndex(Extent.Origin)
		, CornerOffset.Y * WindowSide + CornerOffset.X);
	for (int32 Index = 0; Index < Overview.Flags.Num(); ++Index)
	{
		const FIntPoint Coord = Overview.Window.ToCoord(Index);
		const bool bExpectOutside = Coord.X < Extent.Origin.X || Coord.Y < Extent.Origin.Y;
		if (HasFlag(Overview, Index, ENavMeshTileDebugOverviewFlags::OutOfExtent) != bExpectOutside)
		{
			AddError(FString::Printf(TEXT("OutOfExtent at (%d, %d) reads %d"), Coord.X, Coord.Y, bExpectOutside ? 0 : 1));
		}
	}

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// A tile queued through RebuildTile reads Pending until a synchronous rebuild clears the queue
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshTileDebugOverview_QueuedTileReadsPending,
	"System.Navigation.TileDebugOverview.QueuedTileReadsPending",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshTileDebugOverview_QueuedTileReadsPending::RunTest(const FString& Parameters)
{
	FScopedProgressiveBuildDefault ProgressiveBuild(true);
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	FNavMeshTileDebugOverview GridOverview;
	Environment.NavMesh->GatherTileDebugOverview(Environment.NavMesh->GetTileGridExtent(), GridOverview);
	const int32 BuiltIndex = FirstIndexWithLayers(GridOverview);
	if (BuiltIndex == INDEX_NONE)
	{
		AddError(TEXT("No built tile to queue"));
		return false;
	}

	const FIntPoint Coord = GridOverview.Window.ToCoord(BuiltIndex);
	const FNavMeshTileGridExtent OneTile{ Coord, 1, 1 };
	TArray<FNavMeshDirtyTileElement> Tiles;
	Tiles.Add(FNavMeshDirtyTileElement{ Coord, 0., ENavigationInvokerPriority::Default });
	Environment.NavMesh->RebuildTile(Tiles);

	FNavMeshTileDebugOverview Overview;
	Environment.NavMesh->GatherTileDebugOverview(OneTile, Overview);
	TestTrue(TEXT("The queued tile reads Pending"), HasFlag(Overview, 0, ENavMeshTileDebugOverviewFlags::Pending));
	TestTrue(TEXT("The queued tile keeps its layers until the rebuild lands"), HasFlag(Overview, 0, ENavMeshTileDebugOverviewFlags::HasLayers));

	Environment.NavSys->Build();
	Environment.NavMesh->GatherTileDebugOverview(OneTile, Overview);
	TestFalse(TEXT("Nothing is pending after a synchronous build"), HasFlag(Overview, 0, ENavMeshTileDebugOverviewFlags::Pending));
	TestFalse(TEXT("Nothing is running after a synchronous build"), HasFlag(Overview, 0, ENavMeshTileDebugOverviewFlags::Running));

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// With invoker-only generation, the cells inside the generation radius read Active and match the generator's set
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshTileDebugOverview_InvokerTilesReadActive,
	"System.Navigation.TileDebugOverview.InvokerTilesReadActive",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshTileDebugOverview_InvokerTilesReadActive::RunTest(const FString& Parameters)
{
	FScopedProgressiveBuildDefault ProgressiveBuild(true);
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	// Invoker mode after the full build, the way UNavigationSystemV1 applies it to a registered navmesh, so tiles exist to activate.
	// RestrictBuildingToActiveTiles is public on ANavigationData; ARecastNavMesh overrides it as protected.
	Environment.NavSys->SetGenerateNavigationOnlyAroundNavigationInvokers(true);
	static_cast<ANavigationData&>(*Environment.NavMesh).RestrictBuildingToActiveTiles(true);

	// A root component so SetActorLocation moves the actor, a tile and a half from the origin so the test leaves the origin tile.
	const float TileSize = Environment.NavMesh->GetTileSizeUU();
	const FVector InvokerLocation = Environment.NavMeshOrigin + FVector(1.5f * TileSize, -1.5f * TileSize, 0.f);
	AActor* Invoker = Environment.World->SpawnActor<AActor>();
	USceneComponent* InvokerRoot = NewObject<USceneComponent>(Invoker, TEXT("Root"));
	Invoker->SetRootComponent(InvokerRoot);
	InvokerRoot->RegisterComponent();
	Invoker->SetActorLocation(InvokerLocation);
	TestTrue(TEXT("The invoker moved off the origin"), Invoker->GetActorLocation().Equals(InvokerLocation));
	const float GenerationRadius = 2.f * TileSize;
	UNavigationSystemV1::RegisterNavigationInvoker(*Invoker, GenerationRadius, GenerationRadius + TileSize);

	// Tick runs UpdateInvokers, which rebuilds the active tile set.
	GFrameCounter++;
	Environment.NavSys->Tick(TickDeltaSeconds);

	const TSet<FIntPoint>& ActiveTiles = Environment.NavMesh->GetActiveTileSet();
	if (ActiveTiles.Num() == 0)
	{
		AddError(FString::Printf(TEXT("The invoker activated no tiles: %d cached invoker locations, %d layers in the mesh, Detour mesh %d")
			, Environment.NavSys->GetInvokerLocations().Num(), Environment.NavMesh->GetNumActiveTiles()
			, Environment.NavMesh->GetRecastMesh() ? 1 : 0));
		UNavigationSystemV1::UnregisterNavigationInvoker(*Invoker);
		return false;
	}

	// A window wide enough to hold the whole active set.
	int32 InvokerX = 0;
	int32 InvokerY = 0;
	Environment.NavMesh->GetNavMeshTileXY(InvokerLocation, InvokerX, InvokerY);
	constexpr int32 Side = 11;
	FNavMeshTileDebugOverview Overview;
	Environment.NavMesh->GatherTileDebugOverview(FNavMeshTileGridExtent{ FIntPoint(InvokerX - Side / 2, InvokerY - Side / 2), Side, Side }, Overview);

	int32 NumActiveCells = 0;
	for (int32 Index = 0; Index < Overview.Flags.Num(); ++Index)
	{
		const FIntPoint Coord = Overview.Window.ToCoord(Index);
		const bool bActive = HasFlag(Overview, Index, ENavMeshTileDebugOverviewFlags::Active);
		NumActiveCells += bActive ? 1 : 0;
		if (bActive != ActiveTiles.Contains(Coord))
		{
			AddError(FString::Printf(TEXT("Active at (%d, %d) reads %d, the set says %d"), Coord.X, Coord.Y, bActive ? 1 : 0
				, ActiveTiles.Contains(Coord) ? 1 : 0));
		}
	}

	TestEqual(TEXT("Every active tile is inside the window"), NumActiveCells, ActiveTiles.Num());
	TestTrue(TEXT("The invoker's own tile is active")
		, HasFlag(Overview, Overview.Window.ToIndex(FIntPoint(InvokerX, InvokerY)), ENavMeshTileDebugOverviewFlags::Active));

	UNavigationSystemV1::UnregisterNavigationInvoker(*Invoker);
	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// With progressive build off, the window has no build states and only the layer bit tells what is built
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshTileDebugOverview_ProgressiveBuildOffHasNoBuildStates,
	"System.Navigation.TileDebugOverview.ProgressiveBuildOffHasNoBuildStates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshTileDebugOverview_ProgressiveBuildOffHasNoBuildStates::RunTest(const FString& Parameters)
{
	FScopedProgressiveBuildDefault ProgressiveBuild(false);
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	int32 OriginX = 0;
	int32 OriginY = 0;
	Environment.NavMesh->GetNavMeshTileXY(Environment.NavMeshOrigin, OriginX, OriginY);
	constexpr int32 WindowSide = 9;
	FNavMeshTileDebugOverview Overview;
	const FNavMeshTileGridExtent OriginWindow{ FIntPoint(OriginX - WindowSide / 2, OriginY - WindowSide / 2), WindowSide, WindowSide };
	Environment.NavMesh->GatherTileDebugOverview(OriginWindow, Overview);

	TestFalse(TEXT("No build states without progressive build"), Overview.bHasBuildStates);
	TestTrue(TEXT("The tile under the origin has layers")
		, HasFlag(Overview, Overview.Window.ToIndex(FIntPoint(OriginX, OriginY)), ENavMeshTileDebugOverviewFlags::HasLayers));
	for (int32 Index = 0; Index < Overview.Flags.Num(); ++Index)
	{
		if (HasFlag(Overview, Index, ENavMeshTileDebugOverviewFlags::Built) || HasFlag(Overview, Index, ENavMeshTileDebugOverviewFlags::OutOfExtent))
		{
			AddError(FString::Printf(TEXT("Cell %d carries a build state without progressive build"), Index));
		}
	}

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// The adaptive stats carry the pool headroom and the result of the last coverage scan
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshTileDebugOverview_StatsCarryHeadroomAndCoverageResult,
	"System.Navigation.TileDebugOverview.StatsCarryHeadroomAndCoverageResult",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshTileDebugOverview_StatsCarryHeadroomAndCoverageResult::RunTest(const FString& Parameters)
{
	FScopedProgressiveBuildDefault ProgressiveBuild(true);
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	// One tick runs TickAsyncBuild, whose coverage scan stops at the game-world gate in an editor world.
	GFrameCounter++;
	Environment.NavSys->Tick(TickDeltaSeconds);

	FAdaptiveNavMeshBuildStats Stats;
	TestTrue(TEXT("Adaptive stats are available with progressive build"), Environment.NavMesh->GetAdaptiveBuildStats(Stats));
	TestTrue(TEXT("Headroom is at least one slot"), Stats.PoolHeadroomInSlots >= 1);
	TestTrue(TEXT("A build in flight takes at least one slot"), Stats.SlotsPerBuild >= 1);
	TestTrue(TEXT("Headroom leaves slots for tiles"), Stats.PoolHeadroomInSlots < Environment.NavMesh->GetNavMeshTilesCount());
	TestEqual(TEXT("The coverage scan stopped at the game-world gate"), Stats.LastCoverageTickResult, ENavMeshCoverageTickResult::NotGameWorld);

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// Tile space agrees with GetNavMeshTileXY and inverts back to the world location
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshTileDebugOverview_TileSpaceRoundTrip,
	"System.Navigation.TileDebugOverview.TileSpaceRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshTileDebugOverview_TileSpaceRoundTrip::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	const FVector PointOffset(123.f, -456.f, 0.f);
	constexpr double RoundTripToleranceUU = 0.01;
	const FVector Point = Environment.NavMeshOrigin + PointOffset;
	FVector2D TileSpace;
	TestTrue(TEXT("Tile space is available with a Detour mesh"), Environment.NavMesh->WorldToNavMeshTileSpace(Point, TileSpace));

	int32 TileX = 0;
	int32 TileY = 0;
	TestTrue(TEXT("GetNavMeshTileXY answers for the point"), Environment.NavMesh->GetNavMeshTileXY(Point, TileX, TileY));
	TestEqual(TEXT("Integer tile X matches GetNavMeshTileXY"), FMath::FloorToInt32(TileSpace.X), TileX);
	TestEqual(TEXT("Integer tile Y matches GetNavMeshTileXY"), FMath::FloorToInt32(TileSpace.Y), TileY);

	FVector2D WorldXY;
	TestTrue(TEXT("Tile space inverts with a Detour mesh"), Environment.NavMesh->NavMeshTileSpaceToWorld(TileSpace, WorldXY));
	TestTrue(TEXT("The inverse returns the world X"), FMath::IsNearlyEqual(WorldXY.X, Point.X, RoundTripToleranceUU));
	TestTrue(TEXT("The inverse returns the world Y"), FMath::IsNearlyEqual(WorldXY.Y, Point.Y, RoundTripToleranceUU));

	return !HasAnyErrors();
}

} // namespace UE::Navigation::TileOverviewTest

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
