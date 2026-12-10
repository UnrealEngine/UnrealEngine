// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintGpuUtils.h"
#include "MeshPaintSeamGutter.h"
#include "MeshPaintUVAtlas.h"
#include "Misc/AutomationTest.h"
#include "Misc/Optional.h"
#include "Tests/MeshPaintGpuTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MeshPaintingGpu::Tests
{
	/** Reads an atlas back from the GPU and decodes it the way the paint shader does. */
	struct FAtlasReadback
	{
		explicit FAtlasReadback(FMeshPaintUVAtlas const& InAtlas)
			: Size(InAtlas.GetSize())
			, Bounds(InAtlas.GetLocalBounds())
			, Positions(ReadTexture(InAtlas.GetPositionTexture()))
		{
		}

		bool IsComplete() const
		{
			return Positions.Num() == Size.X * Size.Y;
		}

		FVector3f Position(const int32 InX, const int32 InY) const
		{
			FLinearColor const& Texel = Positions[InY * Size.X + InX];
			return Bounds.Min + FVector3f(Texel.R, Texel.G, Texel.B) * (Bounds.Max - Bounds.Min);
		}

		/** The alpha of a texel as stored: 0 for a texel no triangle reaches, otherwise the code of its normal. */
		int32 NormalCode(const int32 InX, const int32 InY) const
		{
			return FMath::RoundToInt32(Positions[InY * Size.X + InX].A * 65535.0f);
		}

		/** 1 for a texel that has a position, inside a triangle or in a gutter, 0 for a texel no triangle reaches. */
		float Coverage(const int32 InX, const int32 InY) const
		{
			return (NormalCode(InX, InY) != 0) ? 1.0f : 0.0f;
		}

		FVector3f Normal(const int32 InX, const int32 InY) const
		{
			const int32 Packed = NormalCode(InX, InY) - 1;
			const FVector2f Oct((float)(Packed % GAtlasNormalSteps - 127) / 127.0f, (float)(Packed / GAtlasNormalSteps - 127) / 127.0f);
			FVector3f Result(Oct.X, Oct.Y, 1.0f - FMath::Abs(Oct.X) - FMath::Abs(Oct.Y));
			const float Fold = FMath::Max(-Result.Z, 0.0f);
			Result.X += (Result.X >= 0.0f) ? -Fold : Fold;
			Result.Y += (Result.Y >= 0.0f) ? -Fold : Fold;
			return Result.GetSafeNormal();
		}

		FIntPoint Size;
		FBox3f Bounds;
		TArray<FLinearColor> Positions;
	};

	static int32 GetNumTilesPerRow(FMeshPaintUVAtlas const& InAtlas)
	{
		return FMath::DivideAndRoundUp(InAtlas.GetSize().X, GAtlasTileSize);
	}

	static TBitArray<> FindAtlasTiles(FMeshPaintUVAtlas const& InAtlas, FSphere3f const& InSphere)
	{
		return FindAtlasTilesInSphere(InAtlas, InSphere);
	}

	static int32 CountTiles(FMeshPaintUVAtlas const& InAtlas, FSphere3f const& InSphere)
	{
		return FindAtlasTiles(InAtlas, InSphere).CountSetBits();
	}

	/**
	 * Number of texels whose coverage is not what an island that fills the texel rect from InIslandMin to InIslandMax, exclusive,
	 * gives with a gutter of InGutterTexels: 1 inside and for a texel center within the gutter width of the island, 0 beyond.
	 */
	static int32 CountTexelsUnlikeGutterRule(FAtlasReadback const& InReadback, const FIntPoint InIslandMin, const FIntPoint InIslandMax, const int32 InGutterTexels)
	{
		int32 NumUnlike = 0;
		for (int32 Y = 0; Y < InReadback.Size.Y; ++Y)
		{
			for (int32 X = 0; X < InReadback.Size.X; ++X)
			{
				const double DistanceX = FMath::Max3((double)InIslandMin.X - (X + 0.5), 0.0, (X + 0.5) - (double)InIslandMax.X);
				const double DistanceY = FMath::Max3((double)InIslandMin.Y - (Y + 0.5), 0.0, (Y + 0.5) - (double)InIslandMax.Y);
				const double Distance = FMath::Sqrt(DistanceX * DistanceX + DistanceY * DistanceY);
				const float Expected = (Distance <= (double)InGutterTexels) ? 1.0f : 0.0f;
				if (!FMath::IsNearlyEqual(InReadback.Coverage(X, Y), Expected, 1.e-4f))
				{
					++NumUnlike;
				}
			}
		}
		return NumUnlike;
	}

	/** Number of texels that have a position, inside a triangle or in a gutter. */
	static int32 CountCoveredTexels(FAtlasReadback const& InReadback)
	{
		int32 NumCovered = 0;
		for (FLinearColor const& Texel : InReadback.Positions)
		{
			if (Texel.A > 0.0f)
			{
				++NumCovered;
			}
		}
		return NumCovered;
	}

	/** Every texel of two atlases is the same, bit for bit, position and normal. */
	static bool AreAtlasesIdentical(FAtlasReadback const& InA, FAtlasReadback const& InB)
	{
		return InA.Size == InB.Size && InA.Positions == InB.Positions;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintUVAtlasTest, "Editor.MeshPainting.Gpu.UVAtlas", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintUVAtlasTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	// A 100 x 100 quad in the XY plane, facing +Z, mapped to the middle half of the UV square.
	const FVector3f Positions[] = { FVector3f(0, 0, 0), FVector3f(100, 0, 0), FVector3f(100, 100, 0), FVector3f(0, 100, 0) };
	const FVector2f UVs[] = { FVector2f(0.25f, 0.25f), FVector2f(0.75f, 0.25f), FVector2f(0.75f, 0.75f), FVector2f(0.25f, 0.75f) };
	const uint32 Indices[] = { 0, 2, 1, 0, 3, 2 };
	FUVAtlasGeometry Geometry;
	Geometry.Positions = Positions;
	Geometry.UVs = UVs;
	Geometry.Indices = Indices;

	{
		const TSharedPtr<FMeshPaintUVAtlas> Atlas = FMeshPaintUVAtlas::Bake(Geometry, FIntPoint(64, 64));
		if (!TestTrue(TEXT("The atlas was baked"), Atlas.IsValid()))
		{
			return false;
		}
		const Tests::FAtlasReadback Readback(*Atlas);
		if (!TestTrue(TEXT("The atlas textures were read back"), Readback.IsComplete()))
		{
			return false;
		}

		// The center of texel (32, 32) is at UV 0.5078, which is 51.5625 along the quad.
		TestTrue(TEXT("Interior position"), Readback.Position(32, 32).Equals(FVector3f(51.5625f, 51.5625f, 0.0f), 0.05f));
		TestEqual(TEXT("Interior coverage"), Readback.Coverage(32, 32), 1.0f, 1.e-4f);
		TestTrue(TEXT("Interior normal"), Readback.Normal(32, 32).Equals(FVector3f::UpVector, 0.02f));

		// The quad starts at texel 16. Texel 15 is in the gutter and takes the closest point of the quad edge.
		TestEqual(TEXT("First covered texel"), Readback.Coverage(16, 32), 1.0f, 1.e-4f);
		TestEqual(TEXT("The gutter texel has a position"), Readback.Coverage(15, 32), 1.0f, 1.e-4f);
		TestTrue(TEXT("Gutter position is on the triangle edge"), Readback.Position(15, 32).Equals(FVector3f(0.0f, 51.5625f, 0.0f), 0.05f));
		TestTrue(TEXT("Gutter normal"), Readback.Normal(15, 32).Equals(FVector3f::UpVector, 0.02f));
		TestEqual(TEXT("Empty beyond the gutter"), Readback.Coverage(14, 32), 0.0f, 1.e-4f);

		// The sphere is around texel (32, 32) and reaches 3.2 texels from it. The quad has 36 tiles.
		const FSphere3f CenterSphere(FVector3f(50, 50, 0), 10);
		const int32 CenterTile = (32 / GAtlasTileSize) * Tests::GetNumTilesPerRow(*Atlas) + 32 / GAtlasTileSize;
		TestTrue(TEXT("The tile under a sphere is found"), Tests::FindAtlasTiles(*Atlas, CenterSphere)[CenterTile]);
		TestTrue(TEXT("A small sphere finds a few of the tiles"), Tests::CountTiles(*Atlas, CenterSphere) < 36);
		TestEqual(TEXT("No tile for a far sphere"), Tests::CountTiles(*Atlas, FSphere3f(FVector3f(5000, 0, 0), 10)), 0);
		TestTrue(TEXT("A bake that is asked for an atlas gives an atlas"), Atlas->GetKind() == EMeshPaintPositionSourceKind::Atlas);
	}

	// A size that is neither square nor a multiple of the tile size.
	{
		const TSharedPtr<FMeshPaintUVAtlas> Atlas = FMeshPaintUVAtlas::Bake(Geometry, FIntPoint(100, 60));
		if (!TestTrue(TEXT("The 100 x 60 atlas was baked"), Atlas.IsValid()))
		{
			return false;
		}
		const Tests::FAtlasReadback Readback(*Atlas);
		if (!TestTrue(TEXT("The 100 x 60 atlas textures were read back"), Readback.IsComplete()))
		{
			return false;
		}

		TestEqual(TEXT("Texture size is kept"), Atlas->GetSize(), FIntPoint(100, 60));
		// The quad and its gutter cover texels 24 to 75 in X and 14 to 45 in Y, which is 7 x 5 tiles.
		TestEqual(TEXT("A sphere around the quad finds every tile it covers"), Tests::CountTiles(*Atlas, FSphere3f(FVector3f(50, 50, 0), 200)), 35);
		// Texel (50, 30) center is at UV (0.505, 0.5083).
		TestTrue(TEXT("Interior position at 100 x 60"), Readback.Position(50, 30).Equals(FVector3f(51.0f, 51.6667f, 0.0f), 0.05f));
		TestEqual(TEXT("Last texel is empty"), Readback.Coverage(99, 59), 0.0f, 1.e-4f);
	}

	// The same quad standing in the YZ plane, facing +X. Its normal has two components that are exactly zero, and they must
	// stay zero: a face that is exactly perpendicular to a dab is not front facing.
	{
		const FVector3f SidePositions[] = { FVector3f(0, 0, 0), FVector3f(0, 100, 0), FVector3f(0, 100, 100), FVector3f(0, 0, 100) };
		const uint32 SideIndices[] = { 0, 3, 1, 1, 3, 2 };
		FUVAtlasGeometry SideGeometry;
		SideGeometry.Positions = SidePositions;
		SideGeometry.UVs = UVs;
		SideGeometry.Indices = SideIndices;
		const TSharedPtr<FMeshPaintUVAtlas> Atlas = FMeshPaintUVAtlas::Bake(SideGeometry, FIntPoint(64, 64));
		if (TestTrue(TEXT("The side facing atlas was baked"), Atlas.IsValid()))
		{
			const Tests::FAtlasReadback Readback(*Atlas);
			if (TestTrue(TEXT("The side facing atlas textures were read back"), Readback.IsComplete()))
			{
				const FVector3f Normal = Readback.Normal(32, 32);
				TestTrue(TEXT("Side facing normal points along +X"), Normal.X > 0.99f);
				TestTrue(TEXT("Side facing normal has no Y"), Normal.Y == 0.0f);
				TestTrue(TEXT("Side facing normal has no Z"), Normal.Z == 0.0f);
			}
		}
		const TSharedPtr<FMeshPaintUVAtlas> FlatAtlas = FMeshPaintUVAtlas::Bake(Geometry, FIntPoint(64, 64));
		if (TestTrue(TEXT("The flat atlas was baked again"), FlatAtlas.IsValid()))
		{
			const Tests::FAtlasReadback FlatReadback(*FlatAtlas);
			if (TestTrue(TEXT("The flat atlas textures were read back again"), FlatReadback.IsComplete()))
			{
				const FVector3f Normal = FlatReadback.Normal(32, 32);
				TestTrue(TEXT("Up facing normal has no X or Y"), Normal.X == 0.0f && Normal.Y == 0.0f && Normal.Z > 0.99f);
			}
		}
	}

	// A mesh authored in a much larger unit and scaled up by its component has tiny triangles in local space.
	{
		FVector3f TinyPositions[4];
		for (int32 Index = 0; Index < 4; ++Index)
		{
			TinyPositions[Index] = Positions[Index] * 0.00005f;
		}
		FUVAtlasGeometry TinyGeometry;
		TinyGeometry.Positions = TinyPositions;
		TinyGeometry.UVs = UVs;
		TinyGeometry.Indices = Indices;
		const TSharedPtr<FMeshPaintUVAtlas> Atlas = FMeshPaintUVAtlas::Bake(TinyGeometry, FIntPoint(64, 64));
		if (TestTrue(TEXT("The tiny atlas was baked"), Atlas.IsValid()))
		{
			const Tests::FAtlasReadback Readback(*Atlas);
			if (TestTrue(TEXT("The tiny atlas textures were read back"), Readback.IsComplete()))
			{
				TestEqual(TEXT("Tiny triangles are covered"), Readback.Coverage(32, 32), 1.0f, 1.e-4f);
				TestTrue(TEXT("Tiny triangles keep their normal"), Readback.Normal(32, 32).Z > 0.99f);
			}
		}
	}

	// Geometry that can't be baked.
	{
		FUVAtlasGeometry Empty;
		TestFalse(TEXT("Empty geometry gives no atlas"), FMeshPaintUVAtlas::Bake(Empty, FIntPoint(64, 64)).IsValid());
		TestFalse(TEXT("A zero size gives no atlas"), FMeshPaintUVAtlas::Bake(Geometry, FIntPoint(0, 64)).IsValid());
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintUVAtlasFragmentedFindTilesTest, "Editor.MeshPainting.Gpu.UVAtlasFragmented.FindTiles", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintUVAtlasFragmentedFindTilesTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	const FIntPoint Size(256, 256);
	Tests::FTestGeometryStorage Storage;
	const FUVAtlasGeometry Geometry = Tests::MakeFragmentedGeometry(Size, 4.0f, 2.0f, Storage);
	const TSharedPtr<FMeshPaintUVAtlas> Atlas = FMeshPaintUVAtlas::Bake(Geometry, Size);
	if (!TestTrue(TEXT("The fragmented atlas was baked"), Atlas.IsValid()))
	{
		return false;
	}

	constexpr int32 NumQuads = Tests::GFragmentedQuadsPerSide * Tests::GFragmentedQuadsPerSide;
	const int32 NumTilesPerRow = Tests::GetNumTilesPerRow(*Atlas);
	const int32 NumTiles = NumTilesPerRow * FMath::DivideAndRoundUp(Size.Y, GAtlasTileSize);

	// The positions of the reachable texels of each tile, decoded the way the paint shader decodes them.
	const Tests::FAtlasReadback Readback(*Atlas);
	if (!TestTrue(TEXT("The fragmented atlas textures were read back"), Readback.IsComplete()))
	{
		return false;
	}
	TArray<TArray<FVector3f>> TilePositions;
	TilePositions.SetNum(NumTiles);
	for (int32 Y = 0; Y < Size.Y; ++Y)
	{
		for (int32 X = 0; X < Size.X; ++X)
		{
			if (Readback.Coverage(X, Y) > 0.0f)
			{
				TilePositions[(Y / GAtlasTileSize) * NumTilesPerRow + X / GAtlasTileSize].Add(Readback.Position(X, Y));
			}
		}
	}

	// A tile of this layout holds islands from all over the mesh, so the sphere around its texels is large and a dab reaches
	// it from far away. Such a tile is painted without need, never skipped wrongly, which is what is checked here.
	constexpr float SphereRadiusInQuads = 0.5f;
	int32 NumInside = 0;
	int32 NumMissed = 0;
	for (int32 Quad = 0; Quad < NumQuads; ++Quad)
	{
		const FIntPoint QuadCell(Quad % Tests::GFragmentedQuadsPerSide, Quad / Tests::GFragmentedQuadsPerSide);
		const FVector3f Center = FVector3f(QuadCell.X + 0.5f, QuadCell.Y + 0.5f, 0.0f) * Tests::GFragmentedQuadSize;
		const TBitArray<> Found = Tests::FindAtlasTiles(*Atlas, FSphere3f(Center, Tests::GFragmentedQuadSize * SphereRadiusInQuads));
		for (int32 Tile = 0; Tile < NumTiles; ++Tile)
		{
			float NearestDistance = MAX_flt;
			for (FVector3f const& Position : TilePositions[Tile])
			{
				NearestDistance = FMath::Min(NearestDistance, FVector3f::Dist(Position, Center) / Tests::GFragmentedQuadSize);
			}
			if (NearestDistance <= SphereRadiusInQuads)
			{
				++NumInside;
				if (!Found[Tile])
				{
					++NumMissed;
				}
			}
		}
	}
	TestTrue(TEXT("The spheres hold texels"), NumInside > 0);
	TestEqual(TEXT("Every tile holding a texel inside a sphere is found"), NumMissed, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintUVAtlasGutterWidthTest, "Editor.MeshPainting.Gpu.UVAtlasGutter.Width", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintUVAtlasGutterWidthTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	// A quad island from texel 16 to texel 48 on both axes of a 64 x 64 atlas, so its edges are on texel borders.
	const FVector3f Positions[] = { FVector3f(0, 0, 0), FVector3f(100, 0, 0), FVector3f(100, 100, 0), FVector3f(0, 100, 0) };
	const FVector2f UVs[] = { FVector2f(0.25f, 0.25f), FVector2f(0.75f, 0.25f), FVector2f(0.75f, 0.75f), FVector2f(0.25f, 0.75f) };
	const uint32 Indices[] = { 0, 2, 1, 0, 3, 2 };
	FUVAtlasGeometry Geometry;
	Geometry.Positions = Positions;
	Geometry.UVs = UVs;
	Geometry.Indices = Indices;
	const FIntPoint Size(64, 64);
	const FIntPoint IslandMin(16, 16);
	const FIntPoint IslandMax(48, 48);
	constexpr int32 NumInside = 32 * 32;

	const auto BakeAndRead = [this, &Geometry, Size](const int32 InGutterTexels) -> TOptional<Tests::FAtlasReadback>
	{
		const TSharedPtr<FMeshPaintUVAtlas> Atlas = FMeshPaintUVAtlas::Bake(Geometry, Size, InGutterTexels);
		if (!TestTrue(FString::Printf(TEXT("The atlas with a %d texel gutter was baked"), InGutterTexels), Atlas.IsValid()))
		{
			return {};
		}
		Tests::FAtlasReadback Readback(*Atlas);
		if (!TestTrue(FString::Printf(TEXT("The atlas with a %d texel gutter was read back"), InGutterTexels), Readback.IsComplete()))
		{
			return {};
		}
		return Readback;
	};

	const TOptional<Tests::FAtlasReadback> Width0 = BakeAndRead(0);
	const TOptional<Tests::FAtlasReadback> Width1 = BakeAndRead(1);
	const TOptional<Tests::FAtlasReadback> Width2 = BakeAndRead(2);
	if (!Width0.IsSet() || !Width1.IsSet() || !Width2.IsSet())
	{
		return false;
	}

	TestEqual(TEXT("Width 0: no texel is in a gutter"), Tests::CountCoveredTexels(*Width0), NumInside);
	TestEqual(TEXT("Width 0: only the inside texels are covered"), Tests::CountTexelsUnlikeGutterRule(*Width0, IslandMin, IslandMax, 0), 0);
	TestEqual(TEXT("Width 0: the texel next to the island is empty"), Width0->Coverage(15, 32), 0.0f, 1.e-4f);

	// The ring of 34 x 34 texels around the island, corners included: a corner texel center is 0.71 texels from the island.
	TestEqual(TEXT("Width 1: the gutter is the one texel ring around the island"), Tests::CountCoveredTexels(*Width1) - NumInside, 34 * 34 - NumInside);
	TestEqual(TEXT("Width 1: every texel follows the distance rule"), Tests::CountTexelsUnlikeGutterRule(*Width1, IslandMin, IslandMax, 1), 0);
	TestEqual(TEXT("Width 1: two texels out is empty"), Width1->Coverage(14, 32), 0.0f, 1.e-4f);

	// Two rings, without the four outer corners, whose centers are 2.12 texels from the island.
	TestEqual(TEXT("Width 2: the gutter is the two texel rings around the island without their outer corners"), Tests::CountCoveredTexels(*Width2) - NumInside, 36 * 36 - NumInside - 4);
	TestEqual(TEXT("Width 2: every texel follows the distance rule"), Tests::CountTexelsUnlikeGutterRule(*Width2, IslandMin, IslandMax, 2), 0);
	TestEqual(TEXT("Width 2: two texels out is in the gutter"), Width2->Coverage(14, 32), 1.0f, 1.e-4f);
	TestTrue(TEXT("Width 2: a gutter texel two texels out takes the closest point of the island edge"), Width2->Position(14, 32).Equals(FVector3f(0.0f, 51.5625f, 0.0f), 0.05f));
	TestEqual(TEXT("Width 2: three texels out is empty"), Width2->Coverage(13, 32), 0.0f, 1.e-4f);
	TestEqual(TEXT("Width 2: the outer corner of the second ring is empty"), Width2->Coverage(14, 14), 0.0f, 1.e-4f);

	// A bake through the default is today's bake.
	const TSharedPtr<FMeshPaintUVAtlas> DefaultAtlas = FMeshPaintUVAtlas::Bake(Geometry, Size);
	if (TestTrue(TEXT("The atlas with the default gutter was baked"), DefaultAtlas.IsValid()))
	{
		TestTrue(TEXT("A bake without a width is a bake at width 1"), Tests::AreAtlasesIdentical(*Width1, Tests::FAtlasReadback(*DefaultAtlas)));
	}

	const TOptional<Tests::FAtlasReadback> WidthAboveMax = BakeAndRead(UE::MeshPaintingCore::GMaxSeamGutterTexels + 3);
	const TOptional<Tests::FAtlasReadback> WidthBelowZero = BakeAndRead(-1);
	TestTrue(TEXT("A width above the maximum is clamped to it"), WidthAboveMax.IsSet() && Tests::AreAtlasesIdentical(*WidthAboveMax, *Width2));
	TestTrue(TEXT("A negative width is clamped to 0"), WidthBelowZero.IsSet() && Tests::AreAtlasesIdentical(*WidthBelowZero, *Width0));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
