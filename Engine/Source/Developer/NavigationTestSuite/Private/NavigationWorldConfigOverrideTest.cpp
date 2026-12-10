// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "AI/NavigationSystemBase.h"
#include "AI/NavigationSystemConfig.h"
#include "Detour/DetourNavMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/WorldSettings.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavMeshTestWorld.h"

namespace UE::Navigation::WorldConfigOverrideTest
{
using UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment;

/** Points the world at Config and rebuilds the navmesh, which re-reads the per-world overrides and recreates the Detour mesh. */
static void RebuildWithConfig(FNavMeshTestEnvironment& Environment, UNavigationSystemConfig* Config)
{
	Environment.World->GetWorldSettings()->SetNavigationSystemConfigOverride(Config);
	Environment.NavMesh->RebuildAll();
}

/** Returns the tile count CalculateMaxTilesCount gives one square of SideUU at TileSizeUU. It mirrors the integer-division branch for the
 *  current NavMeshVersion, which every navmesh these tests create has. */
static int32 ExpectedTilesForSquare(float SideUU, float TileSizeUU)
{
	const int32 TilesPerAxis = (FMath::CeilToInt32(SideUU) / static_cast<int32>(TileSizeUU)) + 1;
	return TilesPerAxis * TilesPerAxis;
}

/** Returns the slots Tiles take at the navmesh's AverageLayersPerTile, clamped to at least one layer as the generator does. */
static int32 ExpectedSlotsForTiles(const ARecastNavMesh* NavMesh, int32 Tiles)
{
	return FMath::CeilToInt(static_cast<float>(Tiles) * FMath::Max(1.f, NavMesh->AverageLayersPerTile));
}

/** Returns the pool size a configured nav bounds size yields: the slots for the smaller of that square and the nav bounds actually present,
 *  plus the coverage headroom. */
static int32 ExpectedBoundsSizedPool(const ARecastNavMesh* NavMesh, float ConfiguredSizeUU)
{
	const int32 ConfiguredTiles = ExpectedTilesForSquare(ConfiguredSizeUU, NavMesh->GetTileSizeUU());
	const int32 Tiles = FMath::Min(ConfiguredTiles, NavMesh->GetNavBoundsTileExtent().Num());
	return ExpectedSlotsForTiles(NavMesh, Tiles) + NavMesh->CoveragePoolHeadroomInSlots;
}

/** Returns the slot count of the Detour mesh, or INDEX_NONE when there is none, so a failed construction fails the test instead of crashing it. */
static int32 PoolSlotCount(const ARecastNavMesh* NavMesh)
{
	const dtNavMesh* DetourMesh = NavMesh->GetRecastMesh();
	return DetourMesh ? DetourMesh->getMaxTiles() : INDEX_NONE;
}

//----------------------------------------------------------------------//
// The preset turns on every adaptive setting in its class defaults
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationWorldConfigOverride_AdaptivePresetDefaults,
	"System.Navigation.WorldConfigOverride.AdaptivePresetDefaults",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationWorldConfigOverride_AdaptivePresetDefaults::RunTest(const FString& Parameters)
{
	const UAdaptiveNavigationSystemConfig* Preset = GetDefault<UAdaptiveNavigationSystemConfig>();

	TestTrue(TEXT("The preset sets the adaptive switch"), Preset->bEnableAdaptiveNavigation);
	TestEqual(TEXT("Invoker-only generation is forced on"), Preset->GetInvokerGenerationModeOverride(), ENavConfigOverride::ForceEnabled);
	TestEqual(TEXT("Preserving tiles outside invoker radius is forced on")
		, Preset->GetPreserveTilesOutsideInvokerRadiusOverride(), ENavConfigOverride::ForceEnabled);
	TestEqual(TEXT("Progressive build is forced on"), Preset->GetProgressiveBuildOverride(), ENavConfigOverride::ForceEnabled);
	TestEqual(TEXT("Dynamic runtime generation is forced on"), Preset->GetDynamicRuntimeGenerationOverride(), ENavConfigOverride::ForceEnabled);
	TestEqual(TEXT("The tile pool holds the adaptive square of nav bounds")
		, Preset->GetTilePoolNavBoundsSizeUU(), UNavigationSystemConfig::AdaptiveTilePoolNavBoundsSizeUU);

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// The adaptive switch on any config forces the four overrides on, sizes the pool for the adaptive square unless a size is set, and locks the rows
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationWorldConfigOverride_AdaptiveSwitchForcesOverrides,
	"System.Navigation.WorldConfigOverride.AdaptiveSwitchForcesOverrides",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationWorldConfigOverride_AdaptiveSwitchForcesOverrides::RunTest(const FString& Parameters)
{
	UNavigationSystemConfig* Config = NewObject<UNavigationSystemConfig>();
	const UClass* ConfigClass = UNavigationSystemConfig::StaticClass();
	const FProperty* InvokerRow = ConfigClass->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UNavigationSystemConfig, InvokerGenerationModeOverride));
	const FProperty* PoolSizeRow = ConfigClass->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UNavigationSystemConfig, TilePoolNavBoundsSizeUU));

	Config->ProgressiveBuildOverride = ENavConfigOverride::ForceDisabled;
	TestEqual(TEXT("Off, a row reads as saved"), Config->GetProgressiveBuildOverride(), ENavConfigOverride::ForceDisabled);
	TestEqual(TEXT("Off, a pool size of 0 means no bounds-sized pool"), Config->GetTilePoolNavBoundsSizeUU(), 0.f);
	TestTrue(TEXT("Off, the override rows are editable"), Config->CanEditChange(InvokerRow));

	Config->bEnableAdaptiveNavigation = true;
	TestEqual(TEXT("On, invoker-only generation is forced"), Config->GetInvokerGenerationModeOverride(), ENavConfigOverride::ForceEnabled);
	TestEqual(TEXT("On, preserving tiles outside invoker radius is forced")
		, Config->GetPreserveTilesOutsideInvokerRadiusOverride(), ENavConfigOverride::ForceEnabled);
	TestEqual(TEXT("On, progressive build is forced although the row says ForceDisabled")
		, Config->GetProgressiveBuildOverride(), ENavConfigOverride::ForceEnabled);
	TestEqual(TEXT("On, Dynamic runtime generation is forced"), Config->GetDynamicRuntimeGenerationOverride(), ENavConfigOverride::ForceEnabled);
	TestEqual(TEXT("On, the pool is sized for the adaptive square")
		, Config->GetTilePoolNavBoundsSizeUU(), UNavigationSystemConfig::AdaptiveTilePoolNavBoundsSizeUU);
	TestFalse(TEXT("On, the override rows are read-only"), Config->CanEditChange(InvokerRow));
	TestTrue(TEXT("On, the pool size row stays editable"), Config->CanEditChange(PoolSizeRow));

	Config->TilePoolNavBoundsSizeUU = 50000.f;
	TestEqual(TEXT("An explicit pool size wins over the adaptive square"), Config->GetTilePoolNavBoundsSizeUU(), 50000.f);

	Config->bEnableAdaptiveNavigation = false;
	TestEqual(TEXT("Off again, the saved row applies"), Config->GetProgressiveBuildOverride(), ENavConfigOverride::ForceDisabled);
	TestTrue(TEXT("Off again, the override rows are editable"), Config->CanEditChange(InvokerRow));

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// ResolveRuntimeGenerationMode maps ForceEnabled to Dynamic, ForceDisabled to Static, and leaves UseProjectSetting alone
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationWorldConfigOverride_ResolveRuntimeGenerationMode,
	"System.Navigation.WorldConfigOverride.ResolveRuntimeGenerationMode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationWorldConfigOverride_ResolveRuntimeGenerationMode::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("ForceEnabled turns Static into Dynamic")
		, ANavigationData::ResolveRuntimeGenerationMode(ERuntimeGenerationType::Static, ENavConfigOverride::ForceEnabled)
		, ERuntimeGenerationType::Dynamic);
	TestEqual(TEXT("ForceDisabled turns Dynamic into Static")
		, ANavigationData::ResolveRuntimeGenerationMode(ERuntimeGenerationType::Dynamic, ENavConfigOverride::ForceDisabled)
		, ERuntimeGenerationType::Static);
	TestEqual(TEXT("ForceDisabled turns DynamicModifiersOnly into Static")
		, ANavigationData::ResolveRuntimeGenerationMode(ERuntimeGenerationType::DynamicModifiersOnly, ENavConfigOverride::ForceDisabled)
		, ERuntimeGenerationType::Static);
	TestEqual(TEXT("UseProjectSetting keeps DynamicModifiersOnly")
		, ANavigationData::ResolveRuntimeGenerationMode(ERuntimeGenerationType::DynamicModifiersOnly, ENavConfigOverride::UseProjectSetting)
		, ERuntimeGenerationType::DynamicModifiersOnly);

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// The progressive override drives the navmesh without writing its saved property, and removing it turns the feature off again
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationWorldConfigOverride_ProgressiveBuildLeavesPropertyUntouched,
	"System.Navigation.WorldConfigOverride.ProgressiveBuildLeavesPropertyUntouched",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationWorldConfigOverride_ProgressiveBuildLeavesPropertyUntouched::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	ARecastNavMesh* NavMesh = Environment.NavMesh;
	NavMesh->bEnableProgressiveBuild = false;

	UNavigationSystemConfig* Config = NewObject<UNavigationSystemConfig>(Environment.World->GetWorldSettings());
	Config->ProgressiveBuildOverride = ENavConfigOverride::ForceEnabled;
	RebuildWithConfig(Environment, Config);

	const FIntPoint GridOrigin = NavMesh->GetTileGridExtent().Origin;
	TestTrue(TEXT("ForceEnabled turns progressive build on"), NavMesh->IsProgressiveBuildEnabled());
	// PVS-Studio cannot see that RebuildWithConfig reaches NavMesh through Environment, so it reports this check as always false.
	TestFalse(TEXT("The saved property is left untouched"), NavMesh->bEnableProgressiveBuild != 0); //-V547
	TestTrue(TEXT("The tile state grid covers the bounds while the override is on"), NavMesh->IsTileCoordInGrid(GridOrigin));
	TestNotEqual(TEXT("Tiles have a build state while the override is on")
		, NavMesh->GetTileBuildState(GridOrigin), ENavMeshTileBuildState::Disabled);

	Config->ProgressiveBuildOverride = ENavConfigOverride::UseProjectSetting;
	RebuildWithConfig(Environment, Config);

	TestFalse(TEXT("Back on UseProjectSetting the saved value applies again"), NavMesh->IsProgressiveBuildEnabled());
	TestEqual(TEXT("Build states read Disabled again"), NavMesh->GetTileBuildState(GridOrigin), ENavMeshTileBuildState::Disabled);

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// The runtime generation override sets Dynamic or Static, changes what depends on the mode, and UseProjectSetting restores the saved mode
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationWorldConfigOverride_RuntimeGenerationFollowsOverride,
	"System.Navigation.WorldConfigOverride.RuntimeGenerationFollowsOverride",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationWorldConfigOverride_RuntimeGenerationFollowsOverride::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	const ARecastNavMesh* NavMesh = Environment.NavMesh;
	const ERuntimeGenerationType SavedMode = NavMesh->GetRuntimeGenerationMode();
	const FProperty* RuntimeGenerationProperty = ANavigationData::StaticClass()->FindPropertyByName(TEXT("RuntimeGeneration"));

	UNavigationSystemConfig* Config = NewObject<UNavigationSystemConfig>(Environment.World->GetWorldSettings());
	Config->DynamicRuntimeGenerationOverride = ENavConfigOverride::ForceEnabled;
	RebuildWithConfig(Environment, Config);

	TestEqual(TEXT("ForceEnabled makes the navmesh Dynamic"), NavMesh->GetRuntimeGenerationMode(), ERuntimeGenerationType::Dynamic);
	TestFalse(TEXT("A Dynamic navmesh does not support streaming"), NavMesh->SupportsStreaming());
	TestFalse(TEXT("Runtime Generation is read-only while the override applies"), NavMesh->CanEditChange(RuntimeGenerationProperty));

	Config->DynamicRuntimeGenerationOverride = ENavConfigOverride::ForceDisabled;
	RebuildWithConfig(Environment, Config);

	TestEqual(TEXT("ForceDisabled makes the navmesh Static"), NavMesh->GetRuntimeGenerationMode(), ERuntimeGenerationType::Static);
	TestTrue(TEXT("A Static navmesh supports streaming"), NavMesh->SupportsStreaming());

	Config->DynamicRuntimeGenerationOverride = ENavConfigOverride::UseProjectSetting;
	RebuildWithConfig(Environment, Config);

	TestEqual(TEXT("UseProjectSetting restores the saved mode"), NavMesh->GetRuntimeGenerationMode(), SavedMode);
	TestTrue(TEXT("Runtime Generation is editable again without the override"), NavMesh->CanEditChange(RuntimeGenerationProperty));

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// A configured bounds size smaller than the nav bounds sizes the pool to the slots of that square plus the coverage headroom
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationWorldConfigOverride_BoundsSizedTilePoolFollowsConfiguredSize,
	"System.Navigation.WorldConfigOverride.BoundsSizedTilePoolFollowsConfiguredSize",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationWorldConfigOverride_BoundsSizedTilePoolFollowsConfiguredSize::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	const ARecastNavMesh* NavMesh = Environment.NavMesh;
	const float BoundsSideUU = static_cast<float>(Environment.FloorHalfExtent.X) * 2.f;
	const float ConfiguredSizeUU = BoundsSideUU * 0.5f;
	const int32 ConfiguredTiles = ExpectedTilesForSquare(ConfiguredSizeUU, NavMesh->GetTileSizeUU());
	TestTrue(TEXT("The configured square is smaller than the nav bounds grid, so it is the limiting operand")
		, ConfiguredTiles < NavMesh->GetNavBoundsTileExtent().Num());

	UNavigationSystemConfig* Config = NewObject<UNavigationSystemConfig>(Environment.World->GetWorldSettings());
	Config->TilePoolNavBoundsSizeUU = ConfiguredSizeUU;
	RebuildWithConfig(Environment, Config);

	TestEqual(TEXT("The pool holds AverageLayersPerTile slots per tile of the configured square plus the coverage headroom")
		, PoolSlotCount(NavMesh), ExpectedSlotsForTiles(NavMesh, ConfiguredTiles) + NavMesh->CoveragePoolHeadroomInSlots);

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// A configured bounds size larger than the nav bounds sizes the pool to the slots of the bounds grid plus the coverage headroom
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationWorldConfigOverride_BoundsSizedTilePoolClampsToActualBounds,
	"System.Navigation.WorldConfigOverride.BoundsSizedTilePoolClampsToActualBounds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationWorldConfigOverride_BoundsSizedTilePoolClampsToActualBounds::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	const ARecastNavMesh* NavMesh = Environment.NavMesh;
	const float BoundsSideUU = static_cast<float>(Environment.FloorHalfExtent.X) * 2.f;

	UNavigationSystemConfig* Config = NewObject<UNavigationSystemConfig>(Environment.World->GetWorldSettings());
	Config->TilePoolNavBoundsSizeUU = BoundsSideUU * 25.f;
	RebuildWithConfig(Environment, Config);

	TestEqual(TEXT("The pool is clamped to the slots of the nav bounds grid plus the coverage headroom")
		, PoolSlotCount(NavMesh), ExpectedBoundsSizedPool(NavMesh, Config->TilePoolNavBoundsSizeUU));

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// Under a configured bounds size the pool grows when the nav bounds grow and keeps its size when they shrink
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationWorldConfigOverride_BoundsSizedTilePoolGrowsWithBounds,
	"System.Navigation.WorldConfigOverride.BoundsSizedTilePoolGrowsWithBounds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationWorldConfigOverride_BoundsSizedTilePoolGrowsWithBounds::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	TActorIterator<ANavMeshBoundsVolume> BoundsVolumeIterator(Environment.World);
	ANavMeshBoundsVolume* BoundsVolume = BoundsVolumeIterator ? *BoundsVolumeIterator : nullptr;
	if (!TestNotNull(TEXT("The test world has a bounds volume"), BoundsVolume))
	{
		return false;
	}

	const ARecastNavMesh* NavMesh = Environment.NavMesh;
	const float BoundsSideUU = static_cast<float>(Environment.FloorHalfExtent.X) * 2.f;

	UNavigationSystemConfig* Config = NewObject<UNavigationSystemConfig>(Environment.World->GetWorldSettings());
	Config->TilePoolNavBoundsSizeUU = BoundsSideUU * 25.f;
	RebuildWithConfig(Environment, Config);

	const int32 InitialPool = PoolSlotCount(NavMesh);
	TestEqual(TEXT("The pool starts at the slots of the initial bounds grid plus the coverage headroom")
		, InitialPool, ExpectedBoundsSizedPool(NavMesh, Config->TilePoolNavBoundsSizeUU));

	BoundsVolume->SetActorScale3D(FVector(2.f, 2.f, 1.f));
	Environment.NavSys->OnNavigationBoundsUpdated(BoundsVolume);
	Environment.TickNavigationSystem();

	const int32 GrownPool = PoolSlotCount(NavMesh);
	TestTrue(TEXT("Larger bounds grow the pool"), GrownPool > InitialPool);
	TestEqual(TEXT("The grown pool matches the larger bounds grid"), GrownPool, ExpectedBoundsSizedPool(NavMesh, Config->TilePoolNavBoundsSizeUU));

	BoundsVolume->SetActorScale3D(FVector::OneVector);
	Environment.NavSys->OnNavigationBoundsUpdated(BoundsVolume);
	Environment.TickNavigationSystem();

	TestEqual(TEXT("Smaller bounds keep the pool"), PoolSlotCount(NavMesh), GrownPool);

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// Generator construction keeps a saved pool with at least the slots the bounds need and recreates a smaller one
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationWorldConfigOverride_BoundsSizedTilePoolKeptOnGeneratorInit,
	"System.Navigation.WorldConfigOverride.BoundsSizedTilePoolKeptOnGeneratorInit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationWorldConfigOverride_BoundsSizedTilePoolKeptOnGeneratorInit::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	TActorIterator<ANavMeshBoundsVolume> BoundsVolumeIterator(Environment.World);
	ANavMeshBoundsVolume* BoundsVolume = BoundsVolumeIterator ? *BoundsVolumeIterator : nullptr;
	if (!TestNotNull(TEXT("The test world has a bounds volume"), BoundsVolume))
	{
		return false;
	}

	ARecastNavMesh* NavMesh = Environment.NavMesh;
	const float BoundsSideUU = static_cast<float>(Environment.FloorHalfExtent.X) * 2.f;

	UNavigationSystemConfig* Config = NewObject<UNavigationSystemConfig>(Environment.World->GetWorldSettings());
	Config->TilePoolNavBoundsSizeUU = BoundsSideUU * 0.5f;
	RebuildWithConfig(Environment, Config);
	const int32 SmallPool = PoolSlotCount(NavMesh);

	// Constructing the generator runs Init against the current Detour mesh, the path a loaded navmesh takes. A larger configured size
	// now asks for more slots than that mesh has.
	Config->TilePoolNavBoundsSizeUU = BoundsSideUU * 25.f;
	const int32 RequiredPool = ExpectedBoundsSizedPool(NavMesh, Config->TilePoolNavBoundsSizeUU);
	TestTrue(TEXT("The larger configured size needs more slots than the small pool has"), RequiredPool > SmallPool);
	NavMesh->ConditionalConstructGenerator();
	TestEqual(TEXT("A saved pool with fewer slots than the bounds need is recreated"), PoolSlotCount(NavMesh), RequiredPool);

	BoundsVolume->SetActorScale3D(FVector(2.f, 2.f, 1.f));
	Environment.NavSys->OnNavigationBoundsUpdated(BoundsVolume);
	Environment.TickNavigationSystem();
	BoundsVolume->SetActorScale3D(FVector::OneVector);
	Environment.NavSys->OnNavigationBoundsUpdated(BoundsVolume);
	Environment.TickNavigationSystem();
	const int32 GrownPool = PoolSlotCount(NavMesh);
	TestTrue(TEXT("The grown pool has more slots than the bounds need"), GrownPool > RequiredPool);

	NavMesh->ConditionalConstructGenerator();
	TestEqual(TEXT("A saved pool with more slots than the bounds need is kept"), PoolSlotCount(NavMesh), GrownPool);

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// A configured bounds size replaces a fixed pool: the pool follows the config instead of TilePoolSize, which applies again without it
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationWorldConfigOverride_BoundsSizedTilePoolReplacesFixedPool,
	"System.Navigation.WorldConfigOverride.BoundsSizedTilePoolReplacesFixedPool",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationWorldConfigOverride_BoundsSizedTilePoolReplacesFixedPool::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	ARecastNavMesh* NavMesh = Environment.NavMesh;
	const float BoundsSideUU = static_cast<float>(Environment.FloorHalfExtent.X) * 2.f;
	NavMesh->bFixedTilePoolSize = true;
	NavMesh->TilePoolSize = 1024;

	UNavigationSystemConfig* Config = NewObject<UNavigationSystemConfig>(Environment.World->GetWorldSettings());
	RebuildWithConfig(Environment, Config);
	TestFalse(TEXT("A fixed pool does not follow the bounds"), NavMesh->IsResizable());
	TestEqual(TEXT("Without a configured size the fixed pool holds TilePoolSize slots"), PoolSlotCount(NavMesh), NavMesh->TilePoolSize);
	const UClass* NavMeshClass = ARecastNavMesh::StaticClass();
	const FProperty* TilePoolSizeProperty = NavMeshClass->FindPropertyByName(GET_MEMBER_NAME_CHECKED(ARecastNavMesh, TilePoolSize));
	const FProperty* FixedTilePoolSizeProperty = NavMeshClass->FindPropertyByName(GET_MEMBER_NAME_CHECKED(ARecastNavMesh, bFixedTilePoolSize));
	TestTrue(TEXT("Tile Pool Size is editable while the fixed pool applies"), NavMesh->CanEditChange(TilePoolSizeProperty));

	Config->TilePoolNavBoundsSizeUU = BoundsSideUU * 25.f;
	RebuildWithConfig(Environment, Config);
	const int32 ExpectedPool = ExpectedBoundsSizedPool(NavMesh, Config->TilePoolNavBoundsSizeUU);
	TestNotEqual(TEXT("The configured pool differs from TilePoolSize, so the next check is not vacuous"), ExpectedPool, NavMesh->TilePoolSize);
	TestTrue(TEXT("The configured size makes the fixed pool resizable"), NavMesh->IsResizable());
	TestEqual(TEXT("The pool follows the configured size instead of TilePoolSize"), PoolSlotCount(NavMesh), ExpectedPool);
	TestFalse(TEXT("Tile Pool Size is read-only while the configured size applies"), NavMesh->CanEditChange(TilePoolSizeProperty));
	TestFalse(TEXT("Fixed Tile Pool Size is read-only while the configured size applies"), NavMesh->CanEditChange(FixedTilePoolSizeProperty));

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// Switching a built world to the preset configures the navigation system and the navmesh together
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationWorldConfigOverride_AdaptivePresetAppliesToWorld,
	"System.Navigation.WorldConfigOverride.AdaptivePresetAppliesToWorld",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationWorldConfigOverride_AdaptivePresetAppliesToWorld::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	UWorld& World = *Environment.World;
	AWorldSettings* WorldSettings = World.GetWorldSettings();
	UAdaptiveNavigationSystemConfig* Preset = NewObject<UAdaptiveNavigationSystemConfig>(WorldSettings);

	// Like ANavSystemConfigOverride::OverrideNavSystem in a game world: the preset becomes the world's config, and a navigation system
	// created from it replaces the running one and re-registers the existing navmesh before returning.
	WorldSettings->SetNavigationSystemConfigOverride(Preset);
	FNavigationSystem::AddNavigationSystemToWorld(World, FNavigationSystemRunMode::EditorMode, Preset
		, /*bInitializeForWorld=*/true, /*bOverridePreviousNavSys=*/true);
	Environment.NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World);
	if (!TestNotNull(TEXT("The preset creates a navigation system"), Environment.NavSys))
	{
		return false;
	}

	// Flushes whatever the initialization deferred to the first tick.
	Environment.TickNavigationSystem();

	const UNavigationSystemV1& NavSys = *Environment.NavSys;
	TestTrue(TEXT("Invoker-only generation is on"), NavSys.IsActiveTilesGenerationEnabled());
	TestTrue(TEXT("Tiles outside invoker radius are preserved"), NavSys.ShouldPreserveExistingTiles());

	ARecastNavMesh* NavMesh = Environment.NavMesh;
	TestTrue(TEXT("Progressive build is on"), NavMesh->IsProgressiveBuildEnabled());
	TestEqual(TEXT("Runtime generation is Dynamic"), NavMesh->GetRuntimeGenerationMode(), ERuntimeGenerationType::Dynamic);

	// The nav bounds are smaller than the preset's 2 km square, so the pool holds the slots of the bounds grid plus the coverage headroom.
	NavMesh->RebuildAll();
	TestEqual(TEXT("The tile pool is sized from the nav bounds")
		, PoolSlotCount(NavMesh), ExpectedBoundsSizedPool(NavMesh, Preset->GetTilePoolNavBoundsSizeUU()));

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// The tile state draw checkboxes follow the effective progressive build value rather than the saved property
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationWorldConfigOverride_TileStateDrawsFollowOverride,
	"System.Navigation.WorldConfigOverride.TileStateDrawsFollowOverride",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationWorldConfigOverride_TileStateDrawsFollowOverride::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	ARecastNavMesh* NavMesh = Environment.NavMesh;
	NavMesh->bEnableProgressiveBuild = false;
	const UClass* NavMeshClass = ARecastNavMesh::StaticClass();
	const FProperty* DrawTileStateGrid = NavMeshClass->FindPropertyByName(GET_MEMBER_NAME_CHECKED(ARecastNavMesh, bDrawTileStateGrid));
	const FProperty* DrawTileSignificance = NavMeshClass->FindPropertyByName(GET_MEMBER_NAME_CHECKED(ARecastNavMesh, bDrawTileSignificance));

	UNavigationSystemConfig* Config = NewObject<UNavigationSystemConfig>(Environment.World->GetWorldSettings());
	RebuildWithConfig(Environment, Config);
	TestFalse(TEXT("Draw Tile State Grid is read-only while progressive build is off"), NavMesh->CanEditChange(DrawTileStateGrid));
	TestFalse(TEXT("Draw Tile Significance is read-only while progressive build is off"), NavMesh->CanEditChange(DrawTileSignificance));

	Config->ProgressiveBuildOverride = ENavConfigOverride::ForceEnabled;
	RebuildWithConfig(Environment, Config);
	TestFalse(TEXT("The saved property is still false"), NavMesh->bEnableProgressiveBuild != 0); //-V547
	TestTrue(TEXT("The override makes Draw Tile State Grid editable"), NavMesh->CanEditChange(DrawTileStateGrid));
	TestTrue(TEXT("The override makes Draw Tile Significance editable"), NavMesh->CanEditChange(DrawTileSignificance));

	NavMesh->bEnableProgressiveBuild = true;
	Config->ProgressiveBuildOverride = ENavConfigOverride::ForceDisabled;
	RebuildWithConfig(Environment, Config);
	TestFalse(TEXT("ForceDisabled makes Draw Tile State Grid read-only although the saved property is true")
		, NavMesh->CanEditChange(DrawTileStateGrid));
	TestFalse(TEXT("ForceDisabled makes Draw Tile Significance read-only although the saved property is true")
		, NavMesh->CanEditChange(DrawTileSignificance));

	return !HasAnyErrors();
}

} // namespace UE::Navigation::WorldConfigOverrideTest

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
