// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/Array.h"
#include "Containers/BitArray.h"
#include "CoreTypes.h"
#include "Math/Box.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "MeshPaintGpuUtils.h"
#include "MeshPaintPositionSource.h"
#include "MeshPaintSeamGutter.h"
#include "MeshPaintUVAtlas.h"
#include "Misc/AutomationTest.h"
#include "Tests/MeshPaintGpuTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

// The atlas bake rasterizes bands of rows in parallel and only walks the texels near a triangle. What it has to give is
// stated here in the plainest way: one thread, every triangle in index order, every texel of the box around it, first for
// the texels the triangles cover and then for the gutter. The bake must give the same texture, bit for bit.

namespace UE::MeshPaintingGpu::Tests
{
	/** The plain statement of the atlas bake. */
	struct FReferenceUVAtlas
	{
		FReferenceUVAtlas(FUVAtlasGeometry const& InGeometry, const FIntPoint InSize, const int32 InGutterTexels)
			: Geometry(InGeometry)
			, Size(InSize)
		{
			Bounds = FBox3f(ForceInit);
			for (const uint32 Index : Geometry.Indices)
			{
				Bounds += Geometry.Positions[Index];
			}
			BoundsExtent = (Bounds.Max - Bounds.Min).ComponentMax(FVector3f(UE_SMALL_NUMBER));
			Bounds.Max = Bounds.Min + BoundsExtent;
			SameSurfaceTolerance = 2.0f * BoundsExtent.GetMax() / 65535.0f;
			PositionData.SetNumZeroed((int64)Size.X * Size.Y * 4);
			OverlappingTexels.Init(false, Size.X * Size.Y);

			const int32 NumTriangles = Geometry.Indices.Num() / 3;
			for (int32 TriangleIndex = 0; TriangleIndex < NumTriangles; ++TriangleIndex)
			{
				RasterizeTriangle(TriangleIndex, 0.0);
			}
			if (InGutterTexels > 0)
			{
				for (int32 TriangleIndex = 0; TriangleIndex < NumTriangles; ++TriangleIndex)
				{
					RasterizeTriangle(TriangleIndex, (double)InGutterTexels);
				}
			}
		}

		FUVAtlasGeometry const& Geometry;
		FIntPoint Size;
		FBox3f Bounds;
		FVector3f BoundsExtent;
		float SameSurfaceTolerance = 0.0f;
		/** RGBA16 per texel, as the position texture stores it. */
		TArray64<uint16> PositionData;
		TBitArray<> OverlappingTexels;
		int32 NumOverlappingTexels = 0;

	private:
		static FVector2f EncodeOctahedralNormal(FVector3f const& InNormal)
		{
			const float Sum = FMath::Abs(InNormal.X) + FMath::Abs(InNormal.Y) + FMath::Abs(InNormal.Z);
			FVector2f Oct(InNormal.X / Sum, InNormal.Y / Sum);
			if (InNormal.Z <= 0.0f)
			{
				const FVector2f Folded(1.0f - FMath::Abs(Oct.Y), 1.0f - FMath::Abs(Oct.X));
				Oct.X = (Oct.X >= 0.0f) ? Folded.X : -Folded.X;
				Oct.Y = (Oct.Y >= 0.0f) ? Folded.Y : -Folded.Y;
			}
			return Oct;
		}

		static uint8 QuantizeSigned8(const float InValue)
		{
			return (uint8)FMath::Clamp(FMath::RoundToInt32(InValue * 127.0f) + 127, 0, 254);
		}

		FVector3f DecodePosition(const int64 InTexelIndex) const
		{
			uint16 const* Texel = &PositionData[InTexelIndex * 4];
			return Bounds.Min + FVector3f(Texel[0], Texel[1], Texel[2]) / 65535.0f * BoundsExtent;
		}

		void RasterizeTriangle(const int32 InTriangleIndex, const double InGutter)
		{
			FVector3f Local[3];
			FVector2D Texel[3];
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const uint32 VertexIndex = Geometry.Indices[InTriangleIndex * 3 + Corner];
				Local[Corner] = Geometry.Positions[VertexIndex];
				Texel[Corner] = FVector2D(Geometry.UVs[VertexIndex]) * FVector2D(Size);
			}

			const FVector UnnormalizedNormal = FVector::CrossProduct(FVector(Local[2] - Local[0]), FVector(Local[1] - Local[0]));
			const double NormalLength = UnnormalizedNormal.Length();
			if (NormalLength <= 0.0)
			{
				return;
			}
			const FVector3f Normal(UnnormalizedNormal / NormalLength);

			FVector2D const& P0 = Texel[0];
			FVector2D const& P1 = Texel[1];
			FVector2D const& P2 = Texel[2];
			const FVector2D Edge1 = P1 - P0;
			const FVector2D Edge2 = P2 - P0;
			const double Area = FVector2D::CrossProduct(Edge1, Edge2);
			if (FMath::Abs(Area) < UE_DOUBLE_SMALL_NUMBER)
			{
				return;
			}
			const double InvArea = 1.0 / Area;

			const FVector2f OctNormal = EncodeOctahedralNormal(Normal);
			const uint16 NormalCode = EncodeAtlasNormalCode(QuantizeSigned8(OctNormal.X), QuantizeSigned8(OctNormal.Y));

			const FVector2D BoundsMin = FVector2D::Min(P0, FVector2D::Min(P1, P2));
			const FVector2D BoundsMax = FVector2D::Max(P0, FVector2D::Max(P1, P2));
			const int32 MinX = FMath::Max(0, FMath::FloorToInt32(BoundsMin.X - InGutter - 0.5));
			const int32 MinY = FMath::Max(0, FMath::FloorToInt32(BoundsMin.Y - InGutter - 0.5));
			const int32 MaxX = FMath::Min(Size.X - 1, FMath::CeilToInt32(BoundsMax.X + InGutter - 0.5));
			const int32 MaxY = FMath::Min(Size.Y - 1, FMath::CeilToInt32(BoundsMax.Y + InGutter - 0.5));

			for (int32 Y = MinY; Y <= MaxY; ++Y)
			{
				for (int32 X = MinX; X <= MaxX; ++X)
				{
					const int64 TexelIndex = (int64)Y * Size.X + X;
					uint16* PositionTexel = &PositionData[TexelIndex * 4];
					const bool bTaken = PositionTexel[3] != 0;
					if (bTaken && InGutter > 0.0)
					{
						continue;
					}

					FVector2D Point(X + 0.5, Y + 0.5);
					double Barycentric1 = FVector2D::CrossProduct(Point - P0, Edge2) * InvArea;
					double Barycentric2 = FVector2D::CrossProduct(Edge1, Point - P0) * InvArea;
					const bool bInside = Barycentric1 >= 0.0 && Barycentric2 >= 0.0 && (Barycentric1 + Barycentric2) <= 1.0;
					if (!bInside)
					{
						if (InGutter <= 0.0)
						{
							continue;
						}

						const FVector2D Closest01 = FMath::ClosestPointOnSegment2D(Point, P0, P1);
						const FVector2D Closest12 = FMath::ClosestPointOnSegment2D(Point, P1, P2);
						const FVector2D Closest20 = FMath::ClosestPointOnSegment2D(Point, P2, P0);
						const double Distance01 = FVector2D::DistSquared(Point, Closest01);
						const double Distance12 = FVector2D::DistSquared(Point, Closest12);
						const double Distance20 = FVector2D::DistSquared(Point, Closest20);
						const double ClosestDistance = FMath::Min3(Distance01, Distance12, Distance20);
						if (ClosestDistance > FMath::Square(InGutter))
						{
							continue;
						}

						Point = (ClosestDistance == Distance01) ? Closest01 : ((ClosestDistance == Distance12) ? Closest12 : Closest20);
						Barycentric1 = FMath::Clamp(FVector2D::CrossProduct(Point - P0, Edge2) * InvArea, 0.0, 1.0);
						Barycentric2 = FMath::Clamp(FVector2D::CrossProduct(Edge1, Point - P0) * InvArea, 0.0, 1.0 - Barycentric1);
					}

					const float Barycentric0 = (float)(1.0 - Barycentric1 - Barycentric2);
					const FVector3f Position = Local[0] * Barycentric0 + Local[1] * (float)Barycentric1 + Local[2] * (float)Barycentric2;
					if (bTaken)
					{
						if (!DecodePosition(TexelIndex).Equals(Position, SameSurfaceTolerance) && !OverlappingTexels[(int32)TexelIndex])
						{
							OverlappingTexels[(int32)TexelIndex] = true;
							++NumOverlappingTexels;
						}
						continue;
					}
					const FVector3f Normalized = (Position - Bounds.Min) / BoundsExtent;
					PositionTexel[0] = (uint16)FMath::Clamp(FMath::RoundToInt32(Normalized.X * 65535.0f), 0, 65535);
					PositionTexel[1] = (uint16)FMath::Clamp(FMath::RoundToInt32(Normalized.Y * 65535.0f), 0, 65535);
					PositionTexel[2] = (uint16)FMath::Clamp(FMath::RoundToInt32(Normalized.Z * 65535.0f), 0, 65535);
					PositionTexel[3] = NormalCode;
				}
			}
		}
	};

	/** A square of quads on a wavy surface, with UVs that fill the unit square and a little more, so triangles cross the border. */
	static void MakeReferenceGrid(const int32 InQuadsPerSide, const float InUVScale, FTestGeometryStorage& OutStorage)
	{
		const int32 VerticesPerSide = InQuadsPerSide + 1;
		for (int32 Y = 0; Y < VerticesPerSide; ++Y)
		{
			for (int32 X = 0; X < VerticesPerSide; ++X)
			{
				const FVector2f Unit((float)X / (float)InQuadsPerSide, (float)Y / (float)InQuadsPerSide);
				OutStorage.UVs.Add((Unit - FVector2f(0.5f)) * InUVScale + FVector2f(0.5f));
				OutStorage.Positions.Add(FVector3f(Unit.X * 1000.0f, Unit.Y * 1000.0f, 50.0f * FMath::Sin(Unit.X * 12.0f) * FMath::Cos(Unit.Y * 9.0f)));
			}
		}
		for (int32 Y = 0; Y < InQuadsPerSide; ++Y)
		{
			for (int32 X = 0; X < InQuadsPerSide; ++X)
			{
				const uint32 Corner = (uint32)(Y * VerticesPerSide + X);
				const uint32 Quad[6] = { Corner, Corner + 1, Corner + (uint32)VerticesPerSide, Corner + 1, Corner + (uint32)VerticesPerSide + 1, Corner + (uint32)VerticesPerSide };
				OutStorage.Indices.Append(Quad, 6);
			}
		}
	}

	/** Bakes the atlas and counts the values of its position texture that differ from the reference. -1 when it can't be compared. */
	/**
	 * The texture repeats, so the bake brings a triangle into the 0 to 1 UV tile once per whole tile it touches. The
	 * reference rasterizes what it is given, so it is given those triangles, each with vertices of its own.
	 */
	static void MakeGeometryInTile(FUVAtlasGeometry const& InGeometry, FTestGeometryStorage& OutStorage)
	{
		for (int32 FirstIndex = 0; FirstIndex + 2 < InGeometry.Indices.Num(); FirstIndex += 3)
		{
			FVector2f UVMin(TNumericLimits<float>::Max());
			FVector2f UVMax(TNumericLimits<float>::Lowest());
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				FVector2f const& UV = InGeometry.UVs[InGeometry.Indices[FirstIndex + Corner]];
				UVMin = FVector2f::Min(UVMin, UV);
				UVMax = FVector2f::Max(UVMax, UV);
			}
			const FIntPoint FirstTile(FMath::FloorToInt32(UVMin.X), FMath::FloorToInt32(UVMin.Y));
			const FIntPoint LastTile(FMath::Max(FirstTile.X, FMath::CeilToInt32(UVMax.X) - 1), FMath::Max(FirstTile.Y, FMath::CeilToInt32(UVMax.Y) - 1));
			for (int32 TileY = FirstTile.Y; TileY <= LastTile.Y; ++TileY)
			{
				for (int32 TileX = FirstTile.X; TileX <= LastTile.X; ++TileX)
				{
					for (int32 Corner = 0; Corner < 3; ++Corner)
					{
						const uint32 VertexIndex = InGeometry.Indices[FirstIndex + Corner];
						OutStorage.Indices.Add((uint32)OutStorage.Positions.Num());
						OutStorage.Positions.Add(InGeometry.Positions[VertexIndex]);
						OutStorage.UVs.Add(InGeometry.UVs[VertexIndex] - FVector2f((float)TileX, (float)TileY));
					}
				}
			}
		}
	}

	static int32 CountValuesUnlikeReference(FUVAtlasGeometry const& InGeometry, const FIntPoint InSize, const int32 InGutterTexels, int32& OutNumOverlapping, int32& OutNumReferenceOverlapping, int32& OutNumReachable)
	{
		OutNumOverlapping = -1;
		OutNumReferenceOverlapping = -1;
		OutNumReachable = 0;
		const TSharedPtr<FMeshPaintUVAtlas> Atlas = FMeshPaintUVAtlas::Bake(InGeometry, InSize, InGutterTexels);
		if (!Atlas.IsValid())
		{
			return -1;
		}
		const TArray<FLinearColor> Texels = ReadTexture(Atlas->GetPositionTexture());
		if (Texels.Num() != InSize.X * InSize.Y)
		{
			return -1;
		}
		FTestGeometryStorage InTile;
		MakeGeometryInTile(InGeometry, InTile);
		FUVAtlasGeometry ReferenceGeometry;
		ReferenceGeometry.Positions = InTile.Positions;
		ReferenceGeometry.UVs = InTile.UVs;
		ReferenceGeometry.Indices = InTile.Indices;
		const FReferenceUVAtlas Reference(ReferenceGeometry, InSize, InGutterTexels);
		OutNumOverlapping = Atlas->GetNumOverlappingTexels();
		OutNumReferenceOverlapping = Reference.NumOverlappingTexels;

		int32 NumUnlike = 0;
		for (int32 TexelIndex = 0; TexelIndex < Texels.Num(); ++TexelIndex)
		{
			FLinearColor const& Texel = Texels[TexelIndex];
			uint16 const* Expected = &Reference.PositionData[(int64)TexelIndex * 4];
			const float Values[4] = { Texel.R, Texel.G, Texel.B, Texel.A };
			for (int32 Channel = 0; Channel < 4; ++Channel)
			{
				NumUnlike += (FMath::RoundToInt32(Values[Channel] * 65535.0f) != (int32)Expected[Channel]) ? 1 : 0;
			}
			OutNumReachable += (Expected[3] != 0) ? 1 : 0;
		}
		return NumUnlike;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintUVAtlasReferenceTest, "Editor.MeshPainting.Gpu.UVAtlasReference", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintUVAtlasReferenceTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	if (!CanRunGpuBackend())
	{
		AddInfo(TEXT("Skipped, there is no GPU that can run the paint shaders."));
		return true;
	}

	const auto Check = [this](TCHAR const* InName, FUVAtlasGeometry const& InGeometry, const FIntPoint InSize, const bool bInExpectOverlap)
	{
		for (const int32 GutterTexels : { 0, 1, UE::MeshPaintingCore::GMaxSeamGutterTexels })
		{
			int32 NumOverlapping = 0;
			int32 NumReferenceOverlapping = 0;
			int32 NumReachable = 0;
			const int32 NumUnlike = Tests::CountValuesUnlikeReference(InGeometry, InSize, GutterTexels, NumOverlapping, NumReferenceOverlapping, NumReachable);
			const FString What = FString::Printf(TEXT("%s at %d x %d with a gutter of %d"), InName, InSize.X, InSize.Y, GutterTexels);
			TestTrue(*FString::Printf(TEXT("%s: the reference reaches texels"), *What), NumReachable > 0);
			TestEqual(*FString::Printf(TEXT("%s: every value of the position texture is the reference's"), *What), NumUnlike, 0);
			TestEqual(*FString::Printf(TEXT("%s: the overlapping texels are counted as the reference counts them"), *What), NumOverlapping, NumReferenceOverlapping);
			TestEqual(*FString::Printf(TEXT("%s: the fixture overlaps or not as meant"), *What), NumReferenceOverlapping > 0, bInExpectOverlap);
		}
	};

	// Islands with gutters between them, in a texture of more than one band of rows.
	{
		Tests::FTestGeometryStorage Storage;
		const FUVAtlasGeometry Geometry = Tests::MakeFragmentedGeometry(FIntPoint(256, 256), 20.0f, 10.0f, Storage);
		Check(TEXT("Islands"), Geometry, FIntPoint(256, 256), false);
		// Neither square, nor a multiple of the tile, the page or the band.
		Check(TEXT("Islands"), Geometry, FIntPoint(200, 150), false);
	}

	// Small triangles, many per band, some across the border of the texture, which come back in at the other side and
	// overlap the triangles there.
	{
		Tests::FTestGeometryStorage Storage;
		Tests::MakeReferenceGrid(96, 1.1f, Storage);
		FUVAtlasGeometry Geometry;
		Geometry.Positions = Storage.Positions;
		Geometry.UVs = Storage.UVs;
		Geometry.Indices = Storage.Indices;
		Check(TEXT("Small triangles"), Geometry, FIntPoint(512, 512), true);
	}

	// Large triangles that span many bands, less than a texel wide triangles, and a second grid stacked on the first in UV
	// space at another place on the surface, which overlaps.
	{
		Tests::FTestGeometryStorage Storage;
		Tests::MakeReferenceGrid(2, 0.9f, Storage);
		Tests::FTestGeometryStorage Stacked;
		Tests::MakeReferenceGrid(300, 0.5f, Stacked);
		const uint32 FirstStackedVertex = (uint32)Storage.Positions.Num();
		for (int32 Index = 0; Index < Stacked.Positions.Num(); ++Index)
		{
			Storage.Positions.Add(Stacked.Positions[Index] + FVector3f(0.0f, 0.0f, 500.0f));
			Storage.UVs.Add(Stacked.UVs[Index]);
		}
		for (const uint32 Index : Stacked.Indices)
		{
			Storage.Indices.Add(Index + FirstStackedVertex);
		}
		FUVAtlasGeometry Geometry;
		Geometry.Positions = Storage.Positions;
		Geometry.UVs = Storage.UVs;
		Geometry.Indices = Storage.Indices;
		Check(TEXT("Stacked grids"), Geometry, FIntPoint(256, 256), true);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
