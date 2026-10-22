// Copyright Epic Games, Inc. All Rights Reserved.

#include "Geometry/DoodleGeoScene.h"
#include "Algo/Sort.h"
#include "Async/ParallelFor.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Containers/Map.h"
#include "DoodleScene.h"
#include "DoodleSceneFunctions.h"
#include "DoodleUtils.h"
#include "Geometry/DoodleGeoArrow.h"
#include "Geometry/DoodleGeoEllipse.h"
#include "Geometry/DoodleGeoEraser.h"
#include "Geometry/DoodleGeoFreeLine.h"
#include "Geometry/DoodleGeoLasso.h"
#include "Geometry/DoodleGeoLine.h"
#include "Geometry/DoodleGeoRectangle.h"
#include "Geometry/DoodleGeoTriangle.h"
#include "HAL/UnrealMemory.h"
#include "Intersection/IntrTriangle2AxisAlignedBox2.h"
#include "Math/Box2D.h"
#include "Math/Interval.h"
#include "Math/NumericLimits.h"
#include "Misc/Zip.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Templates/Function.h"
#include "Templates/TypeHash.h"
#include "Templates/UnrealTemplate.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

/** Builds one primitive's geometry into a cache entry, indexed from zero rather than from where it lands in a scene */
void BuildPrimitiveGeometry(FGeometryPrimitiveCache& OutEntry, FGeometryPrimitives::FBuildGeometry InBuildGeometry, const FDoodleScene& InScene, int32 InPrimitiveIndex, const FGeometryOptions& InOptions)
{
	OutEntry.Vertices.Reset();
	OutEntry.Triangles.Reset();

	// A single boundary splits the vertices while there are only two groups. A third would need a start of its own.
	static_assert(static_cast<uint8>(EVertexGroup::MAX) == 2, "FGeometryPrimitiveCache::FillVertexStart only splits a Stroke run from a Fill run");

	EVertexGroup CurrentGroup = EVertexGroup::Stroke;
	int32 FillVertexStart = INDEX_NONE;

	auto AddVertex = [&OutEntry](FVector2f InPoint)->int32
		{
			return OutEntry.Vertices.Add(InPoint);
		};

	auto SetVertexGroup = [&OutEntry, &CurrentGroup, &FillVertexStart](EVertexGroup InGroup)
		{
			if (!ensureMsgf(InGroup >= CurrentGroup && InGroup < EVertexGroup::MAX, TEXT("Primitive wrongly went back to an earlier vertex group. Fix it so that groups are selected in EVertexGroup order. See FGeometryBuilder::SetVertexGroup.")))
			{
				return;
			}

			CurrentGroup = InGroup;
			if (InGroup == EVertexGroup::Fill && FillVertexStart == INDEX_NONE)
			{
				FillVertexStart = OutEntry.Vertices.Num();
			}
		};

	auto AddTriangle = [&OutEntry](int32 Index0, int32 Index1, int32 Index2)
		{
			OutEntry.Triangles.Add(FGeometryScene::FTriangle
				{
					.A = Index0,
					.B = Index1,
					.C = Index2,
				});
		};

	const FGeometryBuilder GeometryBuilder
		{
			.AddVertex = AddVertex,
			.SetVertexGroup = SetVertexGroup,
			.AddTriangle = AddTriangle,
		};

	Invoke(InBuildGeometry, GeometryBuilder, InScene, InPrimitiveIndex, InOptions);
	OutEntry.FillVertexStart = FillVertexStart == INDEX_NONE ? OutEntry.Vertices.Num() : FillVertexStart; //-V547
	OutEntry.Vertices.Shrink();
	OutEntry.Triangles.Shrink();
}

/** Vertices of a convex polygon */
using FConvexPolygon = TArray<FVector2f, TInlineAllocator<8>>;

/** Returns the part of the given convex polygon inside the given box, which has no vertices if they don't overlap */
FConvexPolygon ClipToBox(const FConvexPolygon& InPolygon, const FBox2f& InBox)
{
	FBox2f Bounds(ForceInit);
	for (const FVector2f& Vertex : InPolygon)
	{
		Bounds += Vertex;
	}

	// Most polygons are all inside or all outside, for example a stroke's triangles against a marquee or an erase tile
	if (!Bounds.bIsValid || !InBox.Intersect(Bounds))
	{
		return {};
	}

	if (InBox.IsInsideOrOn(Bounds.Min) && InBox.IsInsideOrOn(Bounds.Max))
	{
		return InPolygon;
	}

	FConvexPolygon Buffers[2] = { InPolygon, {} };
	int32 Current = 0;

	// Clips one side of the box at a time, the low then the high bound of each axis
	for (int32 Side = 0; Side < 4; ++Side)
	{
		const int32 Axis = Side / 2;
		const bool bHighBound = Side % 2 == 1;
		const float Bound = bHighBound ? InBox.Max[Axis] : InBox.Min[Axis];

		// The polygon is all inside the sides its bounds don't cross
		if (bHighBound ? Bounds.Max[Axis] <= Bound : Bounds.Min[Axis] >= Bound)
		{
			continue;
		}

		auto IsInside = [Axis, bHighBound, Bound](const FVector2f& InPoint)
			{
				return bHighBound ? InPoint[Axis] <= Bound : InPoint[Axis] >= Bound;
			};

		const FConvexPolygon& Polygon = Buffers[Current];
		FConvexPolygon& Clipped = Buffers[1 - Current];
		Clipped.Reset();

		bool bStartInside = IsInside(Polygon[0]);
		for (int32 Index = 0; Index < Polygon.Num(); ++Index)
		{
			const FVector2f& Start = Polygon[Index];
			const FVector2f& End = Polygon[Index + 1 < Polygon.Num() ? Index + 1 : 0];
			const bool bEndInside = IsInside(End);

			if (bStartInside)
			{
				Clipped.Add(Start);
			}
			if (bStartInside != bEndInside)
			{
				Clipped.Add(FMath::Lerp(Start, End, (Bound - Start[Axis]) / (End[Axis] - Start[Axis])));
			}
			bStartInside = bEndInside;
		}

		Current = 1 - Current;
		if (Clipped.IsEmpty())
		{
			break;
		}
	}
	return Buffers[Current];
}

/** Returns whether geometry in the given erase state has some in the wanted erase state */
bool HasEraseState(EGeometryEraseState InState, EGeometryEraseState InWanted)
{
	if (InState == EGeometryEraseState::None || InWanted == EGeometryEraseState::None)
	{
		return false;
	}
	return InState == InWanted || InState == EGeometryEraseState::Any || InWanted == EGeometryEraseState::Any;
}

/** Returns the erase state of geometry made of geometry in each of the given erase states */
EGeometryEraseState CombineEraseStates(EGeometryEraseState InA, EGeometryEraseState InB)
{
	if (InA == EGeometryEraseState::None || InA == InB)
	{
		return InB;
	}
	return InB == EGeometryEraseState::None ? InA : EGeometryEraseState::Any;
}

/** Gets the tile slots of the erase field of the primitive at the given index */
TConstArrayView<int32> GetTileSlots(const FGeometrySceneErase& InErase, int32 InPrimitiveIndex)
{
	return GetSlicedViewSafe(TConstArrayView<int32>(InErase.TileSlots), InErase.PrimitiveTileStarts, InPrimitiveIndex);
}

/** Returns whether the primitive at the given index has an erase field. A primitive nothing erases has none. */
bool HasEraseField(const FGeometrySceneErase& InErase, int32 InPrimitiveIndex)
{
	if (!InErase.PrimitiveFields.IsValidIndex(InPrimitiveIndex))
	{
		return false;
	}

	const FGeometryEraseField& Field = InErase.PrimitiveFields[InPrimitiveIndex];
	return Field.Width > 0 && GetTileSlots(InErase, InPrimitiveIndex).Num() == Field.Width * Field.Height;
}

/** Gets the values of the tile in the given slot. The slot must have values. */
TConstArrayView<int8> GetTileValues(const FGeometrySceneErase& InErase, int32 InSlot)
{
	return TConstArrayView<int8>(InErase.TileValues).Slice(InSlot * FGeometryEraseField::TileValueCount, FGeometryEraseField::TileValueCount);
}

/**
 * Gets the erase field value at the given point of the primitive at the given index, in its own space. It is negative where the point is erased.
 * DoodleErase.ush must give the same sign.
 */
float SampleEraseField(const FGeometrySceneErase& InErase, int32 InPrimitiveIndex, FVector2f InPoint)
{
	constexpr float NotErased = static_cast<float>(FGeometryEraseField::MaxValue);
	if (!HasEraseField(InErase, InPrimitiveIndex))
	{
		return NotErased;
	}

	constexpr int32 TileSize = FGeometryEraseField::TileSize;
	constexpr int32 RowLength = TileSize + 1;
	const FGeometryEraseField& Field = InErase.PrimitiveFields[InPrimitiveIndex];

	// A sample on the geometry's edge can land just outside the field, for example through the rasterizer's snapping. It reads the edge instead.
	const FVector2f FieldPosition = (InPoint - Field.Origin) / Field.Spacing;
	const FVector2f LatticePosition(FMath::Clamp(FieldPosition.X, 0.f, static_cast<float>(Field.Width * TileSize))
		, FMath::Clamp(FieldPosition.Y, 0.f, static_cast<float>(Field.Height * TileSize)));

	const int32 TileX = FMath::Min(FMath::FloorToInt(LatticePosition.X / TileSize), Field.Width - 1);
	const int32 TileY = FMath::Min(FMath::FloorToInt(LatticePosition.Y / TileSize), Field.Height - 1);
	const int32 Slot = GetTileSlots(InErase, InPrimitiveIndex)[TileY * Field.Width + TileX];
	if (Slot == FGeometryEraseField::ShownTile)
	{
		return NotErased;
	}
	if (Slot == FGeometryEraseField::ErasedTile)
	{
		return -NotErased;
	}

	const FVector2f InTile = LatticePosition - FVector2f(static_cast<float>(TileX), static_cast<float>(TileY)) * TileSize;
	const int32 CellX = FMath::Min(FMath::FloorToInt(InTile.X), TileSize - 1);
	const int32 CellY = FMath::Min(FMath::FloorToInt(InTile.Y), TileSize - 1);
	const float BlendX = InTile.X - static_cast<float>(CellX);
	const float BlendY = InTile.Y - static_cast<float>(CellY);

	const TConstArrayView<int8> Values = GetTileValues(InErase, Slot);
	const int32 Corner = CellY * RowLength + CellX;
	return FMath::Lerp(FMath::Lerp<float>(Values[Corner], Values[Corner + 1], BlendX)
		, FMath::Lerp<float>(Values[Corner + RowLength], Values[Corner + RowLength + 1], BlendX)
		, BlendY);
}

/** Returns whether the given convex polygon covers some area, rather than being a point or a line. The polygon is in units of the field's spacing. */
bool HasArea(const FConvexPolygon& InPolygon)
{
	// Measured from the first vertex, so the precision depends on the polygon's size, not on where it is
	float TwiceArea = 0.f;
	for (int32 Index = 2; Index < InPolygon.Num(); ++Index)
	{
		TwiceArea += FVector2f::CrossProduct(InPolygon[Index - 1] - InPolygon[0], InPolygon[Index] - InPolygon[0]);
	}
	return FMath::Abs(TwiceArea) > UE_KINDA_SMALL_NUMBER;
}

/**
 * Gets the lowest and highest blend of the given corner values over the given convex polygon.
 * The polygon is in the square's own coordinates, from 0 to 1. The corners are in the order (0, 0), (1, 0), (0, 1), (1, 1).
 */
FFloatInterval GetBlendRange(const float (&InCorners)[4], const FConvexPolygon& InPolygon)
{
	// The blend A + B x + C y + D x y has no peak or dip inside the polygon, so its lowest and highest values are on the edges.
	// Along an edge the blend is a quadratic, so each edge needs its two ends and at most one point in between.
	const float A = InCorners[0];
	const float B = InCorners[1] - InCorners[0];
	const float C = InCorners[2] - InCorners[0];
	const float D = InCorners[0] - InCorners[1] - InCorners[2] + InCorners[3];

	auto Blend = [A, B, C, D](const FVector2f& InPoint)
		{
			return A + B * InPoint.X + C * InPoint.Y + D * InPoint.X * InPoint.Y;
		};

	FFloatInterval Range;
	for (int32 Index = 0; Index < InPolygon.Num(); ++Index)
	{
		const FVector2f& Start = InPolygon[Index];
		const FVector2f Edge = InPolygon[Index + 1 < InPolygon.Num() ? Index + 1 : 0] - Start;
		Range.Include(Blend(Start));

		const float Quadratic = D * Edge.X * Edge.Y;
		if (Quadratic != 0.f)
		{
			const float Linear = B * Edge.X + C * Edge.Y + D * (Start.X * Edge.Y + Start.Y * Edge.X);
			const float Along = -Linear / (2.f * Quadratic);
			if (Along > 0.f && Along < 1.f)
			{
				Range.Include(Blend(Start + Edge * Along));
			}
		}
	}
	return Range;
}

/**
 * Finds whether the given convex polygon of the primitive at the given index has shown parts, erased parts, or both, as drawn.
 * Only looks for the wanted state, and stops once it has found all of it. The polygon is in the primitive's own space.
 */
EGeometryEraseState FindPolygonEraseState(const FGeometrySceneErase& InErase, int32 InPrimitiveIndex, const FConvexPolygon& InPolygon, EGeometryEraseState InWanted)
{
	if (!HasEraseField(InErase, InPrimitiveIndex))
	{
		// All of a primitive nothing erases is shown
		return HasEraseState(InWanted, EGeometryEraseState::Shown) ? EGeometryEraseState::Shown : EGeometryEraseState::None;
	}

	constexpr int32 TileSize = FGeometryEraseField::TileSize;
	constexpr int32 RowLength = TileSize + 1;
	const FGeometryEraseField& Field = InErase.PrimitiveFields[InPrimitiveIndex];
	const TConstArrayView<int32> TileSlots = GetTileSlots(InErase, InPrimitiveIndex);

	EGeometryEraseState Found = EGeometryEraseState::None;

	// Returns whether all of the wanted state is found
	auto AddFound = [InWanted, &Found](EGeometryEraseState InState)
		{
			if (HasEraseState(InWanted, InState))
			{
				Found = CombineEraseStates(Found, InState);
			}
			return Found == InWanted;
		};

	auto IsStillWanted = [InWanted, &Found](EGeometryEraseState InState)
		{
			return HasEraseState(InWanted, InState) && !HasEraseState(Found, InState);
		};

	// In units of the spacing, so each square is 1 wide
	FConvexPolygon Polygon;
	FBox2f Bounds(ForceInit);
	for (const FVector2f& Vertex : InPolygon)
	{
		Bounds += Polygon.Add_GetRef((Vertex - Field.Origin) / Field.Spacing);
	}

	if (!Bounds.bIsValid)
	{
		return Found;
	}

	const int32 MinTileX = FMath::Clamp(FMath::FloorToInt(Bounds.Min.X / TileSize), 0, Field.Width - 1);
	const int32 MinTileY = FMath::Clamp(FMath::FloorToInt(Bounds.Min.Y / TileSize), 0, Field.Height - 1);
	const int32 MaxTileX = FMath::Clamp(FMath::FloorToInt(Bounds.Max.X / TileSize), 0, Field.Width - 1);
	const int32 MaxTileY = FMath::Clamp(FMath::FloorToInt(Bounds.Max.Y / TileSize), 0, Field.Height - 1);

	for (int32 TileY = MinTileY; TileY <= MaxTileY; ++TileY)
	{
		for (int32 TileX = MinTileX; TileX <= MaxTileX; ++TileX)
		{
			const FVector2f TileMin = FVector2f(static_cast<float>(TileX), static_cast<float>(TileY)) * TileSize;
			const FConvexPolygon TilePiece = ClipToBox(Polygon, FBox2f(TileMin, TileMin + FVector2f(static_cast<float>(TileSize))));
			if (!HasArea(TilePiece))
			{
				continue;
			}

			const int32 Slot = TileSlots[TileY * Field.Width + TileX];
			if (Slot == FGeometryEraseField::ShownTile || Slot == FGeometryEraseField::ErasedTile)
			{
				if (AddFound(Slot == FGeometryEraseField::ShownTile ? EGeometryEraseState::Shown : EGeometryEraseState::Erased))
				{
					return Found;
				}
				continue;
			}

			float PieceMinY = TNumericLimits<float>::Max();
			float PieceMaxY = TNumericLimits<float>::Lowest();
			for (const FVector2f& Vertex : TilePiece)
			{
				PieceMinY = FMath::Min(PieceMinY, Vertex.Y - TileMin.Y);
				PieceMaxY = FMath::Max(PieceMaxY, Vertex.Y - TileMin.Y);
			}

			const int32 MinCellY = FMath::Clamp(FMath::FloorToInt(PieceMinY), 0, TileSize - 1);
			const int32 MaxCellY = FMath::Clamp(FMath::FloorToInt(PieceMaxY), 0, TileSize - 1);
			const TConstArrayView<int8> Values = GetTileValues(InErase, Slot);

			for (int32 CellY = MinCellY; CellY <= MaxCellY; ++CellY)
			{
				// Only the squares the piece covers in this row, not its whole bounds. This matters for a long diagonal triangle.
				const float RowY = TileMin.Y + static_cast<float>(CellY);
				const FConvexPolygon RowPiece = ClipToBox(TilePiece, FBox2f(FVector2f(TileMin.X, RowY), FVector2f(TileMin.X + TileSize, RowY + 1.f)));
				if (!HasArea(RowPiece))
				{
					continue;
				}

				float RowMinX = TNumericLimits<float>::Max();
				float RowMaxX = TNumericLimits<float>::Lowest();
				for (const FVector2f& Vertex : RowPiece)
				{
					RowMinX = FMath::Min(RowMinX, Vertex.X - TileMin.X);
					RowMaxX = FMath::Max(RowMaxX, Vertex.X - TileMin.X);
				}

				const int32 MinCellX = FMath::Clamp(FMath::FloorToInt(RowMinX), 0, TileSize - 1);
				const int32 MaxCellX = FMath::Clamp(FMath::FloorToInt(RowMaxX), 0, TileSize - 1);

				for (int32 CellX = MinCellX; CellX <= MaxCellX; ++CellX)
				{
					const int32 Corner = CellY * RowLength + CellX;
					const float Corners[4] =
					{
						static_cast<float>(Values[Corner]),
						static_cast<float>(Values[Corner + 1]),
						static_cast<float>(Values[Corner + RowLength]),
						static_cast<float>(Values[Corner + RowLength + 1]),
					};
					const float Lowest = FMath::Min(FMath::Min(Corners[0], Corners[1]), FMath::Min(Corners[2], Corners[3]));
					const float Highest = FMath::Max(FMath::Max(Corners[0], Corners[1]), FMath::Max(Corners[2], Corners[3]));

					// A blend stays between the lowest and highest corner. So the piece is only clipped when the square can have a state that is still missing.
					if (!(Highest >= 0.f && IsStillWanted(EGeometryEraseState::Shown)) && !(Lowest < 0.f && IsStillWanted(EGeometryEraseState::Erased)))
					{
						continue;
					}

					const FVector2f CellMin = TileMin + FVector2f(static_cast<float>(CellX), static_cast<float>(CellY));
					FConvexPolygon CellPiece = ClipToBox(RowPiece, FBox2f(CellMin, CellMin + FVector2f(1.f)));
					if (!HasArea(CellPiece))
					{
						continue;
					}

					FFloatInterval Range(Lowest, Highest);
					if (Lowest < 0.f && Highest >= 0.f)
					{
						for (FVector2f& Vertex : CellPiece)
						{
							Vertex -= CellMin;
						}
						Range = GetBlendRange(Corners, CellPiece);
					}

					if (Range.Max >= 0.f && AddFound(EGeometryEraseState::Shown))
					{
						return Found;
					}
					if (Range.Min < 0.f && AddFound(EGeometryEraseState::Erased))
					{
						return Found;
					}
				}
			}
		}
	}
	return Found;
}

/**
 * Returns whether the erase field of the primitive at the given index has some of the wanted state inside the given box, whether or not there is geometry there.
 * The box is in the primitive's own space. The wanted state must be shown or erased.
 */
bool DoesBoxHaveEraseState(const FGeometrySceneErase& InErase, int32 InPrimitiveIndex, const FBox2f& InBox, EGeometryEraseState InWanted)
{
	const bool bWantsShown = InWanted == EGeometryEraseState::Shown;
	if (!HasEraseField(InErase, InPrimitiveIndex))
	{
		return bWantsShown;
	}

	constexpr int32 TileSize = FGeometryEraseField::TileSize;
	constexpr int32 RowLength = TileSize + 1;
	const FGeometryEraseField& Field = InErase.PrimitiveFields[InPrimitiveIndex];
	const TConstArrayView<int32> TileSlots = GetTileSlots(InErase, InPrimitiveIndex);

	// In units of the spacing, and only where the field is. No geometry lies outside it.
	const FBox2f FieldBox(FVector2f::ZeroVector, FVector2f(static_cast<float>(Field.Width * TileSize), static_cast<float>(Field.Height * TileSize)));
	const FBox2f Box = FieldBox.Overlap(FBox2f((InBox.Min - Field.Origin) / Field.Spacing, (InBox.Max - Field.Origin) / Field.Spacing));
	if (!Box.bIsValid)
	{
		return false;
	}

	const int32 MinTileX = FMath::Clamp(FMath::FloorToInt(Box.Min.X / TileSize), 0, Field.Width - 1);
	const int32 MinTileY = FMath::Clamp(FMath::FloorToInt(Box.Min.Y / TileSize), 0, Field.Height - 1);
	const int32 MaxTileX = FMath::Clamp(FMath::FloorToInt(Box.Max.X / TileSize), 0, Field.Width - 1);
	const int32 MaxTileY = FMath::Clamp(FMath::FloorToInt(Box.Max.Y / TileSize), 0, Field.Height - 1);

	for (int32 TileY = MinTileY; TileY <= MaxTileY; ++TileY)
	{
		for (int32 TileX = MinTileX; TileX <= MaxTileX; ++TileX)
		{
			// The part of the box over the tile, in the tile's own coordinates. A tile the box only touches is skipped.
			const FVector2f TileMin = FVector2f(static_cast<float>(TileX), static_cast<float>(TileY)) * TileSize;
			const FVector2f PartMin = FVector2f::Max(Box.Min - TileMin, FVector2f::ZeroVector);
			const FVector2f PartMax = FVector2f::Min(Box.Max - TileMin, FVector2f(static_cast<float>(TileSize)));
			if (PartMax.X <= PartMin.X || PartMax.Y <= PartMin.Y)
			{
				continue;
			}

			const int32 Slot = TileSlots[TileY * Field.Width + TileX];
			if (Slot == FGeometryEraseField::ShownTile || Slot == FGeometryEraseField::ErasedTile)
			{
				if ((Slot == FGeometryEraseField::ShownTile) == bWantsShown)
				{
					return true;
				}
				continue;
			}

			const int32 MinCellX = FMath::Clamp(FMath::FloorToInt(PartMin.X), 0, TileSize - 1);
			const int32 MinCellY = FMath::Clamp(FMath::FloorToInt(PartMin.Y), 0, TileSize - 1);
			const int32 MaxCellX = FMath::Clamp(FMath::CeilToInt(PartMax.X) - 1, 0, TileSize - 1);
			const int32 MaxCellY = FMath::Clamp(FMath::CeilToInt(PartMax.Y) - 1, 0, TileSize - 1);
			const TConstArrayView<int8> Values = GetTileValues(InErase, Slot);

			for (int32 CellY = MinCellY; CellY <= MaxCellY; ++CellY)
			{
				for (int32 CellX = MinCellX; CellX <= MaxCellX; ++CellX)
				{
					const int32 Corner = CellY * RowLength + CellX;
					const float Corners[4] =
					{
						static_cast<float>(Values[Corner]),
						static_cast<float>(Values[Corner + 1]),
						static_cast<float>(Values[Corner + RowLength]),
						static_cast<float>(Values[Corner + RowLength + 1]),
					};
					const float Lowest = FMath::Min(FMath::Min(Corners[0], Corners[1]), FMath::Min(Corners[2], Corners[3]));
					const float Highest = FMath::Max(FMath::Max(Corners[0], Corners[1]), FMath::Max(Corners[2], Corners[3]));

					if (bWantsShown ? Highest < 0.f : Lowest >= 0.f)
					{
						continue;
					}
					if (bWantsShown ? Lowest >= 0.f : Highest < 0.f)
					{
						return true;
					}

					// The blend over a box is highest and lowest at the box's corners
					const FVector2f CellMin(static_cast<float>(CellX), static_cast<float>(CellY));
					const FVector2f SquareMin = FVector2f::Max(PartMin - CellMin, FVector2f::ZeroVector);
					const FVector2f SquareMax = FVector2f::Min(PartMax - CellMin, FVector2f(1.f));
					const FConvexPolygon SquarePart = { SquareMin, FVector2f(SquareMax.X, SquareMin.Y), SquareMax, FVector2f(SquareMin.X, SquareMax.Y) };
					const FFloatInterval Range = GetBlendRange(Corners, SquarePart);
					if (bWantsShown ? Range.Max >= 0.f : Range.Min < 0.f)
					{
						return true;
					}
				}
			}
		}
	}
	return false;
}

/**
 * Returns whether the primitive at the given index has geometry in the given erase state where the given box overlaps the given triangle of the primitive.
 * The box and the triangle are in the space the primitive is placed in, which the inverse transform maps into the primitive's own space.
 */
bool DoesTriangleHaveEraseState(const FGeometrySceneErase& InErase
	, int32 InPrimitiveIndex
	, const UE::Geometry::FTriangle2f& InTriangle
	, const FBox2f& InBox
	, const FTransform2f& InInverseTransform
	, EGeometryEraseState InEraseState)
{
	// Any matches all of the geometry, and none matches nothing
	if (InEraseState == EGeometryEraseState::Any || InEraseState == EGeometryEraseState::None)
	{
		return InEraseState == EGeometryEraseState::Any;
	}

	// The overlap goes into the primitive's own space, where its erase field is
	FConvexPolygon Overlap = ClipToBox({ InTriangle.V[0], InTriangle.V[1], InTriangle.V[2] }, InBox);
	for (FVector2f& Vertex : Overlap)
	{
		Vertex = InInverseTransform.TransformPoint(Vertex);
	}
	return FindPolygonEraseState(InErase, InPrimitiveIndex, Overlap, InEraseState) != EGeometryEraseState::None;
}

/** Finds the erase state of all of the geometry of the primitive at the given index, from its cache entry */
EGeometryEraseState FindPrimitiveEraseState(const FGeometrySceneErase& InErase, int32 InPrimitiveIndex, const FGeometryPrimitiveCache& InEntry)
{
	if (!HasEraseField(InErase, InPrimitiveIndex))
	{
		return EGeometryEraseState::Shown;
	}

	// The cached geometry is in the primitive's own space, where its erase field is
	EGeometryEraseState State = EGeometryEraseState::None;
	for (const FGeometryScene::FTriangle& Triangle : InEntry.Triangles)
	{
		const FConvexPolygon Polygon = { InEntry.Vertices[Triangle.A], InEntry.Vertices[Triangle.B], InEntry.Vertices[Triangle.C] };
		State = CombineEraseStates(State, FindPolygonEraseState(InErase, InPrimitiveIndex, Polygon, EGeometryEraseState::Any));
		if (State == EGeometryEraseState::Any)
		{
			break;
		}
	}
	return State != EGeometryEraseState::None ? State : EGeometryEraseState::Shown;
}

/**
 * Finds the index matching the given id, or INDEX_NONE if not found.
 * @param InIds container of ids to search from.
 * @param InId the id to search.
 * @param InOutSearchStart index to start the search from. If id is found, this will return one past the found index.
 */
int32 FindIndexWithId(TConstArrayView<FGuid> InIds, const FGuid& InId, int32& InOutSearchStart)
{
	// Iterate from SearchStart to End
	for (int32 Index = InOutSearchStart; Index < InIds.Num(); ++Index)
	{
		if (InIds[Index] == InId)
		{
			InOutSearchStart = Index + 1;
			return Index;
		}
	}

	return INDEX_NONE;
}

/** Gets the bounding box of the given box once transformed */
FBox2f TransformBox(const FTransform2f& InTransform, const FBox2f& InBox)
{
	if (!InBox.bIsValid)
	{
		return InBox;
	}

	FBox2f Box(ForceInit);
	Box += InTransform.TransformPoint(InBox.Min);
	Box += InTransform.TransformPoint(InBox.Max);
	Box += InTransform.TransformPoint(FVector2f(InBox.Min.X, InBox.Max.Y));
	Box += InTransform.TransformPoint(FVector2f(InBox.Max.X, InBox.Min.Y));
	return Box;
}

/**
 * Registers the geometry functions of one primitive type and appends every primitive that type holds.
 * @tparam InPrimitives the FDoodleScene member holding the primitives of this type. Picks the geometry function overloads the type uses.
 */
template<auto InPrimitives>
void AddPrimitives(FGeometryPrimitives& OutPrimitives, EGeometryPrimitiveType InType, const FDoodleScene& InScene)
{
	const uint32 TypeIndex = static_cast<uint32>(InType);

	OutPrimitives.BuildGeometryFunctions[TypeIndex] =
		[](const FGeometryBuilder& InBuilder, const FDoodleScene& InScene, int32 InIndex, FGeometryOptions InOptions)
		{
			BuildGeometry(InBuilder, InScene.*InPrimitives, InIndex, InOptions);
		};

	OutPrimitives.HashGeometryFunctions[TypeIndex] =
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return HashGeometry(InScene.*InPrimitives, InIndex);
		};

	OutPrimitives.GetSceneTransformFunctions[TypeIndex] =
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return (InScene.*InPrimitives).GetSceneTransform(InIndex);
		};

	OutPrimitives.GetVertexColorsFunctions[TypeIndex] =
		[](const FDoodleScene& InScene, int32 InIndex)
		{
			return GetVertexColors(InScene.*InPrimitives, InIndex);
		};

	const FDoodlePrimitiveDescs& Descs = (InScene.*InPrimitives).GetDescs();
	OutPrimitives.DrawOrders.Append(Descs.GetDrawOrders());
	OutPrimitives.Ids.Append(Descs.GetPrimitiveIds());

	for (int32 PrimitiveIndex = 0; PrimitiveIndex < Descs.Num(); ++PrimitiveIndex)
	{
		OutPrimitives.Indices.Add(PrimitiveIndex);
		OutPrimitives.Types.Add(InType);
	}
}

} // Anonymous namespace
} // Private

FGeometrySize GetSceneGeometrySize(const FDoodleScene& InScene, const FGeometryOptions& InOptions)
{
	FGeometrySize GeometrySize;
	GeometrySize.Accumulate(GetGeometrySize(InScene.Lines, InOptions));
	GeometrySize.Accumulate(GetGeometrySize(InScene.FreeLines, InOptions));
	GeometrySize.Accumulate(GetGeometrySize(InScene.Lassos, InOptions));
	GeometrySize.Accumulate(GetGeometrySize(InScene.Ellipses, InOptions));
	GeometrySize.Accumulate(GetGeometrySize(InScene.Rectangles, InOptions));
	GeometrySize.Accumulate(GetGeometrySize(InScene.Triangles, InOptions));
	GeometrySize.Accumulate(GetGeometrySize(InScene.Arrows, InOptions));
	return GeometrySize;
}

void GatherGeometryScenePrimitives(FGeometryPrimitives& OutPrimitives, const FDoodleScene& InScene)
{
	const int32 PrimitiveCount = GetPrimitiveCount(InScene);

	OutPrimitives.Indices.Empty(PrimitiveCount);
	OutPrimitives.Ids.Empty(PrimitiveCount);
	OutPrimitives.DrawOrders.Empty(PrimitiveCount);
	OutPrimitives.Types.Empty(PrimitiveCount);

	static_assert(static_cast<uint32>(EGeometryPrimitiveType::MAX) == 7, "Add the new primitive type below");
	Private::AddPrimitives<&FDoodleScene::Lines>     (OutPrimitives, EGeometryPrimitiveType::Lines     , InScene);
	Private::AddPrimitives<&FDoodleScene::FreeLines> (OutPrimitives, EGeometryPrimitiveType::FreeLines , InScene);
	Private::AddPrimitives<&FDoodleScene::Lassos>    (OutPrimitives, EGeometryPrimitiveType::Lassos    , InScene);
	Private::AddPrimitives<&FDoodleScene::Ellipses>  (OutPrimitives, EGeometryPrimitiveType::Ellipses  , InScene);
	Private::AddPrimitives<&FDoodleScene::Rectangles>(OutPrimitives, EGeometryPrimitiveType::Rectangles, InScene);
	Private::AddPrimitives<&FDoodleScene::Triangles> (OutPrimitives, EGeometryPrimitiveType::Triangles , InScene);
	Private::AddPrimitives<&FDoodleScene::Arrows>    (OutPrimitives, EGeometryPrimitiveType::Arrows    , InScene);

	TArray<int32> OriginalOrder;
	OriginalOrder.Reserve(PrimitiveCount);
	for (int32 Index = 0; Index < PrimitiveCount; ++Index)
	{
		OriginalOrder.Add(Index);
	}

	// Stable Sort Primitives SOA
	Algo::SortBy(UE::Zip(OutPrimitives.DrawOrders, OriginalOrder, OutPrimitives.Indices, OutPrimitives.Ids, OutPrimitives.Types),
		[](const auto& InZip)
		{
			// Form a subset tuple of only the elements used to sort (in order of sort priority).
			// Sort by DrawOrder then by OriginalOrder to keep sorting stable.
			return MakeTuple(InZip.template Get<0>(), InZip.template Get<1>());
		});
}

void BuildGeometryScene(FGeometryScene& OutGeometryScene, const FGeometryPrimitives& InPrimitives, const FDoodleScene& InScene, const FGeometryOptions& InOptions)
{
	FGeometryCache Cache;
	BuildGeometryScene(OutGeometryScene, Cache, InPrimitives, InScene, InOptions);
}

void BuildGeometryScene(FGeometryScene& OutGeometryScene, FGeometryCache& InOutCache, const FGeometryPrimitives& InPrimitives, const FDoodleScene& InScene, const FGeometryOptions& InOptions)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UE::Doodle::BuildGeometryScene);

	const int32 PrimitiveCount = InPrimitives.Num();

	if (!ensure(InPrimitives.Ids.Num() == PrimitiveCount && InPrimitives.Types.Num() == PrimitiveCount))
	{
		return;
	}

	// Options was changed. Invalidate the entire geometry cache.
	if (!InOutCache.Options.Equals(InOptions))
	{
		InOutCache.Ids.Reset();
		InOutCache.Entries.Reset();
		InOutCache.Options = InOptions;
	}

	// Anything the scene no longer draws is never looked up below, and goes away with the previous entries
	const TArray<FGuid> PreviousIds = MoveTemp(InOutCache.Ids);
	TArray<FGeometryPrimitiveCache> PreviousEntries = MoveTemp(InOutCache.Entries);

	InOutCache.Ids = InPrimitives.Ids;
	InOutCache.Entries.SetNum(PrimitiveCount);

	TArray<int32> PreviousIndices;
	PreviousIndices.SetNum(PrimitiveCount);
	{
		int32 SearchStart = 0;
		for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
		{
			PreviousIndices[PrimitiveIndex] = Private::FindIndexWithId(PreviousIds, InPrimitives.Ids[PrimitiveIndex], SearchStart);
		}
	}

	TArray<uint32> GeometryHashes;
	GeometryHashes.SetNum(PrimitiveCount);

	// Balanced ParallelFor as Hashing functions should be relatively fast and have roughly similar computation times
	ParallelFor(TEXT("UE::Doodle::HashGeometryScene"), PrimitiveCount, /*MinBatchSize*/32,
		[&GeometryHashes, &InPrimitives, &InScene](int32 InPrimitiveIndex)
		{
			const int32 SourceIndex = InPrimitives.Indices[InPrimitiveIndex];
			GeometryHashes[InPrimitiveIndex] = Invoke(InPrimitives.GetHashGeometryFunction(InPrimitiveIndex), InScene, SourceIndex);
		});

	TArray<int32> RebuildIndices;
	RebuildIndices.Reserve(PrimitiveCount);

	for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
	{
		FGeometryPrimitiveCache& Entry = InOutCache.Entries[PrimitiveIndex];
		const uint32 GeometryHash = GeometryHashes[PrimitiveIndex];
		const int32 PreviousIndex = PreviousIndices[PrimitiveIndex];

		if (PreviousIndex != INDEX_NONE && PreviousEntries[PreviousIndex].GeometryHash == GeometryHash)
		{
			Entry = MoveTemp(PreviousEntries[PreviousIndex]);
		}
		else
		{
			Entry.GeometryHash = GeometryHash;
			RebuildIndices.Add(PrimitiveIndex);
		}
	}

	// Rebuild Geometry Scene in parallel. Unbalanced as geometry builds have highly variable computation times.
	ParallelFor(TEXT("UE::Doodle::BuildGeometryPrimitives"), RebuildIndices.Num(), /*MinBatchSize*/1,
		[&InOutCache, &RebuildIndices, &InPrimitives, &InScene, &InOptions](int32 InRebuildIndex)
		{
			const int32 PrimitiveIndex = RebuildIndices[InRebuildIndex];
			const int32 SourceIndex = InPrimitives.Indices[PrimitiveIndex];
			Private::BuildPrimitiveGeometry(InOutCache.Entries[PrimitiveIndex], InPrimitives.GetBuildGeometryFunction(PrimitiveIndex), InScene, SourceIndex, InOptions);
		}
		, EParallelForFlags::Unbalanced);

	int32 TotalVertexCount = 0;
	int32 TotalTriangleCount = 0;
	for (const FGeometryPrimitiveCache& Entry : InOutCache.Entries)
	{
		TotalVertexCount += Entry.Vertices.Num();
		TotalTriangleCount += Entry.Triangles.Num();
	}

	OutGeometryScene.Vertices.Reset(TotalVertexCount);
	OutGeometryScene.VertexColors.Reset(TotalVertexCount);
	OutGeometryScene.Triangles.Reset(TotalTriangleCount);
	OutGeometryScene.PrimitiveTriangleStarts.SetNum(PrimitiveCount, EAllowShrinking::Yes);
	OutGeometryScene.PrimitiveVertexStarts.SetNum(PrimitiveCount, EAllowShrinking::Yes);
	OutGeometryScene.PrimitiveLocalBoundingBoxes.SetNum(PrimitiveCount, EAllowShrinking::Yes);

	// Pass 1: Add the vertices to the geometry scene, resolving their group ranges and colors
	for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
	{
		const FGeometryPrimitiveCache& Entry = InOutCache.Entries[PrimitiveIndex];
		const int32 VertexStart = OutGeometryScene.Vertices.Num();
		OutGeometryScene.PrimitiveVertexStarts[PrimitiveIndex] = VertexStart;

		const int32 SourceIndex = InPrimitives.Indices[PrimitiveIndex];

		OutGeometryScene.Vertices.Append(Entry.Vertices);

		// Vertex Groups
		{
			// An entry that was never built has no fill run rather than a fill run at INDEX_NONE.
			const int32 FillVertexStart = Entry.FillVertexStart == INDEX_NONE
				? Entry.Vertices.Num()
				: FMath::Clamp(Entry.FillVertexStart, 0, Entry.Vertices.Num());

			const FVertexColors VertexColors = Invoke(InPrimitives.GetVertexColorsFunction(PrimitiveIndex), InScene, SourceIndex);

			for (int32 VertexIndex = 0; VertexIndex < FillVertexStart; ++VertexIndex)
			{
				OutGeometryScene.VertexColors.Add(VertexColors.Stroke);
			}
			for (int32 VertexIndex = FillVertexStart; VertexIndex < Entry.Vertices.Num(); ++VertexIndex)
			{
				OutGeometryScene.VertexColors.Add(VertexColors.Fill);
			}
		}
	}

	// Pass 2: Build bounding boxes from the vertices
	int32 VertexOffset = 0;
	for (const auto& [Entry, BoundingBox] : UE::Zip(AsConst(InOutCache.Entries), OutGeometryScene.PrimitiveLocalBoundingBoxes))
	{
		BoundingBox = FBox2f(ForceInit);
		const int32 VertexEnd = VertexOffset + Entry.Vertices.Num();
		for (int32 VertexIndex = VertexOffset; VertexIndex < VertexEnd; ++VertexIndex)
		{
			BoundingBox += OutGeometryScene.Vertices[VertexIndex];
		}
		VertexOffset = VertexEnd;
	}

	// Pass 3: Append the triangles, offsetting their indices to where the primitive's vertices landed
	VertexOffset = 0;
	for (const auto& [Entry, TriangleStart] : UE::Zip(AsConst(InOutCache.Entries), OutGeometryScene.PrimitiveTriangleStarts))
	{
		TriangleStart = OutGeometryScene.Triangles.Num();
		for (const FGeometryScene::FTriangle& Triangle : Entry.Triangles)
		{
			OutGeometryScene.Triangles.Add(FGeometryScene::FTriangle
				{
					.A = Triangle.A + VertexOffset,
					.B = Triangle.B + VertexOffset,
					.C = Triangle.C + VertexOffset,
				});
		}
		VertexOffset += Entry.Vertices.Num();
	}
}

void BuildGeometrySceneErase(FGeometrySceneErase& OutErase, FGeometryCache& InOutCache, const FGeometryPrimitives& InPrimitives, const FDoodleScene& InScene)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UE::Doodle::BuildGeometrySceneErase);

	OutErase = FGeometrySceneErase();

	const int32 PrimitiveCount = InPrimitives.Num();
	if (!ensure(InPrimitives.Ids.Num() == PrimitiveCount && InOutCache.Entries.Num() == PrimitiveCount))
	{
		return;
	}

	// The scene keeps the erasers in the order they were made rather than by primitive, so they are grouped by primitive first
	TMap<FGuid, int32> PrimitiveIndices;
	PrimitiveIndices.Reserve(PrimitiveCount);
	for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
	{
		PrimitiveIndices.Add(InPrimitives.Ids[PrimitiveIndex], PrimitiveIndex);
	}

	const TConstArrayView<FGuid> EraserPrimitiveIds = InScene.Erasers.GetPrimitiveIds();

	// Primitive of each eraser, or INDEX_NONE for an eraser of a primitive the scene no longer has
	TArray<int32> EraserPrimitives;
	EraserPrimitives.SetNum(EraserPrimitiveIds.Num());

	// Counts the erasers of each primitive before turning the counts into where each primitive's erasers start
	TArray<int32> PrimitiveEraserStarts;
	PrimitiveEraserStarts.SetNumZeroed(PrimitiveCount);

	for (int32 EraserIndex = 0; EraserIndex < EraserPrimitiveIds.Num(); ++EraserIndex)
	{
		const int32* const PrimitiveIndex = PrimitiveIndices.Find(EraserPrimitiveIds[EraserIndex]);
		EraserPrimitives[EraserIndex] = PrimitiveIndex ? *PrimitiveIndex : INDEX_NONE;

		if (PrimitiveIndex)
		{
			++PrimitiveEraserStarts[*PrimitiveIndex];
		}
	}

	int32 GroupedEraserCount = 0;
	for (int32& PrimitiveEraserStart : PrimitiveEraserStarts)
	{
		const int32 EraserCount = PrimitiveEraserStart;
		PrimitiveEraserStart = GroupedEraserCount;
		GroupedEraserCount += EraserCount;
	}

	TArray<int32> GroupedEraserIndices;
	GroupedEraserIndices.SetNum(GroupedEraserCount);

	TArray<int32> NextEraserSlots = PrimitiveEraserStarts;
	for (int32 EraserIndex = 0; EraserIndex < EraserPrimitives.Num(); ++EraserIndex)
	{
		if (EraserPrimitives[EraserIndex] != INDEX_NONE)
		{
			GroupedEraserIndices[NextEraserSlots[EraserPrimitives[EraserIndex]]++] = EraserIndex;
		}
	}

	auto GetEraserIndices = [&GroupedEraserIndices, &PrimitiveEraserStarts](int32 InPrimitiveIndex)->TConstArrayView<int32>
		{
			return GetSlicedViewSafe(TConstArrayView<int32>(GroupedEraserIndices), PrimitiveEraserStarts, InPrimitiveIndex);
		};

	TArray<uint32> EraseHashes;
	EraseHashes.Reserve(PrimitiveCount);
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UE::Doodle::HashGeometrySceneErase);

		for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
		{
			EraseHashes.Add(HashErasers(InScene.Erasers, GetEraserIndices(PrimitiveIndex)));
		}
	}

	// An entry whose geometry was rebuilt starts without erase data, so it is built again too
	TArray<int32> RebuildIndices;
	RebuildIndices.Reserve(PrimitiveCount);
	for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
	{
		if (InOutCache.Entries[PrimitiveIndex].EraseHash != EraseHashes[PrimitiveIndex])
		{
			RebuildIndices.Add(PrimitiveIndex);
		}
	}

	ParallelFor(TEXT("UE::Doodle::BuildGeometrySceneErase"), RebuildIndices.Num(), /*MinBatchSize*/1,
		[&InOutCache, &RebuildIndices, &InScene, &GetEraserIndices, &EraseHashes](int32 InRebuildIndex)
		{
			const int32 PrimitiveIndex = RebuildIndices[InRebuildIndex];
			BuildPrimitiveErase(InOutCache.Entries[PrimitiveIndex], InScene.Erasers, GetEraserIndices(PrimitiveIndex), EraseHashes[PrimitiveIndex]);
		}
		, EParallelForFlags::Unbalanced);

	// Where each primitive's tiles and values go, so all primitives can be copied in parallel
	TArray<int32> PrimitiveValueTileStarts;
	PrimitiveValueTileStarts.SetNum(PrimitiveCount);
	OutErase.PrimitiveTileStarts.SetNum(PrimitiveCount);

	int32 TileCount = 0;
	int32 ValueTileCount = 0;
	for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
	{
		const FGeometryPrimitiveCache& Entry = InOutCache.Entries[PrimitiveIndex];
		OutErase.PrimitiveTileStarts[PrimitiveIndex] = TileCount;
		PrimitiveValueTileStarts[PrimitiveIndex] = ValueTileCount;
		TileCount += Entry.EraseTileSlots.Num();
		ValueTileCount += Entry.EraseTileValues.Num() / FGeometryEraseField::TileValueCount;
	}

	OutErase.PrimitiveFields.SetNum(PrimitiveCount);
	OutErase.PrimitiveEraseStates.SetNum(PrimitiveCount);
	OutErase.TileSlots.SetNum(TileCount);
	OutErase.TileValues.SetNum(ValueTileCount * FGeometryEraseField::TileValueCount);

	ParallelFor(TEXT("UE::Doodle::CopyGeometrySceneErase"), PrimitiveCount, /*MinBatchSize*/64,
		[&OutErase, &InOutCache, &PrimitiveValueTileStarts](int32 InPrimitiveIndex)
		{
			const FGeometryPrimitiveCache& Entry = InOutCache.Entries[InPrimitiveIndex];
			OutErase.PrimitiveFields[InPrimitiveIndex] = Entry.EraseField;
			OutErase.PrimitiveEraseStates[InPrimitiveIndex] = Entry.EraseState;

			if (Entry.EraseTileSlots.IsEmpty())
			{
				return;
			}

			// Points each tile that has values at where its values go
			const int32 TileStart = OutErase.PrimitiveTileStarts[InPrimitiveIndex];
			const int32 ValueTileStart = PrimitiveValueTileStarts[InPrimitiveIndex];
			for (int32 TileIndex = 0; TileIndex < Entry.EraseTileSlots.Num(); ++TileIndex)
			{
				const int32 Slot = Entry.EraseTileSlots[TileIndex];
				OutErase.TileSlots[TileStart + TileIndex] = Slot >= 0 ? ValueTileStart + Slot : Slot;
			}

			if (!Entry.EraseTileValues.IsEmpty())
			{
				FMemory::Memcpy(OutErase.TileValues.GetData() + ValueTileStart * FGeometryEraseField::TileValueCount, Entry.EraseTileValues.GetData(), Entry.EraseTileValues.NumBytes());
			}
		});

	// Tested on the copied erase data, which the overlap tests read
	ParallelFor(TEXT("UE::Doodle::FindGeometrySceneEraseStates"), RebuildIndices.Num(), /*MinBatchSize*/1,
		[&OutErase, &InOutCache, &RebuildIndices](int32 InRebuildIndex)
		{
			const int32 PrimitiveIndex = RebuildIndices[InRebuildIndex];
			FGeometryPrimitiveCache& Entry = InOutCache.Entries[PrimitiveIndex];
			Entry.EraseState = Private::FindPrimitiveEraseState(OutErase, PrimitiveIndex, Entry);
			OutErase.PrimitiveEraseStates[PrimitiveIndex] = Entry.EraseState;
		}
		, EParallelForFlags::Unbalanced);
}

bool IsErased(const FGeometrySceneErase& InErase, int32 InPrimitiveIndex, FVector2f InPoint)
{
	return Private::SampleEraseField(InErase, InPrimitiveIndex, InPoint) < 0.f;
}

void PlaceGeometryScenePrimitives(FGeometryScenePlacement& OutPlacement, const FGeometryScene& InGeometryScene, const FGeometryPrimitives& InPrimitives, const FDoodleScene& InScene)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UE::Doodle::PlaceGeometryScenePrimitives);

	const int32 PrimitiveCount = InPrimitives.Num();

	OutPlacement.PrimitiveTransforms.Reset(PrimitiveCount);
	OutPlacement.PrimitiveBoundingBoxes.Reset(PrimitiveCount);

	if (!ensure(InGeometryScene.PrimitiveLocalBoundingBoxes.Num() == PrimitiveCount))
	{
		return;
	}

	for (int32 PrimitiveIndex = 0; PrimitiveIndex < PrimitiveCount; ++PrimitiveIndex)
	{
		const int32 SourceIndex = InPrimitives.Indices[PrimitiveIndex];
		const FTransform2f Transform = Invoke(InPrimitives.GetSceneTransformFunction(PrimitiveIndex), InScene, SourceIndex).ToTransform2f();

		OutPlacement.PrimitiveTransforms.Add(Transform);
		OutPlacement.PrimitiveBoundingBoxes.Add(Private::TransformBox(Transform, InGeometryScene.PrimitiveLocalBoundingBoxes[PrimitiveIndex]));
	}
}

void ForEachOverlappingPrimitive(const FGeometryScene& InGeometryScene, const FGeometrySceneErase& InErase, const FGeometryScenePlacement& InPlacement, const FGeometryPrimitives& InPrimitives, const FBox2f& InBox, TFunctionRef<bool(const FGuid&)> InFunc, const FGeometryOverlapOptions& InOptions)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UE::Doodle::ForEachOverlappingPrimitive);

	if (!InBox.bIsValid)
	{
		return;
	}

	const TConstArrayView<FBox2f> BoundingBoxes = InPlacement.PrimitiveBoundingBoxes;
	const TConstArrayView<FTransform2f> Transforms = InPlacement.PrimitiveTransforms;
	const TConstArrayView<int32> TriangleStarts = InGeometryScene.PrimitiveTriangleStarts;
	const TConstArrayView<FVector2f> Vertices = InGeometryScene.Vertices;
	const TConstArrayView<FGeometryScene::FTriangle> Triangles = InGeometryScene.Triangles;

	// BoundingBoxes, Transforms, TriangleStarts and Ids should have matching count (as each index corresponds to a primitive)
	if (!ensure(BoundingBoxes.Num() == InPrimitives.Ids.Num() && Transforms.Num() == InPrimitives.Ids.Num() && TriangleStarts.Num() == InPrimitives.Ids.Num()))
	{
		return;
	}

	UE::Geometry::FIntrTriangle2AxisAlignedBox2f Intersection;
	Intersection.SetBox(UE::Geometry::FAxisAlignedBox2f(InBox));
	Intersection.SetTriangleOriented(false);

	for (int32 PrimitiveIndex = BoundingBoxes.Num() - 1; PrimitiveIndex >= 0; --PrimitiveIndex)
	{
		// Skip primitives whose bounding box is invalid or outside the given test box
		const FBox2f& BoundingBox = BoundingBoxes[PrimitiveIndex];
		if (!BoundingBox.bIsValid || !BoundingBox.Intersect(InBox))
		{
			continue;
		}

		const FTransform2f& Transform = Transforms[PrimitiveIndex];
		const int32 TriangleStart = TriangleStarts[PrimitiveIndex];
		const int32 TriangleEnd = TriangleStarts.IsValidIndex(PrimitiveIndex + 1) ? TriangleStarts[PrimitiveIndex + 1] : Triangles.Num();
		if (TriangleStart >= TriangleEnd)
		{
			continue;
		}

		// Only a primitive with geometry in the asked state can overlap the box with it
		const EGeometryEraseState PrimitiveState = InErase.PrimitiveEraseStates.IsValidIndex(PrimitiveIndex) ? InErase.PrimitiveEraseStates[PrimitiveIndex] : EGeometryEraseState::Shown;
		if (!Private::HasEraseState(PrimitiveState, InOptions.EraseState))
		{
			continue;
		}

		// A box around all of the primitive overlaps all of its geometry
		if (InBox.IsInside(BoundingBox))
		{
			if (!InFunc(InPrimitives.Ids[PrimitiveIndex]))
			{
				return;
			}
			continue;
		}

		// Unless the primitive is both shown and erased and only one is asked for, any overlap of its geometry counts
		const EGeometryEraseState TriangleState = PrimitiveState == EGeometryEraseState::Any ? InOptions.EraseState : EGeometryEraseState::Any;
		const FTransform2f InverseTransform = Transform.Inverse();
		const FBox2f LocalBox = Private::TransformBox(InverseTransform, InBox);

		// The erase field under the box can show that nothing there is in the asked state. Then no triangle needs testing.
		if (TriangleState != EGeometryEraseState::Any && !Private::DoesBoxHaveEraseState(InErase, PrimitiveIndex, LocalBox, TriangleState))
		{
			continue;
		}

		for (const FGeometryScene::FTriangle& Triangle : Triangles.Slice(TriangleStart, TriangleEnd - TriangleStart))
		{
			const FVector2f& VertexA = Vertices[Triangle.A];
			const FVector2f& VertexB = Vertices[Triangle.B];
			const FVector2f& VertexC = Vertices[Triangle.C];

			// Most triangles of a large primitive are far from the box. This is the cheapest way to skip them.
			if (FMath::Max3(VertexA.X, VertexB.X, VertexC.X) < LocalBox.Min.X || FMath::Min3(VertexA.X, VertexB.X, VertexC.X) > LocalBox.Max.X
				|| FMath::Max3(VertexA.Y, VertexB.Y, VertexC.Y) < LocalBox.Min.Y || FMath::Min3(VertexA.Y, VertexB.Y, VertexC.Y) > LocalBox.Max.Y)
			{
				continue;
			}

			const UE::Geometry::FTriangle2f PlacedTriangle(Transform.TransformPoint(VertexA), Transform.TransformPoint(VertexB), Transform.TransformPoint(VertexC));
			Intersection.SetTriangle(PlacedTriangle);

			if (Intersection.Test() && Private::DoesTriangleHaveEraseState(InErase, PrimitiveIndex, PlacedTriangle, InBox, InverseTransform, TriangleState))
			{
				if (!InFunc(InPrimitives.Ids[PrimitiveIndex]))
				{
					return;
				}
				break; // found one overlapping triangle. Move to the next primitive
			}
		}
	}
}

} // UE::Doodle
