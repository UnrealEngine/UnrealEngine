// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "CoreTypes.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "NavDrivablePathTestGrid.h"
#include "NavDrivablePathTypes.h"
#include "NavMeshTestWorld.h"

namespace UE::NavDrivablePath::Test
{
	/**
	 * Builds a real ARecastNavMesh in a headless editor world from a FTestMap at its grid's CellSize in world units: one floor over
	 * the grid and one box per rectangle of blocked cells, with the map's start cell at the world origin where the base fixture probes
	 * the navmesh. Setup builds the world and its navmesh; it replaces the editor's current map through CreateNewMap, which asks nothing,
	 * so it refuses to run while a saved map has unsaved edits.
	 */
	struct FTestRecastWorld : public UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment
	{
		explicit FTestRecastWorld(const FTestMap& InMap);

		/**
		 * Runs the base's Setup after a check of the editor: false, with an error on Test, while a Play In Editor session runs, which
		 * CreateNewMap would end, or when a saved map has unsaved edits, which it would discard, naming their packages. An unsaved untitled
		 * map is discarded, with an info line on Test naming its packages.
		 */
		bool Setup(FAutomationTestBase& Test);

		const FTestMap& GetMap() const
		{
			return Map;
		}

		/** Projects the grid state's location onto the navmesh (the floor top when that fails) and turns its heading into a direction. */
		FDirectedLocation ToWorldDirectedLocation(const FDirectedLocation2D& GridState) const;

	protected:
		virtual bool SpawnFloor(FAutomationTestBase& Test) override;
		virtual bool SpawnObstacles(FAutomationTestBase& Test) override;
		/** Sets the generation properties the grid maps were drawn for on the navmesh, whatever the project's RecastNavMesh config says. */
		virtual void SetNavMeshGenerationProperties() override;

	private:
		/** World location of a grid point at the top of the floor. */
		FVector CellToWorld(const FVector2D& CellPoint) const;

		/** Finds the navmesh point above or below a grid point; false when none lies within half a cell. */
		bool ProjectCellPoint(const FVector2D& CellPoint, FVector& OutLocation) const;

		FTestMap Map;
		/** World XY of the grid's cell (0, 0) corner. */
		FVector2D GridOrigin;
	};
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
