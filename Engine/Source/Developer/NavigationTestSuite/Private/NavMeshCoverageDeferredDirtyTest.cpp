// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "ActorFactories/ActorFactory.h"
#include "AI/Navigation/NavigationInvokerPriority.h"
#include "AI/NavigationSystemBase.h"
#include "Builders/CubeBuilder.h"
#include "Components/BoxComponent.h"
#include "Containers/Set.h"
#include "CoreGlobals.h"
#include "Engine/CollisionProfile.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/Optional.h"
#include "Misc/ScopeExit.h"
#include "NavigationSystem.h"
#include "NavigationSystemTypes.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavMesh/NavMeshTileDebugOverview.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavMesh/RecastNavMeshGenerator.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::Navigation::CoverageDeferredDirtyTest
{

/** Above 1 / DirtyAreasUpdateFreq at its default of 60, so every tick hands the queued dirty areas to the navmesh. */
constexpr float TickDeltaSeconds = 0.1f;
constexpr int32 DefaultCoverageBudget = 4;

constexpr float FloorHalfHeight = 10.f;
constexpr float BoundsHeight = 400.f;

/** Rests on the floor and ends inside the bounds volume: Recast clips geometry to the bounds, so a taller box would lose its top face and leave
 *  the floor inside its walls walkable. Its top is far above the floor probe, so the floor under it stops being walkable once its tile is
 *  rebuilt. */
constexpr float BlockerHalfHeight = 0.2f * BoundsHeight;

/** Fractions of a tile: the blocker covers most of its tile, and the probe stays well inside the blocker's footprint. */
constexpr float BlockerHalfWidthInTiles = 0.4f;
constexpr float ProbeHalfWidthInTiles = 0.1f;
constexpr float ProbeHalfHeight = 50.f;

/** A plate centered on its tile stays this far inside it, well beyond the border its neighbors' generators gather. */
constexpr float PlateHalfWidthInTiles = 0.25f;

/** Whether FAdaptiveGameWorld::Setup spawns the floor under the whole grid. */
enum class EGridFloor : uint8
{
	WholeGrid,
	None
};

bool HasFlag(uint8 Flags, ENavMeshTileDebugOverviewFlags Flag)
{
	return (Flags & static_cast<uint8>(Flag)) != 0;
}

/**
 * A game world with the stock UNavigationSystemV1 and the adaptive navigation preset (UAdaptiveNavigationSystemConfig), which forces
 * invoker-only generation, preserved tiles, progressive build and dynamic generation on. The background coverage scan and tile
 * significance run only there: in the editor world of FNavMeshTestEnvironment both stop at their game-world gate.
 * One Recast navmesh over bounds of FloorSideInTiles x FloorSideInTiles tiles, by default with a flat floor under all of them, driven by one
 * raw invoker.
 */
struct FAdaptiveGameWorld
{
	TStrongObjectPtr<UWorld> World;
	UNavigationSystemV1* NavSys = nullptr;
	ARecastNavMesh* NavMesh = nullptr;
	/** The box under the whole grid, null with EGridFloor::None. The world owns it. */
	AActor* Floor = nullptr;
	float TileSize = 0.f;
	float AgentRadius = 0.f;
	FVector FloorHalfExtent = FVector::ZeroVector;

	~FAdaptiveGameWorld()
	{
		if (World.IsValid())
		{
			World->DestroyWorld(false);
		}
	}

	/** Half width of a plate centered on a tile, or 0 after an error when the tile has no room for one. Recast erodes the plate by the agent
	 *  radius, and the neighbors' generators gather about as far into the tile, so a quarter tile keeps both margins equal. A tile at the
	 *  minimum of four agent radii leaves no walkable plate. */
	float GetPlateHalfWidth(FAutomationTestBase& Test) const
	{
		const float HalfWidth = PlateHalfWidthInTiles * TileSize;
		if (HalfWidth <= AgentRadius)
		{
			Test.AddError(FString::Printf(TEXT("A tile of %f units leaves no plate after the erosion by the %f unit agent radius"), TileSize, AgentRadius));
			return 0.f;
		}
		return HalfWidth;
	}

	bool Setup(FAutomationTestBase& Test, int32 FloorSideInTiles, EGridFloor GridFloor = EGridFloor::WholeGrid, int32 CoverageBudget = DefaultCoverageBudget, bool bUseAdaptiveTileCoverage = true)
	{
		const FName PackageName = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), TEXT("/Temp/NavMeshCoverageDeferredDirtyTest"));
		UPackage* const WorldPackage = NewObject<UPackage>(nullptr, PackageName, RF_Transient);
		World.Reset(NewObject<UWorld>(WorldPackage, NAME_None, RF_Transient));
		World->WorldType = EWorldType::Game;
		World->InitializeNewWorld(UWorld::InitializationValues()
			.AllowAudioPlayback(false)
			.CreatePhysicsScene(false)
			.CreateNavigation(false)
			.CreateAISystem(false)
			.ShouldSimulatePhysics(false)
			.CreateFXSystem(false)
			.SetTransactional(false));

		AWorldSettings* WorldSettings = World->GetWorldSettings();
		UAdaptiveNavigationSystemConfig* Config = NewObject<UAdaptiveNavigationSystemConfig>(WorldSettings);
		// The project's navigation system class can tie its startup to game objects this world lacks, for example by keeping the
		// navigation octree locked until a manager unlocks it, so no geometry would reach the navmesh.
		Config->NavigationSystemClass = FSoftClassPath(UNavigationSystemV1::StaticClass());
		Config->bUseAdaptiveTileCoverage = bUseAdaptiveTileCoverage;
		WorldSettings->SetNavigationSystemConfigOverride(Config);
		NavSys = Cast<UNavigationSystemV1>(Config->CreateAndConfigureNavigationSystem(*World));
		if (NavSys == nullptr)
		{
			Test.AddError(TEXT("The adaptive navigation preset created no UNavigationSystemV1"));
			return false;
		}

		// One navmesh, for the first Recast agent of the project. The spawned navmesh copies its class default, so the floor is measured in
		// that default's tiles. OverrideSupportedAgents keeps only class default agents, matched by equivalence, so the agent comes from the
		// class default. A project that configures no agent has only the fallback the engine adds to the live instance, which is already
		// the single agent.
		const auto IsRecastAgent = [](const FNavDataConfig& Candidate)
		{
			return Candidate.IsValid() && Candidate.GetNavDataClass<ARecastNavMesh>().Get() != nullptr;
		};
		const UNavigationSystemV1* const DefaultNavSys = NavSys->GetClass()->GetDefaultObject<UNavigationSystemV1>();
		const TArray<FNavDataConfig>& DefaultAgents = DefaultNavSys->GetSupportedAgents();
		const FNavDataConfig* RecastAgent = DefaultAgents.IsEmpty() ? NavSys->GetSupportedAgents().FindByPredicate(IsRecastAgent)
			: DefaultAgents.FindByPredicate(IsRecastAgent);
		if (RecastAgent == nullptr)
		{
			Test.AddError(TEXT("The project supports no agent with Recast navigation data"));
			return false;
		}

		const FNavDataConfig Agent = *RecastAgent;
		TileSize = Agent.GetNavDataClass<ARecastNavMesh>().GetDefaultObject()->GetTileSizeUU();
		AgentRadius = Agent.AgentRadius;
		if (DefaultAgents.Num() > 1)
		{
			NavSys->OverrideSupportedAgents({ Agent });
		}

		const double FloorHalfWidth = 0.5 * FloorSideInTiles * TileSize;
		FloorHalfExtent = FVector(FloorHalfWidth, FloorHalfWidth, FloorHalfHeight);
		if (!SpawnBoundsVolume(Test))
		{
			return false;
		}

		if (GridFloor == EGridFloor::WholeGrid)
		{
			Floor = SpawnBox(Test, FVector::ZeroVector, FloorHalfExtent);
			if (Floor == nullptr)
			{
				return false;
			}
		}

		// The geometry is in place before the system starts, so OnWorldInitDone gathers the bounds and fills the octree from it.
		World->SetNavigationSystem(NavSys);
		NavSys->InitializeForWorld(*World, FNavigationSystemRunMode::GameMode);

		constexpr uint8 AllBuildLocks = ENavigationBuildLock::NoUpdateInEditor
			| ENavigationBuildLock::NoUpdateInPIE
			| ENavigationBuildLock::InitialLock
			| ENavigationBuildLock::Custom
			| ENavigationBuildLock::AsyncLoadLock;
		NavSys->RemoveNavigationBuildLock(AllBuildLocks, UNavigationSystemV1::ELockRemovalRebuildAction::NoRebuild);

		// Spawns and registers the navmesh and creates its generator. With no invoker yet, no tile is built.
		NavSys->Build();

		const TActorIterator<ARecastNavMesh> NavMeshIt(World.Get());
		NavMesh = NavMeshIt ? *NavMeshIt : nullptr;

		if (NavMesh == nullptr)
		{
			Test.AddError(TEXT("No ARecastNavMesh was spawned in the game world"));
			return false;
		}

		if (!NavMesh->IsProgressiveBuildEnabled() || !NavSys->IsActiveTilesGenerationEnabled() || !NavSys->ShouldPreserveExistingTiles()
			|| NavMesh->GetTileGridExtent().Num() == 0)
		{
			Test.AddError(FString::Printf(TEXT("The adaptive preset did not take: progressive build %d, invoker mode %d, preserved tiles %d, %d tiles in the grid")
				, NavMesh->IsProgressiveBuildEnabled() ? 1 : 0, NavSys->IsActiveTilesGenerationEnabled() ? 1 : 0
				, NavSys->ShouldPreserveExistingTiles() ? 1 : 0, NavMesh->GetTileGridExtent().Num()));
			return false;
		}

		if (!FMath::IsNearlyEqual(NavMesh->GetTileSizeUU(), TileSize))
		{
			Test.AddError(FString::Printf(TEXT("The navmesh tile size %f differs from its class default %f"), NavMesh->GetTileSizeUU(), TileSize));
			return false;
		}

		NavMesh->MaxCoverageTilesPerTick = CoverageBudget;
		return true;
	}

	/** One navigation tick past the invoker update and significance refresh intervals, then lands every build the tick queued. */
	void Step()
	{
		World->TimeSeconds += NavSys->GetActiveTilesUpdateInterval() + TickDeltaSeconds;
		GFrameCounter++;
		NavSys->Tick(TickDeltaSeconds);
		NavMesh->EnsureBuildCompletion();
	}

	/** Steps until IsDone returns true, at most MaxSteps times. */
	bool StepUntil(FAutomationTestBase& Test, int32 MaxSteps, const TCHAR* What, TFunctionRef<bool()> IsDone)
	{
		for (int32 StepIndex = 0; StepIndex < MaxSteps; ++StepIndex)
		{
			Step();
			if (IsDone())
			{
				return true;
			}
		}

		const FAdaptiveNavMeshBuildStats Stats = GetStats();
		Test.AddError(FString::Printf(TEXT("Waited %d steps for %s: %d built, %d not built, %d active, %d held passive, %d deferred dirty, %d invoker(s)")
			, MaxSteps, What, Stats.BuiltCount, Stats.NotBuiltCount, Stats.ActiveCount, Stats.PassiveCount, Stats.DeferredDirtyCount
			, NavSys->GetInvokerLocations().Num()));
		return false;
	}

	/** Replaces the test's invoker. The world settings own it, so it goes away with the world. */
	void SetInvoker(const FVector& Location, float GenerationRadius, float RemovalRadius)
	{
		FNavAgentSelector Agents(0);
		Agents.Set(NavSys->GetSupportedAgentIndex(NavMesh));
		const FNavigationInvokerRaw Invoker(Location, GenerationRadius, RemovalRadius, Agents, ENavigationInvokerPriority::Default);
		NavSys->SetRawInvokers(World->GetWorldSettings(), TConstArrayView<FNavigationInvokerRaw>(&Invoker, 1));
	}

	FIntPoint GetTileAt(const FVector& Location) const
	{
		FIntPoint Coord = FIntPoint::ZeroValue;
		NavMesh->GetNavMeshTileXY(Location, Coord.X, Coord.Y);
		return Coord;
	}

	/** The center of the tile on the floor's top face. */
	FVector GetTileCenter(const FIntPoint& Coord) const
	{
		FVector2D WorldXY = FVector2D::ZeroVector;
		NavMesh->NavMeshTileSpaceToWorld(FVector2D(Coord.X + 0.5, Coord.Y + 0.5), WorldXY);
		return FVector(WorldXY.X, WorldXY.Y, FloorHalfHeight);
	}

	uint8 GetTileFlags(const FIntPoint& Coord) const
	{
		FNavMeshTileDebugOverview Overview;
		NavMesh->GatherTileDebugOverview(FNavMeshTileGridExtent{ Coord, 1, 1 }, Overview);
		return Overview.Flags.Num() == 1 ? Overview.Flags[0] : 0;
	}

	FAdaptiveNavMeshBuildStats GetStats() const
	{
		FAdaptiveNavMeshBuildStats Stats;
		NavMesh->GetAdaptiveBuildStats(Stats);
		return Stats;
	}

	/** Whether the navmesh has a polygon at floor height within a small square around Location. */
	bool IsFloorWalkableAt(const FVector& Location) const
	{
		const float ProbeHalfWidth = ProbeHalfWidthInTiles * TileSize;
		FNavLocation Projected;
		// The projection can reach above the probe when the navmesh adds vertical compensation, so a polygon on top of the blocker must not count.
		return NavMesh->ProjectPoint(FVector(Location.X, Location.Y, FloorHalfHeight), Projected
			, FVector(ProbeHalfWidth, ProbeHalfWidth, ProbeHalfHeight))
			&& Projected.Location.Z <= 2.f * FloorHalfHeight + ProbeHalfHeight;
	}

	/** Spawns a box that covers most of the tile under Location, standing on the floor. */
	AActor* SpawnBlocker(FAutomationTestBase& Test, const FVector& Location)
	{
		const float BlockerHalfWidth = BlockerHalfWidthInTiles * TileSize;
		return SpawnBox(Test, FVector(Location.X, Location.Y, BlockerHalfHeight), FVector(BlockerHalfWidth, BlockerHalfWidth, BlockerHalfHeight));
	}

	AActor* SpawnBox(FAutomationTestBase& Test, const FVector& Center, const FVector& HalfExtent)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		if (Actor == nullptr)
		{
			Test.AddError(TEXT("Failed to spawn a box actor"));
			return nullptr;
		}

		UBoxComponent* Box = NewObject<UBoxComponent>(Actor, NAME_None);
		Box->SetBoxExtent(HalfExtent);
		Box->SetWorldLocation(Center);
		Box->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		Box->SetMobility(EComponentMobility::Static);
		Actor->SetRootComponent(Box);
		Box->RegisterComponent();
		return Actor;
	}

private:
	bool SpawnBoundsVolume(FAutomationTestBase& Test)
	{
		UCubeBuilder* CubeBuilder = NewObject<UCubeBuilder>();
		CubeBuilder->X = static_cast<float>(2. * FloorHalfExtent.X);
		CubeBuilder->Y = static_cast<float>(2. * FloorHalfExtent.Y);
		CubeBuilder->Z = BoundsHeight;

		ANavMeshBoundsVolume* BoundsVolume = World->SpawnActor<ANavMeshBoundsVolume>();
		if (BoundsVolume == nullptr)
		{
			Test.AddError(TEXT("Failed to spawn ANavMeshBoundsVolume"));
			return false;
		}

		UActorFactory::CreateBrushForVolumeActor(BoundsVolume, CubeBuilder);
		return true;
	}
};

/** Builds FarTile under an invoker, then moves the invoker to InvokerLocation, out of removal range, so FarTile stays held but not active.
 *  Coverage injection must be off (MaxCoverageTilesPerTick 0) so the NotBuilt tiles stay unbuilt. */
bool HoldTileAwayFromInvoker(FAdaptiveGameWorld& Environment, FAutomationTestBase& Test, const FIntPoint& FarTile, const FVector& InvokerLocation)
{
	constexpr int32 MaxStepsToSettle = 4;
	const float TileSize = Environment.TileSize;
	Environment.SetInvoker(Environment.GetTileCenter(FarTile), TileSize, 2.f * TileSize);
	const bool bFarTileBuilt = Environment.StepUntil(Test, MaxStepsToSettle, TEXT("the invoker to build the far tile"), [&Environment, &FarTile]()
	{
		const uint8 Flags = Environment.GetTileFlags(FarTile);
		return HasFlag(Flags, ENavMeshTileDebugOverviewFlags::Built) && HasFlag(Flags, ENavMeshTileDebugOverviewFlags::HasLayers);
	});
	if (!bFarTileBuilt)
	{
		return false;
	}

	Environment.SetInvoker(InvokerLocation, TileSize, 2.f * TileSize);
	const bool bFarTilePassive = Environment.StepUntil(Test, MaxStepsToSettle, TEXT("the far tile to leave the active set"), [&Environment, &FarTile]()
	{
		return !HasFlag(Environment.GetTileFlags(FarTile), ENavMeshTileDebugOverviewFlags::Active);
	});

	return bFarTilePassive && Test.TestTrue(TEXT("The far tile stays held after the invoker leaves")
		, HasFlag(Environment.GetTileFlags(FarTile), ENavMeshTileDebugOverviewFlags::Held));
}

/** Spawns a blocker on Tile with coverage injection off and checks that the change was only recorded: the tile still serves its old floor. */
bool RecordGeometryChangeOnHeldTile(FAdaptiveGameWorld& Environment, FAutomationTestBase& Test, const FIntPoint& Tile)
{
	const FVector TileCenter = Environment.GetTileCenter(Tile);
	if (!Test.TestTrue(TEXT("The held tile serves a floor before the change"), Environment.IsFloorWalkableAt(TileCenter))
		|| Environment.SpawnBlocker(Test, TileCenter) == nullptr)
	{
		return false;
	}

	Environment.Step();
	const bool bRecorded = Test.TestTrue(TEXT("The geometry change is recorded on the held tile")
		, HasFlag(Environment.GetTileFlags(Tile), ENavMeshTileDebugOverviewFlags::DeferredDirty));
	const bool bStale = Test.TestTrue(TEXT("The held tile still serves its old floor under the blocker"), Environment.IsFloorWalkableAt(TileCenter));
	return bRecorded && bStale;
}

//----------------------------------------------------------------------//
// A held tile whose geometry changed is rebuilt by background coverage although no invoker comes back to it
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCoverage_DeferredDirtyTileRebuiltWithoutInvoker,
	"System.Navigation.TileSignificance.Coverage.DeferredDirtyTileRebuiltWithoutInvoker",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCoverage_DeferredDirtyTileRebuiltWithoutInvoker::RunTest(const FString& Parameters)
{
	constexpr int32 FloorSideInTiles = 8;
	FAdaptiveGameWorld Environment;
	if (!Environment.Setup(*this, FloorSideInTiles))
	{
		return false;
	}

	const int32 CoverageBudget = Environment.NavMesh->MaxCoverageTilesPerTick;
	if (!TestTrue(TEXT("The navmesh injects at least one coverage tile per tick"), CoverageBudget > 0))
	{
		return false;
	}

	// The invoker stays one tile in from the west edge; coverage builds every other tile from there outward and holds each landing. Each
	// step injects at least one tile, so the grid size bounds the wait.
	const float TileSize = Environment.TileSize;
	Environment.SetInvoker(FVector(-Environment.FloorHalfExtent.X + TileSize, 0., FloorHalfHeight), TileSize, 2.f * TileSize);
	Environment.Step();
	if (!TestEqual(TEXT("The navigation system keeps the invoker"), Environment.NavSys->GetInvokerLocations().Num(), 1))
	{
		return false;
	}

	const int32 MaxStepsToCover = Environment.GetStats().GridTileCount;
	if (!Environment.StepUntil(*this, MaxStepsToCover, TEXT("coverage to build every tile"), [&Environment]() { return Environment.GetStats().NotBuiltCount == 0; }))
	{
		return false;
	}

	const FIntPoint FarTile = Environment.GetTileAt(FVector(Environment.FloorHalfExtent.X - TileSize, 0., FloorHalfHeight));
	const uint8 FarTileFlags = Environment.GetTileFlags(FarTile);
	if (!TestTrue(TEXT("Coverage holds the far tile"), HasFlag(FarTileFlags, ENavMeshTileDebugOverviewFlags::Held))
		|| !TestFalse(TEXT("The far tile is outside the invoker's range"), HasFlag(FarTileFlags, ENavMeshTileDebugOverviewFlags::Active)))
	{
		return false;
	}

	Environment.NavMesh->MaxCoverageTilesPerTick = 0;
	if (!RecordGeometryChangeOnHeldTile(Environment, *this, FarTile))
	{
		return false;
	}

	// Nothing is NotBuilt, so the whole budget goes to the records; the blocker's dirty area can reach the far tile's held neighbors too.
	// The extra step absorbs a tick that misses the significance refresh.
	Environment.NavMesh->MaxCoverageTilesPerTick = CoverageBudget;
	const int32 MaxStepsToRebuild = FMath::DivideAndRoundUp(Environment.GetStats().DeferredDirtyCount, CoverageBudget) + 1;
	const FVector FarTileCenter = Environment.GetTileCenter(FarTile);
	Environment.StepUntil(*this, MaxStepsToRebuild, TEXT("coverage to rebuild the recorded tiles"), [&Environment, &FarTileCenter]()
	{
		return Environment.GetStats().DeferredDirtyCount == 0 && !Environment.IsFloorWalkableAt(FarTileCenter);
	});

	TestFalse(TEXT("The record is gone"), HasFlag(Environment.GetTileFlags(FarTile), ENavMeshTileDebugOverviewFlags::DeferredDirty));
	TestFalse(TEXT("The rebuilt tile has no floor under the blocker"), Environment.IsFloorWalkableAt(FarTileCenter));
	TestTrue(TEXT("The rebuilt tile stays held"), HasFlag(Environment.GetTileFlags(FarTile), ENavMeshTileDebugOverviewFlags::Held));

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// Deferred rebuilds and unbuilt tiles split the same budget. With an odd budget, the extra build alternates.
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNavMeshCoverage_DeferredDirtyAndUnbuiltTilesShareBudget,
	"System.Navigation.TileSignificance.Coverage.DeferredDirtyAndUnbuiltTilesShareBudget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FNavMeshCoverage_DeferredDirtyAndUnbuiltTilesShareBudget::GetTests(TArray<FString>& OutNames, TArray<FString>& OutCommands) const
{
	OutNames.Add(TEXT("OneBuildAlternates"));
	OutCommands.Add(TEXT("1"));
	OutNames.Add(TEXT("FourBuildsSplitEvenly"));
	OutCommands.Add(TEXT("4"));
}

bool FNavMeshCoverage_DeferredDirtyAndUnbuiltTilesShareBudget::RunTest(const FString& Parameters)
{
	constexpr int32 FloorSideInTiles = 16;
	FAdaptiveGameWorld Environment;
	if (!Environment.Setup(*this, FloorSideInTiles))
	{
		return false;
	}

	// A wide invoker builds a block of tiles, then shrinks so the outer ones stay held but not active. Coverage stays off meanwhile.
	constexpr float WideRadiusInTiles = 3.f;
	constexpr int32 MaxStepsToSettle = 4;
	Environment.NavMesh->MaxCoverageTilesPerTick = 0;
	const float TileSize = Environment.TileSize;
	const FVector InvokerLocation(-Environment.FloorHalfExtent.X + (WideRadiusInTiles + 1.f) * TileSize, 0., FloorHalfHeight);
	Environment.SetInvoker(InvokerLocation, WideRadiusInTiles * TileSize, (WideRadiusInTiles + 1.f) * TileSize);
	for (int32 StepIndex = 0; StepIndex < MaxStepsToSettle; ++StepIndex)
	{
		Environment.Step();
	}

	Environment.SetInvoker(InvokerLocation, 0.5f * TileSize, TileSize);
	if (!Environment.StepUntil(*this, MaxStepsToSettle, TEXT("the outer tiles to turn passive"), [&Environment]() { return Environment.GetStats().PassiveCount > 0; }))
	{
		return false;
	}

	// A thin plate over the whole block records every passive tile under it, and the active ones rebuild through the invoker path.
	constexpr float PlateHalfHeight = 10.f;
	const float PlateHalfWidth = (WideRadiusInTiles + 1.f) * TileSize;
	if (Environment.SpawnBox(*this, FVector(InvokerLocation.X, InvokerLocation.Y, FloorHalfHeight + PlateHalfHeight)
		, FVector(PlateHalfWidth, PlateHalfWidth, PlateHalfHeight)) == nullptr)
	{
		return false;
	}

	Environment.Step();

	const int32 CoverageBudget = FCString::Atoi(*Parameters);
	const int32 MinShare = CoverageBudget / 2;
	const int32 MaxShare = FMath::DivideAndRoundUp(CoverageBudget, 2);
	constexpr int32 NumSteps = 3;
	FAdaptiveNavMeshBuildStats Before = Environment.GetStats();
	if (!TestTrue(TEXT("Deferred records fill their share on every step"), Before.DeferredDirtyCount >= MaxShare * NumSteps)
		|| !TestTrue(TEXT("Unbuilt tiles fill their share on every step"), Before.NotBuiltCount >= MaxShare * NumSteps))
	{
		return false;
	}

	Environment.NavMesh->MaxCoverageTilesPerTick = CoverageBudget;
	int32 PreviousRebuilt = INDEX_NONE;
	for (int32 StepIndex = 0; StepIndex < NumSteps; ++StepIndex)
	{
		Environment.Step();
		const FAdaptiveNavMeshBuildStats After = Environment.GetStats();
		const int32 NumRebuilt = Before.DeferredDirtyCount - After.DeferredDirtyCount;
		const int32 NumBuilt = Before.NotBuiltCount - After.NotBuiltCount;
		TestEqual(TEXT("Each step ran one coverage tick"), After.CoverageTickCount - Before.CoverageTickCount, 1);
		TestEqual(TEXT("Deferred and unbuilt tiles use exactly one shared budget"), NumRebuilt + NumBuilt, CoverageBudget);
		TestTrue(TEXT("Deferred rebuilds receive their share"), NumRebuilt >= MinShare && NumRebuilt <= MaxShare);
		if (PreviousRebuilt != INDEX_NONE)
		{
			TestEqual(TEXT("Both sides get equal work over consecutive ticks"), NumRebuilt + PreviousRebuilt, CoverageBudget);
		}

		PreviousRebuilt = NumRebuilt;
		Before = After;
	}
	return !HasAnyErrors();
}

/** Builds every tile of the 8 x 8 floor from an invoker at the west edge, then records a geometry change on the held tile at the east edge
 *  with coverage injection off. Returns that tile, or nothing on failure. */
TOptional<FIntPoint> RecordChangeOnCoveredFarTile(FAdaptiveGameWorld& Environment, FAutomationTestBase& Test)
{
	constexpr int32 FloorSideInTiles = 8;
	if (!Environment.Setup(Test, FloorSideInTiles)
		|| !Test.TestTrue(TEXT("The navmesh injects at least one coverage tile per tick"), Environment.NavMesh->MaxCoverageTilesPerTick > 0))
	{
		return {};
	}

	const float TileSize = Environment.TileSize;
	Environment.SetInvoker(FVector(-Environment.FloorHalfExtent.X + TileSize, 0., FloorHalfHeight), TileSize, 2.f * TileSize);
	const int32 MaxStepsToCover = Environment.GetStats().GridTileCount + 1;
	if (!Environment.StepUntil(Test, MaxStepsToCover, TEXT("coverage to build every tile"), [&Environment]() { return Environment.GetStats().NotBuiltCount == 0; }))
	{
		return {};
	}

	const FIntPoint FarTile = Environment.GetTileAt(FVector(Environment.FloorHalfExtent.X - TileSize, 0., FloorHalfHeight));
	const uint8 FarTileFlags = Environment.GetTileFlags(FarTile);
	if (!Test.TestTrue(TEXT("Coverage holds the far tile"), HasFlag(FarTileFlags, ENavMeshTileDebugOverviewFlags::Held))
		|| !Test.TestFalse(TEXT("The far tile is outside the invoker's range"), HasFlag(FarTileFlags, ENavMeshTileDebugOverviewFlags::Active)))
	{
		return {};
	}

	Environment.NavMesh->MaxCoverageTilesPerTick = 0;
	if (!RecordGeometryChangeOnHeldTile(Environment, Test, FarTile))
	{
		return {};
	}

	return FarTile;
}

struct FGeneratorTestAccess
{
	static void SetRankings(FRecastNavMeshGenerator& Generator, const FIntPoint& Anchor)
	{
		FNavMeshTileSignificanceField::FRefreshParams Params;
		Params.TileExtent = Generator.DestNavMesh->GetTileGridExtent();
		const FNavMeshSignificanceAnchor Anchors[] = { { Anchor, 0 } };
		Generator.TileSignificanceField.Refresh(Params, Anchors);
		Generator.HeldTilesBySignificance.SortLeastSignificantFirst(Generator.TileSignificanceField, Generator.ExistingTileSet);
		TArray<uint8> TileStates;
		TileStates.Reserve(Params.TileExtent.Num());
		int32 NumNotBuilt = 0;
		for (int32 Index = 0; Index < Params.TileExtent.Num(); ++Index)
		{
			const ENavMeshTileBuildState State = Generator.DestNavMesh->GetTileBuildState(Params.TileExtent.ToCoord(Index));
			TileStates.Add(static_cast<uint8>(State));
			NumNotBuilt += State == ENavMeshTileBuildState::NotBuilt ? 1 : 0;
		}
		const FNavMeshNotBuiltTiles Candidates{ TileStates, Params.TileExtent, NumNotBuilt };
		Generator.NotBuiltTilesBySignificance.SortMostSignificantFirst(Generator.TileSignificanceField, Candidates);
		Generator.DeferredDirtyTilesBySignificance.SortMostSignificantFirst(Generator.TileSignificanceField, Generator.DeferredDirtyTileSet);
	}

	static bool IsIndexedAsRunning(FRecastNavMeshGenerator& Generator, const FIntPoint& Coord)
	{
		// Isolate the index from the task array so a scan cannot satisfy the assertion.
		Generator.RunningDirtyTileCoords.Add(Coord);
		const bool bFound = Generator.IsTileBuildInFlight(Coord);
		Generator.RunningDirtyTileCoords.Remove(Coord);
		return bFound;
	}

	static void SetIndexedAsRunning(FRecastNavMeshGenerator& Generator, const FIntPoint& Coord, bool bRunning)
	{
		if (bRunning)
		{
			Generator.RunningDirtyTileCoords.Add(Coord);
		}
		else
		{
			Generator.RunningDirtyTileCoords.Remove(Coord);
		}
	}

	static int32 GatherDeferred(FRecastNavMeshGenerator& Generator, TArray<FNavMeshDirtyTileElement>& Batch, int32 FreeRebuildSlots = 4)
	{
		int32 PeekBudget = 16;
		TSet<FIntPoint> StagedCoords;
		return Generator.GatherDeferredDirtyTileRebuilds(4, PeekBudget, FreeRebuildSlots, StagedCoords, Batch);
	}

	static void AddDeferredRetry(FRecastNavMeshGenerator& Generator, const FIntPoint& Coord)
	{
		Generator.AddDeferredDirtyTile(Coord);
	}

	static void MarkBuildFailed(FRecastNavMeshGenerator& Generator, const FIntPoint& Coord)
	{
		Generator.MarkTileUnprocessed(Coord);
	}

	static bool HasNavigationData(const FRecastNavMeshGenerator& Generator, const FIntPoint& Coord)
	{
		return Generator.HasNavigationRelevantDataInTile(Coord);
	}

	static void MarkGeometryDirty(FRecastNavMeshGenerator& Generator, const FBox& Bounds)
	{
		Generator.MarkDirtyTiles({FNavigationDirtyArea(Bounds, ENavigationDirtyFlag::Geometry)});
	}

	static ENavMeshCoverageTickResult RunCoverageScan(FRecastNavMeshGenerator& Generator, TArray<FNavTileRef>& OutUpdatedTileRefs)
	{
		return Generator.RunCoverageScan(OutUpdatedTileRefs);
	}

	static bool IsTileBuildInFlight(const FRecastNavMeshGenerator& Generator, const FIntPoint& Coord)
	{
		return Generator.IsTileBuildInFlight(Coord);
	}
};

//----------------------------------------------------------------------//
// A canceled rebuild keeps the record, and a later coverage tick rebuilds the tile
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCoverage_DeferredDirtyRecordSurvivesCanceledRebuild,
	"System.Navigation.TileSignificance.Coverage.DeferredDirtyRecordSurvivesCanceledRebuild",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCoverage_DeferredDirtyRecordSurvivesCanceledRebuild::RunTest(const FString& Parameters)
{
	FAdaptiveGameWorld Environment;
	const TOptional<FIntPoint> RecordedTile = RecordChangeOnCoveredFarTile(Environment, *this);
	if (!RecordedTile.IsSet())
	{
		return false;
	}

	const FIntPoint FarTile = RecordedTile.GetValue();
	const int32 CoverageBudget = DefaultCoverageBudget;
	FRecastNavMeshGenerator* Generator = static_cast<FRecastNavMeshGenerator*>(Environment.NavMesh->GetGenerator());
	if (!TestNotNull(TEXT("The navmesh has a Recast generator"), Generator))
	{
		return false;
	}

	// One more step at a budget of 0 sorts the records, so the direct scan below finds them. The budget then covers every record, so the
	// scan schedules the far tile whatever its rank.
	Environment.Step();
	Environment.NavMesh->MaxCoverageTilesPerTick = FMath::Max(CoverageBudget, Environment.GetStats().DeferredDirtyCount);
	TArray<FNavTileRef> UpdatedTileRefs;
	FGeneratorTestAccess::RunCoverageScan(*Generator, UpdatedTileRefs);
	if (!TestTrue(TEXT("The coverage scan schedules the far tile's rebuild"), FGeneratorTestAccess::IsTileBuildInFlight(*Generator, FarTile)))
	{
		return false;
	}

	Environment.NavMesh->CancelBuild();
	TestFalse(TEXT("The canceled rebuild is no longer in flight"), FGeneratorTestAccess::IsTileBuildInFlight(*Generator, FarTile));
	if (!TestTrue(TEXT("The record outlives the canceled rebuild"), HasFlag(Environment.GetTileFlags(FarTile), ENavMeshTileDebugOverviewFlags::DeferredDirty)))
	{
		return false;
	}

	const FVector FarTileCenter = Environment.GetTileCenter(FarTile);
	TestTrue(TEXT("The far tile still serves its old floor"), Environment.IsFloorWalkableAt(FarTileCenter));

	// The extra steps absorb a tick that misses the significance refresh, which lists the tile again.
	const int32 MaxStepsToRebuild = FMath::DivideAndRoundUp(Environment.GetStats().DeferredDirtyCount, Environment.NavMesh->MaxCoverageTilesPerTick) + 2;
	Environment.StepUntil(*this, MaxStepsToRebuild, TEXT("coverage to rebuild the far tile after the cancel"), [&Environment, &FarTile, &FarTileCenter]()
	{
		return !HasFlag(Environment.GetTileFlags(FarTile), ENavMeshTileDebugOverviewFlags::DeferredDirty) && !Environment.IsFloorWalkableAt(FarTileCenter);
	});

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// With no whole claim free in the pool, the NotBuilt walk injects nothing, but the records still get their rebuilds
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCoverage_DeferredDirtyTileRebuiltWithPoolNearFull,
	"System.Navigation.TileSignificance.Coverage.DeferredDirtyTileRebuiltWithPoolNearFull",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCoverage_DeferredDirtyTileRebuiltWithPoolNearFull::RunTest(const FString& Parameters)
{
	FAdaptiveGameWorld Environment;
	const TOptional<FIntPoint> RecordedTile = RecordChangeOnCoveredFarTile(Environment, *this);
	if (!RecordedTile.IsSet())
	{
		return false;
	}

	// A claim larger than the whole pool puts the drain at the headroom line with no claim free, so the NotBuilt walk gets no budget. The
	// pool itself is untouched, so the headroom pass releases nothing.
	const FIntPoint FarTile = RecordedTile.GetValue();
	const int32 PoolCapacity = Environment.NavMesh->GetNavMeshTilesCount();
	Environment.NavMesh->AverageLayersPerTile = static_cast<float>(PoolCapacity + 1);
	const FAdaptiveNavMeshBuildStats Before = Environment.GetStats();
	if (!TestTrue(TEXT("No whole claim fits in the free pool slots"), (PoolCapacity - Environment.NavMesh->GetNumActiveTiles()) / Before.SlotsPerBuild == 0))
	{
		return false;
	}

	const int32 CoverageBudget = DefaultCoverageBudget;
	Environment.NavMesh->MaxCoverageTilesPerTick = FMath::Max(CoverageBudget, Before.DeferredDirtyCount);
	const FVector FarTileCenter = Environment.GetTileCenter(FarTile);
	constexpr int32 MaxStepsToRebuild = 3;
	Environment.StepUntil(*this, MaxStepsToRebuild, TEXT("coverage to rebuild the recorded tiles with the pool near full"), [&Environment, &FarTileCenter]()
	{
		return Environment.GetStats().DeferredDirtyCount == 0 && !Environment.IsFloorWalkableAt(FarTileCenter);
	});

	TestEqual(TEXT("Every record is rebuilt"), Environment.GetStats().DeferredDirtyCount, 0);
	TestFalse(TEXT("The rebuilt far tile has no floor under the blocker"), Environment.IsFloorWalkableAt(FarTileCenter));

	return !HasAnyErrors();
}

/** Builds every tile of the 8 x 8 floor from an invoker at the west edge, then removes the floor, so the rebuild of every held tile lands
 *  empty and releases it. Returns the tile at the east edge, or nothing on failure. The coverage budget ends at its default. */
TOptional<FIntPoint> EmptyCoveredFloor(FAdaptiveGameWorld& Environment, FAutomationTestBase& Test)
{
	constexpr int32 FloorSideInTiles = 8;
	if (!Environment.Setup(Test, FloorSideInTiles))
	{
		return {};
	}

	const int32 CoverageBudget = Environment.NavMesh->MaxCoverageTilesPerTick;
	if (!Test.TestTrue(TEXT("The navmesh injects at least one coverage tile per tick"), CoverageBudget > 0))
	{
		return {};
	}

	const float TileSize = Environment.TileSize;
	Environment.SetInvoker(FVector(-Environment.FloorHalfExtent.X + TileSize, 0., FloorHalfHeight), TileSize, 2.f * TileSize);
	const int32 MaxStepsToCover = Environment.GetStats().GridTileCount + 1;
	if (!Environment.StepUntil(Test, MaxStepsToCover, TEXT("coverage to build every tile"), [&Environment]() { return Environment.GetStats().NotBuiltCount == 0; }))
	{
		return {};
	}

	const FIntPoint FarTile = Environment.GetTileAt(FVector(Environment.FloorHalfExtent.X - TileSize, 0., FloorHalfHeight));
	const uint8 FarTileFlags = Environment.GetTileFlags(FarTile);
	if (!Test.TestTrue(TEXT("Coverage holds the far tile"), HasFlag(FarTileFlags, ENavMeshTileDebugOverviewFlags::Held))
		|| !Test.TestFalse(TEXT("The far tile is outside the invoker's range"), HasFlag(FarTileFlags, ENavMeshTileDebugOverviewFlags::Active))
		|| !Test.TestTrue(TEXT("The far tile serves the floor"), Environment.IsFloorWalkableAt(Environment.GetTileCenter(FarTile))))
	{
		return {};
	}

	// Removing the floor records every held tile; their rebuilds land empty, which releases them.
	Environment.NavMesh->MaxCoverageTilesPerTick = 0;
	Environment.World->DestroyActor(Environment.Floor);
	Environment.Floor = nullptr;
	Environment.Step();
	if (!Test.TestTrue(TEXT("The floor's removal is recorded on the far tile"), HasFlag(Environment.GetTileFlags(FarTile), ENavMeshTileDebugOverviewFlags::DeferredDirty)))
	{
		return {};
	}

	Environment.NavMesh->MaxCoverageTilesPerTick = CoverageBudget;
	const int32 MaxStepsToEmpty = FMath::DivideAndRoundUp(Environment.GetStats().DeferredDirtyCount, CoverageBudget) + 2;
	const bool bEmptied = Environment.StepUntil(Test, MaxStepsToEmpty, TEXT("coverage to rebuild the far tile empty"), [&Environment, &FarTile]()
	{
		const uint8 Flags = Environment.GetTileFlags(FarTile);
		return Environment.GetStats().DeferredDirtyCount == 0 && !HasFlag(Flags, ENavMeshTileDebugOverviewFlags::HasLayers)
			&& !HasFlag(Flags, ENavMeshTileDebugOverviewFlags::Held);
	});
	if (!bEmptied)
	{
		return {};
	}

	return FarTile;
}

//----------------------------------------------------------------------//
// A held tile rebuilt empty is no longer held, and geometry that returns later is still built by coverage
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCoverage_EmptyTileRebuiltWhenGeometryReturns,
	"System.Navigation.TileSignificance.Coverage.EmptyTileRebuiltWhenGeometryReturns",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCoverage_EmptyTileRebuiltWhenGeometryReturns::RunTest(const FString& Parameters)
{
	FAdaptiveGameWorld Environment;
	const TOptional<FIntPoint> EmptiedTile = EmptyCoveredFloor(Environment, *this);
	if (!EmptiedTile.IsSet())
	{
		return false;
	}

	// The far tile is no longer held, so the new floor's dirty area cannot record it. Only the NotBuilt walk can bring its floor back.
	const FIntPoint FarTile = EmptiedTile.GetValue();
	const FVector FarTileCenter = Environment.GetTileCenter(FarTile);
	Environment.Floor = Environment.SpawnBox(*this, FVector::ZeroVector, Environment.FloorHalfExtent);
	if (Environment.Floor == nullptr)
	{
		return false;
	}

	const int32 MaxStepsToCover = Environment.GetStats().GridTileCount + 1;
	Environment.StepUntil(*this, MaxStepsToCover, TEXT("coverage to build the returned floor on the far tile"), [&Environment, &FarTileCenter]()
	{
		return Environment.IsFloorWalkableAt(FarTileCenter);
	});

	TestTrue(TEXT("The far tile serves the returned floor"), Environment.IsFloorWalkableAt(FarTileCenter));
	TestTrue(TEXT("The rebuilt far tile is held again"), HasFlag(Environment.GetTileFlags(FarTile), ENavMeshTileDebugOverviewFlags::Held));

	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// Over large bounds with geometry on a few tiles, coverage builds only those tiles and marks the empty ones Built without a build
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCoverage_EmptyNotBuiltTilesSkipped,
	"System.Navigation.TileSignificance.Coverage.EmptyNotBuiltTilesSkipped",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCoverage_EmptyNotBuiltTilesSkipped::RunTest(const FString& Parameters)
{
	constexpr int32 GridSideInTiles = 24;
	FAdaptiveGameWorld Environment;
	if (!Environment.Setup(*this, GridSideInTiles, EGridFloor::None))
	{
		return false;
	}

	if (!TestTrue(TEXT("The navmesh injects at least one coverage tile per tick"), Environment.NavMesh->MaxCoverageTilesPerTick > 0))
	{
		return false;
	}

	// Plates in the eastern half, given as fractions of the bounds' half extent: the invoker stays on the west edge, so only coverage builds
	// them.
	const FVector2D PlateFractions[] = { FVector2D(0.5, 0.5), FVector2D(0.5, -0.5), FVector2D(0.8, 0.), FVector2D(0.25, 0.75) };
	const float TileSize = Environment.TileSize;
	const float PlateHalfWidth = Environment.GetPlateHalfWidth(*this);
	if (PlateHalfWidth <= 0.f)
	{
		return false;
	}
	TSet<FIntPoint> PlateTiles;
	for (const FVector2D& Fraction : PlateFractions)
	{
		const FIntPoint Tile = Environment.GetTileAt(FVector(Fraction.X * Environment.FloorHalfExtent.X, Fraction.Y * Environment.FloorHalfExtent.Y, 0.));
		const FVector TileCenter = Environment.GetTileCenter(Tile);
		if (Environment.SpawnBox(*this, FVector(TileCenter.X, TileCenter.Y, 0.), FVector(PlateHalfWidth, PlateHalfWidth, FloorHalfHeight)) == nullptr)
		{
			return false;
		}

		PlateTiles.Add(Tile);
	}

	if (!TestEqual(TEXT("Each plate is on its own tile"), PlateTiles.Num(), static_cast<int32>(UE_ARRAY_COUNT(PlateFractions))))
	{
		return false;
	}

	// Every step processes at least one tile, so the grid size bounds the wait with or without the empty tiles' builds.
	Environment.SetInvoker(FVector(-Environment.FloorHalfExtent.X + TileSize, 0., FloorHalfHeight), TileSize, 2.f * TileSize);
	const int32 GridTileCount = Environment.GetStats().GridTileCount;
	if (!Environment.StepUntil(*this, GridTileCount + 1, TEXT("coverage to process every tile"), [&Environment]() { return Environment.GetStats().NotBuiltCount == 0; }))
	{
		return false;
	}

	const FNavMeshTileGridExtent& Grid = Environment.NavMesh->GetTileGridExtent();
	for (int32 Index = 0; Index < Grid.Num(); ++Index)
	{
		const FIntPoint Coord = Grid.ToCoord(Index);
		const bool bHasLayers = HasFlag(Environment.GetTileFlags(Coord), ENavMeshTileDebugOverviewFlags::HasLayers);
		if (bHasLayers != PlateTiles.Contains(Coord))
		{
			AddError(FString::Printf(TEXT("Tile (%d, %d) %s layers"), Coord.X, Coord.Y, bHasLayers ? TEXT("has unexpected") : TEXT("lacks its plate's")));
		}
	}

	for (const FIntPoint& Tile : PlateTiles)
	{
		TestTrue(FString::Printf(TEXT("The plate on tile (%d, %d) is walkable"), Tile.X, Tile.Y), Environment.IsFloorWalkableAt(Environment.GetTileCenter(Tile)));
	}

	const FAdaptiveNavMeshBuildStats Stats = Environment.GetStats();
	TestEqual(TEXT("Coverage queues a build only for the tiles with geometry"), Stats.NotBuiltBuildCount, PlateTiles.Num());
	TestTrue(TEXT("Coverage marks empty tiles Built without a build"), Stats.NotBuiltEmptyCount > 0);
	TestTrue(TEXT("Coverage finishes no more tiles than the grid holds"), Stats.NotBuiltBuildCount + Stats.NotBuiltEmptyCount <= GridTileCount);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCoverage_UsesRunningIndex,
	"System.Navigation.TileSignificance.Coverage.UsesRunningIndex",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCoverage_UsesRunningIndex::RunTest(const FString& Parameters)
{
	FAdaptiveGameWorld Environment;
	if (!Environment.Setup(*this, 8, EGridFloor::None))
	{
		return false;
	}

	auto& Generator = static_cast<FRecastNavMeshGenerator&>(*Environment.NavMesh->GetGenerator());
	const FIntPoint Coord = Environment.GetTileAt(FVector::ZeroVector);
	TestFalse(TEXT("An idle tile is not in flight"), FGeneratorTestAccess::IsTileBuildInFlight(Generator, Coord));
	TestTrue(TEXT("The in-flight query uses the running-coordinate index"), FGeneratorTestAccess::IsIndexedAsRunning(Generator, Coord));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCoverage_DeferredRetrySurvivesLastLayerLoss,
	"System.Navigation.TileSignificance.Coverage.DeferredRetrySurvivesLastLayerLoss",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCoverage_DeferredRetrySurvivesLastLayerLoss::RunTest(const FString& Parameters)
{
	FAdaptiveGameWorld Environment;
	if (!Environment.Setup(*this, 8, EGridFloor::None))
	{
		return false;
	}

	auto& Generator = static_cast<FRecastNavMeshGenerator&>(*Environment.NavMesh->GetGenerator());
	const FIntPoint Coord = Environment.GetTileAt(FVector::ZeroVector);
	Generator.RegisterExistingTile(Coord);
	FGeneratorTestAccess::AddDeferredRetry(Generator, Coord);
	FGeneratorTestAccess::MarkBuildFailed(Generator, Coord);

	TestEqual(TEXT("A coord without layers is no longer held"), Environment.GetStats().PassiveCount, 0);
	TestEqual(TEXT("A coord without layers keeps its deferred retry"), Environment.GetStats().DeferredDirtyCount, 1);
	FGeneratorTestAccess::SetRankings(Generator, Coord);
	TArray<FNavMeshDirtyTileElement> Batch;
	TestEqual(TEXT("The retry waits when its old layers are gone and the pool is full"), FGeneratorTestAccess::GatherDeferred(Generator, Batch, 0), 0);
	TestEqual(TEXT("The full pool does not erase the deferred retry"), Environment.GetStats().DeferredDirtyCount, 1);
	FGeneratorTestAccess::SetRankings(Generator, Coord);
	TestEqual(TEXT("The deferred walk stages the retry"), FGeneratorTestAccess::GatherDeferred(Generator, Batch), 1);
	if (Batch.Num() == 1)
	{
		TestEqual(TEXT("The retry targets the failed coord"), Batch[0].Coordinates, Coord);
	}

	Environment.NavMesh->RemoveTiles({ Coord });
	TestEqual(TEXT("Explicit removal retires the deferred retry"), Environment.GetStats().DeferredDirtyCount, 0);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCoverage_DataChunkDetachDropsDeferredRetry,
	"System.Navigation.TileSignificance.Coverage.DataChunkDetachDropsDeferredRetry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCoverage_DataChunkDetachDropsDeferredRetry::RunTest(const FString& Parameters)
{
	FAdaptiveGameWorld Environment;
	if (!Environment.Setup(*this, 8, EGridFloor::None))
	{
		return false;
	}

	auto& Generator = static_cast<FRecastNavMeshGenerator&>(*Environment.NavMesh->GetGenerator());
	const FIntPoint Coord = Environment.GetTileAt(FVector::ZeroVector);
	Generator.RegisterExistingTile(Coord);
	FGeneratorTestAccess::AddDeferredRetry(Generator, Coord);

	// A data chunk detach makes this call for each coord it touched once its layers are gone.
	Environment.NavMesh->UnregisterExistingTile(Coord);
	const FAdaptiveNavMeshBuildStats Stats = Environment.GetStats();
	TestEqual(TEXT("A detached coord without layers is no longer held"), Stats.PassiveCount, 0);
	TestEqual(TEXT("A detached coord without layers drops its deferred retry"), Stats.DeferredDirtyCount, 0);

	// A build that started before the change may land without layers and mark the coord Built, so its record must outlive the detach.
	const FIntPoint BuildingCoord = Coord + FIntPoint(1, 0);
	Generator.RegisterExistingTile(BuildingCoord);
	FGeneratorTestAccess::AddDeferredRetry(Generator, BuildingCoord);
	FGeneratorTestAccess::SetIndexedAsRunning(Generator, BuildingCoord, true);
	Environment.NavMesh->UnregisterExistingTile(BuildingCoord);
	FGeneratorTestAccess::SetIndexedAsRunning(Generator, BuildingCoord, false);
	TestEqual(TEXT("A detached coord with a build in flight keeps its deferred retry"), Environment.GetStats().DeferredDirtyCount, 1);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCoverage_DeferredWalkStagesEachCoordOnce,
	"System.Navigation.TileSignificance.Coverage.DeferredWalkStagesEachCoordOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCoverage_DeferredWalkStagesEachCoordOnce::RunTest(const FString& Parameters)
{
	FAdaptiveGameWorld Environment;
	if (!Environment.Setup(*this, 8, EGridFloor::None))
	{
		return false;
	}

	auto& Generator = static_cast<FRecastNavMeshGenerator&>(*Environment.NavMesh->GetGenerator());
	const FIntPoint First = Environment.GetTileAt(FVector::ZeroVector);
	const FIntPoint Second = First + FIntPoint(1, 0);
	FGeneratorTestAccess::AddDeferredRetry(Generator, First);
	FGeneratorTestAccess::SetRankings(Generator, First);
	// Adding a new record after the sort makes Peek re-sort when it exhausts its prior list.
	FGeneratorTestAccess::AddDeferredRetry(Generator, Second);

	TArray<FNavMeshDirtyTileElement> Batch;
	TestEqual(TEXT("The deferred walk spends the budget on two rebuilds"), FGeneratorTestAccess::GatherDeferred(Generator, Batch), 2);
	if (TestEqual(TEXT("The batch holds the two rebuilds"), Batch.Num(), 2))
	{
		TestEqual(TEXT("The existing entry leads the batch"), Batch[0].Coordinates, First);
		TestEqual(TEXT("The newly ranked entry is staged once"), Batch[1].Coordinates, Second);
	}
	return !HasAnyErrors();
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNavMeshCoverage_WaitsAtBuildLimit,
	"System.Navigation.TileSignificance.Coverage.WaitsAtBuildLimit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FNavMeshCoverage_WaitsAtBuildLimit::GetTests(TArray<FString>& OutNames, TArray<FString>& OutCommands) const
{
	OutNames.Add(TEXT("PoolFull"));
	OutCommands.Add(TEXT("PoolFull"));
	OutNames.Add(TEXT("LegacyPoolFull"));
	OutCommands.Add(TEXT("LegacyPoolFull"));
	OutNames.Add(TEXT("DeferredUsesBuildBudget"));
	OutCommands.Add(TEXT("DeferredUsesBuildBudget"));
}

bool FNavMeshCoverage_WaitsAtBuildLimit::RunTest(const FString& Parameters)
{
	const bool bDeferredUsesBudget = Parameters == TEXT("DeferredUsesBuildBudget");
	const bool bUseAdaptiveTileCoverage = Parameters != TEXT("LegacyPoolFull");
	FAdaptiveGameWorld Environment;
	if (!Environment.Setup(*this, 8, EGridFloor::None, 0, bUseAdaptiveTileCoverage))
	{
		return false;
	}

	auto& Generator = static_cast<FRecastNavMeshGenerator&>(*Environment.NavMesh->GetGenerator());
	const FIntPoint Plate = Environment.GetTileAt(FVector::ZeroVector);
	const FIntPoint Empty = Plate + FIntPoint(1, 0);
	const FVector Center = Environment.GetTileCenter(Plate);
	const float HalfWidth = Environment.GetPlateHalfWidth(*this);
	if (HalfWidth <= 0.f)
	{
		return false;
	}
	if (Environment.SpawnBox(*this, FVector(Center.X, Center.Y, 0.), FVector(HalfWidth, HalfWidth, FloorHalfHeight)) == nullptr)
	{
		return false;
	}

	// Give the world a tick to gather the plate while the coverage budget is disabled.
	const float AverageLayersPerTile = Environment.NavMesh->AverageLayersPerTile;
	const int32 PoolCapacity = Environment.NavMesh->GetNavMeshTilesCount();
	Environment.Step();
	if (!TestTrue(TEXT("The leading coord contains navigation data"), FGeneratorTestAccess::HasNavigationData(Generator, Plate))
		|| !TestFalse(TEXT("The next coord is empty"), FGeneratorTestAccess::HasNavigationData(Generator, Empty)))
	{
		return false;
	}

	TArray<FNavTileRef> UpdatedTileRefs;
	const FIntPoint Deferred = Plate - FIntPoint(2, 0);
	if (bDeferredUsesBudget)
	{
		const FAdaptiveNavMeshBuildStats Before = Environment.GetStats();
		if (!TestTrue(TEXT("The fixture has a free build slot"), PoolCapacity - Before.PoolHeadroomInSlots > Before.SlotsPerBuild)
			|| !TestEqual(TEXT("The fixture has no pending builds"), Before.PendingCount + Before.BuildingCount, 0))
		{
			return false;
		}

		// An odd coverage tick gives the one build to the held retry. Its claim already exists.
		if ((Before.CoverageTickCount & 1) != 0)
		{
			FGeneratorTestAccess::RunCoverageScan(Generator, UpdatedTileRefs);
		}
		Generator.RegisterExistingTile(Deferred);
		FGeneratorTestAccess::AddDeferredRetry(Generator, Deferred);
		Environment.NavMesh->MaxCoverageTilesPerTick = 1;
	}
	else
	{
		Environment.NavMesh->MaxCoverageTilesPerTick = DefaultCoverageBudget;
		Environment.NavMesh->AverageLayersPerTile = static_cast<float>(PoolCapacity + 1);
		if (!TestTrue(TEXT("The fixture has no whole build slot"), PoolCapacity / Environment.GetStats().SlotsPerBuild == 0))
		{
			return false;
		}
	}

	// Restrict the ranking to two candidates and put the data-bearing one first.
	const FNavMeshTileGridExtent& Extent = Environment.NavMesh->GetTileGridExtent();
	for (int32 Index = 0; Index < Extent.Num(); ++Index)
	{
		const FIntPoint Coord = Extent.ToCoord(Index);
		Environment.NavMesh->SetTileBuildState(Coord,
			Coord == Plate || Coord == Empty ? ENavMeshTileBuildState::NotBuilt : ENavMeshTileBuildState::Built);
	}
	FGeneratorTestAccess::SetRankings(Generator, Plate);

	FGeneratorTestAccess::RunCoverageScan(Generator, UpdatedTileRefs);
	if (bDeferredUsesBudget)
	{
		TestTrue(TEXT("The deferred rebuild takes the only build for this tick"), FGeneratorTestAccess::IsTileBuildInFlight(Generator, Deferred));
	}
	TestFalse(TEXT("The plate waits for capacity"), FGeneratorTestAccess::IsTileBuildInFlight(Generator, Plate));
	TestEqual(TEXT("The walk does not pass the blocked plate to finish a lower-ranked empty tile"),
		Environment.NavMesh->GetTileBuildState(Empty), ENavMeshTileBuildState::NotBuilt);
	TestEqual(TEXT("No empty tile is finished while no build is available"), Environment.GetStats().NotBuiltEmptyCount, 0);
	Environment.NavMesh->MaxCoverageTilesPerTick = DefaultCoverageBudget;
	Environment.NavMesh->AverageLayersPerTile = AverageLayersPerTile;
	FGeneratorTestAccess::RunCoverageScan(Generator, UpdatedTileRefs);
	TestTrue(TEXT("The walk returns to the plate when capacity returns"), FGeneratorTestAccess::IsTileBuildInFlight(Generator, Plate));
	return !HasAnyErrors();
}

class FFailedCoverageTile : public FRecastTileGenerator
{
public:
	FFailedCoverageTile(FRecastNavMeshGenerator& Generator, FIntPoint Coord, bool bFullBuild = false)
		: FRecastTileGenerator(Generator, Coord, 0.)
	{
		bRegenerateCompressedLayers = bFullBuild;
		bRejectedAtSizeLimit = true;
	}
};

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNavMeshCoverage_FailedFullRebuild,
	"System.Navigation.TileSignificance.Coverage.FailedFullRebuild",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FNavMeshCoverage_FailedFullRebuild::GetTests(TArray<FString>& OutNames, TArray<FString>& OutCommands) const
{
	OutNames.Add(TEXT("LegacyFailureStaysBuilt"));
	OutCommands.Add(TEXT("LegacyFailureStaysBuilt"));
	OutNames.Add(TEXT("AdaptiveFailureStopsAtCap"));
	OutCommands.Add(TEXT("AdaptiveFailureStopsAtCap"));
}

bool FNavMeshCoverage_FailedFullRebuild::RunTest(const FString& Parameters)
{
	FAdaptiveGameWorld Environment;
	constexpr int32 GridSideInTiles = 8;
	constexpr int32 DisabledCoverageBudget = 0;
	const bool bAdaptiveCoverage = Parameters == TEXT("AdaptiveFailureStopsAtCap");
	if (!Environment.Setup(*this, GridSideInTiles, EGridFloor::WholeGrid, DisabledCoverageBudget, bAdaptiveCoverage))
	{
		return false;
	}

	TestEqual(TEXT("The fixture uses the requested coverage mode"), Environment.NavMesh->IsAdaptiveCoverageEnabled(), bAdaptiveCoverage);
	FRecastNavMeshGenerator& Generator = static_cast<FRecastNavMeshGenerator&>(*Environment.NavMesh->GetGenerator());
	const FIntPoint Coord = Environment.GetTileAt(FVector::ZeroVector);
	const FVector InvokerLocation(-Environment.FloorHalfExtent.X + Environment.TileSize, 0., FloorHalfHeight);
	if (!HoldTileAwayFromInvoker(Environment, *this, Coord, InvokerLocation))
	{
		return false;
	}
	TArray<FNavTileRef> OriginalTiles;
	Environment.NavMesh->GetNavMeshTilesAt(Coord.X, Coord.Y, OriginalTiles);
	if (!TestFalse(TEXT("The target has live layers before the failure"), OriginalTiles.IsEmpty()))
	{
		return false;
	}

	const FNavMeshTileGridExtent& Extent = Environment.NavMesh->GetTileGridExtent();
	for (int32 Index = 0; Index < Extent.Num(); ++Index)
	{
		Environment.NavMesh->SetTileBuildState(Extent.ToCoord(Index), ENavMeshTileBuildState::Built);
	}
	Environment.NavMesh->SetTileBuildState(Coord, ENavMeshTileBuildState::NotBuilt);
	FFailedCoverageTile FailedTile(Generator, Coord, /*bFullBuild=*/true);
	constexpr int32 FailureCap = 3;
	constexpr int32 LegacyAttempts = 1;
	if (bAdaptiveCoverage)
	{
		constexpr int32 ExpectedCapWarnings = 1;
		AddExpectedError(TEXT("failed to generate 3 times in a row"), EAutomationExpectedErrorFlags::Contains, ExpectedCapWarnings);
	}
	const int32 NumAttempts = bAdaptiveCoverage ? FailureCap : LegacyAttempts;
	for (int32 Attempt = 0; Attempt < NumAttempts; ++Attempt)
	{
		TestTrue(TEXT("The failed full build changes no tile references"), Generator.AddGeneratedTilesAndGetUpdatedTiles(FailedTile).IsEmpty());
	}
	TArray<FNavTileRef> RemainingTiles;
	Environment.NavMesh->GetNavMeshTilesAt(Coord.X, Coord.Y, RemainingTiles);
	TestTrue(TEXT("The failed full build keeps its old layers"), RemainingTiles == OriginalTiles);
	const ENavMeshTileBuildState ExpectedState = bAdaptiveCoverage ? ENavMeshTileBuildState::NotBuilt : ENavMeshTileBuildState::Built;
	TestEqual(TEXT("The failed tile finishes in the expected state"), Environment.NavMesh->GetTileBuildState(Coord), ExpectedState);

	Environment.NavMesh->MaxCoverageTilesPerTick = DefaultCoverageBudget;
	TArray<FNavTileRef> UpdatedTileRefs;
	TestEqual(TEXT("The background scan has nothing to inject after the failure"),
		FGeneratorTestAccess::RunCoverageScan(Generator, UpdatedTileRefs), ENavMeshCoverageTickResult::NothingToInject);
	TestFalse(TEXT("Background coverage does not re-queue the retained tile"), FGeneratorTestAccess::IsTileBuildInFlight(Generator, Coord));
	TestEqual(TEXT("Coverage preserves the failed tile's state"), Environment.NavMesh->GetTileBuildState(Coord), ExpectedState);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCoverage_SuppressedGenerationRetryReturnsOnChange,
	"System.Navigation.TileSignificance.Coverage.SuppressedGenerationRetryReturnsOnChange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCoverage_SuppressedGenerationRetryReturnsOnChange::RunTest(const FString& Parameters)
{
	FAdaptiveGameWorld Environment;
	if (!Environment.Setup(*this, 8))
	{
		return false;
	}

	auto& Generator = static_cast<FRecastNavMeshGenerator&>(*Environment.NavMesh->GetGenerator());
	const FIntPoint Coord = Environment.GetTileAt(FVector::ZeroVector);
	const FNavMeshTileGridExtent& Extent = Environment.NavMesh->GetTileGridExtent();
	for (int32 Index = 0; Index < Extent.Num(); ++Index)
	{
		Environment.NavMesh->SetTileBuildState(Extent.ToCoord(Index), ENavMeshTileBuildState::Built);
	}
	FGeneratorTestAccess::AddDeferredRetry(Generator, Coord);
	FFailedCoverageTile FailedTile(Generator, Coord);
	AddExpectedError(TEXT("failed to generate 3 times in a row"), EAutomationExpectedErrorFlags::Contains, 1);
	for (int32 Attempt = 0; Attempt < 3; ++Attempt)
	{
		Generator.RegisterExistingTile(Coord);
		Generator.AddGeneratedTilesAndGetUpdatedTiles(FailedTile);
	}
	TestTrue(TEXT("A third failed build remains incomplete"),
		Environment.NavMesh->GetTileBuildState(Coord) == ENavMeshTileBuildState::NotBuilt);
	// A record left in the ranked set would spend the deferred walk's peeks at every sort without a rebuild.
	TestEqual(TEXT("The failure cap drops the deferred record"), Environment.GetStats().DeferredDirtyCount, 0);

	FGeneratorTestAccess::SetRankings(Generator, Coord);
	TArray<FNavMeshDirtyTileElement> Batch;
	TestEqual(TEXT("Background coverage leaves unchanged failed input suppressed"), FGeneratorTestAccess::GatherDeferred(Generator, Batch), 0);

	const FVector Center = Environment.GetTileCenter(Coord);
	Generator.RegisterExistingTile(Coord);
	FGeneratorTestAccess::MarkGeometryDirty(Generator, FBox(Center - FVector(1.), Center + FVector(1.)));
	FGeneratorTestAccess::SetRankings(Generator, Coord);
	TestEqual(TEXT("A new geometry mark records the suppressed tile again"), FGeneratorTestAccess::GatherDeferred(Generator, Batch), 1);
	return !HasAnyErrors();
}

//----------------------------------------------------------------------//
// Tiles at the failure cap spend no peeks, so the NotBuilt walk reaches the candidate ranked after them
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCoverage_SuppressedTilesSpendNoPeeks,
	"System.Navigation.TileSignificance.Coverage.SuppressedTilesSpendNoPeeks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCoverage_SuppressedTilesSpendNoPeeks::RunTest(const FString& Parameters)
{
	FAdaptiveGameWorld Environment;
	constexpr int32 GridSideInTiles = 8;
	constexpr int32 DisabledCoverageBudget = 0;
	if (!Environment.Setup(*this, GridSideInTiles, EGridFloor::WholeGrid, DisabledCoverageBudget))
	{
		return false;
	}

	auto& Generator = static_cast<FRecastNavMeshGenerator&>(*Environment.NavMesh->GetGenerator());
	const FIntPoint Anchor = Environment.GetTileAt(FVector::ZeroVector);
	// Three tiles from the anchor, so the ring of capped tiles around the anchor ranks ahead of it.
	const FIntPoint Candidate = Anchor - FIntPoint(3, 0);
	Environment.Step();
	if (!TestTrue(TEXT("The candidate contains navigation data"), FGeneratorTestAccess::HasNavigationData(Generator, Candidate)))
	{
		return false;
	}

	const FNavMeshTileGridExtent& Extent = Environment.NavMesh->GetTileGridExtent();
	for (int32 Index = 0; Index < Extent.Num(); ++Index)
	{
		Environment.NavMesh->SetTileBuildState(Extent.ToCoord(Index), ENavMeshTileBuildState::Built);
	}

	// One build per tick gives the walk four peeks, and the nine capped tiles around the anchor rank ahead of the candidate.
	constexpr int32 FailureCap = 3;
	TArray<FIntPoint> CappedTiles;
	for (int32 OffsetY = -1; OffsetY <= 1; ++OffsetY)
	{
		for (int32 OffsetX = -1; OffsetX <= 1; ++OffsetX)
		{
			CappedTiles.Add(Anchor + FIntPoint(OffsetX, OffsetY));
		}
	}
	AddExpectedError(TEXT("failed to generate 3 times in a row"), EAutomationExpectedErrorFlags::Contains, CappedTiles.Num());
	for (const FIntPoint& Coord : CappedTiles)
	{
		FFailedCoverageTile FailedTile(Generator, Coord);
		for (int32 Attempt = 0; Attempt < FailureCap; ++Attempt)
		{
			Generator.RegisterExistingTile(Coord);
			Generator.AddGeneratedTilesAndGetUpdatedTiles(FailedTile);
		}
		TestEqual(TEXT("A capped tile stays NotBuilt"), Environment.NavMesh->GetTileBuildState(Coord), ENavMeshTileBuildState::NotBuilt);
	}
	Environment.NavMesh->SetTileBuildState(Candidate, ENavMeshTileBuildState::NotBuilt);

	const FAdaptiveNavMeshBuildStats Before = Environment.GetStats();
	const int32 PoolCapacity = Environment.NavMesh->GetNavMeshTilesCount();
	if (!TestTrue(TEXT("The fixture has a free build slot"), PoolCapacity - Before.PoolHeadroomInSlots > Before.SlotsPerBuild)
		|| !TestEqual(TEXT("The fixture has no pending builds"), Before.PendingCount + Before.BuildingCount, 0)
		|| !TestEqual(TEXT("The fixture has no deferred records"), Before.DeferredDirtyCount, 0))
	{
		return false;
	}

	Environment.NavMesh->MaxCoverageTilesPerTick = 1;
	FGeneratorTestAccess::SetRankings(Generator, Anchor);
	TArray<FNavTileRef> UpdatedTileRefs;
	FGeneratorTestAccess::RunCoverageScan(Generator, UpdatedTileRefs);
	TestTrue(TEXT("The walk passes the capped tiles and starts the candidate"), FGeneratorTestAccess::IsTileBuildInFlight(Generator, Candidate));
	for (const FIntPoint& Coord : CappedTiles)
	{
		TestFalse(TEXT("No capped tile is queued"), FGeneratorTestAccess::IsTileBuildInFlight(Generator, Coord));
	}
	return !HasAnyErrors();
}

/** A real build of one tile, landed by the test instead of the build queue. */
class FCoverageLandingTile : public FRecastTileGenerator
{
public:
	FCoverageLandingTile(FRecastNavMeshGenerator& Generator, const FIntPoint& Coord, const TArray<FBox>& DirtyAreas)
		: FRecastTileGenerator(Generator, Coord, 0.)
	{
		Setup(Generator, DirtyAreas);
	}

	/** Whether the build produced a navmesh layer, so a landing has data to add or refuse. */
	bool HasNavigationLayer()
	{
		return GetNavigationData().ContainsByPredicate([](const FNavMeshTileData& Layer) { return Layer.IsValid(); });
	}
};

//----------------------------------------------------------------------//
// Layers refused on a detached coord leave the tile to coverage, and keep their old outcome without adaptive coverage
//----------------------------------------------------------------------//
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNavMeshCoverage_RefusedLanding,
	"System.Navigation.TileSignificance.Coverage.RefusedLanding",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FNavMeshCoverage_RefusedLanding::GetTests(TArray<FString>& OutNames, TArray<FString>& OutCommands) const
{
	OutNames.Add(TEXT("AdaptiveDetachedTileStaysNotBuilt"));
	OutCommands.Add(TEXT("AdaptiveDetachedTileStaysNotBuilt"));
	OutNames.Add(TEXT("LegacyDetachedTileEndsBuilt"));
	OutCommands.Add(TEXT("LegacyDetachedTileEndsBuilt"));
}

bool FNavMeshCoverage_RefusedLanding::RunTest(const FString& Parameters)
{
	const bool bAdaptiveCoverage = Parameters == TEXT("AdaptiveDetachedTileStaysNotBuilt");
	FAdaptiveGameWorld Environment;
	constexpr int32 GridSideInTiles = 8;
	constexpr int32 DisabledCoverageBudget = 0;
	if (!Environment.Setup(*this, GridSideInTiles, EGridFloor::WholeGrid, DisabledCoverageBudget, bAdaptiveCoverage))
	{
		return false;
	}

	auto& Generator = static_cast<FRecastNavMeshGenerator&>(*Environment.NavMesh->GetGenerator());
	ARecastNavMesh& NavMesh = *Environment.NavMesh;
	// A World Partition dynamic navmesh lands layers only on active or held coords. The fixture has no invoker, so no coord is active.
	NavMesh.bIsWorldPartitioned = true;
	ON_SCOPE_EXIT
	{
		NavMesh.bIsWorldPartitioned = false;
	};
	if (!TestTrue(TEXT("The navmesh lands layers only on active or held coords"), NavMesh.IsWorldPartitionedDynamicNavmesh()))
	{
		return false;
	}

	const FIntPoint Coord = Environment.GetTileAt(FVector::ZeroVector);
	const FNavMeshTileGridExtent& Extent = NavMesh.GetTileGridExtent();
	for (int32 Index = 0; Index < Extent.Num(); ++Index)
	{
		NavMesh.SetTileBuildState(Extent.ToCoord(Index), ENavMeshTileBuildState::Built);
	}
	Generator.RegisterExistingTile(Coord);
	if (bAdaptiveCoverage)
	{
		// The deferred walk stages the held tile, as a coverage tick does before its rebuild starts.
		FGeneratorTestAccess::AddDeferredRetry(Generator, Coord);
		FGeneratorTestAccess::SetRankings(Generator, Coord);
		TArray<FNavMeshDirtyTileElement> Batch;
		if (!TestEqual(TEXT("The deferred walk stages the held tile"), FGeneratorTestAccess::GatherDeferred(Generator, Batch), 1))
		{
			return false;
		}
	}

	// A data chunk detaches the coord's last layer while its build runs, so the coord leaves the held set.
	FGeneratorTestAccess::SetIndexedAsRunning(Generator, Coord, true);
	NavMesh.UnregisterExistingTile(Coord);
	FGeneratorTestAccess::SetIndexedAsRunning(Generator, Coord, false);
	NavMesh.SetTileBuildState(Coord, ENavMeshTileBuildState::NotBuilt);

	const TArray<FBox> DirtyAreas{ FBox(-Environment.FloorHalfExtent, Environment.FloorHalfExtent).ExpandBy(100.) };
	FCoverageLandingTile Landing(Generator, Coord, DirtyAreas);
	if (!TestTrue(TEXT("The tile builds"), Landing.DoWork())
		|| !TestTrue(TEXT("The build has layers to land"), Landing.GetDirtyLayersMask().Find(true) != INDEX_NONE)
		|| !TestTrue(TEXT("The build produced navmesh data"), Landing.HasNavigationLayer()))
	{
		return false;
	}

	TestTrue(TEXT("The navmesh refuses the layers of the detached coord"), Generator.AddGeneratedTilesAndGetUpdatedTiles(Landing).IsEmpty());
	TArray<FNavTileRef> LiveTiles;
	NavMesh.GetNavMeshTilesAt(Coord.X, Coord.Y, LiveTiles);
	TestTrue(TEXT("The detached coord has no layers"), LiveTiles.IsEmpty());
	if (bAdaptiveCoverage)
	{
		TestEqual(TEXT("The refused landing leaves the tile to coverage"), NavMesh.GetTileBuildState(Coord), ENavMeshTileBuildState::NotBuilt);
		TestEqual(TEXT("The refused landing keeps the deferred record"), Environment.GetStats().DeferredDirtyCount, 1);
	}
	else
	{
		TestEqual(TEXT("Without adaptive coverage the refused landing ends Built"), NavMesh.GetTileBuildState(Coord), ENavMeshTileBuildState::Built);
	}
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCoverage_FixtureUsesExplicitBudget,
	"System.Navigation.TileSignificance.Coverage.FixtureUsesExplicitBudget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCoverage_FixtureUsesExplicitBudget::RunTest(const FString& Parameters)
{
	for (const int32 Budget : { 0, 7 })
	{
		FAdaptiveGameWorld Environment;
		if (!Environment.Setup(*this, 8, EGridFloor::None, Budget))
		{
			return false;
		}

		TestEqual(TEXT("The fixture uses the requested budget"), Environment.NavMesh->MaxCoverageTilesPerTick, Budget);
	}
	return !HasAnyErrors();
}

} // namespace UE::Navigation::CoverageDeferredDirtyTest

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
