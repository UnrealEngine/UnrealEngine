// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	 * Maps the cells of a coarse uniform grid to the items that have a surface point inside the cell.
	 * Culling is loose and never lossy: every item with a point inside a sphere is returned, others near it may be.
	 * The GPU is used for fine culling, so here we don't expect high cell counts.
	 * A query walks them all once per batch without any additional accleration structure.
	 */
	class FMeshPaintCullGrid
	{
	public:
		class FBuilder
		{
		public:
			/**
			 * InBounds must contain every position that is added.
			 * InNumReachableItems sizes the cells, so the cell count follows the amount of surface that can be painted.
			 */
			FBuilder(FBox3f const& InBounds, const int32 InNumItems, const int32 InNumReachableItems);

			/** Some of the positions of one item. Can be called several times per item, from one thread. */
			void AddItem(const int32 InItem, TConstArrayView<FVector3f> InPositions);

			/** The cell of a position, for callers that gather the cells of an item themselves. */
			uint32 GetCell(FVector3f const& InPosition) const;

			/** The item has a point in each of the cells. Cells can repeat, and the call can repeat for an item. */
			void AddItemCells(const int32 InItem, TConstArrayView<uint32> InCells);

			[[nodiscard]] FMeshPaintCullGrid Build();

		private:
			FBox3f Bounds;
			FVector3f CellSize = FVector3f::OneVector;
			FIntVector NumCells = FIntVector(1, 1, 1);
			int32 NumItems = 0;
			/** (cell, item) pairs packed with the cell in the high half. Repeats are removed by Build. */
			TArray<uint64> Entries;
		};

		/** Fewest and most cells along the longest axis of the bounds. */
		static constexpr int32 MinCellsAlongLongestAxis = 8;
		static constexpr int32 MaxCellsAlongLongestAxis = 32;

		/** Cell boxes are grown by this fraction of a cell on every side before the sphere test, so float rounding at a cell border never drops an item. */
		static constexpr float CellPaddingFraction = 1.e-3f;

		/**
		 * Sets the bit of every item that has a point in a cell touched by any sphere. InOutItems has GetNumItems() bits.
		 * The spheres are taken as one batch: a cell away from all of them is rejected with one box test, and a cell is tested
		 * against the spheres only until one touches it.
		 */
		void FindItems(TConstArrayView<FSphere3f> InSpheres, TBitArray<>& InOutItems) const;

		int32 GetNumItems() const
		{
			return NumItems;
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
		FBox3f Bounds;
		FVector3f CellSize = FVector3f::OneVector;
		FIntVector NumCells = FIntVector(1, 1, 1);
		int32 NumItems = 0;
		/** The low corner of every cell that holds an item, relative to the low corner of the bounds. */
		TArray<FVector3f> CellMins;
		/** One more than the cells. The items of cell N are CellItems[CellOffsets[N]] to CellItems[CellOffsets[N + 1] - 1]. */
		TArray<uint32> CellOffsets;
		TArray<uint32> CellItems;
	};
}
