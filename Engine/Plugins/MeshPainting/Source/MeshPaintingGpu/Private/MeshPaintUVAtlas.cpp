// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintUVAtlas.h"

#include "Algo/Sort.h"
#include "Algo/Unique.h"
#include "Async/ParallelFor.h"
#include "Containers/BitArray.h"
#include "Containers/Map.h"
#include "Math/IntRect.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "MeshPaintBrushMath.h"
#include "MeshPaintSampleList.h"
#include "MeshPaintUVWrap.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "RHIResources.h"
#include "RHIUtilities.h"
#include "Templates/Tuple.h"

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

		/** A surface point a texel has beside its first one, stored as an atlas texel stores the first. */
		struct FFurtherPoint
		{
			uint16 TexelX;
			uint16 TexelY;
			uint16 Position[3];
			uint16 NormalCode;
		};

		/**
		 * CPU side of the bake. Rasterizes triangles into the array that becomes the position texture.
		 * The texture is cut into bands of rows that are rasterized in parallel. A band takes its triangles in index order,
		 * first all of them for the texels they cover, then all of them for the gutter, so a texel gets what one thread going
		 * through the triangles twice would give it: the first triangle wins.
		 * For a sample list it also keeps the further points of a texel: those of the later triangles that cover it at
		 * another surface point, and with RasterizeIslandGutters those of the other islands that pad it.
		 */
		class FUVAtlasBuilder
		{
		public:
			FUVAtlasBuilder(FUVAtlasGeometry const& InGeometry, const FIntPoint InSize, const int32 InGutterTexels, const bool bInKeepFurtherPoints)
				: Geometry(InGeometry)
				, Size(InSize)
				, GutterTexels(InGutterTexels)
				, bKeepFurtherPoints(bInKeepFurtherPoints)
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

			int32 GetNumBands() const
			{
				return FMath::DivideAndRoundUp(Size.Y, BandRows);
			}

			/** The rows of a band, the last one included. */
			TTuple<int32, int32> GetBandRows(const int32 InBand) const
			{
				const int32 FirstRow = InBand * BandRows;
				return MakeTuple(FirstRow, FMath::Min(FirstRow + BandRows, Size.Y) - 1);
			}

			void Rasterize()
			{
				const int32 NumTriangles = Geometry.Indices.Num() / 3;
				const int32 NumBands = GetNumBands();

				// A triangle goes in every band its rows reach, gutter included, in index order.
				BandOffsets.SetNumZeroed(NumBands + 1);
				for (int32 TriangleIndex = 0; TriangleIndex < NumTriangles; ++TriangleIndex)
				{
					int32 FirstBand = 0;
					int32 LastBand = 0;
					if (GetTriangleBands(TriangleIndex, FirstBand, LastBand))
					{
						for (int32 Band = FirstBand; Band <= LastBand; ++Band)
						{
							++BandOffsets[Band + 1];
						}
					}
				}
				for (int32 Band = 0; Band < NumBands; ++Band)
				{
					BandOffsets[Band + 1] += BandOffsets[Band];
				}
				BandTriangles.SetNumUninitialized(BandOffsets[NumBands]);
				TArray<int32> Cursors(BandOffsets.GetData(), NumBands);
				for (int32 TriangleIndex = 0; TriangleIndex < NumTriangles; ++TriangleIndex)
				{
					int32 FirstBand = 0;
					int32 LastBand = 0;
					if (GetTriangleBands(TriangleIndex, FirstBand, LastBand))
					{
						for (int32 Band = FirstBand; Band <= LastBand; ++Band)
						{
							BandTriangles[Cursors[Band]++] = TriangleIndex;
						}
					}
				}

				struct FBandCounts
				{
					int32 NumOverlappingTexels = 0;
					int32 NumCoveredTexels = 0;
					int32 NumStackedTexels = 0;
					int32 NumTexelsOverDepth = 0;
				};
				TArray<FBandCounts> BandCounts;
				BandCounts.SetNum(NumBands);
				BandFurtherPoints.SetNum(NumBands);
				ParallelFor(NumBands, [this, &BandCounts](const int32 InBand)
				{
					FBand Band;
					Band.FirstRow = GetBandRows(InBand).Get<0>();
					Band.LastRow = GetBandRows(InBand).Get<1>();
					// Covered texels first, so a gutter never takes a texel that a triangle covers.
					for (const int32 TriangleIndex : GetBandTriangles(InBand))
					{
						FTriangle Triangle;
						if (!MakeTriangle(TriangleIndex, Triangle))
						{
							continue;
						}
						VisitTriangleTexels(Triangle, 0.0, Band.FirstRow, Band.LastRow,
							[](const int64 InTexelIndex, const int32 InX, const int32 InY) -> bool
							{
								return true;
							},
							[this, &Triangle, &Band](const int64 InTexelIndex, const int32 InX, const int32 InY, FVector3f const& InPosition)
							{
								uint16* PositionTexel = &PositionData[InTexelIndex * 4];
								if (PositionTexel[3] != 0)
								{
									AddLaterPoint(Triangle, Band, InTexelIndex, InX, InY, InPosition);
									return;
								}
								QuantizePosition(InPosition, PositionTexel);
								PositionTexel[3] = Triangle.NormalCode;
								++Band.NumCoveredTexels;
							});
					}
					if (GutterTexels > 0)
					{
						for (const int32 TriangleIndex : GetBandTriangles(InBand))
						{
							FTriangle Triangle;
							if (!MakeTriangle(TriangleIndex, Triangle))
							{
								continue;
							}
							// Every covered texel is taken before the gutter starts, and the first triangle that reaches a
							// texel no triangle covers takes it.
							VisitTriangleTexels(Triangle, (double)GutterTexels, Band.FirstRow, Band.LastRow,
								[this](const int64 InTexelIndex, const int32 InX, const int32 InY) -> bool
								{
									return PositionData[InTexelIndex * 4 + 3] == 0;
								},
								[this, &Triangle](const int64 InTexelIndex, const int32 InX, const int32 InY, FVector3f const& InPosition)
								{
									uint16* PositionTexel = &PositionData[InTexelIndex * 4];
									QuantizePosition(InPosition, PositionTexel);
									PositionTexel[3] = Triangle.NormalCode;
								});
						}
					}
					BandCounts[InBand].NumOverlappingTexels = Band.NumOverlappingTexels;
					BandCounts[InBand].NumCoveredTexels = Band.NumCoveredTexels;
					BandCounts[InBand].NumStackedTexels = Band.NumStackedTexels;
					BandCounts[InBand].NumTexelsOverDepth = Band.NumTexelsOverDepth;
					BandFurtherPoints[InBand] = MoveTemp(Band.Points);
				});
				for (FBandCounts const& Counts : BandCounts)
				{
					NumOverlappingTexels += Counts.NumOverlappingTexels;
					NumCoveredTexels += Counts.NumCoveredTexels;
					NumStackedTexels += Counts.NumStackedTexels;
					NumTexelsOverDepth += Counts.NumTexelsOverDepth;
				}
			}

			/**
			 * Fills BandGutterPoints, after Rasterize: a texel no triangle covers keeps a point for each further island
			 * within the gutter width, the closest point of the first triangle of that island in index order. The island of
			 * the first triangle to reach it gave the texel its first point already. So stacked islands each pad their own
			 * border, and the triangles of one island around a border vertex give one point.
			 * @param InTriangleIslands	The island of each triangle.
			 */
			void RasterizeIslandGutters(TConstArrayView<int32> InTriangleIslands)
			{
				const int32 NumBands = GetNumBands();
				BandGutterPoints.SetNum(NumBands);
				if (GutterTexels <= 0)
				{
					return;
				}
				ParallelFor(NumBands, [this, InTriangleIslands](const int32 InBand)
				{
					const int32 FirstRow = GetBandRows(InBand).Get<0>();
					const int32 LastRow = GetBandRows(InBand).Get<1>();
					const int32 NumBandTexels = (LastRow - FirstRow + 1) * Size.X;

					// The position data no longer tells a covered texel from a gutter texel.
					TBitArray<> Covered(false, NumBandTexels);
					for (const int32 TriangleIndex : GetBandTriangles(InBand))
					{
						FTriangle Triangle;
						if (!MakeTriangle(TriangleIndex, Triangle))
						{
							continue;
						}
						VisitTriangleTexels(Triangle, 0.0, FirstRow, LastRow,
							[](const int64 InTexelIndex, const int32 InX, const int32 InY) -> bool
							{
								return true;
							},
							[this, &Covered, FirstRow](const int64 InTexelIndex, const int32 InX, const int32 InY, FVector3f const& InPosition)
							{
								Covered[(InY - FirstRow) * Size.X + InX] = true;
							});
					}

					// The islands that reached each gutter texel so far, as chains through the nodes.
					TArray<int32> Heads;
					Heads.Init(INDEX_NONE, NumBandTexels);
					TArray<int32> NodeIslands;
					TArray<int32> NodeNexts;
					TArray<FFurtherPoint>& Points = BandGutterPoints[InBand];
					for (const int32 TriangleIndex : GetBandTriangles(InBand))
					{
						FTriangle Triangle;
						if (!MakeTriangle(TriangleIndex, Triangle))
						{
							continue;
						}
						const int32 Island = InTriangleIslands[TriangleIndex];
						VisitTriangleTexels(Triangle, (double)GutterTexels, FirstRow, LastRow,
							[this, &Covered, FirstRow](const int64 InTexelIndex, const int32 InX, const int32 InY) -> bool
							{
								return !Covered[(InY - FirstRow) * Size.X + InX];
							},
							[this, &Triangle, &Heads, &NodeIslands, &NodeNexts, &Points, Island, FirstRow](const int64 InTexelIndex, const int32 InX, const int32 InY, FVector3f const& InPosition)
							{
								int32& Head = Heads[(InY - FirstRow) * Size.X + InX];
								int32 NumIslands = 0;
								for (int32 Node = Head; Node != INDEX_NONE; Node = NodeNexts[Node])
								{
									if (NodeIslands[Node] == Island)
									{
										return;
									}
									++NumIslands;
								}
								if (NumIslands >= GMaxPointsPerTexel)
								{
									return;
								}
								NodeIslands.Add(Island);
								NodeNexts.Add(Head);
								Head = NodeIslands.Num() - 1;
								// The first island to reach the texel is the one whose point the position data holds.
								if (NumIslands > 0)
								{
									FFurtherPoint& Point = Points.AddDefaulted_GetRef();
									Point.TexelX = (uint16)InX;
									Point.TexelY = (uint16)InY;
									QuantizePosition(InPosition, Point.Position);
									Point.NormalCode = Triangle.NormalCode;
								}
							});
					}
				});
			}

			FVector3f DecodePosition(uint16 const InPosition[3]) const
			{
				return Bounds.Min + FVector3f(InPosition[0], InPosition[1], InPosition[2]) / 65535.0f * BoundsExtent;
			}

			FVector3f DecodePosition(const int64 InTexelIndex) const
			{
				return DecodePosition(&PositionData[InTexelIndex * 4]);
			}

			FUVAtlasGeometry const& Geometry;
			FIntPoint Size;
			int32 GutterTexels = 0;
			bool bKeepFurtherPoints = false;
			FBox3f Bounds;
			FVector3f BoundsExtent;
			/** RGBA16 per texel: normalised position, and the normal code, which is 0 for a texel no triangle reaches. */
			TArray64<uint16> PositionData;
			/** Covered texels that a later triangle maps to another surface point. */
			int32 NumOverlappingTexels = 0;
			/** Texels with their centre inside a triangle. */
			int32 NumCoveredTexels = 0;
			/** Covered texels with a further point. Only counted with bKeepFurtherPoints. */
			int32 NumStackedTexels = 0;
			/** Covered texels that dropped points at GMaxPointsPerTexel. */
			int32 NumTexelsOverDepth = 0;
			/** Per band: the points later triangles map covered texels to. Filled by Rasterize with bKeepFurtherPoints. */
			TArray<TArray<FFurtherPoint>> BandFurtherPoints;
			/** Per band: the points further islands pad gutter texels with. Filled by RasterizeIslandGutters. */
			TArray<TArray<FFurtherPoint>> BandGutterPoints;

		private:
			/** Rows per band. Small enough to spread a texture over every core, large enough that few triangles cross a border. */
			static constexpr int32 BandRows = 64;
			static_assert(BandRows % GAtlasTileSize == 0, "A tile must lie in one band, the spheres of the tiles are grown per band.");

			/** A triangle as the rasterization needs it. */
			struct FTriangle
			{
				FVector3f Local[3];
				/** Corners in texels. */
				FVector2D Texel[3];
				FVector2D Edge1;
				FVector2D Edge2;
				double InvArea = 0.0;
				FVector3f Normal;
				uint16 NormalCode = 0;
			};

			/** The rows one thread rasterizes, and what it finds there. */
			struct FBand
			{
				int32 FirstRow = 0;
				int32 LastRow = 0;
				int32 NumOverlappingTexels = 0;
				int32 NumCoveredTexels = 0;
				int32 NumStackedTexels = 0;
				int32 NumTexelsOverDepth = 0;
				/** One bit per texel of the band, to count each overlapping texel once. Allocated by the first one. */
				TBitArray<> OverlappingTexels;
				/** One bit per texel of the band that dropped a point. Allocated by the first one. */
				TBitArray<> OverDepthTexels;
				/** The further points of the band, and for each the next one of its texel. */
				TArray<FFurtherPoint> Points;
				TArray<int32> PointNexts;
				/** Per texel of the band, its last further point. Allocated by the first one. */
				TArray<int32> PointHeads;
			};

			/** Local distance under which two triangles map a texel to the same surface point. */
			float SameSurfaceTolerance = 0.0f;
			/** One more than the bands. The triangles of band N are BandTriangles[BandOffsets[N]] to BandTriangles[BandOffsets[N + 1] - 1]. */
			TArray<int32> BandOffsets;
			TArray<int32> BandTriangles;

			TConstArrayView<int32> GetBandTriangles(const int32 InBand) const
			{
				return MakeArrayView(BandTriangles).Slice(BandOffsets[InBand], BandOffsets[InBand + 1] - BandOffsets[InBand]);
			}

			void QuantizePosition(FVector3f const& InPosition, uint16 OutPosition[3]) const
			{
				const FVector3f Normalized = (InPosition - Bounds.Min) / BoundsExtent;
				OutPosition[0] = (uint16)FMath::Clamp(FMath::RoundToInt32(Normalized.X * 65535.0f), 0, 65535);
				OutPosition[1] = (uint16)FMath::Clamp(FMath::RoundToInt32(Normalized.Y * 65535.0f), 0, 65535);
				OutPosition[2] = (uint16)FMath::Clamp(FMath::RoundToInt32(Normalized.Z * 65535.0f), 0, 65535);
			}

			/**
			 * Whether two points of a texel are one surface point: at the same place, and not the two sides of a surface.
			 * Triangles that share an edge both cover the texels along it at nearly the same point, with normals a crease
			 * can turn far apart, so only normals that face opposite ways make two points. A double sided card does.
			 */
			bool IsSamePoint(FVector3f const& InPositionA, FVector3f const& InNormalA, FVector3f const& InPositionB, FVector3f const& InNormalB) const
			{
				constexpr float OppositeCosine = -0.9f;
				return InPositionA.Equals(InPositionB, SameSurfaceTolerance) && (InNormalA | InNormalB) > OppositeCosine;
			}

			/** A later triangle covers a texel an earlier one took. Counts the overlap, and keeps the point if it is a new one. */
			void AddLaterPoint(FTriangle const& InTriangle, FBand& InOutBand, const int64 InTexelIndex, const int32 InX, const int32 InY, FVector3f const& InPosition)
			{
				uint16 const* PositionTexel = &PositionData[InTexelIndex * 4];
				const FVector3f FirstPosition = DecodePosition(PositionTexel);
				const int32 NumBandTexels = (InOutBand.LastRow - InOutBand.FirstRow + 1) * Size.X;
				const int32 BandTexel = (InY - InOutBand.FirstRow) * Size.X + InX;

				// Triangles that share an edge both cover the texels along it, at nearly the same point. Another surface
				// point means the earlier triangle keeps a texel this one maps to as well. The tolerance is two quantization
				// steps of the largest axis, so the float noise of a flat axis doesn't count.
				if (!FirstPosition.Equals(InPosition, SameSurfaceTolerance))
				{
					if (InOutBand.OverlappingTexels.IsEmpty())
					{
						InOutBand.OverlappingTexels.Init(false, NumBandTexels);
					}
					if (!InOutBand.OverlappingTexels[BandTexel])
					{
						InOutBand.OverlappingTexels[BandTexel] = true;
						++InOutBand.NumOverlappingTexels;
					}
				}

				if (!bKeepFurtherPoints || IsSamePoint(FirstPosition, DecodeAtlasNormalCode(PositionTexel[3]), InPosition, InTriangle.Normal))
				{
					return;
				}
				if (InOutBand.PointHeads.IsEmpty())
				{
					InOutBand.PointHeads.Init(INDEX_NONE, NumBandTexels);
				}
				int32& Head = InOutBand.PointHeads[BandTexel];
				int32 NumPoints = 1;
				for (int32 PointIndex = Head; PointIndex != INDEX_NONE; PointIndex = InOutBand.PointNexts[PointIndex])
				{
					FFurtherPoint const& Point = InOutBand.Points[PointIndex];
					if (IsSamePoint(DecodePosition(Point.Position), DecodeAtlasNormalCode(Point.NormalCode), InPosition, InTriangle.Normal))
					{
						return;
					}
					++NumPoints;
				}
				if (NumPoints == 1)
				{
					++InOutBand.NumStackedTexels;
				}
				if (NumPoints >= GMaxPointsPerTexel)
				{
					if (InOutBand.OverDepthTexels.IsEmpty())
					{
						InOutBand.OverDepthTexels.Init(false, NumBandTexels);
					}
					if (!InOutBand.OverDepthTexels[BandTexel])
					{
						InOutBand.OverDepthTexels[BandTexel] = true;
						++InOutBand.NumTexelsOverDepth;
					}
					return;
				}

				FFurtherPoint& Point = InOutBand.Points.AddDefaulted_GetRef();
				Point.TexelX = (uint16)InX;
				Point.TexelY = (uint16)InY;
				QuantizePosition(InPosition, Point.Position);
				Point.NormalCode = InTriangle.NormalCode;
				InOutBand.PointNexts.Add(Head);
				Head = InOutBand.Points.Num() - 1;
			}

			/** The bands the texels of a triangle can be in, with the gutter. False when it reaches no row of the texture. */
			bool GetTriangleBands(const int32 InTriangleIndex, int32& OutFirstBand, int32& OutLastBand) const
			{
				double MinY = TNumericLimits<double>::Max();
				double MaxY = TNumericLimits<double>::Lowest();
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					const double Y = (double)Geometry.UVs[Geometry.Indices[InTriangleIndex * 3 + Corner]].Y * (double)Size.Y;
					// As MakeTriangle: a triangle with a corner that is not a number covers nothing.
					if (!FMath::IsFinite(Y))
					{
						return false;
					}
					MinY = FMath::Min(MinY, Y);
					MaxY = FMath::Max(MaxY, Y);
				}
				// The same rows as VisitTriangleTexels walks with the gutter, which hold those it walks without.
				const int32 FirstRow = FMath::Max(0, FMath::FloorToInt32(FMath::Max(MinY - (double)GutterTexels - 0.5, -1.0)));
				const int32 LastRow = FMath::Min(Size.Y - 1, FMath::CeilToInt32(FMath::Min(MaxY + (double)GutterTexels - 0.5, (double)Size.Y)));
				if (FirstRow > LastRow)
				{
					return false;
				}
				OutFirstBand = FirstRow / BandRows;
				OutLastBand = LastRow / BandRows;
				return true;
			}

			/** False for a triangle without an area on the surface or in the texture, which covers nothing. */
			bool MakeTriangle(const int32 InTriangleIndex, FTriangle& OutTriangle) const
			{
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					const uint32 VertexIndex = Geometry.Indices[InTriangleIndex * 3 + Corner];
					OutTriangle.Local[Corner] = Geometry.Positions[VertexIndex];
					OutTriangle.Texel[Corner] = FVector2D(Geometry.UVs[VertexIndex]) * FVector2D(Size);
					// Not a number compares false with everything, so such a corner would pass the tests below and the walk
					// would take texels from it.
					if (!FMath::IsFinite(OutTriangle.Texel[Corner].X) || !FMath::IsFinite(OutTriangle.Texel[Corner].Y) || OutTriangle.Local[Corner].ContainsNaN())
					{
						return false;
					}
				}

				// The paint adapters treat a triangle as front facing when the viewer is on the side of (V2 - V0) x (V1 - V0).
				// In double and without a size tolerance: a mesh authored in a large unit has tiny triangles in local space.
				const FVector UnnormalizedNormal = FVector::CrossProduct(FVector(OutTriangle.Local[2] - OutTriangle.Local[0]), FVector(OutTriangle.Local[1] - OutTriangle.Local[0]));
				const double NormalLength = UnnormalizedNormal.Length();
				if (NormalLength <= 0.0)
				{
					return false;
				}
				OutTriangle.Normal = FVector3f(UnnormalizedNormal / NormalLength);

				OutTriangle.Edge1 = OutTriangle.Texel[1] - OutTriangle.Texel[0];
				OutTriangle.Edge2 = OutTriangle.Texel[2] - OutTriangle.Texel[0];
				const double Area = FVector2D::CrossProduct(OutTriangle.Edge1, OutTriangle.Edge2);
				if (FMath::Abs(Area) < UE_DOUBLE_SMALL_NUMBER)
				{
					return false;
				}
				OutTriangle.InvArea = 1.0 / Area;

				const FVector2f OctNormal = EncodeOctahedralNormal(OutTriangle.Normal);
				OutTriangle.NormalCode = EncodeAtlasNormalCode(QuantizeSigned8(OctNormal.X), QuantizeSigned8(OctNormal.Y));
				return true;
			}

			/**
			 * The extent along x of the part of a triangle between two heights, its corners in texels. False when the
			 * triangle has no point there. A triangle is convex, so the extent is that of its corners between the heights and
			 * of the points where its edges cross them.
			 */
			static bool GetTriangleSpan(FVector2D const InCorners[3], const double InMinY, const double InMaxY, double& OutMinX, double& OutMaxX)
			{
				OutMinX = TNumericLimits<double>::Max();
				OutMaxX = TNumericLimits<double>::Lowest();
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					FVector2D const& Start = InCorners[Corner];
					FVector2D const& End = InCorners[(Corner + 1) % 3];
					if (Start.Y >= InMinY && Start.Y <= InMaxY)
					{
						OutMinX = FMath::Min(OutMinX, Start.X);
						OutMaxX = FMath::Max(OutMaxX, Start.X);
					}
					if (Start.Y == End.Y)
					{
						continue;
					}
					for (const double Height : { InMinY, InMaxY })
					{
						if (Height >= FMath::Min(Start.Y, End.Y) && Height <= FMath::Max(Start.Y, End.Y))
						{
							const double CrossingX = Start.X + (End.X - Start.X) * ((Height - Start.Y) / (End.Y - Start.Y));
							OutMinX = FMath::Min(OutMinX, CrossingX);
							OutMaxX = FMath::Max(OutMaxX, CrossingX);
						}
					}
				}
				return OutMinX <= OutMaxX;
			}

			/**
			 * Calls InVisit with the surface point of every texel of the rows that the triangle gives one: a texel whose
			 * centre is inside it, and with a gutter a texel within the gutter width of it, which takes the closest point of
			 * the triangle. InWants is asked first, before any of the work on a texel, and can turn it down.
			 */
			template<typename WantsType, typename VisitType>
			void VisitTriangleTexels(FTriangle const& InTriangle, const double InGutter, const int32 InFirstRow, const int32 InLastRow, WantsType&& InWants, VisitType&& InVisit) const
			{
				FVector2D const& P0 = InTriangle.Texel[0];
				FVector2D const& P1 = InTriangle.Texel[1];
				FVector2D const& P2 = InTriangle.Texel[2];
				const FVector2D BoundsMin = FVector2D::Min(P0, FVector2D::Min(P1, P2));
				const FVector2D BoundsMax = FVector2D::Max(P0, FVector2D::Max(P1, P2));
				const int32 MinX = FMath::Max(0, FMath::FloorToInt32(BoundsMin.X - InGutter - 0.5));
				const int32 MinY = FMath::Max(InFirstRow, FMath::FloorToInt32(BoundsMin.Y - InGutter - 0.5));
				const int32 MaxX = FMath::Min(Size.X - 1, FMath::CeilToInt32(BoundsMax.X + InGutter - 0.5));
				const int32 MaxY = FMath::Min(InLastRow, FMath::CeilToInt32(BoundsMax.Y + InGutter - 0.5));

				// The heights of a row are compared with the corners of the triangle, whose rounding grows with their size: far
				// outside the texture a corner can be off by more than the tests below notice.
				const double HeightSlack = 1.e-9 * (1.0 + FMath::Max(BoundsMin.GetAbsMax(), BoundsMax.GetAbsMax()));
				for (int32 Y = MinY; Y <= MaxY; ++Y)
				{
					// Only the texels of the row that can be inside the triangle, or within the gutter of it: those between the
					// ends of the part of the triangle that lies within the gutter of the row's centres, grown by the gutter.
					// A texel of slack on each side covers the rounding, the tests below stay the ones that decide.
					const double CenterY = Y + 0.5;
					double SpanMinX = 0.0;
					double SpanMaxX = 0.0;
					if (!GetTriangleSpan(InTriangle.Texel, CenterY - InGutter - HeightSlack, CenterY + InGutter + HeightSlack, SpanMinX, SpanMaxX))
					{
						continue;
					}
					const int32 RowMinX = FMath::Max(MinX, FMath::FloorToInt32(FMath::Max(SpanMinX - InGutter - 0.5, -1.0)) - 1);
					const int32 RowMaxX = FMath::Min(MaxX, FMath::CeilToInt32(FMath::Min(SpanMaxX + InGutter - 0.5, (double)Size.X)) + 1);

					for (int32 X = RowMinX; X <= RowMaxX; ++X)
					{
						const int64 TexelIndex = (int64)Y * Size.X + X;
						if (!InWants(TexelIndex, X, Y))
						{
							continue;
						}

						FVector2D Point(X + 0.5, Y + 0.5);
						double Barycentric1 = FVector2D::CrossProduct(Point - P0, InTriangle.Edge2) * InTriangle.InvArea;
						double Barycentric2 = FVector2D::CrossProduct(InTriangle.Edge1, Point - P0) * InTriangle.InvArea;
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
							Barycentric1 = FMath::Clamp(FVector2D::CrossProduct(Point - P0, InTriangle.Edge2) * InTriangle.InvArea, 0.0, 1.0);
							Barycentric2 = FMath::Clamp(FVector2D::CrossProduct(InTriangle.Edge1, Point - P0) * InTriangle.InvArea, 0.0, 1.0 - Barycentric1);
						}

						const float Barycentric0 = (float)(1.0 - Barycentric1 - Barycentric2);
						InVisit(TexelIndex, X, Y, InTriangle.Local[0] * Barycentric0 + InTriangle.Local[1] * (float)Barycentric1 + InTriangle.Local[2] * (float)Barycentric2);
					}
				}
			}
		};

		static bool IsTexelReachable(FUVAtlasBuilder const& InBuilder, const int64 InTexelIndex)
		{
			return InBuilder.PositionData[InTexelIndex * 4 + 3] != 0;
		}

		/** A vertex as the islands see it: two that agree in position and UV are one. */
		struct FUVAtlasWeldKey
		{
			FVector3f Position;
			FVector2f UV;

			bool operator==(FUVAtlasWeldKey const& InOther) const
			{
				return Position == InOther.Position && UV == InOther.UV;
			}
		};

		static uint32 GetTypeHash(FUVAtlasWeldKey const& InKey)
		{
			return HashCombineFast(HashCombineFast(HashCombineFast(::GetTypeHash(InKey.Position.X), ::GetTypeHash(InKey.Position.Y)), HashCombineFast(::GetTypeHash(InKey.Position.Z), ::GetTypeHash(InKey.UV.X))), ::GetTypeHash(InKey.UV.Y));
		}

		/**
		 * The island of each triangle: triangles are joined across an edge whose two ends agree in position and UV, when they
		 * wind the same way in UV space. An island is what the gutter pads. A mirrored half welded to the other along the
		 * mirror line winds the other way, so it is an island of its own.
		 */
		static TArray<int32> FindTriangleIslands(FUVAtlasGeometry const& InGeometry)
		{
			const int32 NumTriangles = InGeometry.Indices.Num() / 3;

			// Vertices that agree in position and UV count as one.
			TMap<FUVAtlasWeldKey, int32> WeldMap;
			TArray<int32> Welded;
			Welded.SetNumUninitialized(InGeometry.Positions.Num());
			for (int32 VertexIndex = 0; VertexIndex < InGeometry.Positions.Num(); ++VertexIndex)
			{
				// Adding zero turns a negative zero into a positive one: the two are equal, and must hash alike.
				const FUVAtlasWeldKey Key{ InGeometry.Positions[VertexIndex] + FVector3f::ZeroVector, InGeometry.UVs[VertexIndex] + FVector2f::ZeroVector };
				Welded[VertexIndex] = WeldMap.FindOrAdd(Key, VertexIndex);
			}

			// Union find over the triangles.
			TArray<int32> Parents;
			Parents.SetNumUninitialized(NumTriangles);
			for (int32 TriangleIndex = 0; TriangleIndex < NumTriangles; ++TriangleIndex)
			{
				Parents[TriangleIndex] = TriangleIndex;
			}
			const auto FindRoot = [&Parents](int32 InTriangle) -> int32
			{
				while (Parents[InTriangle] != InTriangle)
				{
					Parents[InTriangle] = Parents[Parents[InTriangle]];
					InTriangle = Parents[InTriangle];
				}
				return InTriangle;
			};

			// For each edge, the first triangle of each winding that has it.
			TMap<uint64, TPair<int32, int32>> EdgeTriangles;
			EdgeTriangles.Reserve(NumTriangles * 2);
			for (int32 TriangleIndex = 0; TriangleIndex < NumTriangles; ++TriangleIndex)
			{
				const uint32 Corners[3] = { InGeometry.Indices[TriangleIndex * 3], InGeometry.Indices[TriangleIndex * 3 + 1], InGeometry.Indices[TriangleIndex * 3 + 2] };
				const FVector2D UV0(InGeometry.UVs[Corners[0]]);
				const double Area = FVector2D::CrossProduct(FVector2D(InGeometry.UVs[Corners[1]]) - UV0, FVector2D(InGeometry.UVs[Corners[2]]) - UV0);
				if (Area == 0.0)
				{
					continue;
				}
				const bool bPositive = Area > 0.0;
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					const uint32 A = (uint32)Welded[Corners[Corner]];
					const uint32 B = (uint32)Welded[Corners[(Corner + 1) % 3]];
					if (A == B)
					{
						continue;
					}
					const uint64 EdgeKey = ((uint64)FMath::Min(A, B) << 32) | (uint64)FMath::Max(A, B);
					TPair<int32, int32>& Firsts = EdgeTriangles.FindOrAdd(EdgeKey, TPair<int32, int32>(INDEX_NONE, INDEX_NONE));
					int32& First = bPositive ? Firsts.Key : Firsts.Value;
					if (First == INDEX_NONE)
					{
						First = TriangleIndex;
					}
					else
					{
						const int32 RootA = FindRoot(First);
						const int32 RootB = FindRoot(TriangleIndex);
						// The lower index becomes the root, so the result doesn't depend on the order of the unions.
						Parents[FMath::Max(RootA, RootB)] = FMath::Min(RootA, RootB);
					}
				}
			}

			TArray<int32> Islands;
			Islands.SetNumUninitialized(NumTriangles);
			for (int32 TriangleIndex = 0; TriangleIndex < NumTriangles; ++TriangleIndex)
			{
				Islands[TriangleIndex] = FindRoot(TriangleIndex);
			}
			return Islands;
		}

		/** What the game thread and the dab pass cull with. */
		struct FUVAtlasCullData
		{
			FMeshPaintCullGrid PageGrid;
			TBitArray<> CoveredPages;
			TArray<uint32> PageTileOffsets;
			TArray<uint32> PageTiles;
			/** One per tile of the texture: the centre and the radius of a sphere around its reachable texels, a negative radius for none. */
			TArray<FVector4f> TileBounds;
		};

		/** What BuildCullData makes beside the tiles of the pages and their spheres. */
		enum class EUVAtlasCullGrid : uint8
		{
			/** The grid of pages an atlas finds the pages near a dab with. */
			Pages,
			/** No grid: a sample list finds its pages through its chunks. */
			None,
		};

		/**
		 * The grid and the spheres take the decoded positions, which are what the shader sees, so culling agrees with the
		 * paint pass. Pages are worked on in parallel: a page only reads its own texels and writes the spheres of its own tiles.
		 */
		static FUVAtlasCullData BuildCullData(FUVAtlasBuilder const& InBuilder, const EUVAtlasCullGrid InGrid, const int32 InPageSize)
		{
			const FIntPoint Size = InBuilder.Size;
			const FIntPoint NumTiles(FMath::DivideAndRoundUp(Size.X, GAtlasTileSize), FMath::DivideAndRoundUp(Size.Y, GAtlasTileSize));
			const FIntPoint NumPages = GetNumAtlasPages(Size, InPageSize);
			const int32 NumAllPages = NumPages.X * NumPages.Y;
			const int32 TilesPerPage = InPageSize / GAtlasTileSize;

			FUVAtlasCullData CullData;
			CullData.TileBounds.Init(FVector4f(0.0f, 0.0f, 0.0f, -1.0f), NumTiles.X * NumTiles.Y);

			struct FPage
			{
				/** The tiles with a reachable texel. */
				TArray<uint32> Tiles;
				/** The cells of the grid its reachable texels are in, each once. */
				TArray<uint32> Cells;
			};
			TArray<FPage> Pages;
			Pages.SetNum(NumAllPages);

			const auto GetTileTexels = [Size](const uint32 InTile, const int32 InNumTilesPerRow) -> FIntRect
			{
				const FIntPoint Origin(((int32)InTile % InNumTilesPerRow) * GAtlasTileSize, ((int32)InTile / InNumTilesPerRow) * GAtlasTileSize);
				return FIntRect(Origin, FIntPoint(FMath::Min(Origin.X + GAtlasTileSize, Size.X), FMath::Min(Origin.Y + GAtlasTileSize, Size.Y)));
			};

			TArrayView<FVector4f> TileBounds = CullData.TileBounds;
			ParallelFor(NumAllPages, [&InBuilder, &Pages, &GetTileTexels, TileBounds, Size, NumTiles, NumPages, TilesPerPage](const int32 InPage)
			{
				FPage& Page = Pages[InPage];
				const FIntPoint FirstTile((InPage % NumPages.X) * TilesPerPage, (InPage / NumPages.X) * TilesPerPage);
				const FIntPoint EndTile(FMath::Min(FirstTile.X + TilesPerPage, NumTiles.X), FMath::Min(FirstTile.Y + TilesPerPage, NumTiles.Y));
				TArray<FVector3f, TInlineAllocator<GAtlasTileSize * GAtlasTileSize>> Positions;
				for (int32 TileY = FirstTile.Y; TileY < EndTile.Y; ++TileY)
				{
					for (int32 TileX = FirstTile.X; TileX < EndTile.X; ++TileX)
					{
						const uint32 Tile = (uint32)(TileY * NumTiles.X + TileX);
						const FIntRect Texels = GetTileTexels(Tile, NumTiles.X);
						Positions.Reset();
						FBox3f TileBox(ForceInit);
						for (int32 Y = Texels.Min.Y; Y < Texels.Max.Y; ++Y)
						{
							for (int32 X = Texels.Min.X; X < Texels.Max.X; ++X)
							{
								const int64 TexelIndex = (int64)Y * Size.X + X;
								if (IsTexelReachable(InBuilder, TexelIndex))
								{
									const FVector3f Position = InBuilder.DecodePosition(TexelIndex);
									Positions.Add(Position);
									TileBox += Position;
								}
							}
						}
						if (Positions.IsEmpty())
						{
							continue;
						}

						const FVector3f Centre = TileBox.GetCenter();
						float RadiusSquared = 0.0f;
						for (FVector3f const& Position : Positions)
						{
							RadiusSquared = FMath::Max(RadiusSquared, FVector3f::DistSquared(Position, Centre));
						}
						TileBounds[(int32)Tile] = FVector4f(Centre, FMath::Sqrt(RadiusSquared));
						Page.Tiles.Add(Tile);
					}
				}
			});

			CullData.CoveredPages.Init(false, NumAllPages);
			int32 NumCoveredPages = 0;
			for (int32 Page = 0; Page < NumAllPages; ++Page)
			{
				if (!Pages[Page].Tiles.IsEmpty())
				{
					CullData.CoveredPages[Page] = true;
					++NumCoveredPages;
				}
			}
			CullData.PageTileOffsets.Reserve(NumAllPages + 1);
			for (int32 Page = 0; Page < NumAllPages; ++Page)
			{
				CullData.PageTileOffsets.Add((uint32)CullData.PageTiles.Num());
				CullData.PageTiles.Append(Pages[Page].Tiles);
			}
			CullData.PageTileOffsets.Add((uint32)CullData.PageTiles.Num());

			if (InGrid == EUVAtlasCullGrid::None)
			{
				return CullData;
			}

			// The grid sizes its cells from the number of reachable pages, so the cells of a texel are only known now.
			FMeshPaintCullGrid::FBuilder GridBuilder(InBuilder.Bounds, NumAllPages, NumCoveredPages);
			ParallelFor(NumAllPages, [&InBuilder, &Pages, &GetTileTexels, &GridBuilder, Size, NumTiles](const int32 InPage)
			{
				FPage& Page = Pages[InPage];
				uint32 PreviousCell = MAX_uint32;
				for (const uint32 Tile : Page.Tiles)
				{
					const FIntRect Texels = GetTileTexels(Tile, NumTiles.X);
					for (int32 Y = Texels.Min.Y; Y < Texels.Max.Y; ++Y)
					{
						for (int32 X = Texels.Min.X; X < Texels.Max.X; ++X)
						{
							const int64 TexelIndex = (int64)Y * Size.X + X;
							if (!IsTexelReachable(InBuilder, TexelIndex))
							{
								continue;
							}
							// Neighbouring texels are nearly always in the same cell.
							const uint32 Cell = GridBuilder.GetCell(InBuilder.DecodePosition(TexelIndex));
							if (Cell != PreviousCell)
							{
								PreviousCell = Cell;
								Page.Cells.Add(Cell);
							}
						}
					}
				}
				Algo::Sort(Page.Cells);
				Page.Cells.SetNum(Algo::Unique(Page.Cells));
			});
			for (int32 Page = 0; Page < NumAllPages; ++Page)
			{
				GridBuilder.AddItemCells(Page, Pages[Page].Cells);
			}
			CullData.PageGrid = GridBuilder.Build();
			return CullData;
		}

		/** Spreads the low 10 bits of a value so that two zero bits follow each. */
		static uint32 SpreadBitsBy3(uint32 InValue)
		{
			InValue &= 0x3ffu;
			InValue = (InValue | (InValue << 16)) & 0x030000ffu;
			InValue = (InValue | (InValue << 8)) & 0x0300f00fu;
			InValue = (InValue | (InValue << 4)) & 0x030c30c3u;
			InValue = (InValue | (InValue << 2)) & 0x09249249u;
			return InValue;
		}

		/**
		 * Sorts samples along a Morton curve through their positions, so samples that follow each other are close in space.
		 * Samples at the same place on the curve keep their order, so the result doesn't depend on the threads.
		 */
		static void SortSamplesAlongCurve(TArray<FMeshPaintSurfaceSample>& InOutSamples)
		{
			const int32 NumSamples = InOutSamples.Num();
			if (NumSamples < 2)
			{
				return;
			}

			// A key is the place on the curve, 30 bits, then the index of the sample. The keys are spread over buckets by
			// the high bits of the place, which are then sorted one by one, all in parallel.
			constexpr int32 NumBucketBits = 12;
			constexpr int32 NumBuckets = 1 << NumBucketBits;
			constexpr int32 NumPlaceBits = 30;
			const int32 NumParts = FMath::Clamp(NumSamples / 65536, 1, 64);
			const int32 PartSize = FMath::DivideAndRoundUp(NumSamples, NumParts);

			TArray<uint64> Keys;
			Keys.SetNumUninitialized(NumSamples);
			TArray<int32> PartBucketCounts;
			PartBucketCounts.SetNumZeroed(NumParts * NumBuckets);
			ParallelFor(NumParts, [&InOutSamples, &Keys, &PartBucketCounts, NumSamples, PartSize](const int32 InPart)
			{
				int32* BucketCounts = &PartBucketCounts[InPart * NumBuckets];
				const int32 EndIndex = FMath::Min((InPart + 1) * PartSize, NumSamples);
				for (int32 Index = InPart * PartSize; Index < EndIndex; ++Index)
				{
					FMeshPaintSurfaceSample const& Sample = InOutSamples[Index];
					const uint32 Place = SpreadBitsBy3((uint32)Sample.Position[0] >> 6) | (SpreadBitsBy3((uint32)Sample.Position[1] >> 6) << 1) | (SpreadBitsBy3((uint32)Sample.Position[2] >> 6) << 2);
					Keys[Index] = ((uint64)Place << 32) | (uint64)(uint32)Index;
					++BucketCounts[Place >> (NumPlaceBits - NumBucketBits)];
				}
			});

			// Where each part puts its keys of each bucket: the buckets in order, and within a bucket the parts in order.
			TArray<int32> BucketStarts;
			BucketStarts.SetNumUninitialized(NumBuckets + 1);
			int32 NumBefore = 0;
			for (int32 Bucket = 0; Bucket < NumBuckets; ++Bucket)
			{
				BucketStarts[Bucket] = NumBefore;
				for (int32 Part = 0; Part < NumParts; ++Part)
				{
					const int32 Count = PartBucketCounts[Part * NumBuckets + Bucket];
					PartBucketCounts[Part * NumBuckets + Bucket] = NumBefore;
					NumBefore += Count;
				}
			}
			BucketStarts[NumBuckets] = NumBefore;

			TArray<uint64> BucketKeys;
			BucketKeys.SetNumUninitialized(NumSamples);
			ParallelFor(NumParts, [&Keys, &BucketKeys, &PartBucketCounts, NumSamples, PartSize](const int32 InPart)
			{
				int32* BucketCursors = &PartBucketCounts[InPart * NumBuckets];
				const int32 EndIndex = FMath::Min((InPart + 1) * PartSize, NumSamples);
				for (int32 Index = InPart * PartSize; Index < EndIndex; ++Index)
				{
					const uint64 Key = Keys[Index];
					BucketKeys[BucketCursors[(int32)(Key >> (32 + NumPlaceBits - NumBucketBits))]++] = Key;
				}
			});
			ParallelFor(NumBuckets, [&BucketKeys, &BucketStarts](const int32 InBucket)
			{
				Algo::Sort(MakeArrayView(BucketKeys).Slice(BucketStarts[InBucket], BucketStarts[InBucket + 1] - BucketStarts[InBucket]));
			});

			TArray<FMeshPaintSurfaceSample> Sorted;
			Sorted.Reserve(InOutSamples.Max());
			Sorted.SetNumUninitialized(NumSamples);
			ParallelFor(NumParts, [&InOutSamples, &Sorted, &BucketKeys, NumSamples, PartSize](const int32 InPart)
			{
				const int32 EndIndex = FMath::Min((InPart + 1) * PartSize, NumSamples);
				for (int32 Index = InPart * PartSize; Index < EndIndex; ++Index)
				{
					Sorted[Index] = InOutSamples[(int32)(BucketKeys[Index] & 0xffffffffu)];
				}
			});
			InOutSamples = MoveTemp(Sorted);
		}

		/** Makes the sample list of a rasterized mesh. InOutCullData gives its pages and tiles. Null for a mesh with more samples than a list holds. */
		static TSharedPtr<FMeshPaintSampleList> BuildSampleList(FUVAtlasBuilder const& InBuilder, FUVAtlasCullData& InOutCullData, const float InLocalTexelWorldSize, TArray<FMeshPaintSurfaceSample>* OutSamples, const int32 InPageSize)
		{
			const FIntPoint Size = InBuilder.Size;
			const int32 NumBands = InBuilder.GetNumBands();

			// The samples of a band: a first point for every reachable texel, then its further points.
			TArray<int64> BandSampleOffsets;
			BandSampleOffsets.SetNumZeroed(NumBands + 1);
			ParallelFor(NumBands, [&InBuilder, &BandSampleOffsets, Size](const int32 InBand)
			{
				int64 NumBandSamples = 0;
				const TTuple<int32, int32> Rows = InBuilder.GetBandRows(InBand);
				for (int64 TexelIndex = (int64)Rows.Get<0>() * Size.X; TexelIndex < (int64)(Rows.Get<1>() + 1) * Size.X; ++TexelIndex)
				{
					NumBandSamples += IsTexelReachable(InBuilder, TexelIndex) ? 1 : 0;
				}
				NumBandSamples += InBuilder.BandFurtherPoints.IsValidIndex(InBand) ? InBuilder.BandFurtherPoints[InBand].Num() : 0;
				NumBandSamples += InBuilder.BandGutterPoints.IsValidIndex(InBand) ? InBuilder.BandGutterPoints[InBand].Num() : 0;
				BandSampleOffsets[InBand + 1] = NumBandSamples;
			});
			for (int32 Band = 0; Band < NumBands; ++Band)
			{
				BandSampleOffsets[Band + 1] += BandSampleOffsets[Band];
			}
			if (BandSampleOffsets[NumBands] == 0 || BandSampleOffsets[NumBands] > GMaxSampleListSamples)
			{
				return nullptr;
			}
			const int32 NumSamples = (int32)BandSampleOffsets[NumBands];
			const int32 NumBlocks = FMath::DivideAndRoundUp(NumSamples, GSampleBlockSize);

			// Room for the padding of the last block from the start, so adding it doesn't move the samples.
			TArray<FMeshPaintSurfaceSample> Samples;
			Samples.Reserve(NumBlocks * GSampleBlockSize);
			Samples.SetNumUninitialized(NumSamples);
			ParallelFor(NumBands, [&InBuilder, &BandSampleOffsets, &Samples, Size](const int32 InBand)
			{
				int32 SampleIndex = (int32)BandSampleOffsets[InBand];
				const TTuple<int32, int32> Rows = InBuilder.GetBandRows(InBand);
				for (int32 Y = Rows.Get<0>(); Y <= Rows.Get<1>(); ++Y)
				{
					for (int32 X = 0; X < Size.X; ++X)
					{
						uint16 const* PositionTexel = &InBuilder.PositionData[((int64)Y * Size.X + X) * 4];
						if (PositionTexel[3] != 0)
						{
							FMeshPaintSurfaceSample& Sample = Samples[SampleIndex++];
							Sample.Position[0] = PositionTexel[0];
							Sample.Position[1] = PositionTexel[1];
							Sample.Position[2] = PositionTexel[2];
							Sample.NormalCode = PositionTexel[3];
							Sample.TexelX = (uint16)X;
							Sample.TexelY = (uint16)Y;
						}
					}
				}
				for (TArray<TArray<FFurtherPoint>> const* BandPoints : { &InBuilder.BandFurtherPoints, &InBuilder.BandGutterPoints })
				{
					if (!BandPoints->IsValidIndex(InBand))
					{
						continue;
					}
					for (FFurtherPoint const& Point : (*BandPoints)[InBand])
					{
						FMeshPaintSurfaceSample& Sample = Samples[SampleIndex++];
						Sample.Position[0] = Point.Position[0];
						Sample.Position[1] = Point.Position[1];
						Sample.Position[2] = Point.Position[2];
						Sample.NormalCode = Point.NormalCode;
						Sample.TexelX = Point.TexelX;
						Sample.TexelY = Point.TexelY;
					}
				}
			});

			SortSamplesAlongCurve(Samples);

			// Whole blocks. The padding repeats the last position, so it doesn't grow the sphere of its block.
			FMeshPaintSurfaceSample Padding = Samples.Last();
			Padding.TexelX = GSamplePaddingTexel;
			Padding.TexelY = GSamplePaddingTexel;
			while (Samples.Num() < NumBlocks * GSampleBlockSize)
			{
				Samples.Add(Padding);
			}

			TArray<FVector4f> BlockBounds;
			BlockBounds.SetNumUninitialized(NumBlocks);
			ParallelFor(NumBlocks, [&InBuilder, &Samples, &BlockBounds](const int32 InBlock)
			{
				FVector3f Positions[GSampleBlockSize];
				FBox3f BlockBox(ForceInit);
				for (int32 Index = 0; Index < GSampleBlockSize; ++Index)
				{
					Positions[Index] = InBuilder.DecodePosition(Samples[InBlock * GSampleBlockSize + Index].Position);
					BlockBox += Positions[Index];
				}
				const FVector3f Centre = BlockBox.GetCenter();
				float RadiusSquared = 0.0f;
				for (FVector3f const& Position : Positions)
				{
					RadiusSquared = FMath::Max(RadiusSquared, FVector3f::DistSquared(Position, Centre));
				}
				BlockBounds[InBlock] = FVector4f(Centre, FMath::Sqrt(RadiusSquared));
			});

			// Chunks of blocks, for the game thread: the cells of the grid their samples are in, and the pages they write to.
			const int32 NumChunks = FMath::DivideAndRoundUp(NumBlocks, GSampleChunkBlocks);
			const int32 NumPagesPerRow = GetNumAtlasPages(Size, InPageSize).X;
			struct FChunk
			{
				TArray<uint32> Cells;
				TArray<uint32> Pages;
			};
			TArray<FChunk> Chunks;
			Chunks.SetNum(NumChunks);
			FMeshPaintCullGrid::FBuilder GridBuilder(InBuilder.Bounds, NumChunks, NumChunks);
			ParallelFor(NumChunks, [&InBuilder, &Samples, &Chunks, &GridBuilder, NumPagesPerRow, InPageSize](const int32 InChunk)
			{
				FChunk& Chunk = Chunks[InChunk];
				const int32 EndSample = FMath::Min((InChunk + 1) * GSampleChunkBlocks * GSampleBlockSize, Samples.Num());
				uint32 PreviousCell = MAX_uint32;
				uint32 PreviousPage = MAX_uint32;
				for (int32 Index = InChunk * GSampleChunkBlocks * GSampleBlockSize; Index < EndSample; ++Index)
				{
					FMeshPaintSurfaceSample const& Sample = Samples[Index];
					if (Sample.TexelX == GSamplePaddingTexel)
					{
						continue;
					}
					const uint32 Cell = GridBuilder.GetCell(InBuilder.DecodePosition(Sample.Position));
					if (Cell != PreviousCell)
					{
						PreviousCell = Cell;
						Chunk.Cells.Add(Cell);
					}
					const uint32 Page = (uint32)(((int32)Sample.TexelY / InPageSize) * NumPagesPerRow + (int32)Sample.TexelX / InPageSize);
					if (Page != PreviousPage)
					{
						PreviousPage = Page;
						Chunk.Pages.Add(Page);
					}
				}
				Algo::Sort(Chunk.Cells);
				Chunk.Cells.SetNum(Algo::Unique(Chunk.Cells));
				Algo::Sort(Chunk.Pages);
				Chunk.Pages.SetNum(Algo::Unique(Chunk.Pages));
			});

			FMeshPaintSampleListData Data;
			Data.Size = Size;
			Data.PageSize = InPageSize;
			Data.LocalBounds = InBuilder.Bounds;
			Data.LocalTexelWorldSize = InLocalTexelWorldSize;
			Data.CoveredPages = MoveTemp(InOutCullData.CoveredPages);
			Data.PageTileOffsets = MoveTemp(InOutCullData.PageTileOffsets);
			Data.PageTiles = MoveTemp(InOutCullData.PageTiles);
			Data.NumSamples = NumSamples;
			Data.NumBlocks = NumBlocks;
			Data.NumTexelsOverDepth = InBuilder.NumTexelsOverDepth;
			Data.ChunkPageOffsets.Reserve(NumChunks + 1);
			for (int32 Chunk = 0; Chunk < NumChunks; ++Chunk)
			{
				GridBuilder.AddItemCells(Chunk, Chunks[Chunk].Cells);
				Data.ChunkPageOffsets.Add((uint32)Data.ChunkPages.Num());
				Data.ChunkPages.Append(Chunks[Chunk].Pages);
			}
			Data.ChunkPageOffsets.Add((uint32)Data.ChunkPages.Num());
			Data.ChunkGrid = GridBuilder.Build();

			TSharedPtr<FMeshPaintSampleList> SampleList = MakeShared<FMeshPaintSampleList>(MoveTemp(Data), Samples, BlockBounds);
			if (OutSamples != nullptr)
			{
				*OutSamples = MoveTemp(Samples);
			}
			return SampleList;
		}

		/** Geometry whose triangles were brought into the UV tile of the texture. */
		struct FUVAtlasWrappedGeometry
		{
			TArray<FVector3f> Positions;
			TArray<FVector2f> UVs;
			TArray<uint32> Indices;
		};

		/**
		 * The texture repeats: a triangle outside the 0 to 1 UV tile paints the texels it maps to in every whole tile it
		 * touches. Makes the geometry with each such triangle moved into the tile of the texture, once per tile it touches,
		 * and without the triangles GetUVWrapTiles refuses. Returns false, with nothing made, when every triangle already
		 * lies in the tile of the texture.
		 */
		static bool WrapGeometry(FUVAtlasGeometry const& InGeometry, FUVAtlasWrappedGeometry& OutGeometry)
		{
			using namespace UE::MeshPaintingCore;

			const int32 NumTriangles = InGeometry.Indices.Num() / 3;
			const auto GetTiles = [&InGeometry](const int32 InTriangleIndex, FIntPoint& OutFirstTile, FIntPoint& OutNumTiles) -> bool
			{
				const FVector2D UV0(InGeometry.UVs[InGeometry.Indices[InTriangleIndex * 3]]);
				const FVector2D UV1(InGeometry.UVs[InGeometry.Indices[InTriangleIndex * 3 + 1]]);
				const FVector2D UV2(InGeometry.UVs[InGeometry.Indices[InTriangleIndex * 3 + 2]]);
				return GetUVWrapTiles(FVector2D::Min(UV0, FVector2D::Min(UV1, UV2)), FVector2D::Max(UV0, FVector2D::Max(UV1, UV2)), OutFirstTile, OutNumTiles);
			};

			bool bNeedsWrap = false;
			for (int32 TriangleIndex = 0; TriangleIndex < NumTriangles && !bNeedsWrap; ++TriangleIndex)
			{
				FIntPoint FirstTile;
				FIntPoint NumTiles;
				// Triangles with UVs that are not finite are left for the rasterizer, which drops them.
				bNeedsWrap = GetTiles(TriangleIndex, FirstTile, NumTiles) && (FirstTile != FIntPoint::ZeroValue || NumTiles != FIntPoint(1, 1));
			}
			if (!bNeedsWrap)
			{
				return false;
			}

			OutGeometry.Positions = InGeometry.Positions;
			OutGeometry.UVs = InGeometry.UVs;
			OutGeometry.Indices.Reserve(InGeometry.Indices.Num());
			// A vertex moved by a tile is shared by the triangles moved by that tile, so they stay one UV island.
			TMap<TTuple<uint32, int32, int32>, uint32> MovedVertices;
			for (int32 TriangleIndex = 0; TriangleIndex < NumTriangles; ++TriangleIndex)
			{
				FIntPoint FirstTile;
				FIntPoint NumTiles;
				if (!GetTiles(TriangleIndex, FirstTile, NumTiles))
				{
					continue;
				}
				for (int32 TileY = FirstTile.Y; TileY < FirstTile.Y + NumTiles.Y; ++TileY)
				{
					for (int32 TileX = FirstTile.X; TileX < FirstTile.X + NumTiles.X; ++TileX)
					{
						for (int32 Corner = 0; Corner < 3; ++Corner)
						{
							const uint32 VertexIndex = InGeometry.Indices[TriangleIndex * 3 + Corner];
							if (TileX == 0 && TileY == 0)
							{
								OutGeometry.Indices.Add(VertexIndex);
								continue;
							}
							uint32& MovedIndex = MovedVertices.FindOrAdd(MakeTuple(VertexIndex, TileX, TileY), MAX_uint32);
							if (MovedIndex == MAX_uint32)
							{
								MovedIndex = (uint32)OutGeometry.Positions.Num();
								OutGeometry.Positions.Add(InGeometry.Positions[VertexIndex]);
								OutGeometry.UVs.Add(InGeometry.UVs[VertexIndex] - FVector2f((float)TileX, (float)TileY));
							}
							OutGeometry.Indices.Add(MovedIndex);
						}
					}
				}
			}
			return true;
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

	TSharedPtr<FMeshPaintUVAtlas> FMeshPaintUVAtlas::Bake(FUVAtlasGeometry const& InGeometry, const FIntPoint InSize, const int32 InGutterTexels, const int32 InPageSize)
	{
		return BakeSource(InGeometry, InSize, InGutterTexels, EMeshPaintPositionSourceRequest::Atlas, nullptr, InPageSize).Atlas;
	}

	FMeshPaintPositionBake FMeshPaintUVAtlas::BakeSource(FUVAtlasGeometry const& InGeometry, const FIntPoint InSize, const int32 InGutterTexels, const EMeshPaintPositionSourceRequest InRequest, TArray<FMeshPaintSurfaceSample>* OutSamples, const int32 InPageSize)
	{
		check(IsInGameThread());

		FMeshPaintPositionBake Result;
		if (InGeometry.Indices.Num() < 3 || InGeometry.Positions.Num() != InGeometry.UVs.Num() || InSize.X <= 0 || InSize.Y <= 0 || !IsValidAtlasPageSize(InPageSize))
		{
			return Result;
		}
		for (const uint32 Index : InGeometry.Indices)
		{
			if (!InGeometry.Positions.IsValidIndex((int32)Index))
			{
				return Result;
			}
		}

		// A sample names its texel with 16 bits a side, less the value that marks padding.
		static_assert(GMaxSampleListTextureSize < (int32)GSamplePaddingTexel, "A sample must be able to name every texel of the largest texture.");
		const bool bCanMakeSampleList = InSize.X <= GMaxSampleListTextureSize && InSize.Y <= GMaxSampleListTextureSize;
		if (InRequest == EMeshPaintPositionSourceRequest::SampleList && !bCanMakeSampleList)
		{
			return Result;
		}
		const bool bKeepFurtherPoints = InRequest != EMeshPaintPositionSourceRequest::Atlas && bCanMakeSampleList;

		Private::FUVAtlasWrappedGeometry WrappedGeometry;
		FUVAtlasGeometry Geometry = InGeometry;
		if (Private::WrapGeometry(InGeometry, WrappedGeometry))
		{
			Geometry.Positions = WrappedGeometry.Positions;
			Geometry.UVs = WrappedGeometry.UVs;
			Geometry.Indices = WrappedGeometry.Indices;
			if (Geometry.Indices.Num() < 3)
			{
				return Result;
			}
		}

		Private::FUVAtlasBuilder Builder(Geometry, InSize, FMath::Clamp(InGutterTexels, 0, UE::MeshPaintingCore::GMaxSeamGutterTexels), bKeepFurtherPoints);
		Builder.Rasterize();
		Result.NumCoveredTexels = Builder.NumCoveredTexels;
		Result.NumStackedTexels = Builder.NumStackedTexels;
		Result.NumTexelsOverDepth = Builder.NumTexelsOverDepth;

		bool bSampleList = false;
		if (bKeepFurtherPoints)
		{
			// Judged on the mesh, not on a texel: junk UVs collapsed into a corner must not stop a whole mesh from painting.
			Result.bTooDeep = (float)Builder.NumTexelsOverDepth > GMaxOverDepthFraction * (float)Builder.NumCoveredTexels;
			if (Result.bTooDeep)
			{
				return Result;
			}
			bSampleList = InRequest == EMeshPaintPositionSourceRequest::SampleList || Builder.NumStackedTexels > GMaxStackedTexelsForAtlas;

			// More samples than a list holds: shells stacked a few deep all over a very large texture. Known before the
			// gutters and the samples themselves cost their memory.
			int64 NumFurtherPoints = 0;
			for (TArray<Private::FFurtherPoint> const& BandPoints : Builder.BandFurtherPoints)
			{
				NumFurtherPoints += BandPoints.Num();
			}
			if (bSampleList && (int64)Builder.NumCoveredTexels + NumFurtherPoints > GMaxSampleListSamples)
			{
				bSampleList = false;
				Result.bTooLargeForSampleList = true;
			}
		}

		const float TexelWorldSize = Private::ComputeLocalTexelWorldSize(InGeometry, InSize);
		if (bSampleList)
		{
			if (Builder.GutterTexels > 0)
			{
				Builder.RasterizeIslandGutters(Private::FindTriangleIslands(Geometry));
			}
			Private::FUVAtlasCullData CullData = Private::BuildCullData(Builder, Private::EUVAtlasCullGrid::None, InPageSize);
			Result.SampleList = Private::BuildSampleList(Builder, CullData, TexelWorldSize, OutSamples, InPageSize);
			if (Result.SampleList.IsValid())
			{
				return Result;
			}
			// The gutters took it past what a list holds.
			Result.bTooLargeForSampleList = true;
		}
		if (Result.bTooLargeForSampleList && InRequest == EMeshPaintPositionSourceRequest::SampleList)
		{
			return Result;
		}

		TSharedPtr<FMeshPaintUVAtlas> Atlas = MakeShared<FMeshPaintUVAtlas>();
		Atlas->Size = InSize;
		Atlas->PageSize = InPageSize;
		Atlas->LocalBounds = Builder.Bounds;
		Atlas->LocalTexelWorldSize = TexelWorldSize;
		Private::FUVAtlasCullData CullData = Private::BuildCullData(Builder, Private::EUVAtlasCullGrid::Pages, InPageSize);
		Atlas->PageGrid = MoveTemp(CullData.PageGrid);
		Atlas->CoveredPages = MoveTemp(CullData.CoveredPages);
		Atlas->PageTileOffsets = MoveTemp(CullData.PageTileOffsets);
		Atlas->PageTiles = MoveTemp(CullData.PageTiles);
		Atlas->NumOverlappingTexels = Builder.NumOverlappingTexels;

		FMeshPaintUVAtlas* AtlasPtr = Atlas.Get();
		Private::FUVAtlasBuilder const* BuilderPtr = &Builder;
		TArray<FVector4f> const* TileBoundsPtr = &CullData.TileBounds;
		ENQUEUE_RENDER_COMMAND(MeshPaintCreateUVAtlas)([AtlasPtr, BuilderPtr, TileBoundsPtr, InSize](FRHICommandListImmediate& RHICmdList)
		{
			const FUpdateTextureRegion2D Region(0, 0, 0, 0, (uint32)InSize.X, (uint32)InSize.Y);

			const FRHITextureCreateDesc PositionDesc = FRHITextureCreateDesc::Create2D(TEXT("MeshPaint.AtlasPosition"), InSize, PF_A16B16G16R16)
				.SetFlags(ETextureCreateFlags::ShaderResource)
				.SetInitialState(ERHIAccess::SRVMask);
			AtlasPtr->PositionTexture = RHICmdList.CreateTexture(PositionDesc);
			RHICmdList.UpdateTexture2D(AtlasPtr->PositionTexture, 0, Region, (uint32)InSize.X * 8, (uint8 const*)BuilderPtr->PositionData.GetData());

			const FIntPoint NumTiles(FMath::DivideAndRoundUp(InSize.X, GAtlasTileSize), FMath::DivideAndRoundUp(InSize.Y, GAtlasTileSize));
			const FUpdateTextureRegion2D TileRegion(0, 0, 0, 0, (uint32)NumTiles.X, (uint32)NumTiles.Y);
			const FRHITextureCreateDesc TileBoundsDesc = FRHITextureCreateDesc::Create2D(TEXT("MeshPaint.AtlasTileBounds"), NumTiles, PF_A32B32G32R32F)
				.SetFlags(ETextureCreateFlags::ShaderResource)
				.SetInitialState(ERHIAccess::SRVMask);
			AtlasPtr->TileBoundsTexture = RHICmdList.CreateTexture(TileBoundsDesc);
			RHICmdList.UpdateTexture2D(AtlasPtr->TileBoundsTexture, 0, TileRegion, (uint32)NumTiles.X * sizeof(FVector4f), (uint8 const*)TileBoundsPtr->GetData());
		});
		// The builder's arrays and the tile bounds are read by the render command.
		FlushRenderingCommands();

		Result.Atlas = MoveTemp(Atlas);
		return Result;
	}

	EMeshPaintPositionSourceKind FMeshPaintUVAtlas::GetKind() const
	{
		return EMeshPaintPositionSourceKind::Atlas;
	}

	FRHITexture* FMeshPaintUVAtlas::GetPositionTexture() const
	{
		return PositionTexture;
	}

	void FMeshPaintUVAtlas::FindPages(TConstArrayView<FSphere3f> InLocalSpheres, TBitArray<>& InOutPages) const
	{
		PageGrid.FindItems(InLocalSpheres, InOutPages);
	}

	uint64 FMeshPaintUVAtlas::GetMemorySize() const
	{
		return (uint64)Size.X * (uint64)Size.Y * 8 + GetBaseMemorySize() + PageGrid.GetMemorySize();
	}
}
