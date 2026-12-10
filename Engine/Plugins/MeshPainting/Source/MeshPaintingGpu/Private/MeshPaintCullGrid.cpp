// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintCullGrid.h"

#include "Algo/Sort.h"
#include "Math/UnrealMathUtility.h"

namespace UE::MeshPaintingGpu
{
	namespace Private
	{
		/** Clamped in float first, so a position far outside the grid can't overflow the int conversion. */
		static int32 GetCullGridCellIndex(const float InPosition, const float InMin, const float InCellSize, const int32 InNumCells)
		{
			const float Cell = FMath::FloorToFloat((InPosition - InMin) / InCellSize);
			return static_cast<int32>(FMath::Clamp(Cell, 0.0f, static_cast<float>(InNumCells - 1)));
		}
	}

	FMeshPaintCullGrid::FBuilder::FBuilder(FBox3f const& InBounds, const int32 InNumItems, const int32 InNumReachableItems)
		: Bounds(InBounds)
		, NumItems(InNumItems)
	{
		const FVector3f Extent = InBounds.Max - InBounds.Min;
		const float LongestExtent = FMath::Max3(Extent.X, Extent.Y, Extent.Z);
		const int32 CellsAlongLongestAxis = FMath::Clamp(
			FMath::CeilToInt(FMath::Sqrt(static_cast<float>(FMath::Max(InNumReachableItems, 0)))),
			MinCellsAlongLongestAxis,
			MaxCellsAlongLongestAxis);

		// Relative to the bounds, with no absolute floor: a mesh authored very small and scaled up by its component still
		// gets its cells. Only a bounds with no extent at all needs some nonzero size to divide by.
		const float Size = (LongestExtent > 0.0f) ? (LongestExtent / static_cast<float>(CellsAlongLongestAxis)) : 1.0f;
		CellSize = FVector3f(Size);
		NumCells = FIntVector(
			FMath::Max(1, FMath::CeilToInt(Extent.X / Size)),
			FMath::Max(1, FMath::CeilToInt(Extent.Y / Size)),
			FMath::Max(1, FMath::CeilToInt(Extent.Z / Size)));
	}

	uint32 FMeshPaintCullGrid::FBuilder::GetCell(FVector3f const& InPosition) const
	{
		const int32 X = Private::GetCullGridCellIndex(InPosition.X, Bounds.Min.X, CellSize.X, NumCells.X);
		const int32 Y = Private::GetCullGridCellIndex(InPosition.Y, Bounds.Min.Y, CellSize.Y, NumCells.Y);
		const int32 Z = Private::GetCullGridCellIndex(InPosition.Z, Bounds.Min.Z, CellSize.Z, NumCells.Z);
		return static_cast<uint32>((Z * NumCells.Y + Y) * NumCells.X + X);
	}

	void FMeshPaintCullGrid::FBuilder::AddItem(const int32 InItem, TConstArrayView<FVector3f> InPositions)
	{
		if (!ensure(InItem >= 0 && InItem < NumItems))
		{
			return;
		}

		// Neighbouring positions are nearly always in the same cell, so most repeats are dropped here, before the sort of Build.
		uint64 PreviousEntry = MAX_uint64;
		for (FVector3f const& Position : InPositions)
		{
			const uint64 Entry = (static_cast<uint64>(GetCell(Position)) << 32) | static_cast<uint64>(InItem);
			if (Entry != PreviousEntry)
			{
				PreviousEntry = Entry;
				Entries.Add(Entry);
			}
		}
	}

	void FMeshPaintCullGrid::FBuilder::AddItemCells(const int32 InItem, TConstArrayView<uint32> InCells)
	{
		if (!ensure(InItem >= 0 && InItem < NumItems))
		{
			return;
		}

		const int32 TotalCells = NumCells.X * NumCells.Y * NumCells.Z;
		for (const uint32 Cell : InCells)
		{
			if (ensure(Cell < static_cast<uint32>(TotalCells)))
			{
				Entries.Add((static_cast<uint64>(Cell) << 32) | static_cast<uint64>(InItem));
			}
		}
	}

	FMeshPaintCullGrid FMeshPaintCullGrid::FBuilder::Build()
	{
		FMeshPaintCullGrid Grid;
		Grid.Bounds = Bounds;
		Grid.CellSize = CellSize;
		Grid.NumCells = NumCells;
		Grid.NumItems = NumItems;

		// Sorted by cell, then by item, so the items of a cell come out in index order.
		Algo::Sort(Entries);
		uint64 PreviousEntry = MAX_uint64;
		uint32 PreviousCell = MAX_uint32;
		for (const uint64 Entry : Entries)
		{
			if (Entry == PreviousEntry)
			{
				continue;
			}
			PreviousEntry = Entry;

			const uint32 Cell = static_cast<uint32>(Entry >> 32);
			if (Cell != PreviousCell)
			{
				PreviousCell = Cell;
				const int32 CellIndex = static_cast<int32>(Cell);
				const FIntVector CellCoord(CellIndex % NumCells.X, (CellIndex / NumCells.X) % NumCells.Y, CellIndex / (NumCells.X * NumCells.Y));
				Grid.CellMins.Add(FVector3f(CellCoord.X * CellSize.X, CellCoord.Y * CellSize.Y, CellCoord.Z * CellSize.Z));
				Grid.CellOffsets.Add(static_cast<uint32>(Grid.CellItems.Num()));
			}
			Grid.CellItems.Add(static_cast<uint32>(Entry & 0xffffffffu));
		}
		Grid.CellOffsets.Add(static_cast<uint32>(Grid.CellItems.Num()));
		Entries.Empty();
		return Grid;
	}

	void FMeshPaintCullGrid::FindItems(TConstArrayView<FSphere3f> InSpheres, TBitArray<>& InOutItems) const
	{
		if (!ensure(InOutItems.Num() == NumItems) || CellMins.IsEmpty() || InSpheres.IsEmpty())
		{
			return;
		}

		// Relative to the grid, as the cell of a point is.
		FBox3f BatchBox(ForceInit);
		for (FSphere3f const& Sphere : InSpheres)
		{
			const FVector3f Centre = Sphere.Center - Bounds.Min;
			BatchBox += FBox3f(Centre - FVector3f(Sphere.W), Centre + FVector3f(Sphere.W));
		}

		const FVector3f PaddingVector(GetCellPadding());
		const FVector3f PaddedCellSize = CellSize + PaddingVector;
		for (int32 Cell = 0; Cell < CellMins.Num(); ++Cell)
		{
			const FBox3f CellBox(CellMins[Cell] - PaddingVector, CellMins[Cell] + PaddedCellSize);
			if (!CellBox.Intersect(BatchBox))
			{
				continue;
			}
			for (FSphere3f const& Sphere : InSpheres)
			{
				if (FMath::SphereAABBIntersection(Sphere.Center - Bounds.Min, FMath::Square(Sphere.W), CellBox))
				{
					for (uint32 Index = CellOffsets[Cell]; Index < CellOffsets[Cell + 1]; ++Index)
					{
						InOutItems[CellItems[Index]] = true;
					}
					break;
				}
			}
		}
	}

	uint64 FMeshPaintCullGrid::GetMemorySize() const
	{
		return CellMins.GetAllocatedSize() + CellOffsets.GetAllocatedSize() + CellItems.GetAllocatedSize();
	}
}
