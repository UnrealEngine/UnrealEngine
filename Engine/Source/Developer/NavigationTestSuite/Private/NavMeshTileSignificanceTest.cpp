// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationTestTypes.h"
#include "Containers/Set.h"
#include "NavMesh/NavMeshTileSignificance.h"

#define LOCTEXT_NAMESPACE "NavigationTest"

namespace FNavMeshTileSignificanceTest
{

/** The counter instantiated over a TSet, the type the generator uses for its held tiles (ExistingTileSet). */
using FHeldTilesBySignificance = TNavMeshTilesBySignificance<TSet<FIntPoint>>;

/** Side x Side tiles with Origin (0,0), so TileToFieldCoord subtracts nothing and a tile coord is its own field coord
 *  whenever Side fits TargetFieldExtent. */
static FNavMeshTileSignificanceField::FRefreshParams MakeParams(int32 Side, int32 TargetFieldExtent, int32 MaxSignificance)
{
	FNavMeshTileSignificanceField::FRefreshParams Params;
	Params.TileExtent = FNavMeshTileGridExtent{ FIntPoint::ZeroValue, Side, Side };
	Params.TargetFieldExtent = TargetFieldExtent;
	Params.MaxSignificance = MaxSignificance;
	return Params;
}

//----------------------------------------------------------------------//
// One anchor with no penalty: chamfer 3-4 gives 3*max + min, and significance is Max minus that over 3
//----------------------------------------------------------------------//
struct FSignificance_SingleAnchorFalloff : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		FNavMeshTileSignificanceField Field;
		const FNavMeshSignificanceAnchor Anchors[] = { { FIntPoint(0, 0), 0 } };
		Field.Refresh(MakeParams(32, 200, 60), Anchors);

		AITEST_EQUAL("Anchor cell is the most significant", (int32)Field.GetTileSignificance(FIntPoint(0, 0)), 60);
		AITEST_EQUAL("Orthogonal neighbor costs 3, so drops 1", (int32)Field.GetTileSignificance(FIntPoint(1, 0)), 59);
		AITEST_EQUAL("Other orthogonal neighbor drops 1", (int32)Field.GetTileSignificance(FIntPoint(0, 1)), 59);
		AITEST_EQUAL("Diagonal neighbor costs 4, so also drops 1", (int32)Field.GetTileSignificance(FIntPoint(1, 1)), 59);
		AITEST_EQUAL("Two orthogonal steps cost 6, so drop 2", (int32)Field.GetTileSignificance(FIntPoint(2, 0)), 58);
		AITEST_EQUAL("3*2+1 = 7, so drops 2", (int32)Field.GetTileSignificance(FIntPoint(2, 1)), 58);
		AITEST_EQUAL("3*3+3 = 12, so drops 4", (int32)Field.GetTileSignificance(FIntPoint(3, 3)), 56);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_AUTORTFM(FSignificance_SingleAnchorFalloff, "System.Navigation.TileSignificance.SingleAnchorFalloff");

//----------------------------------------------------------------------//
// Two anchors: the nearer one wins, so significance takes the higher of the two
//----------------------------------------------------------------------//
struct FSignificance_NearestAnchorWins : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		FNavMeshTileSignificanceField Field;
		const FNavMeshSignificanceAnchor Anchors[] = { { FIntPoint(0, 0), 0 }, { FIntPoint(10, 0), 0 } };
		Field.Refresh(MakeParams(32, 200, 60), Anchors);

		AITEST_EQUAL("Tile 4 from the left anchor reads 56", (int32)Field.GetTileSignificance(FIntPoint(4, 0)), 56);
		AITEST_EQUAL("Tile 2 from the right anchor reads 58", (int32)Field.GetTileSignificance(FIntPoint(8, 0)), 58);
		AITEST_EQUAL("Midpoint is 5 from both, so reads 55", (int32)Field.GetTileSignificance(FIntPoint(5, 0)), 55);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_AUTORTFM(FSignificance_NearestAnchorWins, "System.Navigation.TileSignificance.NearestAnchorWins");

//----------------------------------------------------------------------//
// Penalty: a penalized anchor reports less than the maximum at its own cell
//----------------------------------------------------------------------//
struct FSignificance_PenaltyLowersAnchor : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		FNavMeshTileSignificanceField Field;
		const FNavMeshSignificanceAnchor Anchors[] = { { FIntPoint(0, 0), 0 }, { FIntPoint(20, 0), 4 } };
		Field.Refresh(MakeParams(32, 200, 60), Anchors);

		AITEST_EQUAL("A 4-tile penalty gives up 4 at its own cell", (int32)Field.GetTileSignificance(FIntPoint(20, 0)), 56);
		AITEST_EQUAL("One step from the penalized anchor reads 55", (int32)Field.GetTileSignificance(FIntPoint(21, 0)), 55);
		AITEST_EQUAL("The anchor with no penalty still reads the maximum", (int32)Field.GetTileSignificance(FIntPoint(0, 0)), 60);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_AUTORTFM(FSignificance_PenaltyLowersAnchor, "System.Navigation.TileSignificance.PenaltyLowersAnchor");

//----------------------------------------------------------------------//
// A penalty below one field cell still costs one, so a coarse grid keeps a penalized anchor below the rest
//----------------------------------------------------------------------//
struct FSignificance_SubCellPenaltyStillCosts : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		FNavMeshTileSignificanceField Field;

		// 400 tiles against a target of 200 gives shift 1, so one field cell spans 2 tiles and a 1-tile penalty
		// would truncate to zero without the floor.
		const FNavMeshSignificanceAnchor Anchors[] = { { FIntPoint(0, 0), 0 }, { FIntPoint(100, 0), 1 } };
		Field.Refresh(MakeParams(400, 200, 60), Anchors);

		AITEST_EQUAL("Shift is 1", Field.GetDownsampleShift(), 1);
		AITEST_EQUAL("The anchor with no penalty reads the maximum", (int32)Field.GetTileSignificance(FIntPoint(0, 0)), 60);
		AITEST_EQUAL("A 1-tile penalty still costs one level", (int32)Field.GetTileSignificance(FIntPoint(100, 0)), 59);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_AUTORTFM(FSignificance_SubCellPenaltyStillCosts, "System.Navigation.TileSignificance.SubCellPenaltyStillCosts");

//----------------------------------------------------------------------//
// Floor: ground beyond the last level reads 0, and so does anything off the grid
//----------------------------------------------------------------------//
struct FSignificance_FloorsAtZero : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		FNavMeshTileSignificanceField Field;
		const FNavMeshSignificanceAnchor Anchors[] = { { FIntPoint(0, 0), 0 } };
		Field.Refresh(MakeParams(64, 200, 5), Anchors);

		AITEST_EQUAL("Maximum is reported as configured", (int32)Field.GetMaxSignificance(), 5);
		AITEST_EQUAL("Anchor cell reads the maximum", (int32)Field.GetTileSignificance(FIntPoint(0, 0)), 5);
		AITEST_EQUAL("Four steps out reads 1", (int32)Field.GetTileSignificance(FIntPoint(4, 0)), 1);
		AITEST_EQUAL("Five steps out hits the floor", (int32)Field.GetTileSignificance(FIntPoint(5, 0)), 0);
		AITEST_EQUAL("Far beyond the floor stays 0", (int32)Field.GetTileSignificance(FIntPoint(60, 60)), 0);
		AITEST_EQUAL("Outside the tile extent reads 0", (int32)Field.GetTileSignificance(FIntPoint(1000, 1000)), 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_AUTORTFM(FSignificance_FloorsAtZero, "System.Navigation.TileSignificance.FloorsAtZero");

//----------------------------------------------------------------------//
// Downsampling: tiles sharing a field cell share a value, and the shift is derived
//----------------------------------------------------------------------//
struct FSignificance_DownsampleSharesValues : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		FNavMeshTileSignificanceField Field;
		const FNavMeshSignificanceAnchor Anchors[] = { { FIntPoint(0, 0), 0 } };

		// 400 tiles wide against a target of 200 halves once: shift 1, factor 2, field 200 x 200.
		Field.Refresh(MakeParams(400, 200, 60), Anchors);

		AITEST_EQUAL("Shift is 1", Field.GetDownsampleShift(), 1);
		AITEST_EQUAL("Field is 200 wide", Field.GetFieldExtent().Width, 200);

		AITEST_EQUAL("Tile (0,0) reads the maximum", (int32)Field.GetTileSignificance(FIntPoint(0, 0)), 60);
		AITEST_EQUAL("Tile (1,1) shares the anchor's field cell", (int32)Field.GetTileSignificance(FIntPoint(1, 1)), 60);
		AITEST_EQUAL("Tile (2,0) is one field cell out", (int32)Field.GetTileSignificance(FIntPoint(2, 0)), 59);
		AITEST_EQUAL("Tile (3,0) shares that field cell", (int32)Field.GetTileSignificance(FIntPoint(3, 0)), 59);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_AUTORTFM(FSignificance_DownsampleSharesValues, "System.Navigation.TileSignificance.DownsampleSharesValues");

//----------------------------------------------------------------------//
// Change list: populated when values move, empty when a refresh changes nothing
//----------------------------------------------------------------------//
struct FSignificance_ChangeListTracksMovement : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		FNavMeshTileSignificanceField Field;
		const FNavMeshTileSignificanceField::FRefreshParams Params = MakeParams(32, 200, 60);

		const FNavMeshSignificanceAnchor First[] = { { FIntPoint(0, 0), 0 } };
		Field.Refresh(Params, First);
		AITEST_TRUE("First refresh changes cells", Field.GetChangedCells().Num() > 0);

		Field.Refresh(Params, First);
		AITEST_EQUAL("An identical refresh changes nothing", Field.GetChangedCells().Num(), 0);

		const FNavMeshSignificanceAnchor Moved[] = { { FIntPoint(20, 20), 0 } };
		Field.Refresh(Params, Moved);
		AITEST_TRUE("Moving the anchor changes cells", Field.GetChangedCells().Num() > 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_AUTORTFM(FSignificance_ChangeListTracksMovement, "System.Navigation.TileSignificance.ChangeListTracksMovement");

//----------------------------------------------------------------------//
// Degenerate inputs: no anchors, an empty extent, and Reset
//----------------------------------------------------------------------//
struct FSignificance_DegenerateInputs : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		FNavMeshTileSignificanceField Field;

		Field.Refresh(MakeParams(32, 200, 7), TConstArrayView<FNavMeshSignificanceAnchor>());
		AITEST_TRUE("An anchorless refresh still produces a field", Field.IsValid());
		AITEST_EQUAL("Nothing is significant without anchors", (int32)Field.GetTileSignificance(FIntPoint(4, 4)), 0);

		const FNavMeshSignificanceAnchor Anchors[] = { { FIntPoint(0, 0), 0 } };
		Field.Refresh(MakeParams(0, 200, 7), Anchors);
		AITEST_FALSE("An empty extent leaves the field invalid", Field.IsValid());
		AITEST_EQUAL("An invalid field reads 0", (int32)Field.GetTileSignificance(FIntPoint(0, 0)), 0);

		Field.Reset();
		AITEST_FALSE("Reset leaves the field invalid", Field.IsValid());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_AUTORTFM(FSignificance_DegenerateInputs, "System.Navigation.TileSignificance.DegenerateInputs");

//----------------------------------------------------------------------//
// Negative origin: tile coords map through TileExtent.Origin, and an anchor outside the extent places nothing
//----------------------------------------------------------------------//
struct FSignificance_NegativeOriginMapsTiles : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		FNavMeshTileSignificanceField Field;

		// A 32-tile extent from (-16,-16) to (15,15), the shape GetTileGridExtent() reports for bounds centered on the origin.
		FNavMeshTileSignificanceField::FRefreshParams Params = MakeParams(32, 200, 60);
		Params.TileExtent.Origin = FIntPoint(-16, -16);

		// The second anchor sits one tile past the extent's positive edge.
		const FNavMeshSignificanceAnchor Anchors[] = { { FIntPoint(-16, -16), 0 }, { FIntPoint(16, 0), 0 } };
		Field.Refresh(Params, Anchors);

		FIntPoint FieldCoord;
		AITEST_TRUE("The negative corner maps into the field", Field.TileToFieldCoord(FIntPoint(-16, -16), FieldCoord));
		AITEST_EQUAL("It lands on field cell x 0", FieldCoord.X, 0);
		AITEST_EQUAL("It lands on field cell y 0", FieldCoord.Y, 0);
		AITEST_FALSE("A coord below the origin is outside", Field.TileToFieldCoord(FIntPoint(-17, 0), FieldCoord));

		AITEST_EQUAL("The anchor at the negative corner reads the maximum", (int32)Field.GetTileSignificance(FIntPoint(-16, -16)), 60);
		AITEST_EQUAL("One tile along the negative edge drops 1", (int32)Field.GetTileSignificance(FIntPoint(-15, -16)), 59);
		AITEST_EQUAL("Tile (0,0) is 16 diagonal steps: 3*16+16 = 64, so drops 21", (int32)Field.GetTileSignificance(FIntPoint(0, 0)), 39);
		AITEST_EQUAL("The tile beside the outside anchor reads the corner's 3*31+16 = 109, so 24"
			, (int32)Field.GetTileSignificance(FIntPoint(15, 0)), 24);
		AITEST_EQUAL("The outside anchor's own coord reads 0", (int32)Field.GetTileSignificance(FIntPoint(16, 0)), 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_AUTORTFM(FSignificance_NegativeOriginMapsTiles, "System.Navigation.TileSignificance.NegativeOriginMapsTiles");

//----------------------------------------------------------------------//
// Walks: one anchor at (0,0), so tile (k,0) has significance 60 - k and a set along that row has a known order
//----------------------------------------------------------------------//
/** One anchor at (0,0) on a 32 x 32 extent at shift 0, so tile (k,0) has significance 60 - k. */
static FNavMeshTileSignificanceField MakeSingleAnchorField()
{
	FNavMeshTileSignificanceField Field;
	const FNavMeshSignificanceAnchor Anchors[] = { { FIntPoint(0, 0), 0 } };
	Field.Refresh(MakeParams(32, 200, 60), Anchors);
	return Field;
}

static TSet<FIntPoint> MakeTilesOnRowZero(TConstArrayView<int32> XCoordinates)
{
	TSet<FIntPoint> Tiles;
	for (const int32 X : XCoordinates)
	{
		Tiles.Add(FIntPoint(X, 0));
	}

	return Tiles;
}

/** Builds a Side x Side grid where every tile is Built except the given X coordinates on row 0, and returns the NotBuilt view over it.
 *  OutGrid owns the bytes the view points into. */
static FNavMeshNotBuiltTiles MakeRowGrid(int32 Side, TConstArrayView<int32> NotBuiltXCoordinates, TArray<uint8>& OutGrid)
{
	const FNavMeshTileGridExtent Extent{ FIntPoint::ZeroValue, Side, Side };
	OutGrid.Init(static_cast<uint8>(ENavMeshTileBuildState::Built), Extent.Num());
	for (const int32 X : NotBuiltXCoordinates)
	{
		OutGrid[Extent.ToIndex(FIntPoint(X, 0))] = static_cast<uint8>(ENavMeshTileBuildState::NotBuilt);
	}

	return FNavMeshNotBuiltTiles{ OutGrid, Extent, NotBuiltXCoordinates.Num() };
}

/** Peeks and pops up to MaxNum members in walk order without changing the source. The significance array is parallel to the coords. */
template<typename TileSourceType>
static TArray<FIntPoint> PopInWalkOrder(TNavMeshTilesBySignificance<TileSourceType>& Tiles, const FNavMeshTileSignificanceField& Field
	, const TileSourceType& TileSet, int32 MaxNum, TArray<uint8>* OutSignificances = nullptr)
{
	TArray<FIntPoint> Popped;
	FIntPoint Coord;
	uint8 Significance = 0;
	while (Popped.Num() < MaxNum && Tiles.Peek(Field, TileSet, Coord, Significance))
	{
		Popped.Add(Coord);
		if (OutSignificances)
		{
			OutSignificances->Add(Significance);
		}

		Tiles.Pop();
	}

	return Popped;
}

/** What the owner does with a popped member: takes it out of the set and reports the removal. */
static void PopAndRemove(FHeldTilesBySignificance& Tiles, const FNavMeshTileSignificanceField& Field, TSet<FIntPoint>& TileSet
	, const FIntPoint& Coord)
{
	Tiles.Pop();
	TileSet.Remove(Coord);
	Tiles.OnTileRemoved(Field, Coord);
}

/** Five held tiles on row 0 walked least significant first come out from tile 30 (significance 30) up to the anchor tile (60), each with
 *  its significance. Nothing peeks before the first sort, nothing lies outside the extent and no recount happens. */
struct FSignificance_WalkLeastSignificantFirstIsAscending : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		const FNavMeshTileSignificanceField Field = MakeSingleAnchorField();

		const TSet<FIntPoint> Tiles = MakeTilesOnRowZero({ 0, 5, 10, 20, 30 });
		FHeldTilesBySignificance Held;
		FIntPoint Coord;
		uint8 Significance = 0;
		AITEST_FALSE("Nothing to peek before the first sort", Held.Peek(Field, Tiles, Coord, Significance));

		Held.SortLeastSignificantFirst(Field, Tiles);
		TArray<uint8> Significances;
		const TArray<FIntPoint> Walk = PopInWalkOrder(Held, Field, Tiles, 5, &Significances);
		AITEST_EQUAL("All five members come out", Walk.Num(), 5);
		AITEST_TRUE("Tile 30 (significance 30) comes first", Walk[0] == FIntPoint(30, 0));
		AITEST_EQUAL("with its significance", (int32)Significances[0], 30);
		AITEST_TRUE("Tile 20 (40) second", Walk[1] == FIntPoint(20, 0));
		AITEST_TRUE("Tile 10 (50) third", Walk[2] == FIntPoint(10, 0));
		AITEST_TRUE("Tile 5 (55) fourth", Walk[3] == FIntPoint(5, 0));
		AITEST_TRUE("The anchor tile (60) last", Walk[4] == FIntPoint(0, 0));
		AITEST_EQUAL("and reads 60", (int32)Significances[4], 60);
		AITEST_EQUAL("Nothing was outside the extent", Held.GetNumTilesOutsideExtent(), 0);
		AITEST_EQUAL("No mismatch recount on a fresh count", Held.GetNumMismatchRecounts(), 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSignificance_WalkLeastSignificantFirstIsAscending
	, "System.Navigation.TileSignificance.WalkLeastSignificantFirstIsAscending");

/** The same five tiles walked most significant first come out from the anchor tile (60) down to tile 30 (30); sorting again from the
 *  other end reuses the counts and walks tile 30 then tile 20 with no mismatch recount. */
struct FSignificance_WalkMostSignificantFirstIsDescending : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		const FNavMeshTileSignificanceField Field = MakeSingleAnchorField();

		const TSet<FIntPoint> Tiles = MakeTilesOnRowZero({ 0, 5, 10, 20, 30 });
		FHeldTilesBySignificance Held;
		Held.SortMostSignificantFirst(Field, Tiles);
		TArray<uint8> Significances;
		const TArray<FIntPoint> Walk = PopInWalkOrder(Held, Field, Tiles, 5, &Significances);
		AITEST_EQUAL("All five members come out", Walk.Num(), 5);
		AITEST_TRUE("The anchor tile (60) comes first", Walk[0] == FIntPoint(0, 0));
		AITEST_EQUAL("Its significance is 60", (int32)Significances[0], 60);
		AITEST_TRUE("Tile 5 (55) second", Walk[1] == FIntPoint(5, 0));
		AITEST_TRUE("Tile 10 (50) third", Walk[2] == FIntPoint(10, 0));
		AITEST_TRUE("Tile 20 (40) fourth", Walk[3] == FIntPoint(20, 0));
		AITEST_TRUE("Tile 30 (30) last", Walk[4] == FIntPoint(30, 0));
		AITEST_EQUAL("Its significance is 30", (int32)Significances[4], 30);

		// Sorting from the other end reuses the same counts; no recount happens.
		Held.SortLeastSignificantFirst(Field, Tiles);
		const TArray<FIntPoint> Reversed = PopInWalkOrder(Held, Field, Tiles, 2);
		AITEST_EQUAL("Two members from the bottom", Reversed.Num(), 2);
		AITEST_TRUE("Tile 30 first from the bottom", Reversed[0] == FIntPoint(30, 0));
		AITEST_TRUE("then tile 20", Reversed[1] == FIntPoint(20, 0));
		AITEST_EQUAL("No mismatch recount when switching ends", Held.GetNumMismatchRecounts(), 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSignificance_WalkMostSignificantFirstIsDescending
	, "System.Navigation.TileSignificance.WalkMostSignificantFirstIsDescending");

/** A second Peek returns the same member with the same significance until Pop consumes it; the next Peek then moves to the next member. */
struct FSignificance_PeekHoldsUntilPop : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		const FNavMeshTileSignificanceField Field = MakeSingleAnchorField();

		const TSet<FIntPoint> Tiles = MakeTilesOnRowZero({ 10, 20, 30 });
		FHeldTilesBySignificance Held;
		Held.SortLeastSignificantFirst(Field, Tiles);

		FIntPoint First;
		FIntPoint Again;
		uint8 Significance = 0;
		AITEST_TRUE("Peek finds the lowest member", Held.Peek(Field, Tiles, First, Significance));
		AITEST_TRUE("which is tile 30", First == FIntPoint(30, 0));
		AITEST_TRUE("A second Peek returns the same member", Held.Peek(Field, Tiles, Again, Significance) && Again == First);
		AITEST_EQUAL("with the same significance", (int32)Significance, 30);

		Held.Pop();
		AITEST_TRUE("After Pop the next member comes up", Held.Peek(Field, Tiles, Again, Significance));
		AITEST_TRUE("which is tile 20", Again == FIntPoint(20, 0));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSignificance_PeekHoldsUntilPop, "System.Navigation.TileSignificance.PeekHoldsUntilPop");

/** A member removed through OnTileRemoved while peeked is passed over, a cell whose count reached zero is skipped without testing its
 *  tiles, and a walk with nothing live left reports empty. The hooks keep the counts right, so no recount happens. */
struct FSignificance_PeekSkipsRemovedTiles : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		const FNavMeshTileSignificanceField Field = MakeSingleAnchorField();

		TSet<FIntPoint> Tiles = MakeTilesOnRowZero({ 10, 20, 30 });
		FHeldTilesBySignificance Held;
		Held.SortLeastSignificantFirst(Field, Tiles);

		FIntPoint Coord;
		uint8 Significance = 0;
		AITEST_TRUE("Peek holds tile 30", Held.Peek(Field, Tiles, Coord, Significance) && Coord == FIntPoint(30, 0));

		// The owner removes the held member through the hook without popping it.
		Tiles.Remove(FIntPoint(30, 0));
		Held.OnTileRemoved(Field, FIntPoint(30, 0));
		AITEST_TRUE("The walk passes over the member that left the set", Held.Peek(Field, Tiles, Coord, Significance));
		AITEST_TRUE("and holds tile 20", Coord == FIntPoint(20, 0));
		PopAndRemove(Held, Field, Tiles, Coord);

		// A cell whose count reached zero is skipped without testing any of its tiles.
		Tiles.Remove(FIntPoint(10, 0));
		Held.OnTileRemoved(Field, FIntPoint(10, 0));
		AITEST_FALSE("Nothing live remains and nothing was added, so the walk reports empty", Held.Peek(Field, Tiles, Coord, Significance));
		AITEST_EQUAL("The hooks kept the counts right, so no mismatch recount", Held.GetNumMismatchRecounts(), 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSignificance_PeekSkipsRemovedTiles, "System.Navigation.TileSignificance.PeekSkipsRemovedTiles");

/** A tile added through OnTileAdded into a cell the last sort left empty is found once the walk reaches its end and sorts again. With
 *  nothing added since that sort the next exhaustion reports empty, and a further add triggers a further sort. */
struct FSignificance_ExhaustedWalkResortsAfterAdds : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		const FNavMeshTileSignificanceField Field = MakeSingleAnchorField();

		TSet<FIntPoint> Tiles = MakeTilesOnRowZero({ 10, 20 });
		FHeldTilesBySignificance Held;
		Held.SortLeastSignificantFirst(Field, Tiles);

		FIntPoint Coord;
		uint8 Significance = 0;
		AITEST_TRUE("Tile 20 first", Held.Peek(Field, Tiles, Coord, Significance) && Coord == FIntPoint(20, 0));
		PopAndRemove(Held, Field, Tiles, Coord);
		AITEST_TRUE("Tile 10 second", Held.Peek(Field, Tiles, Coord, Significance) && Coord == FIntPoint(10, 0));
		PopAndRemove(Held, Field, Tiles, Coord);

		// A tile added to a cell that was empty at the last sort is not listed until the next sort;
		// a walk that reaches its end sorts again to find it.
		Tiles.Add(FIntPoint(31, 0));
		Held.OnTileAdded(Field, FIntPoint(31, 0));
		AITEST_TRUE("An exhausted walk sorts again and finds the tile added behind it", Held.Peek(Field, Tiles, Coord, Significance));
		AITEST_TRUE("which is tile 31", Coord == FIntPoint(31, 0));
		AITEST_EQUAL("at significance 29", (int32)Significance, 29);
		PopAndRemove(Held, Field, Tiles, Coord);
		AITEST_FALSE("Nothing was added since that sort, so the next exhaustion reports empty", Held.Peek(Field, Tiles, Coord, Significance));

		Tiles.Add(FIntPoint(25, 0));
		Held.OnTileAdded(Field, FIntPoint(25, 0));
		AITEST_TRUE("Another add, another sort: tile 25 comes up", Held.Peek(Field, Tiles, Coord, Significance) && Coord == FIntPoint(25, 0));
		AITEST_EQUAL("Every change went through a hook, so no mismatch recount", Held.GetNumMismatchRecounts(), 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSignificance_ExhaustedWalkResortsAfterAdds, "System.Navigation.TileSignificance.ExhaustedWalkResortsAfterAdds");

//----------------------------------------------------------------------//
// Counts: hooks track adds and removes, and a missed hook is caught by the size check and recounted
//----------------------------------------------------------------------//
struct FSignificance_WalkCountsAddsRemoves : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		const FNavMeshTileSignificanceField Field = MakeSingleAnchorField();

		TSet<FIntPoint> Tiles = MakeTilesOnRowZero({ 10, 20, 30 });
		FHeldTilesBySignificance Held;
		Held.SortLeastSignificantFirst(Field, Tiles);
		AITEST_TRUE("The first sort counts the set", Held.HasCounts());
		AITEST_TRUE("made under this field", Held.CountsMatchField(Field));

		Tiles.Add(FIntPoint(31, 0));
		Held.OnTileAdded(Field, FIntPoint(31, 0));
		Tiles.Remove(FIntPoint(30, 0));
		Held.OnTileRemoved(Field, FIntPoint(30, 0));

		Held.SortLeastSignificantFirst(Field, Tiles);
		AITEST_EQUAL("No recount was needed", Held.GetNumMismatchRecounts(), 0);
		TArray<FIntPoint> Walk = PopInWalkOrder(Held, Field, Tiles, 2);
		AITEST_TRUE("The added tile 31 (29) is now the lowest", Walk[0] == FIntPoint(31, 0));
		AITEST_TRUE("then tile 20 (40)", Walk[1] == FIntPoint(20, 0));

		// A writer that skips the hook: the count no longer matches the set's size.
		Tiles.Add(FIntPoint(25, 0));
		Held.SortLeastSignificantFirst(Field, Tiles);
		AITEST_EQUAL("The size check forced one recount", Held.GetNumMismatchRecounts(), 1);
		Walk = PopInWalkOrder(Held, Field, Tiles, 3);
		AITEST_TRUE("and the order is right anyway: tile 31", Walk[0] == FIntPoint(31, 0));
		AITEST_TRUE("then tile 25 (35)", Walk[1] == FIntPoint(25, 0));
		AITEST_TRUE("then tile 20 (40)", Walk[2] == FIntPoint(20, 0));

		// A tile outside the extent goes into the outside count, so the size check still balances.
		Tiles.Add(FIntPoint(100, 100));
		Held.OnTileAdded(Field, FIntPoint(100, 100));
		Held.SortLeastSignificantFirst(Field, Tiles);
		AITEST_EQUAL("One tile outside the extent", Held.GetNumTilesOutsideExtent(), 1);
		AITEST_EQUAL("No further recount", Held.GetNumMismatchRecounts(), 1);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSignificance_WalkCountsAddsRemoves, "System.Navigation.TileSignificance.WalkCountsAddsRemoves");

//----------------------------------------------------------------------//
// Reshape: a changed downsample shift invalidates the counts, a hook drops them, and the next sort recounts
//----------------------------------------------------------------------//
struct FSignificance_WalkRecountsOnReshape : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		FNavMeshTileSignificanceField Field;
		const FNavMeshSignificanceAnchor Anchors[] = { { FIntPoint(0, 0), 0 } };
		Field.Refresh(MakeParams(32, 200, 60), Anchors);

		TSet<FIntPoint> Tiles = MakeTilesOnRowZero({ 10, 20, 30 });
		FHeldTilesBySignificance Held;
		Held.SortLeastSignificantFirst(Field, Tiles);

		// 32 tiles against a target of 8 gives shift 2: same tile extent, different mapping.
		Field.Refresh(MakeParams(32, 8, 60), Anchors);
		AITEST_EQUAL("Shift is 2", Field.GetDownsampleShift(), 2);
		AITEST_FALSE("Counts no longer match the field", Held.CountsMatchField(Field));

		Tiles.Add(FIntPoint(31, 0));
		Held.OnTileAdded(Field, FIntPoint(31, 0));
		AITEST_FALSE("A hook against the new mapping drops the counts", Held.HasCounts());
		FIntPoint Coord;
		uint8 Significance = 0;
		AITEST_FALSE("Without counts there is nothing to walk", Held.Peek(Field, Tiles, Coord, Significance));

		Held.SortLeastSignificantFirst(Field, Tiles);
		AITEST_TRUE("The sort recounted", Held.CountsMatchField(Field));
		AITEST_EQUAL("No mismatch was flagged, the counts were simply gone", Held.GetNumMismatchRecounts(), 0);
		TArray<uint8> Significances;
		const TArray<FIntPoint> Walk = PopInWalkOrder(Held, Field, Tiles, 4, &Significances);
		AITEST_EQUAL("Four tiles walked", Walk.Num(), 4);

		// Tiles 28-31 share field cell 7 at shift 2 and have significance 53; tile 20 sits in cell 5 and has significance 55.
		AITEST_TRUE("The lowest cell's tiles come first, in tile order", Walk[0] == FIntPoint(30, 0) && Walk[1] == FIntPoint(31, 0));
		AITEST_TRUE("then tile 20", Walk[2] == FIntPoint(20, 0));
		AITEST_TRUE("then tile 10", Walk[3] == FIntPoint(10, 0));
		AITEST_EQUAL("Tiles 30 and 31 share level 53", (int32)Significances[0], 53);
		AITEST_EQUAL("and tile 20 reads 55", (int32)Significances[2], 55);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSignificance_WalkRecountsOnReshape, "System.Navigation.TileSignificance.WalkRecountsOnReshape");

/** An empty set walks nothing; a set sorted against a field that was never refreshed walks nothing and keeps the counts made under the
 *  valid field; a fresh counter sorted against an invalid field makes no counts. The one recount comes from the earlier empty-set count. */
struct FSignificance_WalkOfInvalidFieldIsEmpty : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		const FNavMeshTileSignificanceField Field = MakeSingleAnchorField();

		FHeldTilesBySignificance Held;
		FIntPoint Coord;
		uint8 Significance = 0;
		Held.SortLeastSignificantFirst(Field, TSet<FIntPoint>());
		AITEST_FALSE("An empty set walks nothing", Held.Peek(Field, TSet<FIntPoint>(), Coord, Significance));

		// A sort against an invalid field leaves nothing to walk and keeps the counts made under the valid field.
		const TSet<FIntPoint> Tiles = MakeTilesOnRowZero({ 0, 5 });
		Held.SortLeastSignificantFirst(Field, Tiles);
		AITEST_EQUAL("The counts were made over the empty set, so the size check recounted once", Held.GetNumMismatchRecounts(), 1);
		FNavMeshTileSignificanceField InvalidField;
		Held.SortLeastSignificantFirst(InvalidField, Tiles);
		AITEST_FALSE("An invalid field walks nothing", Held.Peek(InvalidField, Tiles, Coord, Significance));
		AITEST_TRUE("and keeps the counts made under the valid field", Held.CountsMatchField(Field));

		FHeldTilesBySignificance NeverCounted;
		NeverCounted.SortLeastSignificantFirst(InvalidField, Tiles);
		AITEST_FALSE("A fresh unit walks nothing from an invalid field", NeverCounted.Peek(InvalidField, Tiles, Coord, Significance));
		AITEST_FALSE("and makes no counts", NeverCounted.HasCounts());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSignificance_WalkOfInvalidFieldIsEmpty, "System.Navigation.TileSignificance.WalkOfInvalidFieldIsEmpty");

//----------------------------------------------------------------------//
// Cell tile extents: every tile of every cell maps back to that cell, the cells tile the extent exactly, and the last
// row and column are clipped
//----------------------------------------------------------------------//
struct FSignificance_CellTileExtentInvertsMapping : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		FNavMeshTileSignificanceField Field;
		const FNavMeshSignificanceAnchor Anchors[] = { { FIntPoint(0, 0), 0 } };

		// 33 tiles against a target of 20 gives shift 1: 17 cells per side, the last covering one tile instead of two.
		FNavMeshTileSignificanceField::FRefreshParams Params = MakeParams(33, 20, 60);
		Params.TileExtent.Origin = FIntPoint(-16, -16);
		Field.Refresh(Params, Anchors);
		AITEST_EQUAL("Shift is 1", Field.GetDownsampleShift(), 1);
		AITEST_EQUAL("17 cells per side", Field.GetFieldExtent().Width, 17);

		int32 NumTilesCovered = 0;
		bool bEveryTileMapsBack = true;
		for (int32 CellY = 0; CellY < Field.GetFieldExtent().Height; ++CellY)
		{
			for (int32 CellX = 0; CellX < Field.GetFieldExtent().Width; ++CellX)
			{
				const FIntPoint FieldCoord(CellX, CellY);
				const FNavMeshTileGridExtent CellTiles = Field.GetCellTileExtent(FieldCoord);
				NumTilesCovered += CellTiles.Num();
				for (int32 Y = 0; Y < CellTiles.Height; ++Y)
				{
					for (int32 X = 0; X < CellTiles.Width; ++X)
					{
						FIntPoint MappedBack;
						const FIntPoint TileCoord(CellTiles.Origin.X + X, CellTiles.Origin.Y + Y);
						bEveryTileMapsBack &= Field.TileToFieldCoord(TileCoord, MappedBack) && MappedBack == FieldCoord;
					}
				}
			}
		}

		AITEST_EQUAL("The cells cover the tile extent exactly once", NumTilesCovered, 33 * 33);
		AITEST_TRUE("Every tile maps back to its cell", bEveryTileMapsBack);
		AITEST_TRUE("The first cell starts at the tile origin", Field.GetCellTileExtent(FIntPoint(0, 0)).Origin == FIntPoint(-16, -16));
		AITEST_EQUAL("A full cell is two tiles wide", Field.GetCellTileExtent(FIntPoint(0, 0)).Width, 2);
		AITEST_EQUAL("The last cell is clipped to one tile", Field.GetCellTileExtent(FIntPoint(16, 16)).Width, 1);
		AITEST_EQUAL("A cell outside the field is empty", Field.GetCellTileExtent(FIntPoint(17, 0)).Num(), 0);
		AITEST_EQUAL("Cell and tile significance agree", Field.GetCellSignificance(FIntPoint(1, 0)), Field.GetTileSignificance(FIntPoint(-14, -16)));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSignificance_CellTileExtentInvertsMapping, "System.Navigation.TileSignificance.CellTileExtentInvertsMapping");

//----------------------------------------------------------------------//
// The NotBuilt walk: the same unit over FNavMeshNotBuiltTiles
//----------------------------------------------------------------------//
struct FSignificance_NotBuiltWalkReadsGrid : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		const FNavMeshTileSignificanceField Field = MakeSingleAnchorField();

		TArray<uint8> Grid;
		const FNavMeshNotBuiltTiles NotBuiltTiles = MakeRowGrid(32, { 0, 5, 10, 20, 30 }, Grid);
		AITEST_EQUAL("The view counts the NotBuilt bytes", NotBuiltTiles.Num(), 5);
		AITEST_TRUE("A NotBuilt byte is a member", NotBuiltTiles.Contains(FIntPoint(5, 0)));
		AITEST_FALSE("A Built byte is not", NotBuiltTiles.Contains(FIntPoint(6, 0)));
		AITEST_FALSE("A coord outside the extent is not", NotBuiltTiles.Contains(FIntPoint(32, 0)));

		TArray<FIntPoint> Iterated;
		for (const FIntPoint& Coord : NotBuiltTiles)
		{
			Iterated.Add(Coord);
		}

		AITEST_EQUAL("Iteration yields every NotBuilt tile", Iterated.Num(), 5);
		AITEST_TRUE("in grid order", Iterated[0] == FIntPoint(0, 0) && Iterated[4] == FIntPoint(30, 0));

		TNavMeshTilesBySignificance<FNavMeshNotBuiltTiles> NotBuilt;
		NotBuilt.SortMostSignificantFirst(Field, NotBuiltTiles);
		TArray<uint8> Significances;
		const TArray<FIntPoint> Walk = PopInWalkOrder(NotBuilt, Field, NotBuiltTiles, 5, &Significances);
		AITEST_EQUAL("All five members come out", Walk.Num(), 5);
		AITEST_TRUE("The anchor tile (60) comes first", Walk[0] == FIntPoint(0, 0));
		AITEST_EQUAL("Its significance is 60", (int32)Significances[0], 60);
		AITEST_TRUE("Tile 30 (30) last", Walk[4] == FIntPoint(30, 0));
		AITEST_EQUAL("No mismatch recount on a fresh count", NotBuilt.GetNumMismatchRecounts(), 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSignificance_NotBuiltWalkReadsGrid, "System.Navigation.TileSignificance.NotBuiltWalkReadsGrid");

/** A 40-wide grid over a 32-wide field: the NotBuilt tile at X 36 is counted outside the extent and never walked. When its byte flips to
 *  Built and the hook reports it, the outside count follows without a recount. */
struct FSignificance_NotBuiltWalkCountsTilesOutsideExtent : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		// The field covers 32 x 32 tiles while the grid runs to 40, so a tile at X >= 32 has no field cell.
		const FNavMeshTileSignificanceField Field = MakeSingleAnchorField();

		TArray<uint8> Grid;
		FNavMeshNotBuiltTiles NotBuiltTiles = MakeRowGrid(40, { 5, 36 }, Grid);
		TNavMeshTilesBySignificance<FNavMeshNotBuiltTiles> NotBuilt;
		NotBuilt.SortMostSignificantFirst(Field, NotBuiltTiles);
		AITEST_EQUAL("One NotBuilt tile lies outside the field", NotBuilt.GetNumTilesOutsideExtent(), 1);

		FIntPoint Coord;
		uint8 Significance = 0;
		AITEST_TRUE("The walk reaches the tile inside the field"
			, NotBuilt.Peek(Field, NotBuiltTiles, Coord, Significance) && Coord == FIntPoint(5, 0));
		NotBuilt.Pop();
		AITEST_FALSE("and never the one outside it", NotBuilt.Peek(Field, NotBuiltTiles, Coord, Significance));

		// The outside tile is built: its byte flips and the owner reports the change, so the outside count updates without a recount.
		Grid[NotBuiltTiles.Extent.ToIndex(FIntPoint(36, 0))] = static_cast<uint8>(ENavMeshTileBuildState::Built);
		NotBuilt.OnTileRemoved(Field, FIntPoint(36, 0));
		NotBuiltTiles.NumNotBuiltTiles = 1;
		AITEST_EQUAL("The outside count follows the hook", NotBuilt.GetNumTilesOutsideExtent(), 0);
		NotBuilt.SortMostSignificantFirst(Field, NotBuiltTiles);
		AITEST_EQUAL("and the size check finds nothing to recount", NotBuilt.GetNumMismatchRecounts(), 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSignificance_NotBuiltWalkCountsTilesOutsideExtent
	, "System.Navigation.TileSignificance.NotBuiltWalkCountsTilesOutsideExtent");

/** With 4 by 4 tile cells, building the only NotBuilt tile empties its cell and the walk reports empty in one read. A tile reverting to
 *  NotBuilt in a cell the sort never listed is found by the re-sort of an exhausted walk, two cells from the anchor. */
struct FSignificance_NotBuiltWalkSkipsFullyBuiltCell : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		// 32 tiles against a target of 8 gives shift 2: cells of 4 x 4 tiles, so cell 1 holds tiles 4 to 7 and cell 2 tiles 8 to 11.
		FNavMeshTileSignificanceField Field;
		const FNavMeshSignificanceAnchor Anchors[] = { { FIntPoint(0, 0), 0 } };
		Field.Refresh(MakeParams(32, 8, 60), Anchors);

		TArray<uint8> Grid;
		FNavMeshNotBuiltTiles NotBuiltTiles = MakeRowGrid(32, { 5 }, Grid);
		TNavMeshTilesBySignificance<FNavMeshNotBuiltTiles> NotBuilt;
		NotBuilt.SortMostSignificantFirst(Field, NotBuiltTiles);

		FIntPoint Coord;
		uint8 Significance = 0;
		AITEST_TRUE("The one NotBuilt tile is peeked", NotBuilt.Peek(Field, NotBuiltTiles, Coord, Significance) && Coord == FIntPoint(5, 0));
		AITEST_EQUAL("in cell 1, one cell from the anchor", (int32)Significance, 59);

		// The tile is built: its grid byte flips and the owner reports the change, as SetTileBuildState does.
		Grid[NotBuiltTiles.Extent.ToIndex(FIntPoint(5, 0))] = static_cast<uint8>(ENavMeshTileBuildState::Built);
		NotBuilt.OnTileRemoved(Field, FIntPoint(5, 0));
		NotBuiltTiles.NumNotBuiltTiles = 0;
		AITEST_FALSE("Every cell is fully Built, so the walk reports empty", NotBuilt.Peek(Field, NotBuiltTiles, Coord, Significance));

		// A tile goes back to NotBuilt in a cell the last sort did not list; a walk that reaches its end sorts again to find it.
		Grid[NotBuiltTiles.Extent.ToIndex(FIntPoint(9, 0))] = static_cast<uint8>(ENavMeshTileBuildState::NotBuilt);
		NotBuilt.OnTileAdded(Field, FIntPoint(9, 0));
		NotBuiltTiles.NumNotBuiltTiles = 1;
		AITEST_TRUE("The walk finds the tile added behind it", NotBuilt.Peek(Field, NotBuiltTiles, Coord, Significance) && Coord == FIntPoint(9, 0));
		AITEST_EQUAL("in cell 2, two cells from the anchor", (int32)Significance, 58);
		AITEST_EQUAL("Both transitions went through the hooks, so no mismatch recount", NotBuilt.GetNumMismatchRecounts(), 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSignificance_NotBuiltWalkSkipsFullyBuiltCell, "System.Navigation.TileSignificance.NotBuiltWalkSkipsFullyBuiltCell");

/** Byte flips reported through the hooks need no recount and keep the walk order right. A flip made without the hook is caught by the
 *  size check, which forces one recount and still yields the right order. */
struct FSignificance_NotBuiltWalkCountsTransitions : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		const FNavMeshTileSignificanceField Field = MakeSingleAnchorField();

		TArray<uint8> Grid;
		FNavMeshNotBuiltTiles NotBuiltTiles = MakeRowGrid(32, { 10, 20, 30 }, Grid);
		TNavMeshTilesBySignificance<FNavMeshNotBuiltTiles> NotBuilt;
		NotBuilt.SortLeastSignificantFirst(Field, NotBuiltTiles);

		// One tile lands, one reverts, both reported.
		Grid[NotBuiltTiles.Extent.ToIndex(FIntPoint(30, 0))] = static_cast<uint8>(ENavMeshTileBuildState::Built);
		NotBuilt.OnTileRemoved(Field, FIntPoint(30, 0));
		Grid[NotBuiltTiles.Extent.ToIndex(FIntPoint(31, 0))] = static_cast<uint8>(ENavMeshTileBuildState::NotBuilt);
		NotBuilt.OnTileAdded(Field, FIntPoint(31, 0));

		NotBuilt.SortLeastSignificantFirst(Field, NotBuiltTiles);
		AITEST_EQUAL("No recount was needed", NotBuilt.GetNumMismatchRecounts(), 0);
		TArray<FIntPoint> Walk = PopInWalkOrder(NotBuilt, Field, NotBuiltTiles, 3);
		AITEST_EQUAL("Three members", Walk.Num(), 3);
		AITEST_TRUE("Tile 31 (29) is the lowest", Walk[0] == FIntPoint(31, 0));
		AITEST_TRUE("then tile 20 (40)", Walk[1] == FIntPoint(20, 0));
		AITEST_TRUE("then tile 10 (50)", Walk[2] == FIntPoint(10, 0));

		// A writer that flips a byte without the hook: the count no longer matches the view's size.
		Grid[NotBuiltTiles.Extent.ToIndex(FIntPoint(25, 0))] = static_cast<uint8>(ENavMeshTileBuildState::NotBuilt);
		NotBuiltTiles.NumNotBuiltTiles = 4;
		NotBuilt.SortLeastSignificantFirst(Field, NotBuiltTiles);
		AITEST_EQUAL("The size check forced one recount", NotBuilt.GetNumMismatchRecounts(), 1);
		Walk = PopInWalkOrder(NotBuilt, Field, NotBuiltTiles, 2);
		AITEST_TRUE("and the order is right anyway: tile 31, then tile 25 (35)", Walk[0] == FIntPoint(31, 0) && Walk[1] == FIntPoint(25, 0));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSignificance_NotBuiltWalkCountsTransitions, "System.Navigation.TileSignificance.NotBuiltWalkCountsTransitions");

/** Refreshing the field at another downsample shift over the same tile extent invalidates the counts; the next hook drops them, and
 *  the next sort recounts from the grid with no mismatch flagged. */
struct FSignificance_NotBuiltRecountOnReshape : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		FNavMeshTileSignificanceField Field;
		const FNavMeshSignificanceAnchor Anchors[] = { { FIntPoint(0, 0), 0 } };
		Field.Refresh(MakeParams(32, 200, 60), Anchors);

		TArray<uint8> Grid;
		FNavMeshNotBuiltTiles NotBuiltTiles = MakeRowGrid(32, { 10, 20, 30 }, Grid);
		TNavMeshTilesBySignificance<FNavMeshNotBuiltTiles> NotBuilt;
		NotBuilt.SortLeastSignificantFirst(Field, NotBuiltTiles);

		// Same tile extent, a different mapping: 32 tiles against a target of 8 gives shift 2.
		Field.Refresh(MakeParams(32, 8, 60), Anchors);
		AITEST_FALSE("Counts no longer match the field", NotBuilt.CountsMatchField(Field));

		Grid[NotBuiltTiles.Extent.ToIndex(FIntPoint(31, 0))] = static_cast<uint8>(ENavMeshTileBuildState::NotBuilt);
		NotBuilt.OnTileAdded(Field, FIntPoint(31, 0));
		NotBuiltTiles.NumNotBuiltTiles = 4;
		AITEST_FALSE("A hook against the new mapping drops the counts", NotBuilt.HasCounts());

		NotBuilt.SortLeastSignificantFirst(Field, NotBuiltTiles);
		AITEST_TRUE("The sort recounted from the grid", NotBuilt.CountsMatchField(Field));
		AITEST_EQUAL("No mismatch was flagged, the counts were simply gone", NotBuilt.GetNumMismatchRecounts(), 0);
		TArray<uint8> Significances;
		const TArray<FIntPoint> Walk = PopInWalkOrder(NotBuilt, Field, NotBuiltTiles, 4, &Significances);
		AITEST_EQUAL("Four tiles walked", Walk.Num(), 4);

		// Tiles 28-31 share field cell 7 at shift 2 and have significance 53; tile 20 sits in cell 5 and has significance 55.
		AITEST_TRUE("The lowest cell's tiles come first, in tile order", Walk[0] == FIntPoint(30, 0) && Walk[1] == FIntPoint(31, 0));
		AITEST_TRUE("then tile 20", Walk[2] == FIntPoint(20, 0));
		AITEST_EQUAL("Tiles 30 and 31 share level 53", (int32)Significances[0], 53);
		AITEST_EQUAL("and tile 20 reads 55", (int32)Significances[2], 55);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSignificance_NotBuiltRecountOnReshape, "System.Navigation.TileSignificance.NotBuiltRecountOnReshape");

//----------------------------------------------------------------------//
// The seed distance penalty: distance over TilesPerPenalty, floored, capped at MaxPenaltyInTiles, 0 when TilesPerPenalty is 0
//----------------------------------------------------------------------//
struct FSignificance_SeedDistancePenaltyRule : FNavigationTestBase
{
	virtual bool InstantTest() override
	{
		FNavMeshSeedDistancePenalty Penalty;
		Penalty.TilesPerPenalty = 1;
		Penalty.MaxPenaltyInTiles = 40;
		AITEST_TRUE("A positive scale enables the rule", Penalty.IsEnabled());
		AITEST_EQUAL("At the seed there is no penalty", Penalty.GetPenaltyInTiles(0.0), 0);
		AITEST_EQUAL("Two and a half tiles floor to 2", Penalty.GetPenaltyInTiles(2.5), 2);
		AITEST_EQUAL("Far away the cap holds", Penalty.GetPenaltyInTiles(1000.0), 40);

		Penalty.TilesPerPenalty = 4;
		AITEST_EQUAL("Four tiles per penalty: 10 tiles cost 2", Penalty.GetPenaltyInTiles(10.0), 2);

		Penalty.MaxPenaltyInTiles = -5;
		AITEST_EQUAL("A negative cap acts as 0", Penalty.GetPenaltyInTiles(10.0), 0);

		Penalty.MaxPenaltyInTiles = 40;
		Penalty.TilesPerPenalty = 0;
		AITEST_FALSE("Scale 0 disables the rule", Penalty.IsEnabled());
		AITEST_EQUAL("Disabled: no penalty at any distance", Penalty.GetPenaltyInTiles(1000.0), 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSignificance_SeedDistancePenaltyRule, "System.Navigation.TileSignificance.SeedDistancePenaltyRule");

} // namespace FNavMeshTileSignificanceTest

#undef LOCTEXT_NAMESPACE
