// Copyright Epic Games, Inc. All Rights Reserved.

#include "Geometry/DoodleGeoFreeLine.h"
#include "Containers/Array.h"
#include "Curve/GeneralPolygon2.h"
#include "DoodleLog.h"
#include "Geometry/DoodleGeo.h"
#include "Geometry/DoodleGeoStroke.h"
#include "Math/Color.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "Primitives/DoodleFreeLine.h"

namespace UE::Doodle
{

uint32 HashGeometry(const FDoodleFreeLines& InFreeLines, int32 InFreeLineIndex)
{
	uint32 Hash = HashCombineFast(HashBrushGeometry(InFreeLines.GetBrushStyles(), InFreeLineIndex), HashPoints(InFreeLines.GetPoints(InFreeLineIndex)));
	Hash = HashCombineFast(Hash, HashStrokeScales(InFreeLines.GetStrokeScales(InFreeLineIndex)));
	return Hash;
}

FGeometrySize GetGeometrySize(const FDoodleFreeLines& InFreeLines, const FGeometryOptions& InOptions)
{
	const TConstArrayView<int32> PointRanges = InFreeLines.GetPointRanges();
	const TConstArrayView<float> BrushSizes = InFreeLines.GetBrushSizes();

	const int32 FreeLineCount = ensure(PointRanges.Num() == BrushSizes.Num())
		? PointRanges.Num()
		: FMath::Min(PointRanges.Num(), BrushSizes.Num());

	FGeometrySize Size;

	for (int32 Index = 0; Index < FreeLineCount; ++Index)
	{
		// BuildGeometry earlies out for brush sizes less than 0
		if (BrushSizes[Index] <= 0.f)
		{
			continue;
		}

		const TConstArrayView<FVector2f> Points = InFreeLines.GetPoints(Index);
		const int32 PointCount = Points.Num();

		// A preview keeps the polyline, and a stroke that never moved has no path to offset and caps into a dot instead
		if (InOptions.bPreview || !HasValidPath(Points))
		{
			Size.Accumulate(GetPolylineGeometrySize(PointCount,
				{
					.BrushSize = BrushSizes[Index],
					.StrokeScales = InFreeLines.GetStrokeScales(Index),
				}));
			continue;
		}

		// Downgrade bound to estimate once there is an offset stroke to draw.
		// The stroke comes out of a triangulation of the offset path, so this is an estimate for now.
		Size.Bound = EGeometrySizeBound::Estimate;

		constexpr double HalfCircleStepCount = OffsetMaxStepsPerRadian * UE_DOUBLE_PI;

		// A full circle for the two caps, and an estimated one for the joins.
		// Self intersecting lines can go well past this.
		const int32 TotalRoundStepCount = 2 * FMath::CeilToInt32(2.0 * HalfCircleStepCount);

		// Stroke scales outline each disk side with two points, the brush size with one
		const int32 OutlineVertexCountPerPoint = InFreeLines.GetStrokeScales(Index).IsEmpty() ? 2 : 4;

		const int32 StrokeVertexCount = PointCount * OutlineVertexCountPerPoint + TotalRoundStepCount;
		Size.VertexCount += StrokeVertexCount;
		Size.TriangleCount += GetTriangulationTriangleCount(StrokeVertexCount);
	}

	return Size;
}

void BuildGeometry(const FGeometryBuilder& InBuilder, const FDoodleFreeLines& InFreeLines, int32 InFreeLineIndex, const FGeometryOptions& InOptions)
{
	const TConstArrayView<FVector2f> Points = InFreeLines.GetPoints(InFreeLineIndex);
	const float BrushSize = InFreeLines.GetBrushSizes()[InFreeLineIndex];
	if (Points.IsEmpty() || BrushSize <= 0.f)
	{
		return;
	}

	const FPolylineStyle Style
		{
			.BrushSize = BrushSize,
			.StrokeScales = InFreeLines.GetStrokeScales(InFreeLineIndex),
		};

	// A preview rebuilds on every input sample, so use a fast path that skips the more expensive path offset + triangulation.
	if (InOptions.bPreview || !HasValidPath(Points))
	{
		BuildPolylineGeometry(InBuilder, Points, Style);
		return;
	}

	constexpr bool bClosedPath = false;

	// Thickening the path into the area it covers resolves the overlap a turn or a self crossing would otherwise double blend
	TArray<Geometry::FGeneralPolygon2d> StrokePolygons;
	if (!OffsetPath(Points, Style, bClosedPath, StrokePolygons))
	{
		UE_LOGF(LogDoodle, Warning, "The free line at index %d was left undrawn as its path could not be offset by the brush size", InFreeLineIndex);
		return;
	}

	AddPolygonsGeometry(InBuilder, StrokePolygons, EVertexGroup::Stroke, InFreeLineIndex, TEXT("stroke"));
}

FVertexColors GetVertexColors(const FDoodleFreeLines& InFreeLines, int32 InFreeLineIndex)
{
	return FVertexColors{ .Stroke = InFreeLines.GetBrushColors()[InFreeLineIndex] };
}

} // UE::Doodle
