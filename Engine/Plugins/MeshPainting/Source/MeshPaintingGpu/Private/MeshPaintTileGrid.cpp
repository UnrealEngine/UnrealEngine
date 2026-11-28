// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPaintTileGrid.h"

#include "Math/UnrealMathUtility.h"

namespace UE::MeshPaintingGpu
{
	namespace Private
	{
		constexpr int32 MinCellsAlongLongestAxis = 8;
		constexpr int32 MaxCellsAlongLongestAxis = 128;

		/** Clamped in float first, so a position far outside the grid can't overflow the int conversion. */
		static int32 GetCellIndex(const float InPosition, const float InMin, const float InCellSize, const int32 InNumCells)
		{
			const float Cell = FMath::FloorToFloat((InPosition - InMin) / InCellSize);
			return static_cast<int32>(FMath::Clamp(Cell, 0.0f, static_cast<float>(InNumCells - 1)));
		}

		static int64 CountRangeCells(FIntVector const& InMin, FIntVector const& InMax)
		{
			return static_cast<int64>(InMax.X - InMin.X + 1) * (InMax.Y - InMin.Y + 1) * (InMax.Z - InMin.Z + 1);
		}
	}

	FMeshPaintTileGrid::FBuilder::FBuilder(FBox3f const& InBounds, const int32 InNumTiles, const int32 InNumReachableTiles)
		: Bounds(InBounds)
		, NumTiles(InNumTiles)
	{
		const FVector3f Extent = InBounds.Max - InBounds.Min;
		const float LongestExtent = FMath::Max3(Extent.X, Extent.Y, Extent.Z);
		const int32 CellsAlongLongestAxis = FMath::Clamp(
			FMath::CeilToInt(FMath::Sqrt(static_cast<float>(FMath::Max(InNumReachableTiles, 0)))),
			Private::MinCellsAlongLongestAxis,
			Private::MaxCellsAlongLongestAxis);

		// Relative to the bounds, with no absolute floor: a mesh authored very small and scaled up by its component still
		// gets its cells. Only a bounds with no extent at all needs some nonzero size to divide by.
		const float Size = (LongestExtent > 0.0f) ? (LongestExtent / static_cast<float>(CellsAlongLongestAxis)) : 1.0f;
		CellSize = FVector3f(Size);
		NumCells = FIntVector(
			FMath::Max(1, FMath::CeilToInt(Extent.X / Size)),
			FMath::Max(1, FMath::CeilToInt(Extent.Y / Size)),
			FMath::Max(1, FMath::CeilToInt(Extent.Z / Size)));
	}

	void FMeshPaintTileGrid::FBuilder::AddTile(const int32 InTile, TConstArrayView<FVector3f> InPositions)
	{
		if (!ensure(InTile >= 0 && InTile < NumTiles))
		{
			return;
		}

		ScratchCells.Reset();
		for (FVector3f const& Position : InPositions)
		{
			const int32 X = Private::GetCellIndex(Position.X, Bounds.Min.X, CellSize.X, NumCells.X);
			const int32 Y = Private::GetCellIndex(Position.Y, Bounds.Min.Y, CellSize.Y, NumCells.Y);
			const int32 Z = Private::GetCellIndex(Position.Z, Bounds.Min.Z, CellSize.Z, NumCells.Z);
			ScratchCells.Add(static_cast<uint32>((Z * NumCells.Y + Y) * NumCells.X + X));
		}

		ScratchCells.Sort();
		uint32 PreviousCell = MAX_uint32;
		for (const uint32 Cell : ScratchCells)
		{
			if (Cell == PreviousCell)
			{
				continue;
			}
			PreviousCell = Cell;
			EntryCells.Add(Cell);
			EntryTiles.Add(static_cast<uint32>(InTile));
		}
	}

	FMeshPaintTileGrid FMeshPaintTileGrid::FBuilder::Build()
	{
		FMeshPaintTileGrid Grid;
		Grid.Bounds = Bounds;
		Grid.CellSize = CellSize;
		Grid.NumCells = NumCells;
		Grid.NumTiles = NumTiles;

		const int32 TotalCells = NumCells.X * NumCells.Y * NumCells.Z;
		Grid.CellOffsets.SetNumZeroed(TotalCells + 1);
		for (const uint32 Cell : EntryCells)
		{
			++Grid.CellOffsets[Cell + 1];
		}
		for (int32 Cell = 0; Cell < TotalCells; ++Cell)
		{
			if (Grid.CellOffsets[Cell + 1] != 0)
			{
				Grid.NonEmptyCells.Add(static_cast<uint32>(Cell));
			}
			Grid.CellOffsets[Cell + 1] += Grid.CellOffsets[Cell];
		}

		// A counting sort keeps the tiles of a cell in the order they were added.
		Grid.CellTiles.SetNumUninitialized(EntryCells.Num());
		TArray<uint32> Cursors(Grid.CellOffsets.GetData(), TotalCells);
		for (int32 Entry = 0; Entry < EntryCells.Num(); ++Entry)
		{
			Grid.CellTiles[Cursors[EntryCells[Entry]]++] = EntryTiles[Entry];
		}
		return Grid;
	}

	bool FMeshPaintTileGrid::GetCellRange(FSphere3f const& InSphere, FIntVector& OutMin, FIntVector& OutMax) const
	{
		const float PaddedRadius = InSphere.W + GetCellPadding();
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const float Origin = Bounds.Min[Axis];
			const float Size = CellSize[Axis];
			const float Last = static_cast<float>(NumCells[Axis] - 1);
			// Relative to the grid first: subtracting a small radius from a large coordinate would round it away.
			const float Centre = InSphere.Center[Axis] - Origin;
			const float Low = FMath::FloorToFloat((Centre - PaddedRadius) / Size);
			const float High = FMath::FloorToFloat((Centre + PaddedRadius) / Size);
			if (High < 0.0f || Low > Last)
			{
				return false;
			}
			OutMin[Axis] = static_cast<int32>(FMath::Max(Low, 0.0f));
			OutMax[Axis] = static_cast<int32>(FMath::Min(High, Last));
		}
		return true;
	}

	bool FMeshPaintTileGrid::ShouldWalkNonEmptyCells(FIntVector const& InMin, FIntVector const& InMax) const
	{
		return Private::CountRangeCells(InMin, InMax) > NonEmptyCells.Num();
	}

	bool FMeshPaintTileGrid::DoesSphereTouchCell(FSphere3f const& InSphere, FIntVector const& InCell) const
	{
		// Relative to the grid, as the cell of a texel is. In mesh space a bounds far from the local origin would round the
		// box and the padding to a float step of the coordinates.
		const FVector3f PaddingVector(GetCellPadding());
		const FVector3f CellBoxMin = FVector3f(InCell.X * CellSize.X, InCell.Y * CellSize.Y, InCell.Z * CellSize.Z) - PaddingVector;
		const FBox3f CellBox(CellBoxMin, CellBoxMin + CellSize + PaddingVector * 2.0f);
		return FMath::SphereAABBIntersection(InSphere.Center - Bounds.Min, FMath::Square(InSphere.W), CellBox);
	}

	void FMeshPaintTileGrid::AddCellTiles(const int32 InCell, TBitArray<>& InOutTiles) const
	{
		for (uint32 Index = CellOffsets[InCell]; Index < CellOffsets[InCell + 1]; ++Index)
		{
			InOutTiles[CellTiles[Index]] = true;
		}
	}

	void FMeshPaintTileGrid::FindTiles(TConstArrayView<FSphere3f> InSpheres, TBitArray<>& InOutTiles) const
	{
		if (!ensure(InOutTiles.Num() == NumTiles) || CellOffsets.IsEmpty())
		{
			return;
		}

		for (FSphere3f const& Sphere : InSpheres)
		{
			FIntVector CellMin;
			FIntVector CellMax;
			if (!GetCellRange(Sphere, CellMin, CellMax))
			{
				continue;
			}

			if (ShouldWalkNonEmptyCells(CellMin, CellMax))
			{
				// The same cells as the range walk below, minus the empty ones, which add no tile.
				for (const uint32 Cell : NonEmptyCells)
				{
					const int32 CellIndex = static_cast<int32>(Cell);
					const FIntVector CellCoord(CellIndex % NumCells.X, (CellIndex / NumCells.X) % NumCells.Y, CellIndex / (NumCells.X * NumCells.Y));
					if (CellCoord.X < CellMin.X || CellCoord.X > CellMax.X || CellCoord.Y < CellMin.Y || CellCoord.Y > CellMax.Y
						|| CellCoord.Z < CellMin.Z || CellCoord.Z > CellMax.Z || !DoesSphereTouchCell(Sphere, CellCoord))
					{
						continue;
					}
					AddCellTiles(CellIndex, InOutTiles);
				}
				continue;
			}

			for (int32 Z = CellMin.Z; Z <= CellMax.Z; ++Z)
			{
				for (int32 Y = CellMin.Y; Y <= CellMax.Y; ++Y)
				{
					for (int32 X = CellMin.X; X <= CellMax.X; ++X)
					{
						const int32 CellIndex = (Z * NumCells.Y + Y) * NumCells.X + X;
						// A mesh is a surface, so most cells of a range are empty. Skipping them before the box test keeps the
						// cost near the non empty cells of the range.
						if (CellOffsets[CellIndex] == CellOffsets[CellIndex + 1])
						{
							continue;
						}
						if (DoesSphereTouchCell(Sphere, FIntVector(X, Y, Z)))
						{
							AddCellTiles(CellIndex, InOutTiles);
						}
					}
				}
			}
		}
	}

	int64 FMeshPaintTileGrid::CountCellsVisited(TConstArrayView<FSphere3f> InSpheres) const
	{
		if (CellOffsets.IsEmpty())
		{
			return 0;
		}

		int64 NumVisited = 0;
		for (FSphere3f const& Sphere : InSpheres)
		{
			FIntVector CellMin;
			FIntVector CellMax;
			if (!GetCellRange(Sphere, CellMin, CellMax))
			{
				continue;
			}
			NumVisited += ShouldWalkNonEmptyCells(CellMin, CellMax) ? NonEmptyCells.Num() : Private::CountRangeCells(CellMin, CellMax);
		}
		return NumVisited;
	}

	uint64 FMeshPaintTileGrid::GetMemorySize() const
	{
		return static_cast<uint64>(CellOffsets.Num() + CellTiles.Num() + NonEmptyCells.Num()) * sizeof(uint32);
	}
}
