// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavDrivablePathTestGrid.h"
#include "Math/IntPoint.h"
#include "Math/UnrealMathUtility.h"
#include "NavDrivablePathTestsCommon.h"

namespace UE::NavDrivablePath::Test
{
	namespace
	{
		constexpr int32 PresetMapColumns = 120;
		constexpr int32 PresetMapRows = 72;
		constexpr float CellUnitContainmentTolerance = 1e-6f;
		constexpr float CellUnitTessellationTolerance = 0.1f;

		FTestGrid MakeBlank()
		{
			return FTestGrid(PresetMapColumns, PresetMapRows);
		}
	}

	FTestGrid::FTestGrid(const int32 InNumColumns, const int32 InNumRows, const double InCellSize)
		: NumColumns(InNumColumns)
		, NumRows(InNumRows)
		, CellSize(InCellSize)
	{
		Blocked.SetNumZeroed(NumColumns * NumRows);
	}

	bool FTestGrid::IsBlocked(const int32 X, const int32 Y) const
	{
		return !IsInBounds(X, Y) || Blocked[GetIndex(X, Y)] != 0;
	}

	void FTestGrid::FillAll(const bool bBlocked)
	{
		for (uint8& Cell : Blocked)
		{
			Cell = bBlocked ? 1 : 0;
		}
	}

	void FTestGrid::FillRect(const int32 X0, const int32 Y0, const int32 X1, const int32 Y1, const bool bBlocked)
	{
		for (int32 Y = FMath::Max(0, Y0); Y < FMath::Min(NumRows, Y1); ++Y)
		{
			for (int32 X = FMath::Max(0, X0); X < FMath::Min(NumColumns, X1); ++X)
			{
				Blocked[GetIndex(X, Y)] = bBlocked ? 1 : 0;
			}
		}
	}

	FTestGrid FTestGrid::MakeEroded(const double RadiusInCells) const
	{
		const int32 Reach = FMath::CeilToInt32(RadiusInCells);
		// Keeps a cell whose center sits on the radius inside the disc despite rounding.
		constexpr double SquaredRadiusSlack = 1e-9;
		TArray<FIntPoint> Offsets;
		for (int32 OffsetY = -Reach; OffsetY <= Reach; ++OffsetY)
		{
			for (int32 OffsetX = -Reach; OffsetX <= Reach; ++OffsetX)
			{
				if (OffsetX * OffsetX + OffsetY * OffsetY <= RadiusInCells * RadiusInCells + SquaredRadiusSlack)
				{
					Offsets.Add(FIntPoint(OffsetX, OffsetY));
				}
			}
		}

		FTestGrid Out = *this;
		for (int32 Y = 0; Y < NumRows; ++Y)
		{
			for (int32 X = 0; X < NumColumns; ++X)
			{
				if (Blocked[GetIndex(X, Y)])
				{
					continue;
				}

				for (const FIntPoint& Offset : Offsets)
				{
					if (IsBlocked(X + Offset.X, Y + Offset.Y))
					{
						Out.Blocked[GetIndex(X, Y)] = 1;
						break;
					}
				}
			}
		}

		return Out;
	}

	void DecomposeRectangles(const FTestGrid& Grid, TArray<FCellRect>& OutRects)
	{
		OutRects.Reset();
		TArray<uint8> Assigned;
		Assigned.SetNumZeroed(Grid.NumColumns * Grid.NumRows);
		for (int32 Y = 0; Y < Grid.NumRows; ++Y)
		{
			for (int32 X = 0; X < Grid.NumColumns; ++X)
			{
				if (Grid.Blocked[Grid.GetIndex(X, Y)] || Assigned[Grid.GetIndex(X, Y)])
				{
					continue;
				}

				int32 X1 = X;
				while (X1 < Grid.NumColumns && !Grid.Blocked[Grid.GetIndex(X1, Y)] && !Assigned[Grid.GetIndex(X1, Y)])
				{
					++X1;
				}

				int32 Y1 = Y + 1;
				bool bRowFree = true;
				while (Y1 < Grid.NumRows && bRowFree)
				{
					for (int32 SpanX = X; SpanX < X1; ++SpanX)
					{
						if (Grid.Blocked[Grid.GetIndex(SpanX, Y1)] || Assigned[Grid.GetIndex(SpanX, Y1)])
						{
							bRowFree = false;
							break;
						}
					}

					if (bRowFree)
					{
						++Y1;
					}
				}

				for (int32 SpanY = Y; SpanY < Y1; ++SpanY)
				{
					for (int32 SpanX = X; SpanX < X1; ++SpanX)
					{
						Assigned[Grid.GetIndex(SpanX, SpanY)] = 1;
					}
				}

				OutRects.Add(FCellRect{ X, Y, X1, Y1 });
			}
		}
	}

	namespace Maps
	{
		FTestMap MakeOpenRoom()
		{
			return FTestMap{ MakeBlank(), FDirectedLocation2D(FVector2D(20., 36.), UE_DOUBLE_PI), FDirectedLocation2D(FVector2D(100., 36.), 0.) };
		}

		FTestMap MakeLCorridor()
		{
			FTestGrid Grid = MakeBlank();
			Grid.FillAll(true);
			Grid.FillRect(0, 26, 90, 46, false);
			Grid.FillRect(70, 0, 90, PresetMapRows, false);
			return FTestMap{ Grid, FDirectedLocation2D(FVector2D(10., 36.), 0.), FDirectedLocation2D(FVector2D(80., 8.), -UE_DOUBLE_HALF_PI) };
		}

		FTestMap MakeTownBlocks()
		{
			FTestGrid Grid = MakeBlank();
			const FCellRect Blocks[] =
			{
				{ 10, 10, 30, 24 }, { 40, 8, 62, 22 }, { 72, 12, 108, 26 }, { 8, 36, 26, 60 }
				, { 36, 34, 58, 48 }, { 66, 36, 84, 62 }, { 94, 40, 112, 56 }, { 36, 56, 60, 66 }
			};

			for (const FCellRect& Block : Blocks)
			{
				Grid.FillRect(Block.X0, Block.Y0, Block.X1, Block.Y1, true);
			}

			return FTestMap{ Grid, FDirectedLocation2D(FVector2D(5., 30.), 0.), FDirectedLocation2D(FVector2D(115., 33.), UE_DOUBLE_HALF_PI) };
		}

		FTestMap MakeZigzag()
		{
			FTestGrid Grid = MakeBlank();
			Grid.FillAll(true);
			Grid.FillRect(0, 4, 40, 16, false);
			Grid.FillRect(30, 4, 40, 40, false);
			Grid.FillRect(30, 30, 80, 42, false);
			Grid.FillRect(70, 30, 80, 68, false);
			Grid.FillRect(70, 56, PresetMapColumns, 68, false);
			return FTestMap{ Grid, FDirectedLocation2D(FVector2D(6., 10.), 0.), FDirectedLocation2D(FVector2D(114., 62.), 0.) };
		}

		FTestMap MakeSliverStreet()
		{
			// A room, a run of ragged slivers, a wide hall with a staircase above it, then a tall corridor with the goal above the hall.
			FTestGrid Grid = MakeBlank();
			Grid.FillAll(true);
			Grid.FillRect(0, 18, 24, 52, false);
			constexpr int32 NumSlivers = 12;
			constexpr int32 NumStairSteps = 8;
			const int32 Bottoms[NumSlivers] = { 0, 2, 4, 2, 0, 3, 1, 4, 0, 2, 3, 1 };
			const int32 Tops[NumSlivers] = { 3, 0, 2, 4, 1, 0, 3, 2, 4, 0, 1, 3 };
			for (int32 Index = 0; Index < NumSlivers; ++Index)
			{
				Grid.FillRect(24 + 2 * Index, 24 + Bottoms[Index], 26 + 2 * Index, 48 - Tops[Index], false);
			}

			Grid.FillRect(48, 24, 84, 46, false);
			for (int32 Step = 0; Step < NumStairSteps; ++Step)
			{
				Grid.FillRect(52 + 4 * Step, 46, 84, 49 + 3 * Step, false);
			}

			Grid.FillRect(84, 2, 110, 70, false);
			return FTestMap{ Grid, FDirectedLocation2D(FVector2D(12., 33.), 0.3), FDirectedLocation2D(FVector2D(100., 56.), -UE_DOUBLE_HALF_PI) };
		}

		FTestMap MakeHairpinTrap()
		{
			// Hairpin legs 5 wide around a wall 2 thick; erosion leaves legs 3 wide and a wall 4 thick, 10 across, under twice TurnRadiusInCells.
			FTestGrid Grid = MakeBlank();
			Grid.FillAll(true);
			Grid.FillRect(0, 0, 40, 30, false);
			Grid.FillRect(0, 32, 40, PresetMapRows, false);
			Grid.FillRect(40, 25, 70, 30, false);
			Grid.FillRect(65, 30, 70, 32, false);
			Grid.FillRect(40, 32, 70, 37, false);
			Grid.FillRect(40, 2, PresetMapColumns, 20, false);
			Grid.FillRect(100, 2, PresetMapColumns, 70, false);
			Grid.FillRect(40, 52, PresetMapColumns, 70, false);
			return FTestMap{ Grid, FDirectedLocation2D(FVector2D(20., 15.), 0.), FDirectedLocation2D(FVector2D(20., 57.), UE_DOUBLE_PI) };
		}

		FTestMap MakeDeadEndTurnaround()
		{
			FTestGrid Grid = MakeBlank();
			Grid.FillAll(true);
			Grid.FillRect(0, 28, PresetMapColumns, 44, false);
			return FTestMap{ Grid, FDirectedLocation2D(FVector2D(90., 36.), 0.), FDirectedLocation2D(FVector2D(20., 36.), UE_DOUBLE_PI) };
		}
	}

	FNavDrivablePathPlanParams MakeCellUnitParams(const float MinTurnRadius)
	{
		FNavDrivablePathPlanParams Params;
		Params.MinTurnRadius = MinTurnRadius;
		Params.ContainmentTolerance = CellUnitContainmentTolerance;
		Params.TessellationTolerance = CellUnitTessellationTolerance;
		Params.PlanTimeWarningSeconds = NoPlanTimeWarningSeconds;
		// Keeps the grid tests on the lattice; the tests of the corner arcs turn them on themselves.
		Params.bCornerArcFirstAttempt = false;
		return Params;
	}

	FNavDrivablePathPlanParams MakeCornerArcParams(const float MinTurnRadius, const float MinRadiusFraction)
	{
		FNavDrivablePathPlanParams Params = MakeCellUnitParams(MinTurnRadius);
		Params.bCornerArcFirstAttempt = true;
		Params.CornerArcMinRadiusFraction = MinRadiusFraction;
		return Params;
	}

	FDirectedLocation ToDirectedLocation(const FDirectedLocation2D& In)
	{
		FDirectedLocation Out;
		Out.Location = FVector(In.Location, 0.);
		Out.Direction = FVector(In.GetDirection(), 0.);
		return Out;
	}
}
