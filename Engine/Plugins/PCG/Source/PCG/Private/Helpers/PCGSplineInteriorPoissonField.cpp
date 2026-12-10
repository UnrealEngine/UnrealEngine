// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Helpers/PCGSplineInteriorPoissonField.h"

#include "Containers/AllowShrinking.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "HAL/UnrealMemory.h"
#include "Math/Box2D.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Templates/UnrealTemplate.h"

#include <initializer_list>

namespace PCGSplineInteriorPoissonField
{
	/** Maximum number of cells of the first level along the longest side of the bounds. */
	constexpr int32 MaxNumCellsAcross = 16384;

	/** Maximum number of nodes over all of the levels. A level which would go over it is not added. */
	constexpr int32 MaxNumNodes = 1 << 21;

	/** Number of lines across the longest side of the bounds used to measure the area of the interior. */
	constexpr int32 NumAreaLinesAcross = 768;

	/**
	 * Empty cells of the first level kept around the bounds. Not a whole number of cells of any level, so that no grid line runs along a side of the bounds,
	 * where a border which follows that side would be.
	 */
	constexpr double GridMargin = 11.0 / 6.0;

	/** Smallest distance to the border, in cells, a node is solved with. Keeps the system well conditioned. */
	constexpr double MinBorderDistance = 0.05;

	constexpr int32 MaxNumIterations = 1000;

	/** Residual the solver stops at, for a right-hand side of 1. */
	constexpr double SolverTolerance = 1.0e-3;

	/** Parameters of the modified incomplete Cholesky preconditioner. */
	constexpr double PreconditionerTuning = 0.97;
	constexpr double PreconditionerSafety = 0.25;

	/** Cells the first level gets across the average width of the interior (its area over half of its perimeter), so that a long strip is solved in one level. */
	constexpr double BaseNumCellsAcross = 5.5;

	/** Maximum number of cells of the first level when it is sized by BaseNumCellsAcross. */
	constexpr int32 MaxBaseNumCells = 8192;

	/** Maximum number of cells of the first level. */
	constexpr int32 MaxFirstLevelNumCells = 1 << 20;

	/** Maximum number of levels. Each level has cells half the size of the level before. */
	constexpr int32 MaxNumLevels = 6;

	/** Maximum number of entries of the index of the finest levels. */
	constexpr int32 MaxNumFinestLevelEntries = 1 << 22;

	/** A part of the interior is thin, and solved again on a finer level, when it is less than about twice this many cells across. */
	constexpr double ThinRadius = 2.25;

	/** Cells of a level which the finer level also covers around its thin parts. */
	constexpr int32 LevelMargin = 3;

	/** Cells over which a lookup blends from the coarser levels into a level, from the edge of the part it covers, so that the falloff does not step there. */
	constexpr int32 BlendWidth = 2;

	/** Smallest cell size of a level, as a fraction of the distance between the samples. */
	constexpr double MinCellSizeOverSampleSpacing = 0.5;

	/** Consecutive nodes along one row of a grid. */
	struct FNodeRun
	{
		int32 FirstX = 0;
		int32 LastX = 0;

		/** Index of the node at FirstX. The nodes of a run are stored in order. */
		int32 FirstNode = 0;
	};

	enum class ENodeKind : uint8
	{
		/** Outside of the border. */
		Outside,

		/** Inside of the border and solved on this level. */
		Solved,

		/** Inside of the border but outside of the part this level covers. Its depth comes from a coarser level. */
		Given
	};

	/** One grid of the field. The first level covers the whole interior, and each level after it the parts which are too thin for the level before. */
	struct FLevel
	{
		/** Finds the node at the given grid location and the next node along its row. Each is INDEX_NONE if that node is not kept. */
		void FindNodes(int32 X, int32 Y, int32& OutNode, int32& OutNextNode) const
		{
			OutNode = INDEX_NONE;
			OutNextNode = INDEX_NONE;

			if (Y < 0 || Y >= NumY)
			{
				return;
			}

			// First run of the row which ends at or after the location.
			int32 RunIndex = RowOffsets[Y];
			int32 EndIndex = RowOffsets[Y + 1];
			while (RunIndex < EndIndex)
			{
				const int32 MiddleIndex = (RunIndex + EndIndex) / 2;
				if (Runs[MiddleIndex].LastX < X)
				{
					RunIndex = MiddleIndex + 1;
				}
				else
				{
					EndIndex = MiddleIndex;
				}
			}

			if (RunIndex == RowOffsets[Y + 1])
			{
				return;
			}

			const FNodeRun& Run = Runs[RunIndex];
			if (Run.FirstX <= X)
			{
				OutNode = Run.FirstNode + X - Run.FirstX;
				if (X < Run.LastX)
				{
					OutNextNode = OutNode + 1;
				}
				else if (RunIndex + 1 < RowOffsets[Y + 1] && Runs[RunIndex + 1].FirstX == X + 1)
				{
					OutNextNode = Runs[RunIndex + 1].FirstNode;
				}
			}
			else if (Run.FirstX == X + 1)
			{
				OutNextNode = Run.FirstNode;
			}
		}

		/** Location of the first node of the grid. All of the levels share it. */
		FVector2D Origin = FVector2D::ZeroVector;
		double CellSize = 0.0;
		int32 NumX = 0;
		int32 NumY = 0;

		/** Only the solved nodes and their neighbors are kept, as runs along the rows. RowOffsets is the index of the first run of each row, followed by the number of runs. */
		TArray<int32> RowOffsets;
		TArray<FNodeRun> Runs;

		/** Row of each run. */
		TArray<int32> RunRows;

		TArray<ENodeKind> Kinds;

		/** Depth of each node, 0 outside of the border. */
		TArray<double> Depths;

		/** Gradient of the depth of each node. A node outside of the border takes it from the solved nodes next to it. */
		TArray<FVector2D> Gradients;

		/** Weight of this level in a lookup, for each node: 0 at the edge of the part the level covers, 1 from BlendWidth cells inside of it. Empty on the first level. */
		TArray<float> Shares;
	};

	struct FDepthField
	{
		/** From the coarsest, which covers the whole interior, to the finest. */
		TArray<FLevel> Levels;

		/**
		 * Finest level with nodes in each block of cells of the first level, so that a lookup skips the levels with none there. Empty with a single level.
		 * A block is one cell, or more when the interior covers so little of its bounds that an entry for each cell would be more than MaxNumFinestLevelEntries.
		 */
		TArray<uint8> FinestLevels;

		/** Number of blocks along X. */
		int32 NumFinestLevelsX = 0;

		/** Shift from a cell of the first level to its block. */
		int32 FinestLevelsShift = 0;
	};

	/** The four nodes of the cell around a location, and where the location is in the cell. */
	struct FCell
	{
		int32 Nodes[4] = { INDEX_NONE, INDEX_NONE, INDEX_NONE, INDEX_NONE };
		int32 CellX = 0;
		int32 CellY = 0;
		double AlphaX = 0.0;
		double AlphaY = 0.0;
		bool bInGrid = false;

		/** True if all four nodes are kept. */
		bool bComplete = false;
	};

	FCell FindCell(const FLevel& Level, const FVector2D& Location)
	{
		FCell Cell;

		const double GridX = (Location.X - Level.Origin.X) / Level.CellSize;
		const double GridY = (Location.Y - Level.Origin.Y) / Level.CellSize;
		if (!(GridX >= 0.0 && GridY >= 0.0 && GridX < Level.NumX - 1 && GridY < Level.NumY - 1))
		{
			return Cell;
		}

		Cell.CellX = FMath::FloorToInt32(GridX);
		Cell.CellY = FMath::FloorToInt32(GridY);
		Cell.AlphaX = GridX - Cell.CellX;
		Cell.AlphaY = GridY - Cell.CellY;
		Cell.bInGrid = true;
		Level.FindNodes(Cell.CellX, Cell.CellY, Cell.Nodes[0], Cell.Nodes[1]);
		Level.FindNodes(Cell.CellX, Cell.CellY + 1, Cell.Nodes[2], Cell.Nodes[3]);
		Cell.bComplete = Cell.Nodes[0] != INDEX_NONE && Cell.Nodes[1] != INDEX_NONE && Cell.Nodes[2] != INDEX_NONE && Cell.Nodes[3] != INDEX_NONE;
		return Cell;
	}

	/** True if the cell can be read from this level: all of its nodes are kept and none takes its depth from a coarser level. */
	bool IsSolved(const FLevel& Level, const FCell& Cell)
	{
		return Cell.bComplete && Level.Kinds[Cell.Nodes[0]] != ENodeKind::Given && Level.Kinds[Cell.Nodes[1]] != ENodeKind::Given && Level.Kinds[Cell.Nodes[2]] != ENodeKind::Given && Level.Kinds[Cell.Nodes[3]] != ENodeKind::Given;
	}

	/** Depth interpolated between the nodes of a cell. */
	double GetDepth(const FLevel& Level, const FCell& Cell)
	{
		auto GetNodeDepth = [&Level](int32 Node)
		{
			return Node != INDEX_NONE ? Level.Depths[Node] : 0.0;
		};

		return FMath::BiLerp(GetNodeDepth(Cell.Nodes[0]), GetNodeDepth(Cell.Nodes[1]), GetNodeDepth(Cell.Nodes[2]), GetNodeDepth(Cell.Nodes[3]), Cell.AlphaX, Cell.AlphaY);
	}

	/** Depth in a cell from the depth and the gradient of its nodes. Exact where the depth is a parabola, which plain interpolation reads too low. */
	double GetCurvedDepth(const FLevel& Level, const FCell& Cell)
	{
		auto GetNodeDepth = [&Level, &Cell](int32 Corner, double OffsetX, double OffsetY)
		{
			const int32 Node = Cell.Nodes[Corner];
			return Node != INDEX_NONE ? Level.Depths[Node] + 0.5 * Level.CellSize * (Level.Gradients[Node].X * OffsetX + Level.Gradients[Node].Y * OffsetY) : 0.0;
		};

		return FMath::BiLerp(GetNodeDepth(0, Cell.AlphaX, Cell.AlphaY), GetNodeDepth(1, Cell.AlphaX - 1.0, Cell.AlphaY), GetNodeDepth(2, Cell.AlphaX, Cell.AlphaY - 1.0), GetNodeDepth(3, Cell.AlphaX - 1.0, Cell.AlphaY - 1.0),
			Cell.AlphaX, Cell.AlphaY);
	}

	FVector2D GetGradient(const FLevel& Level, const FCell& Cell)
	{
		auto GetNodeGradient = [&Level](int32 Node)
		{
			return Node != INDEX_NONE ? Level.Gradients[Node] : FVector2D::ZeroVector;
		};

		return FMath::BiLerp(GetNodeGradient(Cell.Nodes[0]), GetNodeGradient(Cell.Nodes[1]), GetNodeGradient(Cell.Nodes[2]), GetNodeGradient(Cell.Nodes[3]), Cell.AlphaX, Cell.AlphaY);
	}

	/** Falloff read from a cell of a level. */
	double GetFalloff(const FLevel& Level, const FCell& Cell)
	{
		const double Depth = FMath::Max(GetCurvedDepth(Level, Cell), 0.0);

		// In a disc, the depth plus its squared slope is the same everywhere: the depth at the center. Elsewhere that sum still follows the depth through the middle of the part
		// of the interior around the location. The slope taken against it is 0 where the depth is flat, 1 on the border where the depth is zero, and does not depend on how thick
		// that part is. In a disc it is exactly the distance to the center over the radius.
		const double SlopeSquared = GetGradient(Level, Cell).SizeSquared();
		const double MiddleDepth = Depth + SlopeSquared;
		return (MiddleDepth > UE_DOUBLE_SMALL_NUMBER) ? FMath::Sqrt(SlopeSquared / MiddleDepth) : 1.0;
	}

	/** Falloff at a location, 1 outside of the grid. The levels which cover the location are blended by their shares, from the finest to the first. */
	double FindFalloff(const FDepthField& Field, const FVector2D& Location)
	{
		const FCell FirstCell = FindCell(Field.Levels[0], Location);
		if (!FirstCell.bInGrid)
		{
			return 1.0;
		}

		double Falloff = 0.0;
		double Remaining = 1.0;

		// The levels finer than the finest one with nodes in this cell of the first level have nothing to read here.
		if (!Field.FinestLevels.IsEmpty())
		{
			const int32 BlockX = FirstCell.CellX >> Field.FinestLevelsShift;
			const int32 BlockY = FirstCell.CellY >> Field.FinestLevelsShift;
			for (int32 LevelIndex = Field.FinestLevels[BlockY * Field.NumFinestLevelsX + BlockX]; LevelIndex > 0 && Remaining > 0.0; --LevelIndex)
			{
				const FLevel& Level = Field.Levels[LevelIndex];
				const FCell Cell = FindCell(Level, Location);
				if (!IsSolved(Level, Cell))
				{
					continue;
				}

				const double Share = FMath::BiLerp(Level.Shares[Cell.Nodes[0]], Level.Shares[Cell.Nodes[1]], Level.Shares[Cell.Nodes[2]], Level.Shares[Cell.Nodes[3]], Cell.AlphaX, Cell.AlphaY);
				if (Share > 0.0)
				{
					Falloff += Remaining * Share * GetFalloff(Level, Cell);
					Remaining *= 1.0 - Share;
				}
			}
		}

		if (Remaining > 0.0)
		{
			Falloff += Remaining * GetFalloff(Field.Levels[0], FirstCell);
		}

		return Falloff;
	}

	/** Depth at a location, from the finest of the given levels which covers it. */
	double FindDepth(TConstArrayView<FLevel> Levels, const FVector2D& Location)
	{
		for (int32 LevelIndex = Levels.Num() - 1; LevelIndex >= 0; --LevelIndex)
		{
			const FCell Cell = FindCell(Levels[LevelIndex], Location);
			if (Cell.bComplete || (LevelIndex == 0 && Cell.bInGrid))
			{
				return GetDepth(Levels[LevelIndex], Cell);
			}
		}

		return 0.0;
	}

	/** Sets the array to Num elements of the given value. */
	template <typename ElementType>
	void Fill(TArray<ElementType>& Array, const ElementType& Value, int32 Num)
	{
		Array.SetNumUninitialized(Num, EAllowShrinking::No);
		ElementType* Elements = Array.GetData();
		for (int32 Index = 0; Index < Num; ++Index)
		{
			Elements[Index] = Value;
		}
	}

	/** Range of consecutive nodes of a row, or lines of a grid. Last is included. */
	struct FInterval
	{
		int32 First = 0;
		int32 Last = 0;
	};

	using FIntervals = TArray<FInterval, TInlineAllocator<4>>;

	/** Sorts the intervals and merges the ones which overlap or touch. */
	void Normalize(FIntervals& Intervals)
	{
		if (Intervals.Num() < 2)
		{
			return;
		}

		Intervals.Sort([](const FInterval& A, const FInterval& B)
		{
			return A.First < B.First;
		});

		int32 NumKept = 1;
		for (int32 Index = 1; Index < Intervals.Num(); ++Index)
		{
			if (Intervals[Index].First <= Intervals[NumKept - 1].Last + 1)
			{
				Intervals[NumKept - 1].Last = FMath::Max(Intervals[NumKept - 1].Last, Intervals[Index].Last);
			}
			else
			{
				Intervals[NumKept++] = Intervals[Index];
			}
		}

		Intervals.SetNum(NumKept, EAllowShrinking::No);
	}

	/** Intersects two sorted lists of intervals which do not overlap. */
	void Intersect(TConstArrayView<FInterval> A, TConstArrayView<FInterval> B, FIntervals& OutIntervals)
	{
		OutIntervals.Reset();
		for (int32 IndexA = 0, IndexB = 0; IndexA < A.Num() && IndexB < B.Num();)
		{
			const int32 First = FMath::Max(A[IndexA].First, B[IndexB].First);
			const int32 Last = FMath::Min(A[IndexA].Last, B[IndexB].Last);
			if (First <= Last)
			{
				OutIntervals.Add({ First, Last });
			}

			if (A[IndexA].Last < B[IndexB].Last)
			{
				++IndexA;
			}
			else
			{
				++IndexB;
			}
		}
	}

	/** Subtracts B from A. Both are sorted lists of intervals which do not overlap. */
	void Subtract(TConstArrayView<FInterval> A, TConstArrayView<FInterval> B, FIntervals& OutIntervals)
	{
		OutIntervals.Reset();
		int32 IndexB = 0;
		for (const FInterval& Interval : A)
		{
			int32 First = Interval.First;
			while (IndexB < B.Num() && B[IndexB].Last < First)
			{
				++IndexB;
			}

			for (int32 Index = IndexB; Index < B.Num() && B[Index].First <= Interval.Last && First <= Interval.Last; ++Index)
			{
				if (B[Index].First > First)
				{
					OutIntervals.Add({ First, B[Index].First - 1 });
				}

				First = B[Index].Last + 1;
			}

			if (First <= Interval.Last)
			{
				OutIntervals.Add({ First, Interval.Last });
			}
		}
	}

	/** Sorted set of grid lines, stored as ranges. The slot of a line is its index among all of the lines of the set. */
	struct FLineSet
	{
		void Reset()
		{
			Ranges.Reset();
			FirstSlots.Reset();
			Lines.Reset();
		}

		/** Adds a range. Ranges must be added in increasing order. */
		void AddSorted(int32 First, int32 Last)
		{
			if (!Ranges.IsEmpty() && First <= Ranges.Last().Last + 1)
			{
				Ranges.Last().Last = FMath::Max(Ranges.Last().Last, Last);
			}
			else
			{
				Ranges.Add({ First, Last });
			}
		}

		/** Builds the slots. Call once all of the ranges are added. */
		void Finish()
		{
			FirstSlots.Reset(Ranges.Num());
			Lines.Reset();
			for (const FInterval& Range : Ranges)
			{
				FirstSlots.Add(Lines.Num());
				for (int32 Line = Range.First; Line <= Range.Last; ++Line)
				{
					Lines.Add(Line);
				}
			}
		}

		int32 Num() const
		{
			return Lines.Num();
		}

		/** Index of the first range which ends at or after the line. */
		int32 FindRange(int32 Line) const
		{
			int32 RangeIndex = 0;
			int32 EndIndex = Ranges.Num();
			while (RangeIndex < EndIndex)
			{
				const int32 MiddleIndex = (RangeIndex + EndIndex) / 2;
				if (Ranges[MiddleIndex].Last < Line)
				{
					RangeIndex = MiddleIndex + 1;
				}
				else
				{
					EndIndex = MiddleIndex;
				}
			}

			return RangeIndex;
		}

		/** Slot of a line, INDEX_NONE if the line is not in the set. */
		int32 FindSlot(int32 Line) const
		{
			const int32 RangeIndex = FindRange(Line);
			return (RangeIndex < Ranges.Num() && Ranges[RangeIndex].First <= Line) ? FirstSlots[RangeIndex] + Line - Ranges[RangeIndex].First : INDEX_NONE;
		}

		TArray<FInterval> Ranges;

		/** Slot of the first line of each range. */
		TArray<int32> FirstSlots;

		/** Line of each slot. */
		TArray<int32> Lines;
	};

	/** Where a polygon crosses each line of a set of parallel lines, sorted along the line. */
	struct FCrossings
	{
		TConstArrayView<double> GetLine(int32 Slot) const
		{
			return MakeArrayView(Locations.GetData() + Offsets[Slot], Offsets[Slot + 1] - Offsets[Slot]);
		}

		/** Index in Locations of the first crossing of each slot, followed by the number of crossings. */
		TArray<int32> Offsets;
		TArray<double> Locations;
	};

	template <typename FunctionType>
	void ForEachCrossing(
		TConstArrayView<FVector2D> Polygon,
		int32 Axis,
		double FirstLine,
		double LineSpacing,
		const FLineSet& Lines,
		FunctionType&& Function)
	{
		const int32 AcrossAxis = 1 - Axis;
		for (int32 PointIndex = 0, PreviousIndex = Polygon.Num() - 1; PointIndex < Polygon.Num(); PreviousIndex = PointIndex++)
		{
			const double PreviousAcross = Polygon[PreviousIndex][AcrossAxis];
			const double PointAcross = Polygon[PointIndex][AcrossAxis];
			if (PreviousAcross == PointAcross)
			{
				continue;
			}

			const int32 FirstCandidate = FMath::FloorToInt32((FMath::Min(PreviousAcross, PointAcross) - FirstLine) / LineSpacing);
			const int32 LastCandidate = FMath::CeilToInt32((FMath::Max(PreviousAcross, PointAcross) - FirstLine) / LineSpacing);

			for (int32 RangeIndex = Lines.FindRange(FirstCandidate); RangeIndex < Lines.Ranges.Num() && Lines.Ranges[RangeIndex].First <= LastCandidate; ++RangeIndex)
			{
				const FInterval& Range = Lines.Ranges[RangeIndex];
				for (int32 Line = FMath::Max(FirstCandidate, Range.First); Line <= FMath::Min(LastCandidate, Range.Last); ++Line)
				{
					// A point of the polygon which is on a line counts as below it, for both of its edges. The polygon then crosses every line an even number of times,
					// whether it goes through the line at that point or only touches it.
					const double LineAcross = FirstLine + Line * LineSpacing;
					if ((PreviousAcross > LineAcross) != (PointAcross > LineAcross))
					{
						const double Alpha = (LineAcross - PreviousAcross) / (PointAcross - PreviousAcross);
						Function(Lines.FirstSlots[RangeIndex] + Line - Range.First, FMath::Lerp(Polygon[PreviousIndex][Axis], Polygon[PointIndex][Axis], Alpha));
					}
				}
			}
		}
	}

	/** Finds where the polygon crosses the lines of a set. The lines run along Axis, and FirstLine and LineSpacing place them along the other axis. */
	void FindCrossings(
		TConstArrayView<FVector2D> Polygon,
		int32 Axis,
		double FirstLine,
		double LineSpacing,
		const FLineSet& Lines,
		FCrossings& OutCrossings)
	{
		const int32 NumLines = Lines.Num();

		Fill(OutCrossings.Offsets, 0, NumLines + 1);
		ForEachCrossing(Polygon, Axis, FirstLine, LineSpacing, Lines, [&OutCrossings](int32 Slot, double /*Location*/)
		{
			++OutCrossings.Offsets[Slot + 1];
		});

		for (int32 Slot = 0; Slot < NumLines; ++Slot)
		{
			OutCrossings.Offsets[Slot + 1] += OutCrossings.Offsets[Slot];
		}

		OutCrossings.Locations.SetNumUninitialized(OutCrossings.Offsets[NumLines], EAllowShrinking::No);

		TArray<int32> NextIndices = OutCrossings.Offsets;
		ForEachCrossing(Polygon, Axis, FirstLine, LineSpacing, Lines, [&OutCrossings, &NextIndices](int32 Slot, double Location)
		{
			OutCrossings.Locations[NextIndices[Slot]++] = Location;
		});

		for (int32 Slot = 0; Slot < NumLines; ++Slot)
		{
			MakeArrayView(OutCrossings.Locations.GetData() + OutCrossings.Offsets[Slot], OutCrossings.Offsets[Slot + 1] - OutCrossings.Offsets[Slot]).Sort();
		}
	}

	/** Area of the interior from the crossings of its rows and of its columns. The direction with more crossings measures it better, and weighs more. */
	double MeasureArea(const FCrossings& RowCrossings, const FCrossings& ColumnCrossings, double LineSpacing)
	{
		double WeightedArea = 0.0;
		int32 NumSpans = 0;
		for (const FCrossings* Crossings : { &RowCrossings, &ColumnCrossings })
		{
			// Every line is crossed an even number of times, so the crossings pair up across the lines too.
			double Length = 0.0;
			for (int32 CrossingIndex = 0; CrossingIndex + 1 < Crossings->Locations.Num(); CrossingIndex += 2)
			{
				Length += Crossings->Locations[CrossingIndex + 1] - Crossings->Locations[CrossingIndex];
			}

			const int32 NumAxisSpans = Crossings->Locations.Num() / 2;
			WeightedArea += NumAxisSpans * Length * LineSpacing;
			NumSpans += NumAxisSpans;
		}

		return NumSpans > 0 ? WeightedArea / NumSpans : 0.0;
	}

	/** Area inside of the polygon by the even-odd rule, which the grids use. Unlike the signed area, it is right for a polygon which crosses itself. */
	double MeasureArea(TConstArrayView<FVector2D> Polygon, const FBox2D& Bounds)
	{
		const FVector2D Extent = Bounds.GetSize();
		const double LineSpacing = Extent.GetMax() / NumAreaLinesAcross;

		FLineSet Lines;
		FCrossings Crossings[2];
		for (int32 Axis = 0; Axis < 2; ++Axis)
		{
			const int32 AcrossAxis = 1 - Axis;
			Lines.Reset();
			Lines.AddSorted(0, FMath::CeilToInt32(Extent[AcrossAxis] / LineSpacing) - 1);
			Lines.Finish();
			FindCrossings(Polygon, Axis, Bounds.Min[AcrossAxis] + 0.5 * LineSpacing, LineSpacing, Lines, Crossings[Axis]);
		}

		return MeasureArea(Crossings[0], Crossings[1], LineSpacing);
	}

	/** Absolute value of the signed area of the polygon, which is the area inside of it if it does not cross itself. */
	double MeasureSignedAreaSize(TConstArrayView<FVector2D> Polygon, const FBox2D& Bounds)
	{
		double TwiceArea = 0.0;
		for (int32 PointIndex = 0, PreviousIndex = Polygon.Num() - 1; PointIndex < Polygon.Num(); PreviousIndex = PointIndex++)
		{
			TwiceArea += FVector2D::CrossProduct(Polygon[PreviousIndex] - Bounds.Min, Polygon[PointIndex] - Bounds.Min);
		}

		return 0.5 * FMath::Abs(TwiceArea);
	}

	/** Perimeter of the polygon, skipping the points closer than MinLength to the last point kept. */
	double MeasurePerimeter(TConstArrayView<FVector2D> Polygon, double MinLength)
	{
		double Perimeter = 0.0;
		FVector2D Previous = Polygon[0];
		for (int32 PointIndex = 1; PointIndex < Polygon.Num(); ++PointIndex)
		{
			const double Length = FVector2D::Distance(Previous, Polygon[PointIndex]);
			if (Length >= MinLength)
			{
				Perimeter += Length;
				Previous = Polygon[PointIndex];
			}
		}

		return Perimeter + FVector2D::Distance(Previous, Polygon[0]);
	}

	/** Grid of the first level. */
	struct FBaseGrid
	{
		double CellSize = 0.0;
		FVector2D Origin = FVector2D::ZeroVector;
		int32 NumX = 0;
		int32 NumY = 0;
	};

	FBaseGrid MakeBaseGrid(const FBox2D& Bounds, double Area, double Perimeter, int32 MinNumCells)
	{
		const FVector2D Extent = Bounds.GetSize();
		const double NumCellsForWidth = FMath::Min(FMath::Square(0.5 * BaseNumCellsAcross * Perimeter) / Area, static_cast<double>(MaxBaseNumCells));
		const int32 NumCells = FMath::Min(FMath::Max(MinNumCells, FMath::CeilToInt32(NumCellsForWidth)), MaxFirstLevelNumCells);

		// The cells are sized from the area of the interior and not from its bounds, so that an interior which covers little of its bounds is solved on as many cells as one which fills them.
		FBaseGrid Base;
		Base.CellSize = FMath::Max(FMath::Sqrt(Area / NumCells), Extent.GetMax() / MaxNumCellsAcross);
		Base.Origin = Bounds.Min - FVector2D(GridMargin * Base.CellSize);
		Base.NumX = FMath::CeilToInt32(Extent.X / Base.CellSize + 2.0 * GridMargin) + 1;
		Base.NumY = FMath::CeilToInt32(Extent.Y / Base.CellSize + 2.0 * GridMargin) + 1;
		return Base;
	}

	/**
	 * Solves the linear system of a level with a preconditioned conjugate gradient (modified incomplete Cholesky).
	 * InNodes are the solved nodes, row after row, and the four neighbors of each must be kept nodes.
	 * LinkEast and LinkNorth link a node to the next one along its row and to the one above it, and are 0 where there is no link.
	 */
	void Solve(
		int32 NumNodes,
		TConstArrayView<int32> InNodes,
		TConstArrayView<int32> InSouth,
		TConstArrayView<int32> InNorth,
		TConstArrayView<double> InLinkEast,
		TConstArrayView<double> InLinkNorth,
		TConstArrayView<double> InDiagonal,
		TConstArrayView<double> InRightHandSide,
		TArray<double>& OutSolution)
	{
		const int32 NumSolved = InNodes.Num();
		const int32* Nodes = InNodes.GetData();
		const int32* South = InSouth.GetData();
		const int32* North = InNorth.GetData();
		const double* LinkEast = InLinkEast.GetData();
		const double* LinkNorth = InLinkNorth.GetData();
		const double* Diagonal = InDiagonal.GetData();
		const double* RightHandSide = InRightHandSide.GetData();

		TArray<double> Storage;
		Storage.SetNumZeroed(NumNodes * 12);
		double* LinkWest = Storage.GetData();
		double* LinkSouth = LinkWest + NumNodes;
		double* Scale = LinkSouth + NumNodes;
		double* ForwardWest = Scale + NumNodes;
		double* ForwardSouth = ForwardWest + NumNodes;
		double* BackwardEast = ForwardSouth + NumNodes;
		double* BackwardNorth = BackwardEast + NumNodes;
		double* Residual = BackwardNorth + NumNodes;
		double* Preconditioned = Residual + NumNodes;
		double* Search = Preconditioned + NumNodes;
		double* Product = Search + NumNodes;
		double* Forward = Product + NumNodes;

		OutSolution.Reset();
		OutSolution.SetNumZeroed(NumNodes);
		double* Solution = OutSolution.GetData();

		// The preconditioner is the product of a lower triangular matrix and of its transpose, which has the links of the system and a diagonal picked so that the product has the row sums
		// of the system. Every product of its two sweeps which does not change between iterations is worked out here, which leaves one multiplication and one subtraction between a node
		// and the next one in a sweep.
		for (int32 Index = 0; Index < NumSolved; ++Index)
		{
			const int32 Node = Nodes[Index];
			const int32 West = Node - 1;
			const int32 SouthNode = South[Node];

			double Pivot = Diagonal[Node]
				- FMath::Square(LinkEast[West] * Scale[West])
				- FMath::Square(LinkNorth[SouthNode] * Scale[SouthNode])
				- PreconditionerTuning * (LinkEast[West] * LinkNorth[West] * FMath::Square(Scale[West]) + LinkNorth[SouthNode] * LinkEast[SouthNode] * FMath::Square(Scale[SouthNode]));

			if (Pivot < PreconditionerSafety * Diagonal[Node])
			{
				Pivot = Diagonal[Node];
			}

			Scale[Node] = 1.0 / FMath::Sqrt(Pivot);
			LinkWest[Node] = LinkEast[West];
			LinkSouth[Node] = LinkNorth[SouthNode];
			ForwardWest[Node] = LinkEast[West] * Scale[West] * Scale[Node];
			ForwardSouth[Node] = LinkNorth[SouthNode] * Scale[SouthNode] * Scale[Node];
			BackwardEast[Node] = FMath::Square(Scale[Node]) * LinkEast[Node];
			BackwardNorth[Node] = FMath::Square(Scale[Node]) * LinkNorth[Node];
		}

		// Applies the preconditioner to the residual, and returns the dot product of the two.
		auto ApplyPreconditioner = [NumSolved, Nodes, South, North, Scale, ForwardWest, ForwardSouth, BackwardEast, BackwardNorth, Residual, Preconditioned, Forward]()
		{
			for (int32 Index = 0; Index < NumSolved; ++Index)
			{
				const int32 Node = Nodes[Index];
				Forward[Node] = Scale[Node] * Residual[Node] - ForwardWest[Node] * Forward[Node - 1] - ForwardSouth[Node] * Forward[South[Node]];
			}

			double Sigma = 0.0;
			for (int32 Index = NumSolved - 1; Index >= 0; --Index)
			{
				const int32 Node = Nodes[Index];
				const double Value = Scale[Node] * Forward[Node] - BackwardEast[Node] * Preconditioned[Node + 1] - BackwardNorth[Node] * Preconditioned[North[Node]];
				Preconditioned[Node] = Value;
				Sigma += Value * Residual[Node];
			}

			return Sigma;
		};

		for (int32 Index = 0; Index < NumSolved; ++Index)
		{
			Residual[Nodes[Index]] = RightHandSide[Nodes[Index]];
		}

		double Sigma = ApplyPreconditioner();
		for (int32 Index = 0; Index < NumSolved; ++Index)
		{
			Search[Nodes[Index]] = Preconditioned[Nodes[Index]];
		}

		for (int32 Iteration = 0; Iteration < MaxNumIterations && Sigma > 0.0; ++Iteration)
		{
			double SearchProduct = 0.0;
			for (int32 Index = 0; Index < NumSolved; ++Index)
			{
				const int32 Node = Nodes[Index];
				const double Value = Diagonal[Node] * Search[Node]
					+ LinkWest[Node] * Search[Node - 1] + LinkEast[Node] * Search[Node + 1]
					+ LinkSouth[Node] * Search[South[Node]] + LinkNorth[Node] * Search[North[Node]];
				Product[Node] = Value;
				SearchProduct += Search[Node] * Value;
			}

			const double Alpha = Sigma / SearchProduct;

			double MaxResidual = 0.0;
			for (int32 Index = 0; Index < NumSolved; ++Index)
			{
				const int32 Node = Nodes[Index];
				Solution[Node] += Alpha * Search[Node];
				Residual[Node] -= Alpha * Product[Node];
				MaxResidual = FMath::Max(MaxResidual, FMath::Abs(Residual[Node]));
			}

			if (MaxResidual <= SolverTolerance)
			{
				break;
			}

			const double NewSigma = ApplyPreconditioner();
			const double Beta = NewSigma / Sigma;
			Sigma = NewSigma;

			for (int32 Index = 0; Index < NumSolved; ++Index)
			{
				const int32 Node = Nodes[Index];
				Search[Node] = Preconditioned[Node] + Beta * Search[Node];
			}
		}
	}

	/** Builds FinestLevels. */
	void BuildLevelIndex(FDepthField& Field)
	{
		Field.FinestLevels.Reset();
		Field.NumFinestLevelsX = 0;
		Field.FinestLevelsShift = 0;
		if (Field.Levels.Num() < 2)
		{
			return;
		}

		const int32 NumCellsX = Field.Levels[0].NumX - 1;
		const int32 NumCellsY = Field.Levels[0].NumY - 1;

		int32 NumBlocksX = NumCellsX;
		int32 NumBlocksY = NumCellsY;
		while (static_cast<int64>(NumBlocksX) * NumBlocksY > MaxNumFinestLevelEntries)
		{
			++Field.FinestLevelsShift;
			NumBlocksX = ((NumCellsX - 1) >> Field.FinestLevelsShift) + 1;
			NumBlocksY = ((NumCellsY - 1) >> Field.FinestLevelsShift) + 1;
		}

		Field.NumFinestLevelsX = NumBlocksX;
		Field.FinestLevels.SetNumZeroed(NumBlocksX * NumBlocksY);

		// A cell of a level which has all four of its nodes is in the cell of the first level its first node is in. The levels go from the coarsest to the finest, so the finest is left.
		for (int32 LevelIndex = 1; LevelIndex < Field.Levels.Num(); ++LevelIndex)
		{
			const FLevel& Level = Field.Levels[LevelIndex];
			for (int32 RunIndex = 0; RunIndex < Level.Runs.Num(); ++RunIndex)
			{
				const FNodeRun& Run = Level.Runs[RunIndex];
				const int32 CellY = Level.RunRows[RunIndex] >> LevelIndex;
				const int32 FirstCellX = FMath::Max(Run.FirstX, 0) >> LevelIndex;
				const int32 LastCellX = FMath::Min(Run.LastX >> LevelIndex, NumCellsX - 1);
				if (CellY < NumCellsY && FirstCellX <= LastCellX)
				{
					const int32 BlockY = CellY >> Field.FinestLevelsShift;
					const int32 FirstBlockX = FirstCellX >> Field.FinestLevelsShift;
					const int32 LastBlockX = LastCellX >> Field.FinestLevelsShift;
					FMemory::Memset(Field.FinestLevels.GetData() + BlockY * NumBlocksX + FirstBlockX, static_cast<uint8>(LevelIndex), LastBlockX - FirstBlockX + 1);
				}
			}
		}
	}

	/** Solves the levels of the field from the points of the border. Returns false if the border has no interior. */
	bool BuildField(TConstArrayView<FVector> InBorderPoints, const FPCGSplineInteriorPoissonField::FParams& InParams, FDepthField& OutField)
	{
		OutField = FDepthField();

		TArray<FVector2D> Polygon;
		Polygon.Reserve(InBorderPoints.Num());

		FBox2D Bounds(ForceInit);
		for (const FVector& BorderPoint : InBorderPoints)
		{
			const FVector2D Point(BorderPoint);
			if (Polygon.IsEmpty() || !Point.Equals(Polygon.Last()))
			{
				Polygon.Add(Point);
				Bounds += Point;
			}
		}

		if (Polygon.Num() < 3 || !(Bounds.GetSize().GetMax() > UE_DOUBLE_SMALL_NUMBER) || InParams.MinNumCells <= 0)
		{
			return false;
		}

		// The area sizes the cells. The signed area of the border costs next to nothing, but is not the area inside of a border which crosses itself, so it is checked against
		// the first grid made with it.
		double Area = MeasureSignedAreaSize(Polygon, Bounds);
		bool bAreaIsChecked = false;
		if (!(Area > UE_DOUBLE_SMALL_NUMBER * Bounds.GetArea()))
		{
			Area = MeasureArea(Polygon, Bounds);
			bAreaIsChecked = true;
		}

		if (!(Area > 0.0))
		{
			return false;
		}

		// The perimeter skips the details of the border smaller than a cell of a first level of MinNumCells cells, which do not make the interior any thinner.
		const double Perimeter = MeasurePerimeter(Polygon, FMath::Sqrt(Area / InParams.MinNumCells));
		FBaseGrid Base = MakeBaseGrid(Bounds, Area, Perimeter, InParams.MinNumCells);

		const double MinCellSize = MinCellSizeOverSampleSpacing * InParams.SampleSpacing;

		auto GetBorderDistance = [](bool bLinked, float Distance)
		{
			return bLinked ? 1.0 : FMath::Clamp(static_cast<double>(Distance), MinBorderDistance, 1.0);
		};

		// Part of the diagonal of a node which comes from one axis. Where the border is closer than the next node on both sides, the two links to it are scaled
		// so that they stand for the second derivative on the uneven spacing.
		auto GetAxisDiagonal = [&GetBorderDistance](bool bLinkedBefore, float DistanceBefore, bool bLinkedAfter, float DistanceAfter)
		{
			const double Before = GetBorderDistance(bLinkedBefore, DistanceBefore);
			const double After = GetBorderDistance(bLinkedAfter, DistanceAfter);
			const double Scale = (!bLinkedBefore && !bLinkedAfter) ? 2.0 / (Before + After) : 1.0;
			return Scale * (1.0 / Before + 1.0 / After);
		};

		// Half of the width of a disc on the row this far from its center.
		auto GetHalfWidth = [](double DiscRadius, int32 RowOffset)
		{
			return FMath::FloorToInt32(FMath::Sqrt(FMath::Square(DiscRadius) - FMath::Square(static_cast<double>(RowOffset))));
		};

		// A node is deep when every node within the thin radius of it is inside of the border. The nodes close to a deep node are in a part of the interior
		// thick enough for a level, and the other nodes inside of the border are thin. The nodes are taken in a disc, so that the result does not depend
		// on how a part is turned, and close reaches far enough to cover the nodes in a right-angle corner of a thick part.
		const double CoverRadius = ThinRadius * UE_DOUBLE_SQRT_2 + 0.5;
		const int32 RadiusRows = FMath::FloorToInt32(ThinRadius);
		const int32 CoverRows = FMath::FloorToInt32(CoverRadius);

		// Rows around the ones a level covers which it takes to tell which of the nodes it covers are thin, and columns around the nodes it keeps.
		const int32 RowPadding = RadiusRows + CoverRows + 1;
		const int32 ColumnPadding = 2;

		const FIntervals NoIntervals;

		// Rows of the level being built which it covers, and the nodes of each of them it covers. Not used by the first level, which covers everything.
		FLineSet RegionRows;
		TArray<FIntervals> Region;

		auto GetRegionRow = [&RegionRows, &Region, &NoIntervals](int32 Y) -> const FIntervals&
		{
			const int32 Slot = RegionRows.FindSlot(Y);
			return Slot != INDEX_NONE ? Region[Slot] : NoIntervals;
		};

		// Rows and columns of the grid the level being built looks at: all of them for the first level, and for the others the ones around the part of the interior it covers.
		// What is known of a row is at its slot.
		FLineSet Rows;
		FLineSet Columns;

		auto GetRow = [&Rows, &NoIntervals](TConstArrayView<FIntervals> Table, int32 Y) -> const FIntervals&
		{
			const int32 Slot = Rows.FindSlot(Y);
			return Slot != INDEX_NONE ? Table[Slot] : NoIntervals;
		};

		FCrossings RowCrossings;
		FCrossings ColumnCrossings;
		FIntervals Scratch;
		FIntervals Covered;
		FIntervals Eroded;
		TArray<FIntervals> Inside;
		TArray<FIntervals> Thin;
		TArray<FIntervals> Deep;
		TArray<FIntervals> Solved;
		TArray<uint8> ColumnFlags;
		TArray<int32> ColumnCursors;
		TArray<FNodeRun> NearRuns;

		TArray<float> DistanceWest;
		TArray<float> DistanceEast;
		TArray<float> DistanceSouth;
		TArray<float> DistanceNorth;
		TArray<int32> South;
		TArray<int32> North;
		TArray<int32> Nodes;
		TArray<double> LinkEast;
		TArray<double> LinkNorth;
		TArray<double> Diagonal;
		TArray<double> RightHandSide;
		TArray<double> Solution;
		TArray<FVector2D> OutsideGradients;
		TArray<int32> NumNeighbors;
		TArray<int32> EdgeSteps;

		int32 NumSolvedNodes = 0;
		double MaxDepth = 0.0;

		for (int32 LevelIndex = 0; LevelIndex < MaxNumLevels; ++LevelIndex)
		{
			// Every level has the same origin and half the cell size of the level before, so that every other node of a level is a node of the level before.
			const int32 Scale = 1 << LevelIndex;
			const double CellSize = Base.CellSize / Scale;
			const FVector2D Origin = Base.Origin;
			const int32 NumX = (Base.NumX - 1) * Scale + 1;
			const int32 NumY = (Base.NumY - 1) * Scale + 1;
			if (LevelIndex > 0 && CellSize < MinCellSize)
			{
				break;
			}

			Rows.Reset();
			Columns.Reset();
			if (LevelIndex == 0)
			{
				Rows.AddSorted(0, NumY - 1);
				Columns.AddSorted(0, NumX - 1);
			}
			else
			{
				int32 FirstColumn = NumX;
				int32 LastColumn = INDEX_NONE;
				for (const FIntervals& Intervals : Region)
				{
					if (!Intervals.IsEmpty())
					{
						FirstColumn = FMath::Min(FirstColumn, Intervals[0].First);
						LastColumn = FMath::Max(LastColumn, Intervals.Last().Last);
					}
				}

				if (LastColumn == INDEX_NONE)
				{
					break;
				}

				for (const FInterval& Range : RegionRows.Ranges)
				{
					Rows.AddSorted(FMath::Max(Range.First - RowPadding, 0), FMath::Min(Range.Last + RowPadding, NumY - 1));
				}

				// The columns which have a node covered.
				ColumnFlags.Reset();
				ColumnFlags.SetNumZeroed(LastColumn - FirstColumn + 1);
				for (const FIntervals& Intervals : Region)
				{
					for (const FInterval& Interval : Intervals)
					{
						FMemory::Memset(ColumnFlags.GetData() + Interval.First - FirstColumn, 1, Interval.Last - Interval.First + 1);
					}
				}

				for (int32 Index = 0; Index < ColumnFlags.Num(); ++Index)
				{
					if (ColumnFlags[Index] != 0)
					{
						int32 LastIndex = Index;
						while (LastIndex + 1 < ColumnFlags.Num() && ColumnFlags[LastIndex + 1] != 0)
						{
							++LastIndex;
						}

						Columns.AddSorted(FMath::Max(FirstColumn + Index - ColumnPadding, 0), FMath::Min(FirstColumn + LastIndex + ColumnPadding, NumX - 1));
						Index = LastIndex;
					}
				}
			}

			Rows.Finish();
			Columns.Finish();

			FindCrossings(Polygon, /*Axis=*/0, Origin.Y, CellSize, Rows, RowCrossings);
			FindCrossings(Polygon, /*Axis=*/1, Origin.X, CellSize, Columns, ColumnCrossings);

			// When the signed area is not the area the first grid sees, the first level starts again with cells sized from the area measured on lines.
			if (!bAreaIsChecked)
			{
				bAreaIsChecked = true;

				const double GridArea = MeasureArea(RowCrossings, ColumnCrossings, CellSize);
				if (!(GridArea > 0.75 * Area && GridArea < 1.33 * Area))
				{
					Area = MeasureArea(Polygon, Bounds);
					if (!(Area > 0.0))
					{
						return false;
					}

					Base = MakeBaseGrid(Bounds, Area, Perimeter, InParams.MinNumCells);
					--LevelIndex;
					continue;
				}
			}

			// Nodes inside of the border, and the parts of the interior with at most one node across along a row or a column, which are thin for this level.
			// Where the interior goes between two nodes without containing any, those are the nodes on both sides. A node alone across the interior is thin too: no other node inside of the border gives the depth its shape across that part.
			Inside.Reset();
			Thin.Reset();
			Deep.Reset();
			Solved.Reset();
			Inside.SetNum(Rows.Num());
			Thin.SetNum(Rows.Num());
			Deep.SetNum(Rows.Num());
			Solved.SetNum(Rows.Num());

			for (int32 Slot = 0; Slot < Rows.Num(); ++Slot)
			{
				const TConstArrayView<double> Line = RowCrossings.GetLine(Slot);
				for (int32 CrossingIndex = 0; CrossingIndex + 1 < Line.Num(); CrossingIndex += 2)
				{
					const int32 FirstX = FMath::Max(FMath::FloorToInt32((Line[CrossingIndex] - Origin.X) / CellSize) + 1, 1);
					const int32 LastX = FMath::Min(FMath::CeilToInt32((Line[CrossingIndex + 1] - Origin.X) / CellSize) - 1, NumX - 2);
					if (FirstX <= LastX)
					{
						Inside[Slot].Add({ FirstX, LastX });
						if (FirstX == LastX)
						{
							Thin[Slot].Add({ FirstX, LastX });
						}
					}
					else
					{
						Thin[Slot].Add({ FirstX - 1, FirstX });
					}
				}
			}

			for (int32 ColumnSlot = 0; ColumnSlot < Columns.Num(); ++ColumnSlot)
			{
				const int32 X = Columns.Lines[ColumnSlot];
				const TConstArrayView<double> Line = ColumnCrossings.GetLine(ColumnSlot);
				for (int32 CrossingIndex = 0; CrossingIndex + 1 < Line.Num(); CrossingIndex += 2)
				{
					const int32 FirstY = FMath::Max(FMath::FloorToInt32((Line[CrossingIndex] - Origin.Y) / CellSize) + 1, 1);
					const int32 LastY = FMath::Min(FMath::CeilToInt32((Line[CrossingIndex + 1] - Origin.Y) / CellSize) - 1, NumY - 2);
					if (FirstY > LastY)
					{
						const int32 SlotBelow = Rows.FindSlot(FirstY - 1);
						const int32 SlotAbove = Rows.FindSlot(FirstY);
						if (SlotBelow != INDEX_NONE && SlotAbove != INDEX_NONE)
						{
							Thin[SlotBelow].Add({ X, X });
							Thin[SlotAbove].Add({ X, X });
						}
					}
					else if (FirstY == LastY)
					{
						const int32 SlotAt = Rows.FindSlot(FirstY);
						if (SlotAt != INDEX_NONE)
						{
							Thin[SlotAt].Add({ X, X });
						}
					}
				}
			}

			for (int32 Slot = 0; Slot < Rows.Num(); ++Slot)
			{
				const int32 Y = Rows.Lines[Slot];
				if (Y < RadiusRows || Y > NumY - 1 - RadiusRows)
				{
					continue;
				}

				FIntervals& RowDeep = Deep[Slot];
				for (int32 RowOffset = -RadiusRows; RowOffset <= RadiusRows; ++RowOffset)
				{
					const int32 HalfWidth = GetHalfWidth(ThinRadius, RowOffset);

					Eroded.Reset();
					for (const FInterval& Interval : GetRow(Inside, Y + RowOffset))
					{
						if (Interval.First + HalfWidth <= Interval.Last - HalfWidth)
						{
							Eroded.Add({ Interval.First + HalfWidth, Interval.Last - HalfWidth });
						}
					}

					if (RowOffset == -RadiusRows)
					{
						RowDeep = Eroded;
					}
					else
					{
						Intersect(RowDeep, Eroded, Scratch);
						RowDeep = Scratch;
					}

					if (RowDeep.IsEmpty())
					{
						break;
					}
				}
			}

			// Thin nodes, and the nodes this level solves: the ones inside of the border, in the part of it the level covers.
			for (int32 Slot = 0; Slot < Rows.Num(); ++Slot)
			{
				const int32 Y = Rows.Lines[Slot];

				const FIntervals* RegionRow = nullptr;
				if (LevelIndex > 0)
				{
					RegionRow = &GetRegionRow(Y);
					if (RegionRow->IsEmpty())
					{
						Thin[Slot].Reset();
						continue;
					}
				}

				Covered.Reset();
				for (int32 RowOffset = -CoverRows; RowOffset <= CoverRows; ++RowOffset)
				{
					const int32 HalfWidth = GetHalfWidth(CoverRadius, RowOffset);
					for (const FInterval& Interval : GetRow(Deep, Y + RowOffset))
					{
						Covered.Add({ Interval.First - HalfWidth, Interval.Last + HalfWidth });
					}
				}

				Normalize(Covered);
				Subtract(Inside[Slot], Covered, Scratch);
				Thin[Slot].Append(Scratch);
				Normalize(Thin[Slot]);

				if (RegionRow)
				{
					Intersect(Thin[Slot], *RegionRow, Scratch);
					Thin[Slot] = Scratch;
					Intersect(Inside[Slot], *RegionRow, Solved[Slot]);
				}
				else
				{
					Solved[Slot] = Inside[Slot];
				}
			}

			FLevel Level;
			Level.Origin = Origin;
			Level.CellSize = CellSize;
			Level.NumX = NumX;
			Level.NumY = NumY;

			// The nodes kept are the solved nodes and their eight neighbors: every node the solve, the gradient of a solved node or the interpolation in a cell with a solved node reads.
			int32 NumNodes = 0;
			Level.RowOffsets.SetNumUninitialized(NumY + 1);

			// Rows before this one have their offset.
			int32 NextRow = 0;

			for (int32 Slot = 0; Slot < Rows.Num(); ++Slot)
			{
				const int32 Y = Rows.Lines[Slot];
				const int32 FirstRowRun = Level.Runs.Num();
				for (; NextRow <= Y; ++NextRow)
				{
					Level.RowOffsets[NextRow] = FirstRowRun;
				}

				NearRuns.Reset();
				for (int32 NearY = Y - 1; NearY <= Y + 1; ++NearY)
				{
					for (const FInterval& Interval : GetRow(Solved, NearY))
					{
						FNodeRun& NearRun = NearRuns.AddDefaulted_GetRef();
						NearRun.FirstX = Interval.First - 1;
						NearRun.LastX = Interval.Last + 1;
					}
				}

				NearRuns.Sort([](const FNodeRun& A, const FNodeRun& B)
				{
					return A.FirstX < B.FirstX;
				});

				for (const FNodeRun& NearRun : NearRuns)
				{
					if (Level.Runs.Num() > FirstRowRun && NearRun.FirstX <= Level.Runs.Last().LastX + 1)
					{
						Level.Runs.Last().LastX = FMath::Max(Level.Runs.Last().LastX, NearRun.LastX);
					}
					else
					{
						Level.Runs.Add(NearRun);
					}
				}

				for (int32 RunIndex = FirstRowRun; RunIndex < Level.Runs.Num(); ++RunIndex)
				{
					FNodeRun& Run = Level.Runs[RunIndex];
					Run.FirstNode = NumNodes;
					NumNodes += Run.LastX - Run.FirstX + 1;
					Level.RunRows.Add(Y);
				}
			}

			for (; NextRow <= NumY; ++NextRow)
			{
				Level.RowOffsets[NextRow] = Level.Runs.Num();
			}

			if (NumNodes == 0 || NumSolvedNodes + NumNodes > MaxNumNodes)
			{
				break;
			}

			// What every node kept is, how far the border is from it in each direction, in cells, and the node below and above it. The distances are only meaningful
			// on the nodes inside of the border, and larger than 1 when the next node is inside too.
			Fill(Level.Kinds, ENodeKind::Outside, NumNodes);
			Fill(DistanceWest, 1.0f, NumNodes);
			Fill(DistanceEast, 1.0f, NumNodes);
			Fill(DistanceSouth, 1.0f, NumNodes);
			Fill(DistanceNorth, 1.0f, NumNodes);
			Fill(South, static_cast<int32>(INDEX_NONE), NumNodes);
			Fill(North, static_cast<int32>(INDEX_NONE), NumNodes);
			Fill(Level.Depths, 0.0, NumNodes);
			Fill(Level.Gradients, FVector2D::ZeroVector, NumNodes);
			Nodes.Reset();

			// The runs of a row and of the row above it are both in order, so the nodes above and below each other are found by going along the two rows together.
			for (int32 Slot = 0; Slot < Rows.Num(); ++Slot)
			{
				const int32 Y = Rows.Lines[Slot];
				if (Y + 1 >= NumY)
				{
					continue;
				}

				int32 UpperRunIndex = Level.RowOffsets[Y + 1];
				const int32 UpperRunEnd = Level.RowOffsets[Y + 2];
				for (int32 RunIndex = Level.RowOffsets[Y]; RunIndex < Level.RowOffsets[Y + 1]; ++RunIndex)
				{
					const FNodeRun& Run = Level.Runs[RunIndex];
					while (UpperRunIndex < UpperRunEnd && Level.Runs[UpperRunIndex].LastX < Run.FirstX)
					{
						++UpperRunIndex;
					}

					for (int32 UpperIndex = UpperRunIndex; UpperIndex < UpperRunEnd && Level.Runs[UpperIndex].FirstX <= Run.LastX; ++UpperIndex)
					{
						const FNodeRun& UpperRun = Level.Runs[UpperIndex];
						const int32 FirstX = FMath::Max(Run.FirstX, UpperRun.FirstX);
						const int32 LastX = FMath::Min(Run.LastX, UpperRun.LastX);
						int32 Node = Run.FirstNode + FirstX - Run.FirstX;
						int32 UpperNode = UpperRun.FirstNode + FirstX - UpperRun.FirstX;
						for (int32 X = FirstX; X <= LastX; ++X, ++Node, ++UpperNode)
						{
							North[Node] = UpperNode;
							South[UpperNode] = Node;
						}
					}
				}
			}

			// The rows are gone through from the bottom, so every column remembers which of its crossings the last row got to.
			ColumnCursors.Reset();
			ColumnCursors.SetNumZeroed(Columns.Num());

			for (int32 Slot = 0; Slot < Rows.Num(); ++Slot)
			{
				const int32 Y = Rows.Lines[Slot];
				if (Y < 1 || Y > NumY - 2)
				{
					continue;
				}

				const TConstArrayView<double> RowLine = RowCrossings.GetLine(Slot);
				const FIntervals& RowSolved = Solved[Slot];

				// Along the row, the part of the interior, the range of columns and the interval of solved nodes the node is in or before only move forward.
				int32 CrossingIndex = 0;
				int32 ColumnRangeIndex = 0;
				int32 SolvedIndex = 0;
				double RowStart = 0.0;
				double RowEnd = -1.0;

				for (int32 RunIndex = Level.RowOffsets[Y]; RunIndex < Level.RowOffsets[Y + 1]; ++RunIndex)
				{
					const FNodeRun& Run = Level.Runs[RunIndex];
					for (int32 X = FMath::Max(Run.FirstX, 1); X <= FMath::Min(Run.LastX, NumX - 2); ++X)
					{
						// A node is inside of the border when the border is on both sides of it along its row and along its column. The two only disagree for a node on the border.
						while (!(RowEnd > X) && CrossingIndex + 1 < RowLine.Num())
						{
							RowStart = (RowLine[CrossingIndex] - Origin.X) / CellSize;
							RowEnd = (RowLine[CrossingIndex + 1] - Origin.X) / CellSize;
							CrossingIndex += 2;
						}

						if (!(RowStart < X && RowEnd > X))
						{
							continue;
						}

						while (ColumnRangeIndex < Columns.Ranges.Num() && Columns.Ranges[ColumnRangeIndex].Last < X)
						{
							++ColumnRangeIndex;
						}

						if (ColumnRangeIndex == Columns.Ranges.Num() || Columns.Ranges[ColumnRangeIndex].First > X)
						{
							continue;
						}

						const int32 ColumnSlot = Columns.FirstSlots[ColumnRangeIndex] + X - Columns.Ranges[ColumnRangeIndex].First;
						const TConstArrayView<double> ColumnLine = ColumnCrossings.GetLine(ColumnSlot);
						int32& ColumnCursor = ColumnCursors[ColumnSlot];
						while (ColumnCursor + 1 < ColumnLine.Num() && !((ColumnLine[ColumnCursor + 1] - Origin.Y) / CellSize > Y))
						{
							ColumnCursor += 2;
						}

						if (ColumnCursor + 1 >= ColumnLine.Num())
						{
							continue;
						}

						const double ColumnStart = (ColumnLine[ColumnCursor] - Origin.Y) / CellSize;
						const double ColumnEnd = (ColumnLine[ColumnCursor + 1] - Origin.Y) / CellSize;
						if (!(ColumnStart < Y))
						{
							continue;
						}

						const int32 Node = Run.FirstNode + X - Run.FirstX;
						DistanceWest[Node] = static_cast<float>(X - RowStart);
						DistanceEast[Node] = static_cast<float>(RowEnd - X);
						DistanceSouth[Node] = static_cast<float>(Y - ColumnStart);
						DistanceNorth[Node] = static_cast<float>(ColumnEnd - Y);

						while (SolvedIndex < RowSolved.Num() && RowSolved[SolvedIndex].Last < X)
						{
							++SolvedIndex;
						}

						if (SolvedIndex < RowSolved.Num() && RowSolved[SolvedIndex].First <= X)
						{
							Level.Kinds[Node] = ENodeKind::Solved;
							Nodes.Add(Node);
						}
						else
						{
							Level.Kinds[Node] = ENodeKind::Given;
							Level.Depths[Node] = FindDepth(OutField.Levels, Origin + FVector2D(X, Y) * CellSize);
						}
					}
				}
			}

			if (Nodes.IsEmpty())
			{
				break;
			}

			// Five-point Laplacian, kept symmetric: two nodes inside of the border are linked with a weight of -1, and a node whose neighbor is outside of the border is tied
			// to a zero depth on the border, at the distance the border actually is. A given node is tied to the solved nodes next to it like a solved one, and its depth
			// goes to their right-hand side.
			Fill(LinkEast, 0.0, NumNodes);
			Fill(LinkNorth, 0.0, NumNodes);
			Fill(Diagonal, 0.0, NumNodes);
			Fill(RightHandSide, 0.0, NumNodes);

			const TArray<ENodeKind>& Kinds = Level.Kinds;
			auto AreLinked = [&Kinds](int32 Node, float Distance, int32 NextNode, float NextDistance)
			{
				return Kinds[Node] != ENodeKind::Outside && Kinds[NextNode] != ENodeKind::Outside
					&& (Kinds[Node] == ENodeKind::Solved || Kinds[NextNode] == ENodeKind::Solved)
					&& Distance > 1.0f && NextDistance > 1.0f;
			};

			for (const FNodeRun& Run : Level.Runs)
			{
				for (int32 X = Run.FirstX; X <= Run.LastX; ++X)
				{
					const int32 Node = Run.FirstNode + X - Run.FirstX;
					if (X < Run.LastX && AreLinked(Node, DistanceEast[Node], Node + 1, DistanceWest[Node + 1]))
					{
						LinkEast[Node] = -1.0;
					}

					if (North[Node] != INDEX_NONE && AreLinked(Node, DistanceNorth[Node], North[Node], DistanceSouth[North[Node]]))
					{
						LinkNorth[Node] = -1.0;
					}
				}
			}

			// The depth is solved in cells, where the right-hand side of a node without a given neighbor is 1.
			const double DepthScale = FMath::Square(CellSize);
			for (int32 Node : Nodes)
			{
				const int32 SouthNode = South[Node];
				const int32 NorthNode = North[Node];

				Diagonal[Node] = GetAxisDiagonal(LinkEast[Node - 1] != 0.0, DistanceWest[Node], LinkEast[Node] != 0.0, DistanceEast[Node])
					+ GetAxisDiagonal(LinkNorth[SouthNode] != 0.0, DistanceSouth[Node], LinkNorth[Node] != 0.0, DistanceNorth[Node]);

				// The depth of the given nodes is zero in the solution, so the links to them only count here.
				RightHandSide[Node] = 1.0
					- (LinkEast[Node - 1] * Level.Depths[Node - 1] + LinkEast[Node] * Level.Depths[Node + 1]
					+ LinkNorth[SouthNode] * Level.Depths[SouthNode] + LinkNorth[Node] * Level.Depths[NorthNode]) / DepthScale;
			}

			Solve(NumNodes, Nodes, South, North, LinkEast, LinkNorth, Diagonal, RightHandSide, Solution);
			NumSolvedNodes += Nodes.Num();

			for (int32 Node : Nodes)
			{
				Level.Depths[Node] = FMath::Max(Solution[Node], 0.0) * DepthScale;
				MaxDepth = FMath::Max(MaxDepth, Level.Depths[Node]);
			}

			// Slope of the parabola through a node and its two neighbors along an axis, at the node. A neighbor outside of the border is replaced by the border itself,
			// where the depth is zero.
			auto GetSlope = [CellSize](double DepthBefore, double DistanceBefore, double Depth, double DepthAfter, double DistanceAfter)
			{
				return (DepthAfter * FMath::Square(DistanceBefore) - DepthBefore * FMath::Square(DistanceAfter) + Depth * (FMath::Square(DistanceAfter) - FMath::Square(DistanceBefore)))
					/ (DistanceBefore * DistanceAfter * (DistanceBefore + DistanceAfter) * CellSize);
			};

			for (int32 Node : Nodes)
			{
				const int32 SouthNode = South[Node];
				const int32 NorthNode = North[Node];

				const bool bLinkedWest = LinkEast[Node - 1] != 0.0;
				const bool bLinkedEast = LinkEast[Node] != 0.0;
				const bool bLinkedSouth = LinkNorth[SouthNode] != 0.0;
				const bool bLinkedNorth = LinkNorth[Node] != 0.0;

				const double DepthWest = bLinkedWest ? Level.Depths[Node - 1] : 0.0;
				const double DepthEast = bLinkedEast ? Level.Depths[Node + 1] : 0.0;
				const double DepthSouth = bLinkedSouth ? Level.Depths[SouthNode] : 0.0;
				const double DepthNorth = bLinkedNorth ? Level.Depths[NorthNode] : 0.0;

				Level.Gradients[Node].X = GetSlope(DepthWest, GetBorderDistance(bLinkedWest, DistanceWest[Node]), Level.Depths[Node], DepthEast, GetBorderDistance(bLinkedEast, DistanceEast[Node]));
				Level.Gradients[Node].Y = GetSlope(DepthSouth, GetBorderDistance(bLinkedSouth, DistanceSouth[Node]), Level.Depths[Node], DepthNorth, GetBorderDistance(bLinkedNorth, DistanceNorth[Node]));
			}

			// The nodes around the solved ones take the gradient of the solved nodes next to them, so that the gradient interpolated in a cell crossed by the border is not pulled towards zero.
			Fill(OutsideGradients, FVector2D::ZeroVector, NumNodes);
			Fill(NumNeighbors, 0, NumNodes);

			for (int32 Node : Nodes)
			{
				for (int32 RowNode : { South[Node], Node, North[Node] })
				{
					for (int32 Neighbor = RowNode - 1; Neighbor <= RowNode + 1; ++Neighbor)
					{
						if (Kinds[Neighbor] != ENodeKind::Solved)
						{
							OutsideGradients[Neighbor] += Level.Gradients[Node];
							++NumNeighbors[Neighbor];
						}
					}
				}
			}

			for (int32 Node = 0; Node < NumNodes; ++Node)
			{
				if (NumNeighbors[Node] > 0)
				{
					Level.Gradients[Node] = OutsideGradients[Node] / NumNeighbors[Node];
				}
			}

			if (LevelIndex > 0)
			{
				// Steps from every solved node to the closest node taken from a coarser level, where a step goes to any of the eight nodes around a node. They are counted up to
				// where the share of the level is 1.
				constexpr int32 MaxNumSteps = BlendWidth + 1;

				EdgeSteps.SetNumUninitialized(NumNodes, EAllowShrinking::No);
				for (int32 Node = 0; Node < NumNodes; ++Node)
				{
					EdgeSteps[Node] = (Kinds[Node] == ENodeKind::Given) ? 0 : MaxNumSteps;
				}

				for (int32 NumSteps = 1; NumSteps < MaxNumSteps; ++NumSteps)
				{
					for (int32 Node : Nodes)
					{
						if (EdgeSteps[Node] != MaxNumSteps)
						{
							continue;
						}

						for (int32 RowNode : { South[Node], Node, North[Node] })
						{
							for (int32 Neighbor = RowNode - 1; Neighbor <= RowNode + 1; ++Neighbor)
							{
								if (EdgeSteps[Neighbor] == NumSteps - 1)
								{
									EdgeSteps[Node] = NumSteps;
								}
							}
						}
					}
				}

				// A cell with a node taken from a coarser level is not read, so the first cells which are read have the solved nodes one step from those nodes on their side,
				// where the share starts from 0.
				Fill(Level.Shares, 1.0f, NumNodes);
				for (int32 Node : Nodes)
				{
					Level.Shares[Node] = static_cast<float>(EdgeSteps[Node] - 1) / BlendWidth;
				}

				// The nodes outside of the border take the smallest share of the solved nodes around them, so that the share interpolated in a cell crossed by the border is not pulled towards 1.
				for (int32 Node : Nodes)
				{
					for (int32 RowNode : { South[Node], Node, North[Node] })
					{
						for (int32 Neighbor = RowNode - 1; Neighbor <= RowNode + 1; ++Neighbor)
						{
							if (Kinds[Neighbor] == ENodeKind::Outside)
							{
								Level.Shares[Neighbor] = FMath::Min(Level.Shares[Neighbor], Level.Shares[Node]);
							}
						}
					}
				}
			}

			OutField.Levels.Add(MoveTemp(Level));

			// The next level covers the thin parts of this one and a margin around them.
			const int32 NextNumX = (Base.NumX - 1) * Scale * 2 + 1;
			const int32 NextNumY = (Base.NumY - 1) * Scale * 2 + 1;

			FLineSet NextRegionRows;
			for (int32 Slot = 0; Slot < Rows.Num(); ++Slot)
			{
				if (!Thin[Slot].IsEmpty())
				{
					const int32 Y = Rows.Lines[Slot];
					NextRegionRows.AddSorted(FMath::Max(2 * (Y - LevelMargin), 0), FMath::Min(2 * (Y + LevelMargin), NextNumY - 1));
				}
			}

			if (NextRegionRows.Ranges.IsEmpty())
			{
				break;
			}

			NextRegionRows.Finish();

			TArray<FIntervals> NextRegion;
			NextRegion.SetNum(NextRegionRows.Num());
			for (int32 Slot = 0; Slot < Rows.Num(); ++Slot)
			{
				if (Thin[Slot].IsEmpty())
				{
					continue;
				}

				const int32 Y = Rows.Lines[Slot];
				const int32 FirstNextY = FMath::Max(2 * (Y - LevelMargin), 0);
				const int32 LastNextY = FMath::Min(2 * (Y + LevelMargin), NextNumY - 1);
				const int32 FirstNextSlot = NextRegionRows.FindSlot(FirstNextY);

				for (const FInterval& Interval : Thin[Slot])
				{
					const FInterval NextInterval = { FMath::Max(2 * (Interval.First - LevelMargin), 0), FMath::Min(2 * (Interval.Last + LevelMargin), NextNumX - 1) };
					for (int32 NextY = FirstNextY; NextY <= LastNextY; ++NextY)
					{
						NextRegion[FirstNextSlot + NextY - FirstNextY].Add(NextInterval);
					}
				}
			}

			for (FIntervals& Intervals : NextRegion)
			{
				Normalize(Intervals);
			}

			RegionRows = MoveTemp(NextRegionRows);
			Region = MoveTemp(NextRegion);
		}

		if (OutField.Levels.IsEmpty())
		{
			return false;
		}

		BuildLevelIndex(OutField);

		return MaxDepth > 0.0;
	}
}

struct FPCGSplineInteriorPoissonField::FState
{
	PCGSplineInteriorPoissonField::FDepthField Field;
	bool bHasInterior = false;
};

void FPCGSplineInteriorPoissonField::Initialize(TConstArrayView<FVector> InBorderPoints, const FParams& InParams)
{
	TSharedRef<FState> NewState = MakeShared<FState>();
	NewState->bHasInterior = PCGSplineInteriorPoissonField::BuildField(InBorderPoints, InParams, NewState->Field);
	State = NewState;
}

bool FPCGSplineInteriorPoissonField::FindFalloff(const FVector2D& InLocation, double& OutFalloff) const
{
	if (!State.IsValid() || !State->bHasInterior)
	{
		return false;
	}

	OutFalloff = PCGSplineInteriorPoissonField::FindFalloff(State->Field, InLocation);
	return true;
}
