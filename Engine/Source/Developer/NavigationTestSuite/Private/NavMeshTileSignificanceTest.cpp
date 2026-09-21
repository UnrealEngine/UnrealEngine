// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigationTestTypes.h"
#include "NavMesh/NavMeshTileSignificance.h"

#define LOCTEXT_NAMESPACE "NavigationTest"

namespace FNavMeshTileSignificanceTest
{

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
IMPLEMENT_AI_INSTANT_TEST(FSignificance_SingleAnchorFalloff, "System.Navigation.TileSignificance.SingleAnchorFalloff");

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
IMPLEMENT_AI_INSTANT_TEST(FSignificance_NearestAnchorWins, "System.Navigation.TileSignificance.NearestAnchorWins");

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
IMPLEMENT_AI_INSTANT_TEST(FSignificance_PenaltyLowersAnchor, "System.Navigation.TileSignificance.PenaltyLowersAnchor");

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
IMPLEMENT_AI_INSTANT_TEST(FSignificance_SubCellPenaltyStillCosts, "System.Navigation.TileSignificance.SubCellPenaltyStillCosts");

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
IMPLEMENT_AI_INSTANT_TEST(FSignificance_FloorsAtZero, "System.Navigation.TileSignificance.FloorsAtZero");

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
IMPLEMENT_AI_INSTANT_TEST(FSignificance_DownsampleSharesValues, "System.Navigation.TileSignificance.DownsampleSharesValues");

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
IMPLEMENT_AI_INSTANT_TEST(FSignificance_ChangeListTracksMovement, "System.Navigation.TileSignificance.ChangeListTracksMovement");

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
IMPLEMENT_AI_INSTANT_TEST(FSignificance_DegenerateInputs, "System.Navigation.TileSignificance.DegenerateInputs");

//----------------------------------------------------------------------//
// Negative origin: tile coords map through TileExtent.Origin, and an anchor outside the extent seeds nothing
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
IMPLEMENT_AI_INSTANT_TEST(FSignificance_NegativeOriginMapsTiles, "System.Navigation.TileSignificance.NegativeOriginMapsTiles");

} // namespace FNavMeshTileSignificanceTest

#undef LOCTEXT_NAMESPACE
