// Copyright Epic Games, Inc. All Rights Reserved.

#include "Geometry/DoodleGeoLasso.h"
#include "Containers/Array.h"
#include "Curve/GeneralPolygon2.h"
#include "DoodleLog.h"
#include "Geometry/DoodleGeo.h"
#include "Geometry/DoodleGeoStroke.h"
#include "Math/Color.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "Polygon2.h"
#include "Primitives/DoodleLasso.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

/** Collects the holes a lasso's border ring left behind, each turned outside in so it reads as an area of its own */
void GatherLassoHoles(TConstArrayView<Geometry::FGeneralPolygon2d> InRing, TArray<Geometry::FGeneralPolygon2d>& OutHoles)
{
	OutHoles.Reset();
	for (const Geometry::FGeneralPolygon2d& RingPart : InRing)
	{
		for (const Geometry::FPolygon2d& Hole : RingPart.GetHoles())
		{
			Geometry::FPolygon2d Area = Hole;
			if (Area.IsClockwise())
			{
				Area.Reverse(); // Wound as a hole of the ring, and wanted as an area in its own right
			}
			OutHoles.Add(Geometry::FGeneralPolygon2d(MoveTemp(Area)));
		}
	}
}

} // Anonymous namespace
} // Private

uint32 HashGeometry(const FDoodleLassos& InLassos, int32 InLassoIndex)
{
	uint32 Hash = HashBrushGeometry(InLassos.GetBrushStyles(), InLassoIndex);
	Hash = HashCombineFast(Hash, HashPoints(InLassos.GetPoints(InLassoIndex)));
	Hash = HashCombineFast(Hash, HashStrokeScales(InLassos.GetStrokeScales(InLassoIndex)));

	const bool bHasFillOpacity = InLassos.GetFillOpacities()[InLassoIndex] > 0.f;
	Hash = HashCombineFast(Hash, GetTypeHash(bHasFillOpacity));
	return Hash;
}

FGeometrySize GetGeometrySize(const FDoodleLassos& InLassos, const FGeometryOptions& InOptions)
{
	const TConstArrayView<int32> PointRanges = InLassos.GetPointRanges();
	const TConstArrayView<float> BrushSizes = InLassos.GetBrushSizes();
	const TConstArrayView<float> FillOpacities = InLassos.GetFillOpacities();

	const int32 LassoCount = ensure(PointRanges.Num() == BrushSizes.Num() && PointRanges.Num() == FillOpacities.Num())
		? PointRanges.Num()
		: FMath::Min(PointRanges.Num(), BrushSizes.Num(), FillOpacities.Num());

	if (LassoCount == 0)
	{
		// Return empty size if no lasso. No lasso can return an empty "exact" geometry size.
		return FGeometrySize();
	}

	FGeometrySize Size;

	for (int32 Index = 0; Index < LassoCount; ++Index)
	{
		// BuildGeometry earlies out for brush sizes less than 0
		if (BrushSizes[Index] <= 0.f)
		{
			continue;
		}

		const TConstArrayView<FVector2f> Points = InLassos.GetPoints(Index);
		const int32 PointCount = Points.Num();

		// A preview keeps the open path, and a lasso short of three distinct points encloses nothing and caps into a dot
		if (InOptions.bPreview || PointCount < 3 || !HasValidPath(Points))
		{
			Size.Accumulate(GetPolylineGeometrySize(PointCount,
				{
					.BrushSize = BrushSizes[Index],
					.StrokeScales = InLassos.GetStrokeScales(Index),
				}));
			continue;
		}

		// Downgrade bound to estimate once there is a closed lasso to draw.
		// The border and the fill both come out of a triangulation of the offset path, so this is an estimate for now.
		Size.Bound = EGeometrySizeBound::Estimate;

		constexpr double HalfCircleStepCount = OffsetMaxStepsPerRadian * UE_DOUBLE_PI;

		// An estimated full circle of joins for each side of the ring.
		// Self intersecting lassos can go well past this.
		const int32 TotalRoundStepCount = 2 * FMath::CeilToInt32(2.0 * HalfCircleStepCount);

		// Stroke scales outline each disk side with two points, the brush size with one
		const int32 OutlineVertexCountPerPoint = InLassos.GetStrokeScales(Index).IsEmpty() ? 2 : 4;

		const int32 BorderVertexCount = PointCount * OutlineVertexCountPerPoint + TotalRoundStepCount;
		Size.VertexCount += BorderVertexCount;
		Size.TriangleCount += GetTriangulationTriangleCount(BorderVertexCount);

		if (FillOpacities[Index] > 0.f)
		{
			// The fill is outlined by the inner side of the border
			const int32 FillVertexCount = PointCount * OutlineVertexCountPerPoint / 2;
			Size.VertexCount += FillVertexCount;
			Size.TriangleCount += GetTriangulationTriangleCount(FillVertexCount);
		}
	}

	return Size;
}

void BuildGeometry(const FGeometryBuilder& InBuilder, const FDoodleLassos& InLassos, int32 InLassoIndex, const FGeometryOptions& InOptions)
{
	const TConstArrayView<FVector2f> Points = InLassos.GetPoints(InLassoIndex);
	const float BrushSize = InLassos.GetBrushSizes()[InLassoIndex];
	if (Points.IsEmpty() || BrushSize <= 0.f)
	{
		return;
	}

	const FPolylineStyle Style
		{
			.BrushSize = BrushSize,
			.StrokeScales = InLassos.GetStrokeScales(InLassoIndex),
		};

	// A preview is an open lasso with no fill, and a lasso short of three distinct points encloses nothing and caps into a dot.
	// Both skip the more expensive steps of path offset + triangulation.
	if (InOptions.bPreview || Points.Num() < 3 || !HasValidPath(Points))
	{
		BuildPolylineGeometry(InBuilder, Points, Style);
		return;
	}

	constexpr bool bClosedPath = true;

	TArray<Geometry::FGeneralPolygon2d> BorderPolygons;
	if (!OffsetPath(Points, Style, bClosedPath, BorderPolygons))
	{
		UE_LOGF(LogDoodle, Warning, "The lasso at index %d was left undrawn as its path could not be offset by the brush size", InLassoIndex);
		return;
	}

	AddPolygonsGeometry(InBuilder, BorderPolygons, EVertexGroup::Stroke, InLassoIndex, TEXT("border"));

	if (InLassos.GetFillOpacities()[InLassoIndex] > 0.f)
	{
		TArray<Geometry::FGeneralPolygon2d> LassoHoles;
		Private::GatherLassoHoles(BorderPolygons, LassoHoles);
		AddPolygonsGeometry(InBuilder, LassoHoles, EVertexGroup::Fill, InLassoIndex, TEXT("fill"));
	}
}

FVertexColors GetVertexColors(const FDoodleLassos& InLassos, int32 InLassoIndex)
{
	const FLinearColor BrushColor = InLassos.GetBrushColors()[InLassoIndex];
	return FVertexColors
		{
			.Stroke = BrushColor,
			.Fill = GetFillColor(BrushColor, InLassos.GetFillOpacities()[InLassoIndex]),
		};
}

} // UE::Doodle
