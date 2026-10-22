// Copyright Epic Games, Inc. All Rights Reserved.

#include "Geometry/DoodleGeoEraser.h"
#include "Algo/AnyOf.h"
#include "Algo/Count.h"
#include "Containers/Array.h"
#include "Containers/BitArray.h"
#include "Geometry/DoodleGeo.h"
#include "Geometry/DoodleGeoScene.h"
#include "Math/Box2D.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Primitives/DoodleEraser.h"
#include "Templates/TypeHash.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

/** A point of an eraser's path, in the space of its primitive's built geometry */
struct FErasePoint
{
	FVector2f Position = FVector2f::ZeroVector;

	/** Half the width of the eraser at the point */
	float Radius = 0.f;
};

/** Appends the points of the paths of the erasers at the given indices near the given bounds, and the index of the start point of each segment. The erasers must all erase one primitive. */
void AddEraseSegments(TArray<FErasePoint>& OutPoints, TArray<int32>& OutSegments, const FDoodleErasers& InErasers, TConstArrayView<int32> InEraserIndices, const FBox2f& InPrimitiveBounds)
{
	if (!InPrimitiveBounds.bIsValid)
	{
		return;
	}

	for (const int32 EraserIndex : InEraserIndices)
	{
		const TConstArrayView<FVector2f> Points = InErasers.GetPoints(EraserIndex);
		const TConstArrayView<float> StrokeScales = InErasers.GetStrokeScales(EraserIndex);
		const float BrushRadius = InErasers.GetBrushSizes()[EraserIndex] * 0.5f;

		if (Points.IsEmpty() || BrushRadius <= 0.f)
		{
			continue;
		}

		auto MakePoint = [&Points, &StrokeScales, BrushRadius](int32 InPointIndex)
			{
				return FErasePoint
					{
						.Position = Points[InPointIndex],
						.Radius = BrushRadius * (StrokeScales.IsValidIndex(InPointIndex) ? StrokeScales[InPointIndex] : 1.f),
					};
			};

		// Index into Points of the last point added, so that a segment going on from the one before shares its start
		int32 LastAddedPointIndex = INDEX_NONE;

		auto AddSegmentNearPrimitive = [&OutPoints, &OutSegments, &InPrimitiveBounds, &MakePoint, &LastAddedPointIndex](int32 InStartIndex, int32 InEndIndex)
			{
				const FErasePoint Start = MakePoint(InStartIndex);
				const FErasePoint End = MakePoint(InEndIndex);

				FBox2f SegmentBounds(ForceInit);
				SegmentBounds += Start.Position;
				SegmentBounds += End.Position;

				if (!SegmentBounds.ExpandBy(FMath::Max(Start.Radius, End.Radius)).Intersect(InPrimitiveBounds))
				{
					return;
				}

				if (LastAddedPointIndex != InStartIndex)
				{
					OutPoints.Add(Start);
				}
				OutSegments.Add(OutPoints.Num() - 1);
				OutPoints.Add(End);
				LastAddedPointIndex = InEndIndex;
			};

		// A single point erases as a disk, with a segment that ends where it starts
		if (Points.Num() == 1)
		{
			AddSegmentNearPrimitive(0, 0);
			continue;
		}

		for (int32 PointIndex = 0; PointIndex + 1 < Points.Num(); ++PointIndex)
		{
			AddSegmentNearPrimitive(PointIndex, PointIndex + 1);
		}
	}
}

/** Gets how far the given point is from the area the given segment erases. Negative inside that area. */
float GetEraseSegmentDistance(const FErasePoint& InStart, const FErasePoint& InEnd, FVector2f InPoint)
{
	const FVector2f Segment = InEnd.Position - InStart.Position;
	const float SegmentLengthSquared = Segment.SizeSquared();

	float ProjectionAlpha = 0.f;
	if (SegmentLengthSquared > 0.f)
	{
		// The point's projection on the segment, as a fraction of the segment's length
		const float ProjectionFraction = FVector2f::DotProduct(InPoint - InStart.Position, Segment) / SegmentLengthSquared;
		ProjectionAlpha = FMath::Clamp(ProjectionFraction, 0.f, 1.f);
	}

	// Uses the radius at the closest point. A stroke's width changes slowly, so this is close enough.
	return FVector2f::Distance(InPoint, InStart.Position + Segment * ProjectionAlpha) - FMath::Lerp(InStart.Radius, InEnd.Radius, ProjectionAlpha);
}

/** Segments of some erasers of one primitive, near its geometry */
struct FEraseSegments
{
	TArray<FErasePoint> Points;

	/** Index of each segment's start in Points. A segment ends at the next point. */
	TArray<int32> Starts;

	/** For each eraser, the index in Starts just past its last segment */
	TArray<int32> EraserEnds;

	/** Smallest radius of the points. The largest float when no point has a radius. */
	float MinRadius = TNumericLimits<float>::Max();
};

/** Gathers the segments of the erasers at the given indices near the given bounds. The erasers must all erase one primitive. */
FEraseSegments GatherEraseSegments(const FDoodleErasers& InErasers, TConstArrayView<int32> InEraserIndices, const FBox2f& InPrimitiveBounds)
{
	// An eraser adds no more segments than its points, and at most one point more than its points
	int32 PointCount = 0;
	for (const int32 EraserIndex : InEraserIndices)
	{
		PointCount += InErasers.GetPoints(EraserIndex).Num();
	}

	FEraseSegments Segments;
	Segments.Points.Reserve(PointCount + InEraserIndices.Num());
	Segments.Starts.Reserve(PointCount);
	Segments.EraserEnds.Reserve(InEraserIndices.Num());

	for (const int32& EraserIndex : InEraserIndices)
	{
		AddEraseSegments(Segments.Points, Segments.Starts, InErasers, MakeArrayView(&EraserIndex, 1), InPrimitiveBounds);
		Segments.EraserEnds.Add(Segments.Starts.Num());
	}

	for (const FErasePoint& Point : Segments.Points)
	{
		if (Point.Radius > 0.f)
		{
			Segments.MinRadius = FMath::Min(Segments.MinRadius, Point.Radius);
		}
	}
	return Segments;
}

/** Gets the spacing of an erase field from the smallest radius of its erasers and the size of its primitive */
float GetEraseFieldSpacing(float InMinRadius, const FVector2f& InExtent)
{
	// Points closer than the smallest radius keep the round ends of the thinnest eraser, down to a lower limit
	constexpr float MinSpacing = 0.5f;
	constexpr int32 MaxTilesAlongAxis = 256;
	return FMath::Max3(InMinRadius * 0.5f, MinSpacing, InExtent.GetMax() / (MaxTilesAlongAxis * FGeometryEraseField::TileSize));
}

} // Anonymous namespace
} // Private

uint32 HashErasers(const FDoodleErasers& InErasers, TConstArrayView<int32> InEraserIndices)
{
	uint32 Hash = 0;
	for (const int32 EraserIndex : InEraserIndices)
	{
		Hash = HashCombineFast(Hash, HashPoints(InErasers.GetPoints(EraserIndex)));
		Hash = HashCombineFast(Hash, GetTypeHash(InErasers.GetBrushSizes()[EraserIndex]));

		for (const float StrokeScale : InErasers.GetStrokeScales(EraserIndex))
		{
			Hash = HashCombineFast(Hash, GetTypeHash(StrokeScale));
		}
	}

	// 0 is kept for a primitive with no erased portions
	return Hash == 0 && !InEraserIndices.IsEmpty() ? 1 : Hash;
}

void BuildPrimitiveErase(FGeometryPrimitiveCache& InOutEntry, const FDoodleErasers& InErasers, TConstArrayView<int32> InEraserIndices, uint32 InEraseHash)
{
	FBox2f Bounds(ForceInit);
	for (const FVector2f& Vertex : InOutEntry.Vertices)
	{
		Bounds += Vertex;
	}

	const FVector2f Extent = Bounds.GetSize();
	FGeometryEraseField& Field = InOutEntry.EraseField;
	TArray<int32>& TileSlots = InOutEntry.EraseTileSlots;
	TArray<int8>& TileValues = InOutEntry.EraseTileValues;

	// Erasers are only added or removed at the end of the list. So if the field was built from the first of the given erasers, only the rest need adding.
	const int32 BuiltCount = InOutEntry.EraseEraserCount;
	bool bAddsToField = BuiltCount <= InEraserIndices.Num() && HashErasers(InErasers, InEraserIndices.Left(BuiltCount)) == InOutEntry.EraseHash;

	Private::FEraseSegments Segments = Private::GatherEraseSegments(InErasers, InEraserIndices.RightChop(bAddsToField ? BuiltCount : 0), Bounds);
	float MinRadius = bAddsToField && BuiltCount > 0 ? FMath::Min(InOutEntry.EraseMinRadius, Segments.MinRadius) : Segments.MinRadius;

	// A thinner eraser than before needs closer points, so all erasers are added again
	if (bAddsToField && Field.Width > 0 && Private::GetEraseFieldSpacing(MinRadius, Extent) != Field.Spacing)
	{
		bAddsToField = false;
		Segments = Private::GatherEraseSegments(InErasers, InEraserIndices, Bounds);
		MinRadius = Segments.MinRadius;
	}

	// Only a field that erases something is kept
	const bool bErasedBefore = bAddsToField && Field.Width > 0;

	if (!bAddsToField)
	{
		Field = FGeometryEraseField();
		TileSlots.Reset();
		TileValues.Reset();
	}

	InOutEntry.EraseEraserCount = InEraserIndices.Num();
	InOutEntry.EraseHash = InEraseHash;
	InOutEntry.EraseMinRadius = MinRadius;

	if (Segments.Starts.IsEmpty() || MinRadius == TNumericLimits<float>::Max())
	{
		return;
	}

	constexpr int32 TileSize = FGeometryEraseField::TileSize;
	constexpr int32 RowLength = TileSize + 1;
	constexpr int32 TileValueCount = FGeometryEraseField::TileValueCount;
	constexpr int32 MaxValue = FGeometryEraseField::MaxValue;

	if (Field.Width <= 0)
	{
		Field.Origin = Bounds.Min;
		Field.Spacing = Private::GetEraseFieldSpacing(MinRadius, Extent);
		Field.Width = FMath::Max(FMath::CeilToInt(Extent.X / (Field.Spacing * TileSize)), 1);
		Field.Height = FMath::Max(FMath::CeilToInt(Extent.Y / (Field.Spacing * TileSize)), 1);
		TileSlots.Init(FGeometryEraseField::ShownTile, Field.Width * Field.Height);
		TileValues.Reset();
	}

	// An eraser thinner than the grid could slip between its points and erase nothing. A radius of 3/4 of the spacing always reaches one.
	const float MinGridRadius = 0.75f * Field.Spacing;
	for (Private::FErasePoint& Point : Segments.Points)
	{
		Point.Radius = FMath::Max(Point.Radius, MinGridRadius);
	}

	const float ClampDistance = FGeometryEraseField::ClampSpacings * Field.Spacing;
	const float ValueScale = MaxValue / ClampDistance;
	const float TileLength = TileSize * Field.Spacing;

	// The last tiles reach past the geometry. LastX and LastY are the last points over it.
	const int32 LastX = FMath::Min(FMath::CeilToInt(Extent.X / Field.Spacing), Field.Width * TileSize);
	const int32 LastY = FMath::Min(FMath::CeilToInt(Extent.Y / Field.Spacing), Field.Height * TileSize);

	// Tiles changed by all the erasers added, and by the one being added now
	TArray<int32> TouchedTiles;
	TBitArray<> IsTouched(false, TileSlots.Num());
	TArray<int32> EraserTiles;
	TArray<int32> TileEraserStamps;
	TileEraserStamps.Init(INDEX_NONE, TileSlots.Num());

	// Lowers the points near the given segment, in each tile. The stamp tells which of the added erasers the segment is from.
	auto AddSegment = [&Field, &TileSlots, &TileValues, &TouchedTiles, &IsTouched, &EraserTiles, &TileEraserStamps, ClampDistance, ValueScale, TileLength, LastX, LastY]
		(const Private::FErasePoint& InStart, const Private::FErasePoint& InEnd, int32 InEraserStamp)
		{
			// Points farther from the segment's area than the clamp distance keep the largest value
			const float Reach = FMath::Max(InStart.Radius, InEnd.Radius) + ClampDistance;
			const FVector2f ReachMin = (FVector2f::Min(InStart.Position, InEnd.Position) - Reach - Field.Origin) / Field.Spacing;
			const FVector2f ReachMax = (FVector2f::Max(InStart.Position, InEnd.Position) + Reach - Field.Origin) / Field.Spacing;

			const int32 MinX = FMath::Max(FMath::CeilToInt(ReachMin.X), 0);
			const int32 MinY = FMath::Max(FMath::CeilToInt(ReachMin.Y), 0);
			const int32 MaxX = FMath::Min(FMath::FloorToInt(ReachMax.X), LastX);
			const int32 MaxY = FMath::Min(FMath::FloorToInt(ReachMax.Y), LastY);
			if (MinX > MaxX || MinY > MaxY)
			{
				return;
			}

			// A tile's last point is also the next tile's first point
			const int32 MinTileX = FMath::Max(FMath::DivideAndRoundUp(MinX, TileSize) - 1, 0);
			const int32 MinTileY = FMath::Max(FMath::DivideAndRoundUp(MinY, TileSize) - 1, 0);
			const int32 MaxTileX = FMath::Min(MaxX / TileSize, Field.Width - 1);
			const int32 MaxTileY = FMath::Min(MaxY / TileSize, Field.Height - 1);

			// Every point this far inside the segment's narrowest part gets the lowest value
			const float DeepRadius = FMath::Min(InStart.Radius, InEnd.Radius) - ClampDistance;
			const Private::FErasePoint DeepStart{ .Position = InStart.Position, .Radius = DeepRadius };
			const Private::FErasePoint DeepEnd{ .Position = InEnd.Position, .Radius = DeepRadius };

			for (int32 TileY = MinTileY; TileY <= MaxTileY; ++TileY)
			{
				for (int32 TileX = MinTileX; TileX <= MaxTileX; ++TileX)
				{
					const int32 TileIndex = TileY * Field.Width + TileX;
					int32& Slot = TileSlots[TileIndex];
					if (Slot == FGeometryEraseField::ErasedTile)
					{
						continue;
					}

					// That area has no dents, so when a tile's 4 corners are inside it, the whole tile is
					const FVector2f TileOrigin = Field.Origin + FVector2f(static_cast<float>(TileX), static_cast<float>(TileY)) * TileLength;
					if (DeepRadius > 0.f
						&& Private::GetEraseSegmentDistance(DeepStart, DeepEnd, TileOrigin) <= 0.f
						&& Private::GetEraseSegmentDistance(DeepStart, DeepEnd, TileOrigin + FVector2f(TileLength, 0.f)) <= 0.f
						&& Private::GetEraseSegmentDistance(DeepStart, DeepEnd, TileOrigin + FVector2f(0.f, TileLength)) <= 0.f
						&& Private::GetEraseSegmentDistance(DeepStart, DeepEnd, TileOrigin + FVector2f(TileLength)) <= 0.f)
					{
						Slot = FGeometryEraseField::ErasedTile;
						continue;
					}

					if (Slot == FGeometryEraseField::ShownTile)
					{
						Slot = TileValues.Num() / TileValueCount;
						TileValues.SetNum(TileValues.Num() + TileValueCount);
						for (int32 ValueIndex = Slot * TileValueCount; ValueIndex < TileValues.Num(); ++ValueIndex)
						{
							TileValues[ValueIndex] = static_cast<int8>(MaxValue);
						}
					}

					if (TileEraserStamps[TileIndex] != InEraserStamp)
					{
						TileEraserStamps[TileIndex] = InEraserStamp;
						EraserTiles.Add(TileIndex);
					}
					if (!IsTouched[TileIndex])
					{
						IsTouched[TileIndex] = true;
						TouchedTiles.Add(TileIndex);
					}

					const TArrayView<int8> Values = TArrayView<int8>(TileValues).Slice(Slot * TileValueCount, TileValueCount);
					const int32 FirstX = FMath::Max(MinX - TileX * TileSize, 0);
					const int32 FirstY = FMath::Max(MinY - TileY * TileSize, 0);
					const int32 EndX = FMath::Min(MaxX - TileX * TileSize, TileSize);
					const int32 EndY = FMath::Min(MaxY - TileY * TileSize, TileSize);

					for (int32 Y = FirstY; Y <= EndY; ++Y)
					{
						for (int32 X = FirstX; X <= EndX; ++X)
						{
							const FVector2f LatticePoint = TileOrigin + FVector2f(static_cast<float>(X), static_cast<float>(Y)) * Field.Spacing;
							const int32 Value = FMath::Clamp(FMath::RoundToInt(Private::GetEraseSegmentDistance(InStart, InEnd, LatticePoint) * ValueScale), -MaxValue, MaxValue);
							int8& StoredValue = Values[Y * RowLength + X];
							StoredValue = FMath::Min(StoredValue, static_cast<int8>(Value));
						}
					}
				}
			}
		};

	// Finds whether the tile's points over the geometry are all erased, whether some are, and whether all still have the largest value
	auto ClassifyTile = [&Field, &TileValues, LastX, LastY](int32 InTileIndex, int32 InSlot, bool& bOutAllErased, bool& bOutAnyErased, bool& bOutUntouched)
		{
			const int32 LocalLastX = FMath::Min(LastX - InTileIndex % Field.Width * TileSize, TileSize);
			const int32 LocalLastY = FMath::Min(LastY - InTileIndex / Field.Width * TileSize, TileSize);
			const TConstArrayView<int8> Values = TConstArrayView<int8>(TileValues).Slice(InSlot * TileValueCount, TileValueCount);

			bOutAllErased = true;
			bOutAnyErased = false;
			bOutUntouched = true;
			for (int32 Y = 0; Y <= LocalLastY; ++Y)
			{
				for (int32 X = 0; X <= LocalLastX; ++X)
				{
					const int8 Value = Values[Y * RowLength + X];
					bOutAllErased &= Value < 0;
					bOutAnyErased |= Value < 0;
					bOutUntouched &= Value == MaxValue;
				}
			}
		};

	int32 SegmentIndex = 0;
	for (int32 EraserStamp = 0; EraserStamp < Segments.EraserEnds.Num(); ++EraserStamp)
	{
		EraserTiles.Reset();
		for (; SegmentIndex < Segments.EraserEnds[EraserStamp]; ++SegmentIndex)
		{
			const int32 StartPoint = Segments.Starts[SegmentIndex];
			AddSegment(Segments.Points[StartPoint], Segments.Points[StartPoint + 1], EraserStamp);
		}

		// Later erasers skip a tile this eraser fully erased. This keeps erasing over erased areas cheap.
		for (const int32 TileIndex : EraserTiles)
		{
			int32& Slot = TileSlots[TileIndex];
			if (Slot < 0)
			{
				continue;
			}

			bool bAllErased = false;
			bool bAnyErased = false;
			bool bUntouched = false;
			ClassifyTile(TileIndex, Slot, bAllErased, bAnyErased, bUntouched);
			if (bAllErased)
			{
				Slot = FGeometryEraseField::ErasedTile;
			}
		}
	}

	bool bErasesAnything = bErasedBefore || Algo::AnyOf(TileSlots,
		[](int32 InSlot)
		{
			return InSlot == FGeometryEraseField::ErasedTile;
		});

	// A tile no eraser came near needs no values. A tile near an eraser but not erased keeps them, as adding an eraser later needs them to match a full rebuild.
	for (const int32 TileIndex : TouchedTiles)
	{
		int32& Slot = TileSlots[TileIndex];
		if (Slot < 0)
		{
			continue;
		}

		bool bAllErased = false;
		bool bAnyErased = false;
		bool bUntouched = false;

		ClassifyTile(TileIndex, Slot, bAllErased, bAnyErased, bUntouched);
		bErasesAnything |= bAnyErased;

		if (bAllErased || bUntouched)
		{
			Slot = bAllErased ? FGeometryEraseField::ErasedTile : FGeometryEraseField::ShownTile;
			continue;
		}

		// Points past the geometry copy the values at its edge. A sample on the edge can land just past it, for example through the rasterizer's snapping.
		const int32 LocalLastX = FMath::Min(LastX - TileIndex % Field.Width * TileSize, TileSize);
		const int32 LocalLastY = FMath::Min(LastY - TileIndex / Field.Width * TileSize, TileSize);
		if (LocalLastX < TileSize || LocalLastY < TileSize)
		{
			const TArrayView<int8> Values = TArrayView<int8>(TileValues).Slice(Slot * TileValueCount, TileValueCount);
			for (int32 Y = 0; Y <= TileSize; ++Y)
			{
				for (int32 X = 0; X <= TileSize; ++X)
				{
					Values[Y * RowLength + X] = Values[FMath::Min(Y, LocalLastY) * RowLength + FMath::Min(X, LocalLastX)];
				}
			}
		}
	}

	// A field that erases nothing is dropped, so hit tests and drawing skip the primitive.
	// Adding an eraser later would need its values near the erasers, so the next build adds all erasers again.
	if (!bErasesAnything)
	{
		Field = FGeometryEraseField();
		TileSlots.Reset();
		TileValues.Reset();
		InOutEntry.EraseEraserCount = 0;
		return;
	}

	// Packs the values of the tiles that still have them, in tile order
	TArray<int8> KeptTileValues;
	KeptTileValues.Reserve(Algo::CountIf(TileSlots,
		[](int32 InSlot)
		{
			return InSlot >= 0;
		})
		* TileValueCount);

	for (int32& Slot : TileSlots)
	{
		if (Slot >= 0)
		{
			const int32 PreviousSlot = Slot;
			Slot = KeptTileValues.Num() / TileValueCount;
			KeptTileValues.Append(TConstArrayView<int8>(TileValues).Slice(PreviousSlot * TileValueCount, TileValueCount));
		}
	}

	TileValues = MoveTemp(KeptTileValues);
}

} // UE::Doodle
