// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPaintUVAtlas.h"

#include "Math/UnrealMathUtility.h"
#include "MeshPaintBrushMath.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "RHIResources.h"
#include "RHIUtilities.h"

namespace UE::MeshPaintingGpu
{
	namespace Private
	{
		/** Same mapping as the shader side DecodeAtlasNormal in MeshPaintDabBatch.usf. */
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

		/**
		 * Maps -1..1 to 0..254, so that 0 is stored exactly. A face that is exactly perpendicular to a dab must not turn into
		 * a slightly front facing one, or a brush on one side of a box would paint its neighbours.
		 */
		static uint8 QuantizeSigned8(const float InValue)
		{
			return (uint8)FMath::Clamp(FMath::RoundToInt32(InValue * 127.0f) + 127, 0, 254);
		}

		/** CPU side of the bake. Rasterizes triangles into the arrays that become the atlas textures. */
		class FUVAtlasBuilder
		{
		public:
			FUVAtlasBuilder(FUVAtlasGeometry const& InGeometry, const FIntPoint InSize, const int32 InGutterTexels)
				: Geometry(InGeometry)
				, Size(InSize)
				, GutterTexels(InGutterTexels)
			{
				Bounds = FBox3f(ForceInit);
				for (const uint32 Index : Geometry.Indices)
				{
					Bounds += Geometry.Positions[Index];
				}
				// A flat mesh has no extent along one axis. Keep the normalisation finite.
				BoundsExtent = (Bounds.Max - Bounds.Min).ComponentMax(FVector3f(UE_SMALL_NUMBER));
				Bounds.Max = Bounds.Min + BoundsExtent;
				SameSurfaceTolerance = 2.0f * BoundsExtent.GetMax() / 65535.0f;

				PositionData.SetNumZeroed((int64)Size.X * Size.Y * 4);
			}

			void Rasterize()
			{
				// Covered texels first, so a gutter never takes a texel that a triangle covers.
				const int32 NumTriangles = Geometry.Indices.Num() / 3;
				for (int32 TriangleIndex = 0; TriangleIndex < NumTriangles; ++TriangleIndex)
				{
					RasterizeTriangle(TriangleIndex, 0.0);
				}
				if (GutterTexels <= 0)
				{
					return;
				}
				for (int32 TriangleIndex = 0; TriangleIndex < NumTriangles; ++TriangleIndex)
				{
					RasterizeTriangle(TriangleIndex, (double)GutterTexels);
				}
			}

			FVector3f DecodePosition(const int64 InTexelIndex) const
			{
				uint16 const* Texel = &PositionData[InTexelIndex * 4];
				return Bounds.Min + FVector3f(Texel[0], Texel[1], Texel[2]) / 65535.0f * BoundsExtent;
			}

			FUVAtlasGeometry const& Geometry;
			FIntPoint Size;
			int32 GutterTexels = 0;
			FBox3f Bounds;
			FVector3f BoundsExtent;
			/** RGBA16 per texel: normalised position, and the normal code, which is 0 for a texel no triangle reaches. */
			TArray64<uint16> PositionData;
			/** Covered texels that a later triangle maps to another surface point. */
			int32 NumOverlappingTexels = 0;

		private:
			/** Local distance under which two triangles map a texel to the same surface point. */
			float SameSurfaceTolerance = 0.0f;
			/** Counts each overlapping texel once. Allocated by the first one. */
			TBitArray<> OverlappingTexels;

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

				// The paint adapters treat a triangle as front facing when the viewer is on the side of (V2 - V0) x (V1 - V0).
				// In double and without a size tolerance: a mesh authored in a large unit has tiny triangles in local space.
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
						// Every covered texel is taken before the gutter pass starts, so only a covered texel can be taken here.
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
							// Triangles that share an edge both cover the texels along it, at nearly the same point. Another
							// surface point means the earlier triangle keeps a texel this one maps to as well. The tolerance is
							// two quantization steps of the largest axis, so the float noise of a flat axis doesn't count.
							if (!DecodePosition(TexelIndex).Equals(Position, SameSurfaceTolerance))
							{
								if (OverlappingTexels.IsEmpty())
								{
									OverlappingTexels.Init(false, (int32)((int64)Size.X * Size.Y));
								}
								if (!OverlappingTexels[(int32)TexelIndex])
								{
									OverlappingTexels[(int32)TexelIndex] = true;
									++NumOverlappingTexels;
								}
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

		static bool IsTexelReachable(FUVAtlasBuilder const& InBuilder, const int64 InTexelIndex)
		{
			return InBuilder.PositionData[InTexelIndex * 4 + 3] != 0;
		}

		/** The tiles that have a reachable texel. */
		static TBitArray<> FindReachableTiles(FUVAtlasBuilder const& InBuilder)
		{
			const FIntPoint Size = InBuilder.Size;
			const FIntPoint NumTiles(FMath::DivideAndRoundUp(Size.X, GAtlasTileSize), FMath::DivideAndRoundUp(Size.Y, GAtlasTileSize));
			TBitArray<> ReachableTiles(false, NumTiles.X * NumTiles.Y);
			for (int32 Y = 0; Y < Size.Y; ++Y)
			{
				for (int32 X = 0; X < Size.X; ++X)
				{
					if (IsTexelReachable(InBuilder, (int64)Y * Size.X + X))
					{
						ReachableTiles[(Y / GAtlasTileSize) * NumTiles.X + X / GAtlasTileSize] = true;
					}
				}
			}
			return ReachableTiles;
		}

		/** The grid takes the decoded positions, which are what the shader sees, so culling agrees with the paint pass. */
		static FMeshPaintTileGrid BuildTileGrid(FUVAtlasBuilder const& InBuilder, TBitArray<> const& InReachableTiles)
		{
			const FIntPoint Size = InBuilder.Size;
			const FIntPoint NumTiles(FMath::DivideAndRoundUp(Size.X, GAtlasTileSize), FMath::DivideAndRoundUp(Size.Y, GAtlasTileSize));

			// The grid sizes its cells from the number of reachable tiles, so they are counted before the first one is added.
			FMeshPaintTileGrid::FBuilder GridBuilder(InBuilder.Bounds, InReachableTiles.Num(), InReachableTiles.CountSetBits());
			TArray<FVector3f> Positions;
			Positions.Reserve(GAtlasTileSize * GAtlasTileSize);
			for (TConstSetBitIterator<> TileIt(InReachableTiles); TileIt; ++TileIt)
			{
				const int32 Tile = TileIt.GetIndex();
				const FIntPoint Origin((Tile % NumTiles.X) * GAtlasTileSize, (Tile / NumTiles.X) * GAtlasTileSize);
				const FIntPoint End(FMath::Min(Origin.X + GAtlasTileSize, Size.X), FMath::Min(Origin.Y + GAtlasTileSize, Size.Y));
				Positions.Reset();
				for (int32 Y = Origin.Y; Y < End.Y; ++Y)
				{
					for (int32 X = Origin.X; X < End.X; ++X)
					{
						const int64 TexelIndex = (int64)Y * Size.X + X;
						if (IsTexelReachable(InBuilder, TexelIndex))
						{
							Positions.Add(InBuilder.DecodePosition(TexelIndex));
						}
					}
				}
				GridBuilder.AddTile(Tile, Positions);
			}
			return GridBuilder.Build();
		}

		/** Same sums as the CPU texture backend, over every triangle of the geometry. */
		static float ComputeLocalTexelWorldSize(FUVAtlasGeometry const& InGeometry, const FIntPoint InSize)
		{
			double SurfaceArea = 0.0;
			double UVArea = 0.0;
			for (int32 FirstIndex = 0; FirstIndex + 2 < InGeometry.Indices.Num(); FirstIndex += 3)
			{
				const uint32 Index0 = InGeometry.Indices[FirstIndex];
				const uint32 Index1 = InGeometry.Indices[FirstIndex + 1];
				const uint32 Index2 = InGeometry.Indices[FirstIndex + 2];
				const FVector Position0(InGeometry.Positions[Index0]);
				const FVector2D UV0(InGeometry.UVs[Index0]);
				SurfaceArea += 0.5 * FVector::CrossProduct(FVector(InGeometry.Positions[Index1]) - Position0, FVector(InGeometry.Positions[Index2]) - Position0).Size();
				UVArea += 0.5 * FMath::Abs(FVector2D::CrossProduct(FVector2D(InGeometry.UVs[Index1]) - UV0, FVector2D(InGeometry.UVs[Index2]) - UV0));
			}
			return UE::MeshPaintingCore::ComputeTexelWorldSize(SurfaceArea, UVArea, InSize);
		}
	}

	TSharedPtr<FMeshPaintUVAtlas> FMeshPaintUVAtlas::Bake(FUVAtlasGeometry const& InGeometry, const FIntPoint InSize, const int32 InGutterTexels)
	{
		check(IsInGameThread());

		if (InGeometry.Indices.Num() < 3 || InGeometry.Positions.Num() != InGeometry.UVs.Num() || InSize.X <= 0 || InSize.Y <= 0)
		{
			return nullptr;
		}
		for (const uint32 Index : InGeometry.Indices)
		{
			if (!InGeometry.Positions.IsValidIndex((int32)Index))
			{
				return nullptr;
			}
		}

		Private::FUVAtlasBuilder Builder(InGeometry, InSize, FMath::Clamp(InGutterTexels, 0, UE::MeshPaintingCore::GMaxSeamGutterTexels));
		Builder.Rasterize();

		TSharedPtr<FMeshPaintUVAtlas> Atlas = MakeShared<FMeshPaintUVAtlas>();
		Atlas->Size = InSize;
		Atlas->LocalBounds = Builder.Bounds;
		Atlas->LocalTexelWorldSize = Private::ComputeLocalTexelWorldSize(InGeometry, InSize);
		Atlas->CoveredTiles = Private::FindReachableTiles(Builder);
		Atlas->TileGrid = Private::BuildTileGrid(Builder, Atlas->CoveredTiles);
		Atlas->NumOverlappingTexels = Builder.NumOverlappingTexels;

		FMeshPaintUVAtlas* AtlasPtr = Atlas.Get();
		Private::FUVAtlasBuilder const* BuilderPtr = &Builder;
		ENQUEUE_RENDER_COMMAND(MeshPaintCreateUVAtlas)([AtlasPtr, BuilderPtr, InSize](FRHICommandListImmediate& RHICmdList)
		{
			const FUpdateTextureRegion2D Region(0, 0, 0, 0, (uint32)InSize.X, (uint32)InSize.Y);

			const FRHITextureCreateDesc PositionDesc = FRHITextureCreateDesc::Create2D(TEXT("MeshPaint.AtlasPosition"), InSize, PF_A16B16G16R16)
				.SetFlags(ETextureCreateFlags::ShaderResource)
				.SetInitialState(ERHIAccess::SRVMask);
			AtlasPtr->PositionTexture = RHICmdList.CreateTexture(PositionDesc);
			RHICmdList.UpdateTexture2D(AtlasPtr->PositionTexture, 0, Region, (uint32)InSize.X * 8, (uint8 const*)BuilderPtr->PositionData.GetData());
		});
		// The builder's arrays are read by the render command.
		FlushRenderingCommands();

		return Atlas;
	}

	FIntPoint FMeshPaintUVAtlas::GetSize() const
	{
		return Size;
	}

	int32 FMeshPaintUVAtlas::GetNumCandidates() const
	{
		return 1;
	}

	FRHITexture* FMeshPaintUVAtlas::GetPositionTexture() const
	{
		return PositionTexture;
	}

	FBox3f FMeshPaintUVAtlas::GetLocalBounds() const
	{
		return LocalBounds;
	}

	float FMeshPaintUVAtlas::GetLocalTexelWorldSize() const
	{
		return LocalTexelWorldSize;
	}

	void FMeshPaintUVAtlas::FindTiles(TConstArrayView<FSphere3f> InLocalSpheres, TBitArray<>& InOutTiles) const
	{
		TileGrid.FindTiles(InLocalSpheres, InOutTiles);
	}

	void FMeshPaintUVAtlas::GetCoveredTiles(TBitArray<>& OutTiles) const
	{
		OutTiles = CoveredTiles;
	}

	uint64 FMeshPaintUVAtlas::GetMemorySize() const
	{
		return (uint64)Size.X * (uint64)Size.Y * 8 + TileGrid.GetMemorySize() + CoveredTiles.GetAllocatedSize();
	}
}
