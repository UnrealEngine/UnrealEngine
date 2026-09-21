// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/IntPoint.h"
#include "NavMesh/RecastNavMesh.h"

/** A tile the game has marked as mattering, and how many tiles of significance it gives up against the most important kind. */
struct FNavMeshSignificanceAnchor
{
	FIntPoint Coord = FIntPoint::ZeroValue;

	/** 0 ranks the anchor highest. N makes it rank as though it already sat N tiles from an anchor with no penalty. */
	int32 PenaltyInTiles = 0;
};

/**
 * How much each tile matters, from a two-pass chamfer distance to the nearest anchor over a grid that may be coarser
 * than the tile grid. Higher is more significant. Holds no engine state, so it tests standalone.
 */
class FNavMeshTileSignificanceField
{
public:
	/** Chamfer step costs for the internal distance sweep. Significance divides by OrthogonalStepCost, then inverts. */
	static constexpr int32 OrthogonalStepCost = 3;
	static constexpr int32 DiagonalStepCost = 4;

	/** Highest MaxSignificance that keeps MaxStoredDistance plus one diagonal step, and the reshape sentinel one above
	 *  MaxStoredDistance, inside a uint8. */
	static constexpr int32 MaxSupportedSignificance = (MAX_uint8 - DiagonalStepCost) / OrthogonalStepCost;

	struct FRefreshParams
	{
		/** Tile-coord rectangle the field covers. Pass ARecastNavMesh::GetTileGridExtent(). */
		FNavMeshTileGridExtent TileExtent;

		/** The field halves until neither side exceeds this, which sets the downsample shift. */
		int32 TargetFieldExtent = 200;

		/** Significance at an anchor, dropping 1 per orthogonal field cell, so also how far out it reaches 0 on an axis.
		 *  Diagonally a cell costs 4, reaching 0 in three quarters of that. Clamped to 1 through MaxSupportedSignificance. */
		int32 MaxSignificance = 60;
	};

	/** Recomputes the field and the change list. Reallocates whenever the tile-to-cell mapping (cell count, field width,
	 *  shift or tile origin) or MaxSignificance moves, so a resized grid cannot alias a differently shaped array. */
	NAVIGATIONSYSTEM_API void Refresh(const FRefreshParams& Params, TConstArrayView<FNavMeshSignificanceAnchor> Anchors);

	/** How much the tile matters, from MaxSignificance at an anchor down to 0. Returns 0 outside TileExtent and before
	 *  the first Refresh, so callers need no bounds check. */
	NAVIGATIONSYSTEM_API uint8 GetTileSignificance(const FIntPoint& TileCoord) const;

	/** Field cells whose significance moved in the last Refresh. Field-cell coords, not tile coords. */
	TConstArrayView<FIntPoint> GetChangedCells() const { return ChangedCells; }

	/** A field cell spans 1 << GetDownsampleShift() tiles per side, so it covers the square of that many tiles. */
	int32 GetDownsampleShift() const { return DownsampleShift; }

	/** Field-cell rectangle, origin always zero. Width and Height are the tile extent shifted down, rounded up. */
	const FNavMeshTileGridExtent& GetFieldExtent() const { return FieldExtent; }

	/** Significance reported at an anchor, and the value every level is measured against. */
	uint8 GetMaxSignificance() const { return MaxSignificance; }

	/** False before the first Refresh, after Reset, and after a Refresh on an empty extent. */
	bool IsValid() const { return DistanceInChamferUnits.Num() > 0; }

	/** Maps a tile coord into the field. False when the coord lies outside TileExtent. */
	NAVIGATIONSYSTEM_API bool TileToFieldCoord(const FIntPoint& TileCoord, FIntPoint& OutFieldCoord) const;

	/** Drops the field, the change list and the derived extent. GetMaxSignificance() keeps reporting the last value set. */
	NAVIGATIONSYSTEM_API void Reset();

	/** Bytes held, for logging. */
	NAVIGATIONSYSTEM_API int32 GetAllocatedSize() const;

private:
	void SweepForward();
	void SweepBackward();

	/** Copies Scratch over DistanceInChamferUnits, and lists the cells that changed in ChangedCells. */
	void CommitAndCollectChanges();

	/** Significance for a stored chamfer distance. Anchors sit at 0 distance, so they report MaxSignificance. */
	uint8 ToSignificance(uint8 ChamferDistance) const
	{
		return static_cast<uint8>(MaxSignificance - ChamferDistance / OrthogonalStepCost);
	}

	/** Tile rectangle the field mirrors. Kept so a Refresh can detect a reshape. */
	FNavMeshTileGridExtent TileExtent;

	/** Field-cell rectangle. Origin is zero; field coords are relative to TileExtent.Origin. */
	FNavMeshTileGridExtent FieldExtent;

	/** Chamfer distance to the nearest anchor per cell, clamped to MaxStoredDistance. Indexed by FieldExtent.ToIndex. */
	TArray<uint8> DistanceInChamferUnits;

	/** Sweep target. Committed into DistanceInChamferUnits, which is what makes the change list possible. */
	TArray<uint8> Scratch;

	/** Field cells whose significance moved in the last Refresh. */
	TArray<FIntPoint> ChangedCells;

	int32 DownsampleShift = 0;

	uint8 MaxSignificance = 0;

	/** MaxSignificance * OrthogonalStepCost. The distance an unreached cell holds, which reports significance 0. */
	uint8 MaxStoredDistance = 0;
};
