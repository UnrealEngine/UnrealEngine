// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavDrivablePathTestRecastWorld.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "Components/BoxComponent.h"
#include "Containers/Array.h"
#include "Editor.h"
#include "Engine/CollisionProfile.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "NavDrivablePathTestLoadedRecastWorld.h"
#include "NavMesh/RecastNavMesh.h"
#include "UObject/Package.h"

namespace UE::NavDrivablePath::Test
{
	namespace
	{
		/** Obstacle boxes rise twice this above the floor top: over the agent height the base fixture configures, under its 200-unit bounds top. */
		constexpr double ObstacleHalfHeightUU = 75.;
		/** Vertical reach of the navmesh probe above and below a grid point. */
		constexpr double ProjectionHalfHeightUU = 500.;

		/** Spawns a static blocking box; null without a world or when it refuses the actor. */
		AActor* SpawnBlockingBox(UWorld* const World, const FVector& Center, const FVector& HalfExtent)
		{
			if (World == nullptr)
			{
				return nullptr;
			}

			AActor* const Actor = World->SpawnActor<AActor>();
			if (Actor == nullptr)
			{
				return nullptr;
			}

			UBoxComponent* const Box = NewObject<UBoxComponent>(Actor, NAME_None);
			Box->SetBoxExtent(HalfExtent);
			Box->SetWorldLocation(Center);
			Box->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
			Box->SetMobility(EComponentMobility::Static);
			Actor->SetRootComponent(Box);
			Box->RegisterComponent();
			return Actor;
		}
	}

	FTestRecastWorld::FTestRecastWorld(const FTestMap& InMap)
		: Map(InMap)
		, GridOrigin(-InMap.Start.Location * InMap.Grid.CellSize)
	{
		// The base's bounds volume is a cube at the origin: its half extent reaches the farthest grid edge plus one cell.
		const double CellSize = Map.Grid.CellSize;
		const double Width = Map.Grid.NumColumns * CellSize;
		const double Height = Map.Grid.NumRows * CellSize;
		FloorHalfExtent.X = FMath::Max(FMath::Abs(GridOrigin.X), FMath::Abs(GridOrigin.X + Width)) + CellSize;
		FloorHalfExtent.Y = FMath::Max(FMath::Abs(GridOrigin.Y), FMath::Abs(GridOrigin.Y + Height)) + CellSize;
	}

	FVector FTestRecastWorld::CellToWorld(const FVector2D& CellPoint) const
	{
		return FVector(GridOrigin + CellPoint * Map.Grid.CellSize, FloorHalfExtent.Z);
	}

	bool FTestRecastWorld::ProjectCellPoint(const FVector2D& CellPoint, FVector& OutLocation) const
	{
		check(NavMesh != nullptr);
		FNavLocation OnNavMesh;
		const FVector Extent(0.5 * Map.Grid.CellSize, 0.5 * Map.Grid.CellSize, ProjectionHalfHeightUU);
		if (!NavMesh->ProjectPoint(CellToWorld(CellPoint), OnNavMesh, Extent))
		{
			return false;
		}

		OutLocation = OnNavMesh.Location;
		return true;
	}

	FDirectedLocation FTestRecastWorld::ToWorldDirectedLocation(const FDirectedLocation2D& GridState) const
	{
		FDirectedLocation WorldState;
		if (!ProjectCellPoint(GridState.Location, WorldState.Location))
		{
			WorldState.Location = CellToWorld(GridState.Location);
		}

		WorldState.Direction = FVector(GridState.GetDirection(), 0.);
		return WorldState;
	}

	bool FTestRecastWorld::Setup(FAutomationTestBase& Test)
	{
		// CreateNewMap, in the base's Setup, ends a Play In Editor session without asking.
		if (GEditor != nullptr && GEditor->PlayWorld != nullptr)
		{
			Test.AddError(TEXT("The test world was not built: a Play In Editor session is running; stop it first"));
			return false;
		}

		TArray<UPackage*> DirtyWorldPackages;
		TArray<UPackage*> DirtyUntitledPackages;
		CollectPackagesLostOnNewMap(DirtyWorldPackages, DirtyUntitledPackages);
		if (DirtyWorldPackages.Num() > 0)
		{
			Test.AddError(FString::Printf(TEXT("The test world was not built: unsaved map changes in %s; save or discard them first")
				, *JoinPackageNames(DirtyWorldPackages)));
			return false;
		}

		if (DirtyUntitledPackages.Num() > 0)
		{
			Test.AddInfo(FString::Printf(TEXT("The test world replaces the unsaved untitled map: edits in %s are lost")
				, *JoinPackageNames(DirtyUntitledPackages)));
		}

		return FNavMeshTestEnvironment::Setup(Test);
	}

	void FTestRecastWorld::SetNavMeshGenerationProperties()
	{
		// AIProject's Default-resolution values, set on every resolution, which the maps' expected routes were checked against; a project with
		// another config builds the same navmesh. The base's config writes reach neither the class default object nor this instance.
		constexpr float TileSizeUU = 1000.f;
		constexpr float CellSizeUU = 19.f;
		constexpr float CellHeightUU = 10.f;
		constexpr float AgentMaxStepHeightUU = 35.f;
		constexpr float AgentRadiusUU = 35.f;
		constexpr float AgentHeightUU = 144.f;
		constexpr float AgentMaxSlopeInDegrees = 44.f;
		constexpr int32 ChunkSplitsPerAxis = 2;
		NavMesh->TileSizeUU = TileSizeUU;
		for (uint8 Index = 0; Index < static_cast<uint8>(ENavigationDataResolution::MAX); ++Index)
		{
			const ENavigationDataResolution Resolution = static_cast<ENavigationDataResolution>(Index);
			NavMesh->SetCellSize(Resolution, CellSizeUU);
			NavMesh->SetCellHeight(Resolution, CellHeightUU);
			NavMesh->SetAgentMaxStepHeight(Resolution, AgentMaxStepHeightUU);
		}

		NavMesh->AgentRadius = AgentRadiusUU;
		NavMesh->AgentHeight = AgentHeightUU;
		NavMesh->AgentMaxSlope = AgentMaxSlopeInDegrees;
		NavMesh->RegionPartitioning = ERecastPartitioning::ChunkyMonotone;
		NavMesh->LayerPartitioning = ERecastPartitioning::ChunkyMonotone;
		NavMesh->RegionChunkSplits = ChunkSplitsPerAxis;
		NavMesh->LayerChunkSplits = ChunkSplitsPerAxis;
		// A fixed tile pool smaller than the floor or a build around invokers alone would leave the fixture's navmesh without its tiles; the
		// generator took the invoker setting when it was constructed, so it is told as well, through the base that declares the call public.
		NavMesh->bFixedTilePoolSize = false;
		NavSys->SetGenerateNavigationOnlyAroundNavigationInvokers(false);
		static_cast<ANavigationData&>(*NavMesh).RestrictBuildingToActiveTiles(false);
	}

	bool FTestRecastWorld::SpawnFloor(FAutomationTestBase& Test)
	{
		const FVector2D HalfSize(0.5 * Map.Grid.NumColumns * Map.Grid.CellSize, 0.5 * Map.Grid.NumRows * Map.Grid.CellSize);
		if (SpawnBlockingBox(World, FVector(GridOrigin + HalfSize, 0.), FVector(HalfSize, FloorHalfExtent.Z)) == nullptr)
		{
			Test.AddError(TEXT("Failed to spawn the floor"));
			return false;
		}

		return true;
	}

	bool FTestRecastWorld::SpawnObstacles(FAutomationTestBase& Test)
	{
		// DecomposeRectangles covers the free cells, so the blocked cells are covered through an inverted copy.
		FTestGrid Inverted = Map.Grid;
		for (uint8& Cell : Inverted.Blocked)
		{
			Cell = Cell != 0 ? 0 : 1;
		}

		TArray<FCellRect> Rects;
		DecomposeRectangles(Inverted, Rects);
		for (const FCellRect& Rect : Rects)
		{
			const FVector2D Min = GridOrigin + FVector2D(Rect.X0, Rect.Y0) * Map.Grid.CellSize;
			const FVector2D Max = GridOrigin + FVector2D(Rect.X1, Rect.Y1) * Map.Grid.CellSize;
			const FVector Center(0.5 * (Min + Max), FloorHalfExtent.Z + ObstacleHalfHeightUU);
			const FVector HalfExtent(0.5 * (Max - Min), ObstacleHalfHeightUU);
			if (SpawnBlockingBox(World, Center, HalfExtent) == nullptr)
			{
				Test.AddError(TEXT("Failed to spawn an obstacle"));
				return false;
			}
		}

		return true;
	}
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
