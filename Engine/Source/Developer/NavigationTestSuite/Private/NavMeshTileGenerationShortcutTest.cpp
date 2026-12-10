// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationTestTypes.h"

#if WITH_RECAST

#include "Containers/Array.h"
#include "DetourTileCache/DetourTileCacheBuilder.h"
#include "Math/RandomStream.h"
#include "Recast/Recast.h"

namespace FNavMeshTileGenerationShortcutTest
{

constexpr int32 HeightfieldSizeInCells = 24;
constexpr rcReal CellSizeUU = 10.;
constexpr rcReal CellHeightUU = 5.;
constexpr rcReal HeightfieldMinYUU = -100.;
constexpr rcReal HeightfieldMaxYUU = 100.;
constexpr rcReal WalkableSlopeAngleDegrees = 45.;
constexpr int32 WalkableClimbInCells = 2;
constexpr int32 TriangleCount = 600;
constexpr int32 RandomSeed = 7;
/** Triangles reach this far past each side of the heightfield, so that many of them miss it in x, z or y. */
constexpr rcReal MarginUU = 120.;
constexpr rcReal MaxTriangleSizeUU = 60.;
constexpr int32 LayerSizeInCells = 32;
constexpr unsigned char WalkableLayerArea = 1;
constexpr unsigned char MarkedLayerArea = 7;
constexpr unsigned char FilterLayerArea = WalkableLayerArea;
/** Polygons with more vertices than the row test of dtMarkConvexArea handles take its pointInPoly path. */
constexpr int32 LargePolygonVertexCount = 80;
/** The height range of the convex areas holds the height 0 of every layer cell. */
constexpr dtReal MinAreaHeightUU = -1.;
constexpr dtReal MaxAreaHeightUU = 1.;

/** Returns pointInPoly of DetourTileCacheBuilder.cpp: the reference for the cells that dtMarkConvexArea and dtReplaceConvexArea mark. */
bool IsInsidePolygon(const TArray<dtReal>& Verts, const dtReal* Point)
{
	const int32 NumVerts = Verts.Num() / 3;
	bool bInside = false;
	for (int32 i = 0, j = NumVerts - 1; i < NumVerts; j = i++)
	{
		const dtReal* Vi = &Verts[i * 3];
		const dtReal* Vj = &Verts[j * 3];
		if (((Vi[2] > Point[2]) != (Vj[2] > Point[2])) && (Point[0] < (Vj[0] - Vi[0]) * (Point[2] - Vi[2]) / (Vj[2] - Vi[2]) + Vi[0]))
		{
			bInside = !bInside;
		}
	}

	return bInside;
}

/** Owns a heightfield of HeightfieldSizeInCells cells per side, with its origin at (0, HeightfieldMinYUU, 0). */
struct FScopedHeightfield
{
	explicit FScopedHeightfield(rcContext& Context, const bool bAllocateTempSpanColumns)
	{
		const rcReal BoundsMin[3] = { 0., HeightfieldMinYUU, 0. };
		const rcReal BoundsMax[3] = { HeightfieldSizeInCells * CellSizeUU, HeightfieldMaxYUU, HeightfieldSizeInCells * CellSizeUU };
		Heightfield = rcAllocHeightfield();
		bIsValid = Heightfield != nullptr && rcCreateHeightfield(&Context, *Heightfield, HeightfieldSizeInCells, HeightfieldSizeInCells, BoundsMin
			, BoundsMax, CellSizeUU, CellHeightUU, bAllocateTempSpanColumns);
	}

	~FScopedHeightfield()
	{
		rcFreeHeightField(Heightfield);
	}

	rcHeightfield* Heightfield = nullptr;
	bool bIsValid = false;
};

/** Returns true when both heightfields hold the same spans, column by column and in the same order. */
bool HaveSameSpans(const rcHeightfield& A, const rcHeightfield& B, int32& OutNumSpans)
{
	OutNumSpans = 0;
	for (int32 Column = 0; Column < A.width * A.height; ++Column)
	{
		const rcSpan* SpanA = A.spans[Column];
		const rcSpan* SpanB = B.spans[Column];
		for (; SpanA && SpanB; SpanA = SpanA->next, SpanB = SpanB->next)
		{
			if (SpanA->data.smin != SpanB->data.smin || SpanA->data.smax != SpanB->data.smax || SpanA->data.area != SpanB->data.area)
			{
				return false;
			}

			++OutNumSpans;
		}

		if (SpanA || SpanB)
		{
			return false;
		}
	}

	return true;
}

struct FNavMeshTileGenerationShortcutTestBase : FNavigationTestBase
{
	/**
	 * Rasterizes random triangles, many outside the heightfield, once with the areas of rcMarkWalkableTriangles and once only the
	 * triangles that rcMarkWalkableTrianglesOverlappingHeightfield lists, with its areas. Both must give the same spans.
	 */
	bool TestOnlyOverlappingTrianglesAddSpans(const int RasterizationFlags)
	{
		rcContext Context(/*state*/ false);
		const bool bAsFilledConvex = (RasterizationFlags & RC_RASTERIZE_AS_FILLED_CONVEX) != 0;

		FRandomStream Random(RandomSeed);
		TArray<rcReal> Verts;
		TArray<int32> Tris;
		const rcReal MinXZ = -MarginUU;
		const rcReal MaxXZ = HeightfieldSizeInCells * CellSizeUU + MarginUU;
		for (int32 TriangleIndex = 0; TriangleIndex < TriangleCount; ++TriangleIndex)
		{
			const rcReal CenterX = Random.FRandRange(MinXZ, MaxXZ);
			const rcReal CenterZ = Random.FRandRange(MinXZ, MaxXZ);
			const rcReal CenterY = Random.FRandRange(HeightfieldMinYUU - MarginUU, HeightfieldMaxYUU + MarginUU);
			// One triangle in four is flat, so both the flat and the sloped paths of the rasterizer run.
			const bool bIsFlat = Random.RandRange(0, 3) == 0;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				Tris.Add(Verts.Num() / 3);
				Verts.Add(CenterX + Random.FRandRange(-MaxTriangleSizeUU, MaxTriangleSizeUU));
				Verts.Add(bIsFlat ? CenterY : CenterY + Random.FRandRange(-MaxTriangleSizeUU, MaxTriangleSizeUU));
				Verts.Add(CenterZ + Random.FRandRange(-MaxTriangleSizeUU, MaxTriangleSizeUU));
			}
		}

		const int32 NumVerts = Verts.Num() / 3;
		const rcReal VertsMin[3] = { MinXZ - MaxTriangleSizeUU, HeightfieldMinYUU - MarginUU - MaxTriangleSizeUU, MinXZ - MaxTriangleSizeUU };
		const rcReal VertsMax[3] = { MaxXZ + MaxTriangleSizeUU, HeightfieldMaxYUU + MarginUU + MaxTriangleSizeUU, MaxXZ + MaxTriangleSizeUU };

		FScopedHeightfield Reference(Context, bAsFilledConvex);
		FScopedHeightfield Listed(Context, bAsFilledConvex);
		AITEST_TRUE("Both heightfields should be created", Reference.bIsValid && Listed.bIsValid);

		TArray<unsigned char> ReferenceAreas;
		ReferenceAreas.SetNumZeroed(TriangleCount);
		rcMarkWalkableTriangles(&Context, WalkableSlopeAngleDegrees, Verts.GetData(), NumVerts, Tris.GetData(), TriangleCount
			, ReferenceAreas.GetData());
		rcRasterizeTriangles(&Context, Verts.GetData(), NumVerts, Tris.GetData(), ReferenceAreas.GetData(), TriangleCount, *Reference.Heightfield
			, WalkableClimbInCells, RasterizationFlags, /*rasterizationMasks*/ nullptr, VertsMin, VertsMax);

		TArray<int32> ListedTris;
		ListedTris.SetNumUninitialized(TriangleCount * 3);
		TArray<unsigned char> ListedAreas;
		ListedAreas.SetNumUninitialized(TriangleCount);
		const int32 NumListed = rcMarkWalkableTrianglesOverlappingHeightfield(&Context, WalkableSlopeAngleDegrees, Verts.GetData(), NumVerts
			, Tris.GetData(), TriangleCount, *Listed.Heightfield, ListedTris.GetData(), ListedAreas.GetData());
		rcRasterizeTriangles(&Context, Verts.GetData(), NumVerts, ListedTris.GetData(), ListedAreas.GetData(), NumListed, *Listed.Heightfield
			, WalkableClimbInCells, RasterizationFlags, /*rasterizationMasks*/ nullptr, VertsMin, VertsMax);

		AITEST_TRUE("Some triangles should miss the heightfield and some should reach it", NumListed > 0 && NumListed < TriangleCount);

		// The listed triangles keep their order and the area that rcMarkWalkableTriangles gives them.
		int32 SourceIndex = 0;
		for (int32 ListedIndex = 0; ListedIndex < NumListed; ++ListedIndex, ++SourceIndex)
		{
			while (SourceIndex < TriangleCount && Tris[SourceIndex * 3] != ListedTris[ListedIndex * 3])
			{
				++SourceIndex;
			}

			AITEST_TRUE("A listed triangle should come after the one listed before it", SourceIndex < TriangleCount);
			AITEST_EQUAL("A listed triangle should keep its area", ListedAreas[ListedIndex], ReferenceAreas[SourceIndex]);
		}

		int32 NumSpans = 0;
		const bool bHaveSameSpans = HaveSameSpans(*Reference.Heightfield, *Listed.Heightfield, NumSpans);
		AITEST_TRUE("Rasterizing the listed triangles should give the same spans", bHaveSameSpans);
		AITEST_TRUE("The triangles should add spans", NumSpans > 0);
		return true;
	}

	/** Marks a convex polygon on a layer with dtMarkConvexArea and dtReplaceConvexArea, and checks each cell against pointInPoly. */
	bool TestConvexAreaCells(const int32 NumPolygonVerts, const dtReal RotationRadians)
	{
		dtTileCacheLayerHeader Header = {};
		Header.width = LayerSizeInCells;
		Header.height = LayerSizeInCells;
		TArray<unsigned short> Heights;
		Heights.SetNumZeroed(LayerSizeInCells * LayerSizeInCells);
		TArray<unsigned char> Areas;
		Areas.Init(WalkableLayerArea, LayerSizeInCells * LayerSizeInCells);
		dtTileCacheLayer Layer = {};
		Layer.header = &Header;
		Layer.heights = Heights.GetData();
		Layer.areas = Areas.GetData();

		// Builds a polygon centered on a cell corner, with a radius that ends on a cell center, so that some vertices and edges sit exactly
		// on the rows of cell centers, which tests the ties of the comparisons.
		const dtReal Origin[3] = { 0., 0., 0. };
		const dtReal CenterXZ = LayerSizeInCells * CellSizeUU * 0.5;
		const dtReal RadiusUU = 11. * CellSizeUU + 0.5 * CellSizeUU;
		TArray<dtReal> Verts;
		for (int32 VertIndex = 0; VertIndex < NumPolygonVerts; ++VertIndex)
		{
			const dtReal Angle = RotationRadians + 2. * UE_DOUBLE_PI * VertIndex / NumPolygonVerts;
			Verts.Add(CenterXZ + RadiusUU * FMath::Cos(Angle));
			Verts.Add(0.);
			Verts.Add(CenterXZ + RadiusUU * FMath::Sin(Angle));
		}

		for (const bool bReplace : { false, true })
		{
			Areas.Init(WalkableLayerArea, LayerSizeInCells * LayerSizeInCells);
			const dtStatus Status = bReplace
				? dtReplaceConvexArea(Layer, Origin, CellSizeUU, CellHeightUU, Verts.GetData(), NumPolygonVerts, MinAreaHeightUU, MaxAreaHeightUU
					, MarkedLayerArea, FilterLayerArea)
				: dtMarkConvexArea(Layer, Origin, CellSizeUU, CellHeightUU, Verts.GetData(), NumPolygonVerts, MinAreaHeightUU, MaxAreaHeightUU
					, MarkedLayerArea);
			AITEST_TRUE("Marking the convex area should succeed", dtStatusSucceed(Status));

			int32 NumMarked = 0;
			for (int32 Z = 0; Z < LayerSizeInCells; ++Z)
			{
				for (int32 X = 0; X < LayerSizeInCells; ++X)
				{
					const dtReal Point[3] = { Origin[0] + (dtReal(X) + 0.5f) * CellSizeUU, 0., Origin[2] + (dtReal(Z) + 0.5f) * CellSizeUU };
					const unsigned char Expected = IsInsidePolygon(Verts, Point) ? MarkedLayerArea : WalkableLayerArea;
					AITEST_EQUAL(FString::Printf(TEXT("Area of cell (%d, %d)"), X, Z), Areas[X + Z * LayerSizeInCells], Expected);
					NumMarked += Expected == MarkedLayerArea ? 1 : 0;
				}
			}

			AITEST_TRUE("The polygon should cover some cells", NumMarked > 0);
		}

		return true;
	}
};

//----------------------------------------------------------------------//
// Only the triangles that reach the heightfield add spans
//----------------------------------------------------------------------//
struct FTileGenerationShortcut_OverlappingTriangles : FNavMeshTileGenerationShortcutTestBase
{
	virtual bool InstantTest() override
	{
		return TestOnlyOverlappingTrianglesAddSpans(/*RasterizationFlags*/ 0);
	}
};

IMPLEMENT_AI_INSTANT_TEST(FTileGenerationShortcut_OverlappingTriangles, "System.Navigation.NavMesh.TileGenerationShortcut.OverlappingTriangles");

//----------------------------------------------------------------------//
// Only the triangles that reach the heightfield add spans, rasterized as a filled convex volume
//----------------------------------------------------------------------//
struct FTileGenerationShortcut_OverlappingTrianglesFilledConvex : FNavMeshTileGenerationShortcutTestBase
{
	virtual bool InstantTest() override
	{
		return TestOnlyOverlappingTrianglesAddSpans(RC_RASTERIZE_AS_FILLED_CONVEX);
	}
};

IMPLEMENT_AI_INSTANT_TEST(FTileGenerationShortcut_OverlappingTrianglesFilledConvex
	, "System.Navigation.NavMesh.TileGenerationShortcut.OverlappingTrianglesFilledConvex");

//----------------------------------------------------------------------//
// Convex area cells, with the row test and with the pointInPoly fallback
//----------------------------------------------------------------------//
struct FTileGenerationShortcut_ConvexAreaCells : FNavMeshTileGenerationShortcutTestBase
{
	virtual bool InstantTest() override
	{
		constexpr int32 PentagonVertexCount = 5;
		constexpr int32 SquareVertexCount = 4;
		constexpr dtReal NoRotation = 0.;
		constexpr dtReal SomeRotation = 0.3;
		return TestConvexAreaCells(PentagonVertexCount, SomeRotation)
			&& TestConvexAreaCells(SquareVertexCount, NoRotation)
			&& TestConvexAreaCells(LargePolygonVertexCount, SomeRotation);
	}
};

IMPLEMENT_AI_INSTANT_TEST(FTileGenerationShortcut_ConvexAreaCells, "System.Navigation.NavMesh.TileGenerationShortcut.ConvexAreaCells");

} // namespace FNavMeshTileGenerationShortcutTest

#endif // WITH_RECAST
