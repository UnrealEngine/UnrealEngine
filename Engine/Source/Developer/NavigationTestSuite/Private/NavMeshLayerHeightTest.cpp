// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationTestTypes.h"

#if WITH_RECAST

#include "Containers/Array.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Optional.h"
#include "Misc/ScopeExit.h"
#include "Recast/Recast.h"

#define LOCTEXT_NAMESPACE "NavigationTest"

namespace FNavMeshLayerHeightTest
{

constexpr rcReal CellSizeUU = 10.;
constexpr rcReal CellHeightUU = 10.;
constexpr int32 TileSizeInCells = 16;
/** The two border sizes differ, as they can in FRecastTileGenerator, so a test fails when the code swaps them. */
constexpr int32 LowBorderSizeInCells = 4;
constexpr int32 HighBorderSizeInCells = 6;
constexpr int32 WalkableHeightInCells = 10;
constexpr int32 WalkableClimbInCells = 4;
constexpr int32 ChunkSizeInCells = 8;
constexpr int32 QuadVertexCount = 4;
constexpr int32 QuadTriangleCount = 2;
constexpr int32 CoordinatesPerVertex = 3;
constexpr rcReal GroundExtentInTiles = 2.;
/** Coordinates, along each axis, of the two tiles and of the two cells on either side of the origin. */
constexpr int32 CoordinatesAroundOrigin[] = { -1, 0 };
constexpr int32 TilesPerAxisAroundOrigin = 2;
constexpr rcReal SlopeDirections[] = { -1., 1. };
/** HeightfieldMinYUU is a multiple of CellHeightUU, so Recast rounds heights up to multiples of CellHeightUU. */
constexpr rcReal HeightfieldMinYUU = -200.;
constexpr rcReal HeightfieldMaxYUU = 400.;
/** With this height and slope the four cells around the origin reach 5, 8, 8 and 11, so one rasterizes at 20 and three at 10. */
constexpr rcReal GroundHeightAtOriginUU = 5.;
constexpr rcReal GroundSlope = 0.3;
/** Distance between the origin and the edges of a quarter quad. It keeps the quad out of the cells of the neighbor tiles. */
constexpr rcReal QuarterQuadInsetUU = 5.;
/** A ceiling this far above the ground at the origin leaves less than WalkableHeightInCells of room, so the ground under it is not walkable. */
constexpr rcReal BlockingCeilingHeightUU = 50.;
/**
 * A ceiling this far above the ground at the origin rasterizes exactly WalkableHeightInCells above the lowest cell at the origin.
 * That cell stays walkable, and a higher stored height leaves less room than that under the ceiling.
 */
constexpr rcReal TightCeilingHeightUU = 107.;
/** Rise between two plateaus. One rise is under WalkableClimbInCells, so the plateaus connect; three rises are over it. */
constexpr rcReal PlateauRiseUU = 30.;
/**
 * Distances along the tile edge between the tile corner and the two edge cells that TestEdgeCellHeights reads, with the default ground.
 * At the first distance the cell across the edge rasterizes one cell height above the edge cell. At the second it rasterizes at the same
 * height, and the cell that touches the edge cell only at a corner rasterizes one cell height higher.
 */
constexpr int32 EdgeCellDistanceWithHigherCellAcrossInCells = 2;
constexpr int32 EdgeCellDistanceWithHigherDiagonalCellInCells = 3;

/**
 * Returns true when ai.nav.EnableSpanHeightRasterizationFix is on, which is its default. Recast then rounds heights up,
 * as FSurfacePlane::GetCellHeightUU does.
 */
bool IsSpanHeightRasterizationFixEnabled()
{
	const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.nav.EnableSpanHeightRasterizationFix"));
	return !Variable || Variable->GetBool();
}

/** Plane in Recast coordinates, given by its height at the origin and its slope along each axis. */
struct FSurfacePlane
{
	rcReal HeightAtOriginUU = GroundHeightAtOriginUU;
	rcReal SlopeX = GroundSlope;
	rcReal SlopeZ = GroundSlope;

	rcReal GetHeightUU(const rcReal X, const rcReal Z) const
	{
		return HeightAtOriginUU + SlopeX * X + SlopeZ * Z;
	}

	/** Returns the height Recast gives to the cell whose low corner is (CellMinX, CellMinZ): the highest point of the cell, rounded up. */
	rcReal GetCellHeightUU(const rcReal CellMinX, const rcReal CellMinZ) const
	{
		const rcReal HighestX = CellMinX + (SlopeX > 0. ? CellSizeUU : 0.);
		const rcReal HighestZ = CellMinZ + (SlopeZ > 0. ? CellSizeUU : 0.);
		return FMath::CeilToDouble(GetHeightUU(HighestX, HighestZ) / CellHeightUU) * CellHeightUU;
	}

	/** Returns the height of the highest of the four cells that meet at the origin. */
	rcReal GetHighestCellHeightAtOriginUU() const
	{
		rcReal HighestCellHeightUU = HeightfieldMinYUU;
		for (const int32 CellZ : CoordinatesAroundOrigin)
		{
			for (const int32 CellX : CoordinatesAroundOrigin)
			{
				HighestCellHeightUU = FMath::Max(HighestCellHeightUU, GetCellHeightUU(CellX * CellSizeUU, CellZ * CellSizeUU));
			}
		}

		return HighestCellHeightUU;
	}
};

/** A flat quad over the quarter of the ground that tile (TileX, TileZ) lies in. */
struct FQuarterQuad
{
	int32 TileX = 0;
	int32 TileZ = 0;
	rcReal HeightAboveGroundAtOriginUU = 0.;
	uint8 Area = RC_WALKABLE_AREA;
};

/** Names one tile to build and the scene it is built over. TileX and TileZ are -1 or 0, so the four tiles meet at the origin. */
struct FTileBuild
{
	rcRegionPartitioning Partitioning = RC_REGION_WATERSHED;
	FSurfacePlane Ground;
	TArray<FQuarterQuad> QuarterQuads;
	int32 TileX = 0;
	int32 TileZ = 0;
};

/** Rasterizes the part of a plane between two corners. */
void RasterizeQuad(rcContext& Context, rcHeightfield& Heightfield, const FSurfacePlane& Plane, const rcReal MinCorner[2], const rcReal MaxCorner[2]
	, const uint8 Area)
{
	const rcReal Corners[QuadVertexCount][2] = { { MinCorner[0], MinCorner[1] }, { MinCorner[0], MaxCorner[1] }
		, { MaxCorner[0], MaxCorner[1] }, { MaxCorner[0], MinCorner[1] } };
	rcReal Vertices[QuadVertexCount * CoordinatesPerVertex];
	for (int32 CornerIndex = 0; CornerIndex < QuadVertexCount; ++CornerIndex)
	{
		rcReal* Vertex = &Vertices[CornerIndex * CoordinatesPerVertex];
		Vertex[0] = Corners[CornerIndex][0];
		Vertex[1] = Plane.GetHeightUU(Corners[CornerIndex][0], Corners[CornerIndex][1]);
		Vertex[2] = Corners[CornerIndex][1];
	}

	const int32 Triangles[QuadTriangleCount * CoordinatesPerVertex] = { 0, 1, 2, 0, 2, 3 };
	const uint8 Areas[QuadTriangleCount] = { Area, Area };
	rcRasterizeTriangles(&Context, Vertices, QuadVertexCount, Triangles, Areas, QuadTriangleCount, Heightfield);
}

/** Heights read from the one layer of a built tile. */
struct FLayerSample
{
	/** Height stored for the requested layer cell. */
	rcReal CellHeightUU = 0.;
	/** Upper vertical bound of the layer. */
	rcReal LayerMaxHeightUU = 0.;
};

/**
 * Builds the layers of a tile over its scene and reads layer cell (CellX, CellZ).
 * @return false when a Recast step fails or the tile does not have exactly one layer.
 */
bool SampleLayer(const FTileBuild& Tile, const int32 CellX, const int32 CellZ, FLayerSample& OutSample)
{
	const rcReal TileSizeUU = TileSizeInCells * CellSizeUU;
	const rcReal LowBorderSizeUU = LowBorderSizeInCells * CellSizeUU;
	const rcReal HighBorderSizeUU = HighBorderSizeInCells * CellSizeUU;
	const int32 HeightfieldSizeInCells = TileSizeInCells + LowBorderSizeInCells + HighBorderSizeInCells;
	const rcReal BoundsMin[3] = { Tile.TileX * TileSizeUU - LowBorderSizeUU, HeightfieldMinYUU, Tile.TileZ * TileSizeUU - LowBorderSizeUU };
	const rcReal BoundsMax[3] = { (Tile.TileX + 1) * TileSizeUU + HighBorderSizeUU, HeightfieldMaxYUU
		, (Tile.TileZ + 1) * TileSizeUU + HighBorderSizeUU };

	const bool bEnableLogAndTimers = false;
	rcContext Context(bEnableLogAndTimers);
	rcHeightfield* Heightfield = rcAllocHeightfield();
	rcCompactHeightfield* CompactHeightfield = rcAllocCompactHeightfield();
	rcHeightfieldLayerSet* LayerSet = rcAllocHeightfieldLayerSet();
	ON_SCOPE_EXIT
	{
		rcFreeHeightField(Heightfield);
		rcFreeCompactHeightfield(CompactHeightfield);
		// A layer builder that fails to allocate the layers leaves a layer count without an array, which rcFreeHeightfieldLayerSet reads.
		if (LayerSet && !LayerSet->layers)
		{
			LayerSet->nlayers = 0;
		}

		rcFreeHeightfieldLayerSet(LayerSet);
	};

	if (!Heightfield || !CompactHeightfield || !LayerSet
		|| !rcCreateHeightfield(&Context, *Heightfield, HeightfieldSizeInCells, HeightfieldSizeInCells, BoundsMin, BoundsMax, CellSizeUU
			, CellHeightUU))
	{
		return false;
	}

	// One quad of ground covers the four tiles and their borders.
	const rcReal GroundExtentUU = GroundExtentInTiles * TileSizeUU;
	const rcReal GroundMin[2] = { -GroundExtentUU, -GroundExtentUU };
	const rcReal GroundMax[2] = { GroundExtentUU, GroundExtentUU };
	RasterizeQuad(Context, *Heightfield, Tile.Ground, GroundMin, GroundMax, RC_WALKABLE_AREA);

	for (const FQuarterQuad& Quad : Tile.QuarterQuads)
	{
		FSurfacePlane FlatPlane;
		FlatPlane.HeightAtOriginUU = Tile.Ground.HeightAtOriginUU + Quad.HeightAboveGroundAtOriginUU;
		FlatPlane.SlopeX = 0.;
		FlatPlane.SlopeZ = 0.;
		const rcReal QuadMin[2] = { Quad.TileX < 0 ? -GroundExtentUU : QuarterQuadInsetUU, Quad.TileZ < 0 ? -GroundExtentUU : QuarterQuadInsetUU };
		const rcReal QuadMax[2] = { Quad.TileX < 0 ? -QuarterQuadInsetUU : GroundExtentUU, Quad.TileZ < 0 ? -QuarterQuadInsetUU : GroundExtentUU };
		RasterizeQuad(Context, *Heightfield, FlatPlane, QuadMin, QuadMax, Quad.Area);
	}

	// The ground under a low quad has no room to walk. The generator removes such spans the same way.
	rcFilterWalkableLowHeightSpans(&Context, WalkableHeightInCells, *Heightfield);

	if (!rcBuildCompactHeightfield(&Context, WalkableHeightInCells, WalkableClimbInCells, *Heightfield, *CompactHeightfield))
	{
		return false;
	}

	const rcBorderSize Border = { LowBorderSizeInCells, HighBorderSizeInCells };
	bool bHasBuiltLayers = false;
	switch (Tile.Partitioning)
	{
	case RC_REGION_MONOTONE:
		bHasBuiltLayers = rcBuildHeightfieldLayersMonotone(&Context, *CompactHeightfield, Border, WalkableHeightInCells, *LayerSet);
		break;
	case RC_REGION_WATERSHED:
		bHasBuiltLayers = rcBuildDistanceField(&Context, *CompactHeightfield)
			&& rcBuildHeightfieldLayers(&Context, *CompactHeightfield, Border, WalkableHeightInCells, *LayerSet);
		break;
	case RC_REGION_CHUNKY:
		bHasBuiltLayers = rcBuildHeightfieldLayersChunky(&Context, *CompactHeightfield, Border, WalkableHeightInCells, ChunkSizeInCells, *LayerSet);
		break;
	default:
		break;
	}

	if (!bHasBuiltLayers || LayerSet->nlayers != 1)
	{
		return false;
	}

	const rcHeightfieldLayer& Layer = LayerSet->layers[0];
	OutSample.CellHeightUU = Layer.bmin[1] + Layer.heights[CellX + CellZ * Layer.width] * Layer.ch;
	OutSample.LayerMaxHeightUU = Layer.bmax[1];
	return true;
}

/** Height each tile around the origin must store for its cell at the origin, indexed [TileZ + 1][TileX + 1]. An unset entry skips the tile. */
struct FExpectedCornerHeights
{
	TOptional<rcReal> HeightsUU[TilesPerAxisAroundOrigin][TilesPerAxisAroundOrigin];

	TOptional<rcReal>& ForTile(const int32 TileX, const int32 TileZ)
	{
		return HeightsUU[TileZ + 1][TileX + 1];
	}

	void SetAll(const rcReal HeightUU)
	{
		for (const int32 TileZ : CoordinatesAroundOrigin)
		{
			for (const int32 TileX : CoordinatesAroundOrigin)
			{
				ForTile(TileX, TileZ) = HeightUU;
			}
		}
	}
};

struct FLayerHeightTestBase : FNavigationTestBase
{
	/** Tests that each tile around the origin stores its expected height for its cell at the origin, inside the bounds of its layer. */
	bool TestCornerCellHeights(FTileBuild Scene, FExpectedCornerHeights Expected)
	{
		for (const int32 TileZ : CoordinatesAroundOrigin)
		{
			for (const int32 TileX : CoordinatesAroundOrigin)
			{
				const TOptional<rcReal>& ExpectedHeightUU = Expected.ForTile(TileX, TileZ);
				if (!ExpectedHeightUU.IsSet())
				{
					continue;
				}

				Scene.TileX = TileX;
				Scene.TileZ = TileZ;
				const int32 CellX = (TileX < 0) ? TileSizeInCells - 1 : 0;
				const int32 CellZ = (TileZ < 0) ? TileSizeInCells - 1 : 0;
				FLayerSample Corner;
				AITEST_TRUE(FString::Printf(TEXT("Every Recast step of tile (%d, %d) should succeed and build exactly one layer"), TileX, TileZ)
					, SampleLayer(Scene, CellX, CellZ, Corner));
				AITEST_EQUAL(FString::Printf(TEXT("Corner cell height of tile (%d, %d)"), TileX, TileZ), Corner.CellHeightUU
					, ExpectedHeightUU.GetValue());
				AITEST_TRUE(FString::Printf(TEXT("Layer bounds of tile (%d, %d) should contain the corner cell height"), TileX, TileZ)
					, Corner.CellHeightUU <= Corner.LayerMaxHeightUU);
			}
		}

		return true;
	}

	/**
	 * Tests that the four tiles around the origin store the same height for their cell at the origin: the height of the highest of the
	 * four cells that meet there. Each slope direction puts that highest cell in a different tile.
	 */
	bool TestTileCornerHeights(const rcRegionPartitioning Partitioning)
	{
		for (const rcReal SlopeDirectionZ : SlopeDirections)
		{
			for (const rcReal SlopeDirectionX : SlopeDirections)
			{
				FTileBuild Scene;
				Scene.Partitioning = Partitioning;
				Scene.Ground.SlopeX = GroundSlope * SlopeDirectionX;
				Scene.Ground.SlopeZ = GroundSlope * SlopeDirectionZ;

				// The cell diagonal to the highest cell is the lowest, and its two side neighbors do not reach the highest height.
				const rcReal HighestCellHeightUU = Scene.Ground.GetHighestCellHeightAtOriginUU();
				const rcReal LowestCellHeightUU = Scene.Ground.GetCellHeightUU(SlopeDirectionX > 0. ? -CellSizeUU : 0.
					, SlopeDirectionZ > 0. ? -CellSizeUU : 0.);
				AITEST_TRUE("The lowest cell at the origin should rasterize below the highest one", LowestCellHeightUU < HighestCellHeightUU);

				FExpectedCornerHeights Expected;
				Expected.SetAll(HighestCellHeightUU);
				if (!TestCornerCellHeights(Scene, Expected))
				{
					return false;
				}
			}
		}

		return true;
	}

	/**
	 * Tests the tile corner when the ground of one of the two tiles next to the lowest cell lies under a low ceiling and is not walkable.
	 * The lowest cell then reaches the highest cell through its other side neighbor only, one walk direction per ceiling position.
	 */
	bool TestTileCornerHeightsWithBlockedSide(const rcRegionPartitioning Partitioning)
	{
		// With the default ground the lowest cell is in tile (-1, -1) and the highest in tile (0, 0).
		const int32 SideTiles[][2] = { { 0, -1 }, { -1, 0 } };
		for (const int32* SideTile : SideTiles)
		{
			FTileBuild Scene;
			Scene.Partitioning = Partitioning;
			Scene.QuarterQuads.Add({ SideTile[0], SideTile[1], BlockingCeilingHeightUU, RC_NULL_AREA });

			FExpectedCornerHeights Expected;
			Expected.SetAll(Scene.Ground.GetHighestCellHeightAtOriginUU());
			Expected.ForTile(SideTile[0], SideTile[1]).Reset();
			if (!TestCornerCellHeights(Scene, Expected))
			{
				return false;
			}
		}

		return true;
	}

	/**
	 * Tests four plateaus that rise by one step each around the origin, from tile (-1, -1) through (0, -1) and (0, 0) to (-1, 0).
	 * The lowest and the highest plateau do not connect to each other, so the lowest reaches the highest only by a walk of three steps.
	 */
	bool TestTileCornerHeightsAroundSteps(const rcRegionPartitioning Partitioning)
	{
		FTileBuild Scene;
		Scene.Partitioning = Partitioning;
		Scene.Ground.SlopeX = 0.;
		Scene.Ground.SlopeZ = 0.;
		Scene.QuarterQuads.Add({ 0, -1, PlateauRiseUU, RC_WALKABLE_AREA });
		Scene.QuarterQuads.Add({ 0, 0, 2. * PlateauRiseUU, RC_WALKABLE_AREA });
		Scene.QuarterQuads.Add({ -1, 0, 3. * PlateauRiseUU, RC_WALKABLE_AREA });

		FSurfacePlane HighestPlateau = Scene.Ground;
		HighestPlateau.HeightAtOriginUU += 3. * PlateauRiseUU;
		FExpectedCornerHeights Expected;
		Expected.SetAll(HighestPlateau.GetCellHeightUU(-CellSizeUU, 0.));
		return TestCornerCellHeights(Scene, Expected);
	}

	/**
	 * Tests the tile corner when the lowest cell lies under a ceiling that leaves exactly the walkable height above it. The four tiles
	 * still store the height of the highest cell: the room under a ceiling does not limit the stored height.
	 */
	bool TestTileCornerHeightsUnderTightCeiling(const rcRegionPartitioning Partitioning)
	{
		// With the default ground the lowest cell is in tile (-1, -1).
		FTileBuild Scene;
		Scene.Partitioning = Partitioning;
		Scene.QuarterQuads.Add({ -1, -1, TightCeilingHeightUU, RC_NULL_AREA });

		FExpectedCornerHeights Expected;
		Expected.SetAll(Scene.Ground.GetHighestCellHeightAtOriginUU());
		return TestCornerCellHeights(Scene, Expected);
	}

	/**
	 * Tests two cells on a tile edge, away from the tile corners. Each stores the higher of its own height and the height of the cell
	 * across the edge, and does not take the height of a cell that touches it only at a corner.
	 */
	bool TestEdgeCellHeights(const rcRegionPartitioning Partitioning)
	{
		FTileBuild Tile;
		Tile.Partitioning = Partitioning;
		Tile.TileX = -1;
		Tile.TileZ = -1;

		// The cells lie on the edge of tile (-1, -1) that runs along the Z axis at X = 0.
		const int32 CellX = TileSizeInCells - 1;
		const rcReal CellMinX = -CellSizeUU;
		const rcReal CellAcrossMinX = 0.;
		for (const int32 DistanceInCells : { EdgeCellDistanceWithHigherCellAcrossInCells, EdgeCellDistanceWithHigherDiagonalCellInCells })
		{
			const int32 CellZ = TileSizeInCells - 1 - DistanceInCells;
			const rcReal CellMinZ = -(DistanceInCells + 1) * CellSizeUU;
			const rcReal OwnHeightUU = Tile.Ground.GetCellHeightUU(CellMinX, CellMinZ);
			const rcReal HeightAcrossUU = Tile.Ground.GetCellHeightUU(CellAcrossMinX, CellMinZ);
			const rcReal DiagonalHeightUU = Tile.Ground.GetCellHeightUU(CellAcrossMinX, CellMinZ + CellSizeUU);
			const rcReal ExpectedHeightUU = FMath::Max(OwnHeightUU, HeightAcrossUU);

			if (DistanceInCells == EdgeCellDistanceWithHigherCellAcrossInCells)
			{
				AITEST_TRUE("The cell across the edge should rasterize higher than the edge cell", OwnHeightUU < HeightAcrossUU);
			}
			else
			{
				AITEST_TRUE("The cell diagonal to the edge cell should rasterize higher than the cell across the edge"
					, ExpectedHeightUU < DiagonalHeightUU);
			}

			FLayerSample EdgeCell;
			AITEST_TRUE("Every Recast step of tile (-1, -1) should succeed and build exactly one layer", SampleLayer(Tile, CellX, CellZ, EdgeCell));
			AITEST_EQUAL(FString::Printf(TEXT("Height of the edge cell %d cells from the corner of tile (-1, -1)"), DistanceInCells)
				, EdgeCell.CellHeightUU, ExpectedHeightUU);
		}

		return true;
	}

	bool TestTileBorderHeights(const rcRegionPartitioning Partitioning)
	{
		// The scenes expect heights that Recast rounds up. The test reads the variable and never sets it,
		// because tile generation reads it on other threads.
		if (!IsSpanHeightRasterizationFixEnabled())
		{
			GetTestRunner().AddInfo(TEXT("Skipped: the scenes need ai.nav.EnableSpanHeightRasterizationFix to be on"));
			return true;
		}

		return TestTileCornerHeights(Partitioning)
			&& TestTileCornerHeightsWithBlockedSide(Partitioning)
			&& TestTileCornerHeightsAroundSteps(Partitioning)
			&& TestTileCornerHeightsUnderTightCeiling(Partitioning)
			&& TestEdgeCellHeights(Partitioning);
	}
};

//----------------------------------------------------------------------//
// Layer heights on the tile border, watershed layers
//----------------------------------------------------------------------//
struct FLayerHeight_TileBorderWatershed : FLayerHeightTestBase
{
	virtual bool InstantTest() override
	{
		return TestTileBorderHeights(RC_REGION_WATERSHED);
	}
};

IMPLEMENT_AI_INSTANT_TEST(FLayerHeight_TileBorderWatershed, "System.Navigation.NavMesh.LayerHeight.TileBorderWatershed");

//----------------------------------------------------------------------//
// Layer heights on the tile border, monotone layers
//----------------------------------------------------------------------//
struct FLayerHeight_TileBorderMonotone : FLayerHeightTestBase
{
	virtual bool InstantTest() override
	{
		return TestTileBorderHeights(RC_REGION_MONOTONE);
	}
};

IMPLEMENT_AI_INSTANT_TEST(FLayerHeight_TileBorderMonotone, "System.Navigation.NavMesh.LayerHeight.TileBorderMonotone");

//----------------------------------------------------------------------//
// Layer heights on the tile border, chunky layers
//----------------------------------------------------------------------//
struct FLayerHeight_TileBorderChunky : FLayerHeightTestBase
{
	virtual bool InstantTest() override
	{
		return TestTileBorderHeights(RC_REGION_CHUNKY);
	}
};

IMPLEMENT_AI_INSTANT_TEST(FLayerHeight_TileBorderChunky, "System.Navigation.NavMesh.LayerHeight.TileBorderChunky");

} // namespace FNavMeshLayerHeightTest

#undef LOCTEXT_NAMESPACE

#endif // WITH_RECAST
