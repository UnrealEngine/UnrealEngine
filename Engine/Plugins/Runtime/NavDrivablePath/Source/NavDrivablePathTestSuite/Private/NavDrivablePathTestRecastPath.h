// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "AI/Navigation/NavigationTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "NavDrivablePathArcNavMeshPath.h"
#include "NavDrivablePathTypes.h"
#include "Templates/SharedPointer.h"

class ARecastNavMesh;
struct FNavPathPoint;
struct FPathFindingResult;

namespace UE::NavDrivablePath::Test
{
	/** A point is on the navmesh when the navmesh has a point within this of it horizontally, in world units. */
	constexpr double OnNavMeshTolerance = 10.;

	/**
	 * Runs CreateForQuery, then the navigation system's synchronous search from Start to Goal on NavMesh, with the plan left pending for
	 * the test to run; OutResult is the search's outcome. Null, with an empty OutResult, when NavMesh is null.
	 */
	FArcNavMeshPathSharedPtr FindUnplannedArcPath(const ARecastNavMesh* NavMesh
		, const FDirectedLocation& Start
		, const FDirectedLocation& Goal
		, const FNavDrivablePathPlanParams& Params
		, FPathFindingResult& OutResult);

	/**
	 * Returns true when every point lies within OnNavMeshTolerance, horizontally, of a navmesh polygon Filter accepts, the navmesh's
	 * default filter when null; false for a null navmesh.
	 */
	bool AreAllPointsOnNavMesh(const ARecastNavMesh* NavMesh, const TArray<FNavPathPoint>& Points, FSharedConstNavQueryFilter Filter = nullptr);

	/** Returns true when every consecutive pair of corridor polygons shares an edge, so the engine finds a portal between them. */
	bool AreConsecutivePolysAdjacent(const ARecastNavMesh* NavMesh, TConstArrayView<NavNodeRef> Corridor);

	/**
	 * Adds one error to Test, prefixed by Label, for each invariant a planned arc path breaks: a point off the navmesh its filter accepts,
	 * corridor polygons that do not share an edge, a step that climbs more than the navmesh's AgentMaxSlope over its horizontal length plus
	 * the largest AgentMaxStepHeight of its resolutions, or a primitive index count unlike the point count. True when all hold; false for
	 * a null navmesh.
	 */
	bool AreArcPathInvariantsMet(FAutomationTestBase& Test, const FString& Label, const ARecastNavMesh* NavMesh, const FArcNavMeshPath& Path);
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
