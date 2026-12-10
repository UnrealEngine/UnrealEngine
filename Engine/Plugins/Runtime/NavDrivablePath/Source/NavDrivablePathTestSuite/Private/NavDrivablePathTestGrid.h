// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Math/Vector2D.h"
#include "NavDrivablePathTypes.h"

namespace UE::NavDrivablePath::Test
{
	/** Holds a cell grid of obstacles that stands in for level geometry. One cell is one world unit by default. */
	struct FTestGrid
	{
		int32 NumColumns = 0;
		int32 NumRows = 0;
		double CellSize = 1.;
		TArray<uint8> Blocked;

		FTestGrid(int32 InNumColumns, int32 InNumRows, double InCellSize = 1.);

		int32 GetIndex(const int32 X, const int32 Y) const
		{
			return Y * NumColumns + X;
		}

		bool IsInBounds(const int32 X, const int32 Y) const
		{
			return X >= 0 && Y >= 0 && X < NumColumns && Y < NumRows;
		}

		/** Cells outside the grid count as blocked. */
		bool IsBlocked(int32 X, int32 Y) const;

		void FillAll(bool bBlocked);

		/** Cells from X0 up to but excluding X1 and from Y0 up to but excluding Y1, clamped to the grid. */
		void FillRect(int32 X0, int32 Y0, int32 X1, int32 Y1, bool bBlocked);

		/** Free cells within RadiusInCells of a blocked cell or the border become blocked, as Recast erodes by the agent radius. */
		FTestGrid MakeEroded(double RadiusInCells) const;
	};

	/** Cells from X0 up to but excluding X1 and from Y0 up to but excluding Y1. */
	struct FCellRect
	{
		int32 X0 = 0;
		int32 Y0 = 0;
		int32 X1 = 0;
		int32 Y1 = 0;
	};

	/** Greedy row-major cover of the free cells: grow right along the row, then down while the whole span stays free and unassigned. */
	void DecomposeRectangles(const FTestGrid& Grid, TArray<FCellRect>& OutRects);

	struct FTestMap
	{
		FTestGrid Grid;
		FDirectedLocation2D Start;
		FDirectedLocation2D Goal;
	};

	/** Preset maps, all of one size. */
	namespace Maps
	{
		/** The agent radius the preset maps are eroded by before planning, in cells. */
		constexpr double AgentRadiusInCells = 1.5;

		/** The turning radius the preset maps are drawn for, in cells; the hairpin trap is too narrow at it. */
		constexpr float TurnRadiusInCells = 6.f;

		FTestMap MakeOpenRoom();
		FTestMap MakeLCorridor();
		FTestMap MakeTownBlocks();
		FTestMap MakeZigzag();
		FTestMap MakeSliverStreet();
		/** Two rooms joined by a hairpin too narrow to turn at TurnRadiusInCells and by a long wide detour; the polygon search picks the hairpin. */
		FTestMap MakeHairpinTrap();
		FTestMap MakeDeadEndTurnaround();

		/** Names a preset map and the function that builds it. */
		struct FNamedMap
		{
			const TCHAR* Name;
			FTestMap (*Make)();
		};

		/** Lists every preset map with its name, in the order the benchmarks report them. */
		inline const FNamedMap NamedMaps[] =
		{
			{ TEXT("Open room"), &MakeOpenRoom }
			, { TEXT("L corridor"), &MakeLCorridor }
			, { TEXT("Town blocks"), &MakeTownBlocks }
			, { TEXT("Zigzag"), &MakeZigzag }
			, { TEXT("Sliver street"), &MakeSliverStreet }
			, { TEXT("Hairpin trap"), &MakeHairpinTrap }
			, { TEXT("Dead end turnaround"), &MakeDeadEndTurnaround }
		};
	}

	/** Plan params in cell units: a tight containment tolerance, no plan-time warning and no corner-arc attempt. */
	FNavDrivablePathPlanParams MakeCellUnitParams(float MinTurnRadius);

	/** Returns the cell-unit params with the corner arcs on; a corner's circle may shrink to MinRadiusFraction of the radius, 1 forbids it. */
	FNavDrivablePathPlanParams MakeCornerArcParams(float MinTurnRadius, float MinRadiusFraction = 1.f);

	FDirectedLocation ToDirectedLocation(const FDirectedLocation2D& In);
}
