// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavDrivablePathTestRecastPath.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "AI/NavigationSystemBase.h"
#include "Engine/World.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "NavigationSystem.h"
#include "NavigationSystemTypes.h"
#include "NavMesh/RecastNavMesh.h"

namespace UE::NavDrivablePath::Test
{
	namespace
	{
		/** Reaches this many tolerances up and down with the probe; only the horizontal distance is the tolerance under test. */
		constexpr double VerticalReachInTolerances = 10.;
		constexpr double OnNavMeshVerticalExtent = VerticalReachInTolerances * OnNavMeshTolerance;

		/**
		 * A straight over a ramp spans one long segment, so a step is judged against the slope over its horizontal length plus one step
		 * height. A segment whose detail surface climbs several steps inside one polygon fails.
		 */
		bool AreAllStepsWalkable(const TArray<FNavPathPoint>& Points, const double MaxSlopeTangent, const double MaxStepHeight)
		{
			for (int32 Index = 1; Index < Points.Num(); ++Index)
			{
				const FVector& From = Points[Index - 1].Location;
				const FVector& To = Points[Index].Location;
				if (FMath::Abs(To.Z - From.Z) > FVector::Dist2D(From, To) * MaxSlopeTangent + MaxStepHeight)
				{
					return false;
				}
			}

			return true;
		}
	}

	FArcNavMeshPathSharedPtr FindUnplannedArcPath(const ARecastNavMesh* NavMesh
		, const FDirectedLocation& Start
		, const FDirectedLocation& Goal
		, const FNavDrivablePathPlanParams& Params
		, FPathFindingResult& OutResult)
	{
		OutResult = FPathFindingResult();
		if (NavMesh == nullptr)
		{
			return nullptr;
		}

		FPathFindingQuery Query(nullptr, *NavMesh, Start.Location, Goal.Location);
		// The tests expect a route to the goal, so a search that reaches only part of the way fails instead of planning a partial path.
		Query.bAllowPartialPaths = false;
		const FArcNavMeshPathSharedPtr Path = FArcNavMeshPath::CreateForQuery(Query, Params, Start.Direction, Goal.Direction);
		UNavigationSystemV1* const NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(NavMesh->GetWorld());
		if (NavSys != nullptr)
		{
			OutResult = NavSys->FindPathSync(Query);
		}

		return Path;
	}

	bool AreAllPointsOnNavMesh(const ARecastNavMesh* NavMesh, const TArray<FNavPathPoint>& Points, const FSharedConstNavQueryFilter Filter)
	{
		if (NavMesh == nullptr)
		{
			return false;
		}

		const FVector Extent(OnNavMeshTolerance, OnNavMeshTolerance, OnNavMeshVerticalExtent);
		for (const FNavPathPoint& Point : Points)
		{
			FNavLocation OnNavMesh;
			if (!NavMesh->ProjectPoint(Point.Location, OnNavMesh, Extent, Filter))
			{
				return false;
			}

			if (FVector::Dist2D(OnNavMesh.Location, Point.Location) > OnNavMeshTolerance)
			{
				return false;
			}
		}

		return true;
	}

	bool AreConsecutivePolysAdjacent(const ARecastNavMesh* NavMesh, const TConstArrayView<NavNodeRef> Corridor)
	{
		if (NavMesh == nullptr)
		{
			return false;
		}

		TArray<NavNodeRef> Neighbors;
		for (int32 Index = 1; Index < Corridor.Num(); ++Index)
		{
			Neighbors.Reset();
			if (!NavMesh->GetPolyNeighbors(Corridor[Index - 1], Neighbors) || !Neighbors.Contains(Corridor[Index]))
			{
				return false;
			}
		}

		return true;
	}

	bool AreArcPathInvariantsMet(FAutomationTestBase& Test, const FString& Label, const ARecastNavMesh* NavMesh, const FArcNavMeshPath& Path)
	{
		if (NavMesh == nullptr)
		{
			Test.AddError(FString::Printf(TEXT("%s: no navmesh to check the path against"), *Label));
			return false;
		}

		// A map can mix tiles of every resolution, each with its own step height; the largest allows every step the navmesh does.
		double MaxStepHeight = 0.;
		for (uint8 Resolution = 0; Resolution < static_cast<uint8>(ENavigationDataResolution::MAX); ++Resolution)
		{
			const float ResolutionStepHeight = NavMesh->GetAgentMaxStepHeight(static_cast<ENavigationDataResolution>(Resolution));
			MaxStepHeight = FMath::Max(MaxStepHeight, static_cast<double>(ResolutionStepHeight));
		}

		const double MaxSlopeTangent = FMath::Tan(FMath::DegreesToRadians(NavMesh->AgentMaxSlope));
		bool bAllHold = true;
		const TArray<FNavPathPoint>& Points = Path.GetPathPoints();
		if (!AreAllPointsOnNavMesh(NavMesh, Points, Path.GetFilter()))
		{
			Test.AddError(FString::Printf(TEXT("%s: a path point lies more than %.0f from the navmesh"), *Label, OnNavMeshTolerance));
			bAllHold = false;
		}

		if (!AreConsecutivePolysAdjacent(NavMesh, Path.PathCorridor))
		{
			Test.AddError(FString::Printf(TEXT("%s: consecutive corridor polygons do not share an edge"), *Label));
			bAllHold = false;
		}

		if (!AreAllStepsWalkable(Points, MaxSlopeTangent, MaxStepHeight))
		{
			Test.AddError(FString::Printf(TEXT("%s: a step between consecutive path points climbs more than the agent's %.0f degree slope ")
				TEXT("and %.0f step height allow"), *Label, NavMesh->AgentMaxSlope, MaxStepHeight));
			bAllHold = false;
		}

		if (Path.GetPrimitiveIndexPerPathPoint().Num() != Points.Num())
		{
			Test.AddError(FString::Printf(TEXT("%s: %d primitive indices for %d path points"), *Label, Path.GetPrimitiveIndexPerPathPoint().Num()
				, Points.Num()));
			bAllHold = false;
		}

		return bAllHold;
	}
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
