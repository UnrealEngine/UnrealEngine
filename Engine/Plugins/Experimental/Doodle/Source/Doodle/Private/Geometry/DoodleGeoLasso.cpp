// Copyright Epic Games, Inc. All Rights Reserved.

#include "Geometry/DoodleGeoLasso.h"
#include "ConstrainedDelaunay2.h"
#include "Containers/Array.h"
#include "Curve/GeneralPolygon2.h"
#include "Curve/PolygonOffsetUtils.h"
#include "DoodleLog.h"
#include "Geometry/DoodleGeo.h"
#include "IndexTypes.h"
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

/** The triangles a triangulation of the given number of vertices is expected to need. */
int32 GetLassoTriangleCount(int32 InVertexCount)
{
	// A triangulation of V points has 2V - 2 - H triangles, where H is the number of those points on its convex hull,
	// which is at least 3. Only the subset of those triangles that lands inside the polygons is kept.
	return FMath::Max(0, 2 * InVertexCount - 5);
}

/**
 * Defines a limit on how many vertices/ steps a round join or cap may spend per radian for a turn 
 * With a limit set we can have a better estimate of the amount of vertices the lasso might need.
 */
constexpr double LassoMaxStepsPerRadian = 10.0;

/** Returns true if there are points in the lasso that differ from the first */
bool IsValidLasso(TConstArrayView<FVector2f> InPoints)
{
	if (InPoints.IsEmpty())
	{
		return false;
	}

	const FVector2f FirstPoint = InPoints[0];
	for (const FVector2f& Point : InPoints.RightChop(1))
	{
		if (!FirstPoint.Equals(Point))
		{
			return true;
		}
	}
	return false;
}

/** Offsets a closed lasso's path outwards by the brush size to get the ring its border occupies. */
bool MakeLassoBorder(TConstArrayView<FVector2f> InPoints, float InBrushSize, TArray<Geometry::FGeneralPolygon2d>& OutBorderPolygons)
{
	// The offset works in double precision
	TArray<FVector2d> PathVertices;
	PathVertices.Reserve(InPoints.Num());
	for (const FVector2f& Point : InPoints)
	{
		PathVertices.Add(FVector2d(Point));
	}

	OutBorderPolygons.Reset(1);
	OutBorderPolygons.Add(Geometry::FGeneralPolygon2d(Geometry::FPolygon2d(MoveTemp(PathVertices))));

	constexpr bool bCopyInputOnFailure = false;
	constexpr double MiterLimit = 0.0; // Unused, as the join type is not miter
	constexpr Geometry::EPolygonOffsetJoinType JoinType = Geometry::EPolygonOffsetJoinType::Round;

	// Thickening the path as a closed polyline is what leaves the ring the holes the fill is taken from
	constexpr Geometry::EPolygonOffsetEndType EndType = Geometry::EPolygonOffsetEndType::Joined;

	return Geometry::PolygonsOffset(InBrushSize, OutBorderPolygons, OutBorderPolygons, bCopyInputOnFailure, MiterLimit, JoinType, EndType, LassoMaxStepsPerRadian);
}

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

/** Triangulates the given polygons and adds the result to the geometry. */
void AddLassoPolygons(const FGeometryBuilder& InBuilder, TConstArrayView<Geometry::FGeneralPolygon2d> InPolygons, const FLinearColor& InColor, int32 InLassoIndex, const TCHAR* InDebugName)
{
	if (InPolygons.IsEmpty())
	{
		return;
	}

	Geometry::FConstrainedDelaunay2f Delaunay;
	Delaunay.FillRule = Geometry::FConstrainedDelaunay2f::EFillRule::NonZero;
	for (const Geometry::FGeneralPolygon2d& Polygon : InPolygons)
	{
		Delaunay.Add(Polygon); // Converts down to single precision on the way in
	}

	Delaunay.Triangulate();
	if (Delaunay.Triangles.IsEmpty())
	{
		UE_LOG(LogDoodle, Verbose, TEXT("The %s of the lasso at index %d was left undrawn as its polygons could not be triangulated"), InDebugName, InLassoIndex);
		return;
	}

	// Delaunay's fill rule drops every triangle outside the polygons,
	// so emitting the whole triangulation would leave unreferenced vertices, causing padding in the scene buffer.
	TArray<int32> VertexRemap;
	VertexRemap.Init(INDEX_NONE, Delaunay.Vertices.Num());

	auto MapVertex =
		[&InBuilder, &Delaunay, &VertexRemap, &InColor](int32 InSourceIndex)->int32
		{
			int32& MappedIndex = VertexRemap[InSourceIndex];
			if (MappedIndex == INDEX_NONE)
			{
				MappedIndex = InBuilder.AddVertex(Delaunay.Vertices[InSourceIndex], InColor);
			}
			return MappedIndex;
		};

	for (const Geometry::FIndex3i& Triangle : Delaunay.Triangles)
	{
		// Evaluation order is unspecified. Evaluate them as locals first.
		// https://en.cppreference.com/cpp/language/eval_order
		const int32 IndexA = MapVertex(Triangle.A);
		const int32 IndexB = MapVertex(Triangle.B);
		const int32 IndexC = MapVertex(Triangle.C);

		InBuilder.AddTriangle(IndexA, IndexB, IndexC);
	}
}

} // Anonymous namespace
} // Private

uint32 HashGeometry(const FDoodleLassos& InLassos, int32 InLassoIndex)
{
	uint32 Hash = HashBrushStyle(InLassos.GetBrushStyles(), InLassoIndex);
	Hash = HashCombineFast(Hash, HashPoints(InLassos.GetPoints(InLassoIndex)));
	Hash = HashCombineFast(Hash, GetTypeHash(InLassos.GetFillOpacities()[InLassoIndex]));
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

		// BuildGeometry earlies out for invalid lassos
		if (PointCount < 3 || !Private::IsValidLasso(Points))
		{
			continue;
		}

		// A lasso in preview is an open path free line. Every other lasso is closed and pays for the offset and triangulation below.
		if (InOptions.bPreview)
		{
			Size.Accumulate(GetPolylineGeometrySize(PointCount,
				{
					.BrushSize = BrushSizes[Index],
				}));
			continue;
		}

		// Downgrade bound to estimate once there is a closed lasso to draw.
		// The border and the fill both come out of a triangulation of the offset path, so this is an estimate for now.
		Size.Bound = EGeometrySizeBound::Estimate;

		constexpr double HalfCircleStepCount = Private::LassoMaxStepsPerRadian * UE_DOUBLE_PI;

		// Each side of the ring closes a full circle (2 sides * 2 halves * half circle)
		const int32 TotalRoundStepCount = 2 * FMath::CeilToInt32(2.0 * HalfCircleStepCount);

		const int32 BorderVertexCount = PointCount * 2 + TotalRoundStepCount;
		Size.VertexCount += BorderVertexCount;
		Size.TriangleCount += Private::GetLassoTriangleCount(BorderVertexCount);

		if (FillOpacities[Index] > 0.f)
		{
			Size.VertexCount += PointCount;
			Size.TriangleCount += Private::GetLassoTriangleCount(PointCount);
		}
	}

	return Size;
}

void BuildGeometry(const FGeometryBuilder& InBuilder, const FDoodleLassos& InLassos, int32 InLassoIndex, const FGeometryOptions& InOptions)
{
	const TConstArrayView<FVector2f> Points = InLassos.GetPoints(InLassoIndex);
	const float BrushSize = InLassos.GetBrushSizes()[InLassoIndex];
	if (Points.Num() < 3 || BrushSize <= 0.f || !Private::IsValidLasso(Points))
	{
		return;
	}

	const FLinearColor BrushColor = InLassos.GetBrushColors()[InLassoIndex];

	// Preview is an open lasso with no fill. Draw a normal polyline to skip the more expensive steps of path offset + triangulation.
	if (InOptions.bPreview)
	{
		BuildPolylineGeometry(InBuilder, Points,
			{
				.Color = BrushColor,
				.BrushSize = BrushSize,
			});
		return;
	}

	TArray<Geometry::FGeneralPolygon2d> BorderPolygons;
	if (!Private::MakeLassoBorder(Points, BrushSize, BorderPolygons))
	{
		UE_LOG(LogDoodle, Verbose, TEXT("The lasso at index %d was left undrawn as its path could not be offset by the brush size"), InLassoIndex);
		return;
	}

	Private::AddLassoPolygons(InBuilder, BorderPolygons, BrushColor, InLassoIndex, TEXT("border"));

	const float FillOpacity = InLassos.GetFillOpacities()[InLassoIndex];
	if (FillOpacity > 0.f)
	{
		TArray<Geometry::FGeneralPolygon2d> LassoHoles;
		Private::GatherLassoHoles(BorderPolygons, LassoHoles);
		Private::AddLassoPolygons(InBuilder, LassoHoles, GetFillColor(BrushColor, FillOpacity), InLassoIndex, TEXT("fill"));
	}
}

} // UE::Doodle
