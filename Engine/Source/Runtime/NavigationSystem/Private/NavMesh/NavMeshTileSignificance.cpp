// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavMesh/NavMeshTileSignificance.h"

#include "Containers/Set.h"
#include "Misc/AssertionMacros.h"
#include "Misc/OutputDevice.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace UE::NavMesh::Private
{
	/** Halves LongestSide until it fits TargetFieldExtent. A power-of-two factor makes the tile-to-field map a shift. */
	static int32 ComputeSignificanceDownsampleShift(int32 LongestSide, int32 TargetFieldExtent)
	{
		const int32 Target = FMath::Max(TargetFieldExtent, 1);
		int32 Shift = 0;
		while ((LongestSide >> Shift) > Target && Shift < 30)
		{
			++Shift;
		}

		return Shift;
	}
} // namespace UE::NavMesh::Private

void FNavMeshTileSignificanceField::Refresh(const FRefreshParams& Params, TConstArrayView<FNavMeshSignificanceAnchor> Anchors)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FNavMeshTileSignificanceField::Refresh);

	ChangedCells.Reset();

	// Derive into locals first: the reshape test below compares them against the current members, so assigning early would
	// hide a MaxSignificance change from it.
	const int32 ClampedMax = FMath::Clamp(Params.MaxSignificance, 1, MaxSupportedSignificance);
	const uint8 NewMaxSignificance = static_cast<uint8>(ClampedMax);
	const uint8 NewMaxStoredDistance = static_cast<uint8>(ClampedMax * OrthogonalStepCost);

	const int32 NewShift = UE::NavMesh::Private::ComputeSignificanceDownsampleShift(
		FMath::Max(Params.TileExtent.Width, Params.TileExtent.Height), Params.TargetFieldExtent);

	const int32 Factor = 1 << NewShift;
	FNavMeshTileGridExtent NewFieldExtent;
	NewFieldExtent.Origin = FIntPoint::ZeroValue;
	NewFieldExtent.Width = (Params.TileExtent.Width + Factor - 1) >> NewShift;
	NewFieldExtent.Height = (Params.TileExtent.Height + Factor - 1) >> NewShift;

	const int32 NumCells = NewFieldExtent.Num();

	// The field never has more cells than the tile grid, so only a tile extent already past MaxAllowedNum gets here.
	const bool bOversized = !ensureMsgf(NumCells <= FNavMeshTileGridExtent::MaxAllowedNum
		, TEXT("Refusing a %dx%d field of %d cells (max %d) for a %dx%d tile extent at shift %d. The field stays invalid.")
		, NewFieldExtent.Width, NewFieldExtent.Height, NumCells, FNavMeshTileGridExtent::MaxAllowedNum
		, Params.TileExtent.Width, Params.TileExtent.Height, NewShift);

	if (NumCells <= 0 || bOversized)
	{
		// An empty or oversized extent has nothing to rank. Leave the field invalid so GetTileSignificance returns 0.
		Reset();
		MaxSignificance = NewMaxSignificance;
		MaxStoredDistance = NewMaxStoredDistance;
		return;
	}

	// A reshape invalidates every stored value, so report the whole field as changed rather than diffing against an array
	// that indexed a different rectangle or saturated at a different distance.
	const bool bReshaped = NumCells != DistanceInChamferUnits.Num()
		|| NewShift != DownsampleShift
		|| NewFieldExtent.Width != FieldExtent.Width
		|| Params.TileExtent.Origin != TileExtent.Origin
		|| NewMaxStoredDistance != MaxStoredDistance;

	TileExtent = Params.TileExtent;
	FieldExtent = NewFieldExtent;
	DownsampleShift = NewShift;
	MaxSignificance = NewMaxSignificance;
	MaxStoredDistance = NewMaxStoredDistance;

	if (bReshaped)
	{
		DistanceInChamferUnits.Reset();

		// One past the highest distance a sweep can write, so the commit below reports every cell as changed. A consumer
		// holding cells in significance buckets must rebuild all of them after a reshape. MaxStoredDistance is at most 249.
		DistanceInChamferUnits.Init(static_cast<uint8>(MaxStoredDistance + 1), NumCells);
		ChangedCells.Reserve(NumCells);
	}

	Scratch.Init(MaxStoredDistance, NumCells);

	// Place the anchors. A penalty in tiles becomes a penalty in field cells, then in chamfer units. Min-merge, because a coarse grid
	// can land two anchors in one cell and the smaller penalty has to win.
	for (const FNavMeshSignificanceAnchor& Anchor : Anchors)
	{
		FIntPoint FieldCoord;
		if (!TileToFieldCoord(Anchor.Coord, FieldCoord))
		{
			continue;
		}

		const int32 Index = FieldExtent.ToIndex(FieldCoord);
		if (Index == INDEX_NONE)
		{
			continue;
		}

		// A penalty smaller than one field cell still has to cost one, or a coarse grid would silently place a penalized
		// anchor at the same value as one with no penalty. At a 16-tile field cell, 8 tiles would otherwise truncate to nothing.
		const int32 ClampedPenaltyInTiles = FMath::Max(Anchor.PenaltyInTiles, 0);
		const int32 PenaltyInFieldCells = (ClampedPenaltyInTiles > 0) ? FMath::Max(ClampedPenaltyInTiles >> DownsampleShift, 1) : 0;
		const int32 AnchorDistance = FMath::Min(PenaltyInFieldCells * OrthogonalStepCost, static_cast<int32>(MaxStoredDistance));
		Scratch[Index] = static_cast<uint8>(FMath::Min(static_cast<int32>(Scratch[Index]), AnchorDistance));
	}

	SweepForward();
	SweepBackward();
	CommitAndCollectChanges();
}

void FNavMeshTileSignificanceField::SweepForward()
{
	// Rows top to bottom, cells left to right, reading the three cells above and the one to the left - all already final
	// for this pass. Clamping to MaxStoredDistance keeps every candidate inside a uint8.
	const int32 Width = FieldExtent.Width;
	const int32 Height = FieldExtent.Height;
	uint8* Values = Scratch.GetData();

	for (int32 Y = 0; Y < Height; ++Y)
	{
		uint8* Row = Values + static_cast<int64>(Y) * Width;
		const uint8* RowAbove = (Y > 0) ? (Row - Width) : nullptr;

		for (int32 X = 0; X < Width; ++X)
		{
			int32 Best = Row[X];

			if (RowAbove != nullptr)
			{
				Best = FMath::Min(Best, RowAbove[X] + OrthogonalStepCost);
				if (X > 0)
				{
					Best = FMath::Min(Best, RowAbove[X - 1] + DiagonalStepCost);
				}

				if (X + 1 < Width)
				{
					Best = FMath::Min(Best, RowAbove[X + 1] + DiagonalStepCost);
				}
			}

			if (X > 0)
			{
				Best = FMath::Min(Best, Row[X - 1] + OrthogonalStepCost);
			}

			Row[X] = static_cast<uint8>(FMath::Min(Best, static_cast<int32>(MaxStoredDistance)));
		}
	}
}

void FNavMeshTileSignificanceField::SweepBackward()
{
	// Mirrors SweepForward: rows bottom to top, cells right to left, reading the three cells below and the one to the right.
	const int32 Width = FieldExtent.Width;
	const int32 Height = FieldExtent.Height;
	uint8* Values = Scratch.GetData();

	for (int32 Y = Height - 1; Y >= 0; --Y)
	{
		uint8* Row = Values + static_cast<int64>(Y) * Width;
		const uint8* RowBelow = (Y + 1 < Height) ? (Row + Width) : nullptr;

		for (int32 X = Width - 1; X >= 0; --X)
		{
			int32 Best = Row[X];

			if (RowBelow != nullptr)
			{
				Best = FMath::Min(Best, RowBelow[X] + OrthogonalStepCost);
				if (X > 0)
				{
					Best = FMath::Min(Best, RowBelow[X - 1] + DiagonalStepCost);
				}

				if (X + 1 < Width)
				{
					Best = FMath::Min(Best, RowBelow[X + 1] + DiagonalStepCost);
				}
			}

			if (X + 1 < Width)
			{
				Best = FMath::Min(Best, Row[X + 1] + OrthogonalStepCost);
			}

			Row[X] = static_cast<uint8>(FMath::Min(Best, static_cast<int32>(MaxStoredDistance)));
		}
	}
}

void FNavMeshTileSignificanceField::CommitAndCollectChanges()
{
	// Compare significance, not raw chamfer distance: a distance moving by 1 or 2 usually leaves significance alone, which
	// keeps the change list roughly three times shorter than the raw difference would.
	const int32 NumCells = DistanceInChamferUnits.Num();

	for (int32 Index = 0; Index < NumCells; ++Index)
	{
		const uint8 NewDistance = Scratch[Index];
		const uint8 OldDistance = DistanceInChamferUnits[Index];
		if (NewDistance == OldDistance)
		{
			continue;
		}

		// The reshape sentinel is one past MaxStoredDistance, which ToSignificance maps to 0 - the same value an unreached
		// cell reports. Testing it explicitly is what makes a reshape report every cell as changed.
		const bool bWasSentinel = OldDistance > MaxStoredDistance;

		DistanceInChamferUnits[Index] = NewDistance;

		if (bWasSentinel || ToSignificance(NewDistance) != ToSignificance(OldDistance))
		{
			ChangedCells.Add(FieldExtent.ToCoord(Index));
		}
	}
}

bool FNavMeshTileSignificanceField::TileToFieldCoord(const FIntPoint& TileCoord, FIntPoint& OutFieldCoord) const
{
	if (!TileExtent.Contains(TileCoord))
	{
		return false;
	}

	// Contains() proves both differences are non-negative, so the shift is well defined.
	OutFieldCoord = FIntPoint((TileCoord.X - TileExtent.Origin.X) >> DownsampleShift
		, (TileCoord.Y - TileExtent.Origin.Y) >> DownsampleShift);
	return true;
}

uint8 FNavMeshTileSignificanceField::GetTileSignificance(const FIntPoint& TileCoord) const
{
	// An invalid field has an empty TileExtent, so the lookup fails and the tile gets significance 0.
	FIntPoint FieldCoord;
	return TileToFieldCoord(TileCoord, FieldCoord) ? GetCellSignificance(FieldCoord) : 0;
}

uint8 FNavMeshTileSignificanceField::GetCellSignificance(const FIntPoint& FieldCoord) const
{
	if (!IsValid())
	{
		return 0;
	}

	const int32 Index = FieldExtent.ToIndex(FieldCoord);
	return Index != INDEX_NONE ? ToSignificance(DistanceInChamferUnits[Index]) : 0;
}

FNavMeshTileGridExtent FNavMeshTileSignificanceField::GetCellTileExtent(const FIntPoint& FieldCoord) const
{
	if (!IsValid() || !FieldExtent.Contains(FieldCoord))
	{
		return FNavMeshTileGridExtent();
	}

	// The last row and column of cells run past the tile extent when its side is not a multiple of the cell side.
	const int32 CellSide = 1 << DownsampleShift;
	const FIntPoint CellOrigin(TileExtent.Origin.X + (FieldCoord.X << DownsampleShift), TileExtent.Origin.Y + (FieldCoord.Y << DownsampleShift));
	return FNavMeshTileGridExtent
	{
		CellOrigin
		, FMath::Min(CellSide, TileExtent.Origin.X + TileExtent.Width - CellOrigin.X)
		, FMath::Min(CellSide, TileExtent.Origin.Y + TileExtent.Height - CellOrigin.Y)
	};
}

void FNavMeshTileSignificanceField::Reset()
{
	DistanceInChamferUnits.Reset();
	Scratch.Reset();
	ChangedCells.Reset();
	FieldExtent = FNavMeshTileGridExtent();
	TileExtent = FNavMeshTileGridExtent();
	DownsampleShift = 0;
}

int32 FNavMeshTileSignificanceField::GetAllocatedSize() const
{
	return static_cast<int32>(DistanceInChamferUnits.GetAllocatedSize() + Scratch.GetAllocatedSize()
		+ ChangedCells.GetAllocatedSize());
}

//----------------------------------------------------------------------//
// TNavMeshTilesBySignificance
//----------------------------------------------------------------------//

template<typename TileSourceType>
int32 TNavMeshTilesBySignificance<TileSourceType>::CellIndexOf(const FNavMeshTileSignificanceField& Field, const FIntPoint& TileCoord)
{
	FIntPoint FieldCoord;
	return Field.TileToFieldCoord(TileCoord, FieldCoord) ? Field.GetFieldExtent().ToIndex(FieldCoord) : INDEX_NONE;
}

template<typename TileSourceType>
void TNavMeshTilesBySignificance<TileSourceType>::CountTiles(const FNavMeshTileSignificanceField& Field
	, const TileSourceType& TileSource
	, TArray<uint32>& OutNumTilesPerCell
	, int32& OutNumTilesInsideExtent
	, int32& OutNumTilesOutsideExtent)
{
	OutNumTilesPerCell.Reset();
	OutNumTilesPerCell.SetNumZeroed(Field.GetFieldExtent().Num());
	OutNumTilesInsideExtent = 0;
	OutNumTilesOutsideExtent = 0;

	for (const FIntPoint& TileCoord : TileSource)
	{
		const int32 CellIndex = CellIndexOf(Field, TileCoord);
		if (CellIndex == INDEX_NONE)
		{
			++OutNumTilesOutsideExtent;
			continue;
		}

		++OutNumTilesPerCell[CellIndex];
		++OutNumTilesInsideExtent;
	}
}

template<typename TileSourceType>
void TNavMeshTilesBySignificance<TileSourceType>::OnTileAdded(const FNavMeshTileSignificanceField& Field, const FIntPoint& TileCoord)
{
	if (!HasCounts())
	{
		return;
	}

	if (!CountsMatchField(Field))
	{
		// The counts were made under another tile-to-cell mapping. Updating them here would corrupt them, and they would pass as valid
		// again if that mapping came back, so they are dropped now.
		Reset();
		return;
	}

	const int32 CellIndex = CellIndexOf(Field, TileCoord);
	if (CellIndex == INDEX_NONE)
	{
		++NumTilesOutsideExtent;
		return;
	}

	++NumTilesPerCell[CellIndex];
	++NumTilesInsideExtent;
	Cursor.bTilesAddedSinceSort = true;
}

template<typename TileSourceType>
void TNavMeshTilesBySignificance<TileSourceType>::OnTileRemoved(const FNavMeshTileSignificanceField& Field, const FIntPoint& TileCoord)
{
	if (!HasCounts())
	{
		return;
	}

	if (!CountsMatchField(Field))
	{
		Reset();
		return;
	}

	const int32 CellIndex = CellIndexOf(Field, TileCoord);
	if (CellIndex == INDEX_NONE)
	{
		if (!ensureMsgf(NumTilesOutsideExtent > 0
			, TEXT("Tile (%d,%d) lies outside the counted extent and was removed without being added or counted."), TileCoord.X, TileCoord.Y))
		{
			Reset();
			return;
		}

		--NumTilesOutsideExtent;
		return;
	}

	if (!ensureMsgf(NumTilesPerCell[CellIndex] > 0
		, TEXT("Field cell %d counts no tiles, so tile (%d,%d) was removed without being added or counted."), CellIndex, TileCoord.X, TileCoord.Y))
	{
		Reset();
		return;
	}

	--NumTilesPerCell[CellIndex];
	--NumTilesInsideExtent;
}

template<typename TileSourceType>
void TNavMeshTilesBySignificance<TileSourceType>::Recount(const FNavMeshTileSignificanceField& Field, const TileSourceType& TileSource)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(TNavMeshTilesBySignificance::Recount);

	TileExtent = Field.GetTileExtent();
	DownsampleShift = Field.GetDownsampleShift();

	// The sorted cell list holds indices into the counts, so new counts make that list wrong; it is cleared.
	CellsBySignificance.Reset();
	RestartWalk();

	if (!Field.IsValid())
	{
		NumTilesPerCell.Reset();
		NumTilesInsideExtent = 0;
		NumTilesOutsideExtent = 0;
		return;
	}

	// @todo: the NotBuilt recount walks every tile of the grid on the game thread, which can be costly on large maps. Move it to
	// UpdateNavMeshTileStateGridExtent, where the grid is sized, or slice it over a few ticks.
	CountTiles(Field, TileSource, NumTilesPerCell, NumTilesInsideExtent, NumTilesOutsideExtent);
}

template<typename TileSourceType>
void TNavMeshTilesBySignificance<TileSourceType>::Reset()
{
	NumTilesPerCell.Reset();
	NumTilesInsideExtent = 0;
	NumTilesOutsideExtent = 0;
	TileExtent = FNavMeshTileGridExtent();
	DownsampleShift = 0;
	SignificancePerCell.Reset();
	CellsBySignificance.Reset();
	CellStartPerSignificance.Reset();
	Cursor = FCursor();
}

template<typename TileSourceType>
int32 TNavMeshTilesBySignificance<TileSourceType>::GetAllocatedSize() const
{
	return static_cast<int32>(NumTilesPerCell.GetAllocatedSize() + SignificancePerCell.GetAllocatedSize() + CellsBySignificance.GetAllocatedSize()
		+ CellStartPerSignificance.GetAllocatedSize());
}

template<typename TileSourceType>
bool TNavMeshTilesBySignificance<TileSourceType>::CountsMatchField(const FNavMeshTileSignificanceField& Field) const
{
	return HasCounts() && Field.IsValid() && Field.GetTileExtent() == TileExtent && Field.GetDownsampleShift() == DownsampleShift;
}

template<typename TileSourceType>
void TNavMeshTilesBySignificance<TileSourceType>::SortLeastSignificantFirst(const FNavMeshTileSignificanceField& Field
	, const TileSourceType& TileSource)
{
	Sort(Field, TileSource, /*bLeastSignificantFirst*/ true);
}

template<typename TileSourceType>
void TNavMeshTilesBySignificance<TileSourceType>::SortMostSignificantFirst(const FNavMeshTileSignificanceField& Field
	, const TileSourceType& TileSource)
{
	Sort(Field, TileSource, /*bLeastSignificantFirst*/ false);
}

template<typename TileSourceType>
void TNavMeshTilesBySignificance<TileSourceType>::Sort(const FNavMeshTileSignificanceField& Field, const TileSourceType& TileSource
	, bool bLeastSignificantFirst)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(TNavMeshTilesBySignificance::Sort);

	Cursor.bLeastSignificantFirst = bLeastSignificantFirst;
	if (!Field.IsValid())
	{
		CellsBySignificance.Reset();
		RestartWalk();
		return;
	}

	if (!CountsMatchField(Field))
	{
		Recount(Field, TileSource);
	}
	else if (NumTilesInsideExtent + NumTilesOutsideExtent != TileSource.Num())
	{
		// A writer skipped a hook. A missed add and a missed remove that cancel are the only drift this cannot see.
		++NumMismatchRecounts;
		Recount(Field, TileSource);
	}

	SortCellsBySignificance(Field);
	RestartWalk();
}

template<typename TileSourceType>
void TNavMeshTilesBySignificance<TileSourceType>::SortCellsBySignificance(const FNavMeshTileSignificanceField& Field)
{
	// Counting sort of the cells that hold tiles, ascending by significance. NumTilesPerCell is indexed by FieldExtent.ToIndex.
	const FNavMeshTileGridExtent& FieldExtent = Field.GetFieldExtent();
	const int32 NumCells = NumTilesPerCell.Num();
	const int32 NumSignificanceValues = Field.GetMaxSignificance() + 1;

	CellStartPerSignificance.Reset();
	CellStartPerSignificance.SetNumZeroed(NumSignificanceValues + 1);
	SignificancePerCell.SetNumUninitialized(NumCells);

	int32 NumCellsWithTiles = 0;
	for (int32 CellIndex = 0; CellIndex < NumCells; ++CellIndex)
	{
		const uint32 NumTiles = NumTilesPerCell[CellIndex];
		if (NumTiles == 0)
		{
			continue;
		}

		const uint8 Significance = Field.GetCellSignificance(FieldExtent.ToCoord(CellIndex));
		SignificancePerCell[CellIndex] = Significance;
		++CellStartPerSignificance[Significance + 1];
		++NumCellsWithTiles;
	}

	for (int32 Significance = 1; Significance <= NumSignificanceValues; ++Significance)
	{
		CellStartPerSignificance[Significance] += CellStartPerSignificance[Significance - 1];
	}

	TArray<int32, TInlineAllocator<FNavMeshTileSignificanceField::MaxSupportedSignificance + 2>> NextSlotPerSignificance;
	NextSlotPerSignificance.Append(CellStartPerSignificance);
	CellsBySignificance.SetNumUninitialized(NumCellsWithTiles);
	for (int32 CellIndex = 0; CellIndex < NumCells; ++CellIndex)
	{
		if (NumTilesPerCell[CellIndex] > 0)
		{
			CellsBySignificance[NextSlotPerSignificance[SignificancePerCell[CellIndex]]++] = CellIndex;
		}
	}
}

template<typename TileSourceType>
void TNavMeshTilesBySignificance<TileSourceType>::RestartWalk()
{
	Cursor.Slot = Cursor.bLeastSignificantFirst ? 0 : CellsBySignificance.Num() - 1;
	Cursor.TileIndex = 0;
	Cursor.bHasPeeked = false;
	Cursor.bTilesAddedSinceSort = false;
}

template<typename TileSourceType>
bool TNavMeshTilesBySignificance<TileSourceType>::Peek(const FNavMeshTileSignificanceField& Field, const TileSourceType& TileSource
	, FIntPoint& OutTileCoord, uint8& OutSignificance)
{
	// The held member was counted under another mapping and now points at a different tile, so it is dropped with the counts.
	if (!CountsMatchField(Field))
	{
		Cursor.bHasPeeked = false;
		return false;
	}

	// The owner may have removed the held member since the last Peek; the search then resumes at its position.
	if (Cursor.bHasPeeked && !TileSource.Contains(Cursor.PeekedTileCoord))
	{
		Cursor.bHasPeeked = false;
	}

	if (!Cursor.bHasPeeked && !FindNextLiveTile(Field, TileSource) && Cursor.bTilesAddedSinceSort)
	{
		// Members added through the hooks since the last sort may sit in cells the walk passed or the sort never listed.
		Sort(Field, TileSource, Cursor.bLeastSignificantFirst);
		FindNextLiveTile(Field, TileSource);
	}

	if (!Cursor.bHasPeeked)
	{
		return false;
	}

	OutTileCoord = Cursor.PeekedTileCoord;
	OutSignificance = Cursor.PeekedSignificance;
	return true;
}

template<typename TileSourceType>
bool TNavMeshTilesBySignificance<TileSourceType>::FindNextLiveTile(const FNavMeshTileSignificanceField& Field, const TileSourceType& TileSource)
{
	// A cell's count says how many members it holds, not which, so the tiles of a cell are tested against the source in tile order.
	const FNavMeshTileGridExtent& FieldExtent = Field.GetFieldExtent();
	const int32 Step = Cursor.bLeastSignificantFirst ? 1 : -1;
	while (CellsBySignificance.IsValidIndex(Cursor.Slot))
	{
		const int32 CellIndex = CellsBySignificance[Cursor.Slot];

		// The hooks keep each count current, so a cell emptied since the sort costs one read and no tile test.
		if (NumTilesPerCell[CellIndex] > 0)
		{
			const FNavMeshTileGridExtent CellTiles = Field.GetCellTileExtent(FieldExtent.ToCoord(CellIndex));
			const int32 NumCellTiles = CellTiles.Num();
			while (Cursor.TileIndex < NumCellTiles)
			{
				const FIntPoint TileCoord = CellTiles.ToCoord(Cursor.TileIndex);
				if (TileSource.Contains(TileCoord))
				{
					Cursor.PeekedTileCoord = TileCoord;
					Cursor.PeekedSignificance = SignificancePerCell[CellIndex];
					Cursor.bHasPeeked = true;
					return true;
				}

				++Cursor.TileIndex;
			}
		}

		Cursor.Slot += Step;
		Cursor.TileIndex = 0;
	}

	return false;
}

#if !UE_BUILD_SHIPPING
template<typename TileSourceType>
void TNavMeshTilesBySignificance<TileSourceType>::ValidateTileCounts(const FNavMeshTileSignificanceField& Field
	, const TileSourceType& TileSource
	, FOutputDevice& Out) const
{
	if (!CountsMatchField(Field))
	{
		Out.Logf(TEXT("Tile counts: %s. The next sort recounts."), HasCounts() ? TEXT("made under another field mapping") : TEXT("none"));
		return;
	}

	TArray<uint32> ExpectedNumTilesPerCell;
	int32 ExpectedNumTilesInsideExtent = 0;
	int32 ExpectedNumTilesOutsideExtent = 0;
	CountTiles(Field, TileSource, ExpectedNumTilesPerCell, ExpectedNumTilesInsideExtent, ExpectedNumTilesOutsideExtent);

	int32 NumMismatches = 0;
	for (int32 CellIndex = 0; CellIndex < ExpectedNumTilesPerCell.Num(); ++CellIndex)
	{
		if (ExpectedNumTilesPerCell[CellIndex] != NumTilesPerCell[CellIndex])
		{
			++NumMismatches;
			const FIntPoint FieldCoord = Field.GetFieldExtent().ToCoord(CellIndex);
			Out.Logf(TEXT("Cell %d (%d,%d): counted %u, the source holds %u."), CellIndex, FieldCoord.X, FieldCoord.Y
				, NumTilesPerCell[CellIndex], ExpectedNumTilesPerCell[CellIndex]);
		}
	}

	Out.Logf(TEXT("Tile counts: %d cell(s) disagree. Counted %d inside + %d outside the extent (source holds %d + %d, %d in all); ")
		TEXT("%d mismatch recount(s) so far.")
		, NumMismatches, NumTilesInsideExtent, NumTilesOutsideExtent, ExpectedNumTilesInsideExtent, ExpectedNumTilesOutsideExtent
		, TileSource.Num(), NumMismatchRecounts);
}
#endif // !UE_BUILD_SHIPPING

template class NAVIGATIONSYSTEM_API TNavMeshTilesBySignificance<TSet<FIntPoint>>;
template class NAVIGATIONSYSTEM_API TNavMeshTilesBySignificance<FNavMeshNotBuiltTiles>;
