// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavMesh/NavMeshTileSignificance.h"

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

	// The field never has more cells than the tile grid, and ARecastNavMesh::UpdateTileStateGridExtent refuses a grid past
	// MaxAllowedNum, so an oversized extent came from a caller that built its own.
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

	// Seed. A penalty in tiles becomes a penalty in field cells, then in chamfer units. Min-merge, because a coarse grid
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

		// A penalty smaller than one field cell still has to cost one, or a coarse grid would silently seed a penalized
		// anchor at the same value as one with no penalty. At a 16-tile field cell, 8 tiles would otherwise truncate to nothing.
		const int32 ClampedPenaltyInTiles = FMath::Max(Anchor.PenaltyInTiles, 0);
		const int32 PenaltyInFieldCells = (ClampedPenaltyInTiles > 0) ? FMath::Max(ClampedPenaltyInTiles >> DownsampleShift, 1) : 0;
		const int32 SeedDistance = FMath::Min(PenaltyInFieldCells * OrthogonalStepCost, static_cast<int32>(MaxStoredDistance));
		Scratch[Index] = static_cast<uint8>(FMath::Min(static_cast<int32>(Scratch[Index]), SeedDistance));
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
	const int32 Width = FieldExtent.Width;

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
			ChangedCells.Add(FIntPoint(Index % Width, Index / Width));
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
	if (!IsValid())
	{
		return 0;
	}

	FIntPoint FieldCoord;
	if (!TileToFieldCoord(TileCoord, FieldCoord))
	{
		return 0;
	}

	const int32 Index = FieldExtent.ToIndex(FieldCoord);
	if (Index == INDEX_NONE)
	{
		return 0;
	}

	return ToSignificance(DistanceInChamferUnits[Index]);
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
