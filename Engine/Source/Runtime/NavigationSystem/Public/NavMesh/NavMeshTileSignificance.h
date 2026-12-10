// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Math/IntPoint.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "NavMesh/RecastNavMesh.h"

class FOutputDevice;

/** A tile the significance field spreads out from. */
struct FNavMeshSignificanceAnchor
{
	FIntPoint Coord = FIntPoint::ZeroValue;

	/** 0 ranks the anchor highest. N makes it rank as though it already sat N tiles from an anchor with no penalty. */
	int32 PenaltyInTiles = 0;
};

/** How an invoker's distance to the nearest seed location lowers its anchor. GetPenaltyInTiles holds the rule; an invoker with no seed to
 *  measure against gets no penalty. */
struct FNavMeshSeedDistancePenalty
{
	/** Tiles of seed distance per tile of penalty. 0 disables the penalty. */
	int32 TilesPerPenalty = 4;

	/** Caps the penalty, so an invoker far from every seed still ranks as though it sat this many tiles from a penalty-free anchor and
	 *  coverage still grows around it. */
	int32 MaxPenaltyInTiles = 40;

	bool IsEnabled() const { return TilesPerPenalty > 0; }

	/** The penalty for an invoker this far from its nearest seed: the distance over TilesPerPenalty, floored and capped. 0 when disabled. */
	int32 GetPenaltyInTiles(double SeedDistanceInTiles) const
	{
		return IsEnabled() ? FMath::Min(FMath::FloorToInt32(SeedDistanceInTiles / TilesPerPenalty), FMath::Max(MaxPenaltyInTiles, 0)) : 0;
	}
};

/**
 * How much each navmesh tile matters right now, as a number from 0 to MaxSignificance: MaxSignificance at an anchor, one less per
 * field cell of distance from the nearest anchor, 0 from MaxSignificance cells away. The field is a grid that may be coarser than
 * the tile grid: TargetFieldExtent caps the cells per side and a cell covers 1 << DownsampleShift tiles per side, so a large map
 * costs the same sweep as a small one.
 *
 * Refresh computes the field in two passes of a chamfer distance transform from the anchors (orthogonal step 3, diagonal step 4)
 * and lists the cells whose value changed.
 *
 * Holds no engine state, so it tests standalone. Game thread only.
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

	/** Inputs of one Refresh. */
	struct FRefreshParams
	{
		/** Tile-coord rectangle the field covers. */
		FNavMeshTileGridExtent TileExtent;

		/** The field halves until neither side exceeds this, which sets the downsample shift. */
		int32 TargetFieldExtent = 200;

		/** Significance at an anchor, dropping 1 per orthogonal field cell, so also how far out it reaches 0 on an axis.
		 *  Diagonally a cell costs 4, reaching 0 in three quarters of that. Clamped to 1 through MaxSupportedSignificance. */
		int32 MaxSignificance = 60;
	};

	/** Recomputes the field and the change list, ignoring anchors outside Params.TileExtent. Reallocates whenever the tile-to-cell
	 *  mapping (cell count, field width, shift or tile origin) or MaxSignificance moves, so a resized grid cannot alias another shape. */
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

	/** Tile rectangle the field mirrors. Empty before the first Refresh and after Reset. */
	const FNavMeshTileGridExtent& GetTileExtent() const
	{
		return TileExtent;
	}

	/** Significance of one field cell. Returns 0 outside GetFieldExtent() and before the first Refresh. */
	NAVIGATIONSYSTEM_API uint8 GetCellSignificance(const FIntPoint& FieldCoord) const;

	/** Tile rectangle a field cell covers, clipped to GetTileExtent() on the last row and column. Empty for a coord outside
	 *  GetFieldExtent(). Inverse of TileToFieldCoord: every tile in the result maps back to FieldCoord. */
	NAVIGATIONSYSTEM_API FNavMeshTileGridExtent GetCellTileExtent(const FIntPoint& FieldCoord) const;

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

/**
 * Ranks the tiles of one source by significance without sorting the tiles themselves. The source is a set-like view of tile coords;
 * TSet<FIntPoint> and FNavMeshNotBuiltTiles are the only instantiations. Tiles in the same field cell share one significance, so the
 * counter keeps one count per cell, sorts the cells that hold tiles by significance (a counting sort over at most MaxSignificance + 1
 * values), and walks the cells from one end, testing each tile of a cell against the source in tile order.
 *
 * The owner keeps the counts current with OnTileAdded and OnTileRemoved, sorts once per field refresh, then alternates Peek and
 * Pop: Peek finds the next member and holds it, Pop consumes it until the next sort. A member left peeked stays at the head of the walk for the
 * next call. When the field's tile-to-cell mapping changes, the counts are dropped and the next sort recounts the source. Game thread only.
 */
template<typename TileSourceType>
class TNavMeshTilesBySignificance final
{
public:
	/** The source gained TileCoord. No-op before the first sort. If Field's tile-to-cell mapping differs from the one the
	 *  counts were made under, drops the counts instead; the next sort recounts. */
	void OnTileAdded(const FNavMeshTileSignificanceField& Field, const FIntPoint& TileCoord);

	/** The source lost TileCoord. Same no-op and mapping rules as OnTileAdded. A cell that counted nothing means a writer skipped
	 *  a hook: the counts are dropped after an ensure, and the next sort recounts. */
	void OnTileRemoved(const FNavMeshTileSignificanceField& Field, const FIntPoint& TileCoord);

	/** Drops the counts, the recorded mapping, the sorted cells and the walk. */
	void Reset();

	/** True while the counts exist and were made under Field's current tile extent and downsample shift. */
	bool CountsMatchField(const FNavMeshTileSignificanceField& Field) const;

	/** Orders the cells that hold tiles by Field's current significance and restarts the walk at the least significant end. Recounts
	 *  first when the counts are missing or stale (see GetNumMismatchRecounts). An invalid field leaves nothing to walk and keeps the counts. */
	void SortLeastSignificantFirst(const FNavMeshTileSignificanceField& Field, const TileSourceType& TileSource);

	/** SortLeastSignificantFirst with the walk reversed: most significant first. */
	void SortMostSignificantFirst(const FNavMeshTileSignificanceField& Field, const TileSourceType& TileSource);

	/** Finds the next member of TileSource in walk order and holds it until Pop. Ties break by field-cell order, then by tile order in the cell.
	 *  Skips members that left the source. False before the first sort, and at the walk's end unless the hooks added members since the sort. */
	bool Peek(const FNavMeshTileSignificanceField& Field, const TileSourceType& TileSource, FIntPoint& OutTileCoord, uint8& OutSignificance);

	/** Consumes the member the last Peek returned until the walk is sorted again; that Peek must have succeeded. The re-sort Peek runs at the
	 *  walk's end, after hooks added members, restarts from the first cell, so a popped member still in the source can come up again. */
	void Pop()
	{
		checkf(Cursor.bHasPeeked, TEXT("Pop without a member held by Peek."));
		Cursor.bHasPeeked = false;
		++Cursor.TileIndex;
	}

	/** Source members outside the field's tile extent. They hold no cell, so a walk cannot reach them. */
	int32 GetNumTilesOutsideExtent() const
	{
		return NumTilesOutsideExtent;
	}

	/** Sorts that found the counts disagreeing with the source's size and recounted. Nonzero means a writer skipped a hook. */
	int32 GetNumMismatchRecounts() const
	{
		return NumMismatchRecounts;
	}

	/** True once a Recount has run and nothing dropped the counts since. */
	bool HasCounts() const
	{
		return NumTilesPerCell.Num() > 0;
	}

	/** Bytes held by the counts and the sort, for logging. */
	int32 GetAllocatedSize() const;

#if !UE_BUILD_SHIPPING
	/** Recounts TileSource into a scratch copy and logs every cell whose count disagrees, then the totals. */
	void ValidateTileCounts(const FNavMeshTileSignificanceField& Field, const TileSourceType& TileSource, FOutputDevice& Out) const;
#endif

private:
	/** Where the walk stands: the sorted cell, the tile inside it, the member the last Peek holds, and the direction. One per counter. */
	struct FCursor
	{
		/** Index into CellsBySignificance of the cell being walked. */
		int32 Slot = 0;

		/** Linear index inside that cell's tile rectangle, for FNavMeshTileGridExtent::ToCoord. */
		int32 TileIndex = 0;

		FIntPoint PeekedTileCoord = FIntPoint::ZeroValue;
		uint8 PeekedSignificance = 0;
		bool bHasPeeked = false;
		bool bLeastSignificantFirst = true;

		/** OnTileAdded ran since the last sort, so an exhausted walk has a reason to sort again. */
		bool bTilesAddedSinceSort = false;
	};

	/** Index into a per-cell array laid out by Field's field extent, or INDEX_NONE outside Field's tile extent. */
	static int32 CellIndexOf(const FNavMeshTileSignificanceField& Field, const FIntPoint& TileCoord);

	/** Counts TileSource per cell of Field and reports how many members fall inside and outside Field's tile extent. */
	static void CountTiles(const FNavMeshTileSignificanceField& Field
		, const TileSourceType& TileSource
		, TArray<uint32>& OutNumTilesPerCell
		, int32& OutNumTilesInsideExtent
		, int32& OutNumTilesOutsideExtent);

	/** Counts TileSource again under Field's current mapping. One walk of the source. On an invalid field leaves no counts. */
	void Recount(const FNavMeshTileSignificanceField& Field, const TileSourceType& TileSource);

	/** Body of both sorts: validates the counts, sorts the cells, restarts the walk from the chosen end. */
	void Sort(const FNavMeshTileSignificanceField& Field, const TileSourceType& TileSource, bool bLeastSignificantFirst);

	/** Fills SignificancePerCell, CellsBySignificance and CellStartPerSignificance from the counts. */
	void SortCellsBySignificance(const FNavMeshTileSignificanceField& Field);

	/** Rewinds Cursor to the walk's starting end and drops the held member. */
	void RestartWalk();

	/** Advances Cursor to the next TileSource member and holds it. Skips cells whose live count is zero. False at the far end. */
	bool FindNextLiveTile(const FNavMeshTileSignificanceField& Field, const TileSourceType& TileSource);

	/** Source tiles in each field cell, indexed by the field extent the counts were made under. Empty until the first Recount. */
	TArray<uint32> NumTilesPerCell;

	/** Sum of NumTilesPerCell. NumTilesInsideExtent + NumTilesOutsideExtent must equal the source's size, which a sort checks. */
	int32 NumTilesInsideExtent = 0;

	int32 NumTilesOutsideExtent = 0;

	int32 NumMismatchRecounts = 0;

	/** The tile-to-cell mapping the counts were made under. Same meaning as the field's members of the same names. */
	FNavMeshTileGridExtent TileExtent;
	int32 DownsampleShift = 0;

	/** Counting-sort result and scratch: the significance of every cell, the indices of the cells that held tiles at sort time
	 *  ascending by significance, and one start offset per value. */
	TArray<uint8> SignificancePerCell;
	TArray<int32> CellsBySignificance;
	TArray<int32> CellStartPerSignificance;

	FCursor Cursor;
};

#if PLATFORM_COMPILER_CLANG
#define UE_EXTERN_TEMPLATE_API NAVIGATIONSYSTEM_API
#else
#define UE_EXTERN_TEMPLATE_API
#endif

#if !UE_MERGED_MODULES
// The member bodies live in NavMeshTileSignificance.cpp, which instantiates the two sources named below. These declarations tell
// every other translation unit to link to those instantiations instead of compiling the bodies again. The export macro is used only
// under Clang (MSVC rejects extern with dllexport and links exported functions without dllimport), and skipped when modules are merged
// into one binary. A third TileSourceType needs a line there and here.
extern template class UE_EXTERN_TEMPLATE_API TNavMeshTilesBySignificance<TSet<FIntPoint>>;
extern template class UE_EXTERN_TEMPLATE_API TNavMeshTilesBySignificance<FNavMeshNotBuiltTiles>;
#endif

#undef UE_EXTERN_TEMPLATE_API
