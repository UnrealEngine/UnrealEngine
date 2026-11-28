// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/BitArray.h"
#include "CoreTypes.h"
#include "Math/Box.h"
#include "Math/IntVector.h"
#include "Math/Sphere.h"
#include "Math/Vector.h"

namespace UE::MeshPaintingGpu
{
	/**
	 * Maps the cells of a uniform world grid to the tiles of a paint texture that have a reachable texel inside the cell.
	 * A per tile bounding box is useless on a fragmented UV layout where a tile holds many small islands spread over the mesh,
	 * while a cell only lists the tiles that really have a texel in it.
	 * Culling is loose and never lossy: every tile with a texel inside a sphere is returned, a few extra tiles near it may be.
	 */
	class FMeshPaintTileGrid
	{
	public:
		class FBuilder
		{
		public:
			/**
			 * InBounds must contain every position that is added.
			 * InNumReachableTiles sizes the cells, so the cell count follows the amount of texture that can be painted.
			 */
			FBuilder(FBox3f const& InBounds, const int32 InNumTiles, const int32 InNumReachableTiles);

			/** The positions of the reachable texels of one tile. Call once per tile that has any. */
			void AddTile(const int32 InTile, TConstArrayView<FVector3f> InPositions);

			[[nodiscard]] FMeshPaintTileGrid Build();

		private:
			FBox3f Bounds;
			FVector3f CellSize = FVector3f::OneVector;
			FIntVector NumCells = FIntVector(1, 1, 1);
			int32 NumTiles = 0;
			/** One entry per distinct (cell, tile) pair, in the order the tiles were added. */
			TArray<uint32> EntryCells;
			TArray<uint32> EntryTiles;
			/** The cells of the tile being added, kept to avoid an allocation per tile. */
			TArray<uint32> ScratchCells;
		};

		/**
		 * Cell boxes are grown by this fraction of a cell on every side before the sphere test, so float rounding at a cell
		 * border never drops a tile.
		 */
		static constexpr float CellPaddingFraction = 1.e-3f;

		/**
		 * Sets the bit of every tile that has a texel in a cell touched by any sphere. InOutTiles has GetNumTiles() bits.
		 * A sphere costs at most the smaller of the cells in its range and the non empty cells, so a large brush on a large
		 * grid doesn't pay for the empty cells around a surface.
		 */
		void FindTiles(TConstArrayView<FSphere3f> InSpheres, TBitArray<>& InOutTiles) const;

		/**
		 * How many cells FindTiles walks for the spheres, an upper bound on the cells it tests against them: the range walk
		 * skips empty cells before the test. For tests and logging.
		 */
		int64 CountCellsVisited(TConstArrayView<FSphere3f> InSpheres) const;

		int32 GetNumTiles() const
		{
			return NumTiles;
		}

		/** For tests and logging. */
		int32 GetNumNonEmptyCells() const
		{
			return NonEmptyCells.Num();
		}

		FIntVector GetNumCells() const
		{
			return NumCells;
		}

		FVector3f GetCellSize() const
		{
			return CellSize;
		}

		/** How far cell boxes are grown on every side before the sphere test. For tests and logging. */
		float GetCellPadding() const
		{
			return CellSize.X * CellPaddingFraction;
		}

		uint64 GetMemorySize() const;

	private:
		/** The clamped range of cells a sphere can touch. False when the sphere misses the grid. */
		bool GetCellRange(FSphere3f const& InSphere, FIntVector& OutMin, FIntVector& OutMax) const;

		/** Whether the query walks the non empty cells rather than the range, which visits fewer cells. */
		bool ShouldWalkNonEmptyCells(FIntVector const& InMin, FIntVector const& InMax) const;

		/** The sphere against the padded box of the cell. */
		bool DoesSphereTouchCell(FSphere3f const& InSphere, FIntVector const& InCell) const;

		void AddCellTiles(const int32 InCell, TBitArray<>& InOutTiles) const;

		FBox3f Bounds;
		FVector3f CellSize = FVector3f::OneVector;
		FIntVector NumCells = FIntVector(1, 1, 1);
		int32 NumTiles = 0;
		/** The cells that hold any tile, in index order. */
		TArray<uint32> NonEmptyCells;
		/** NumCells.X * NumCells.Y * NumCells.Z + 1 offsets into CellTiles. */
		TArray<uint32> CellOffsets;
		/** The tiles of each cell, one entry per tile. */
		TArray<uint32> CellTiles;
	};
}
