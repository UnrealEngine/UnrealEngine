// Copyright Epic Games, Inc. All Rights Reserved.

#include "Geometry/DoodleGeometryUtils.h"
#include "ConstrainedDelaunay2.h"
#include "Curve/PolygonOffsetUtils.h"
#include "DoodleLog.h"
#include "IndexTypes.h"
#include "Math/UnrealMathUtility.h"
#include "Polygon2.h"

namespace UE::Doodle
{
namespace
{

/** Returns the number of segments for a join arc with the given angle */
int32 GetJoinArcSegmentCount(float InAngle, float InRadius)
{
	return FMath::CeilToInt32(GetSemiCircleSegmentCount(InRadius) * InAngle * UE_INV_PI);
}

/** Normals the offset edges of each segment run along. A segment with no length inherits its nearest neighbour's. */
void ComputePolylineSegmentNormals(TArray<FVector2f>& OutNormals, TConstArrayView<FVector2f> InPoints)
{
	const int32 SegmentCount = InPoints.Num() - 1;

	OutNormals.Reset(SegmentCount);
	for (int32 SegmentIndex = 0; SegmentIndex < SegmentCount; ++SegmentIndex)
	{
		const FVector2f Direction = (InPoints[SegmentIndex + 1] - InPoints[SegmentIndex]).GetSafeNormal();
		OutNormals.Add(FVector2f(-Direction.Y, Direction.X));
	}

	// A repeated point would otherwise leave a zero normal, and a join reading one sweeps a right angle out of nowhere
	for (int32 SegmentIndex = 1; SegmentIndex < SegmentCount; ++SegmentIndex)
	{
		if (OutNormals[SegmentIndex].IsNearlyZero())
		{
			OutNormals[SegmentIndex] = OutNormals[SegmentIndex - 1];
		}
	}
	for (int32 SegmentIndex = SegmentCount - 2; SegmentIndex >= 0; --SegmentIndex)
	{
		if (OutNormals[SegmentIndex].IsNearlyZero())
		{
			OutNormals[SegmentIndex] = OutNormals[SegmentIndex + 1];
		}
	}

	// Every point repeated leaves no direction to inherit, so fall back the way a single point stroke does
	if (SegmentCount > 0 && OutNormals[0].IsNearlyZero())
	{
		for (FVector2f& Normal : OutNormals)
		{
			Normal = FVector2f(0.f, 1.f);
		}
	}
}

} // Anonymous namespace

int32 GetTriangulationTriangleCount(int32 InVertexCount)
{
	// A triangulation of V points has 2V - 2 - H triangles, where H is the number of those points on its convex hull,
	// which is at least 3. Only the subset of those triangles that lands inside the polygons is kept.
	return FMath::Max(0, 2 * InVertexCount - 5);
}

bool HasValidPath(TConstArrayView<FVector2f> InPoints)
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

bool OffsetPath(TConstArrayView<FVector2f> InPoints, double InThickness, bool bInClosedPath, TArray<Geometry::FGeneralPolygon2d>& OutPolygons)
{
	// The offset works in double precision
	TArray<FVector2d> PathVertices;
	PathVertices.Reserve(InPoints.Num());
	for (const FVector2f& Point : InPoints)
	{
		PathVertices.Add(FVector2d(Point));
	}

	OutPolygons.Reset(1);
	OutPolygons.Add(Geometry::FGeneralPolygon2d(Geometry::FPolygon2d(MoveTemp(PathVertices))));

	constexpr bool bCopyInputOnFailure = false;
	constexpr double MiterLimit = 0.0; // Unused, as the join type is not miter
	constexpr Geometry::EPolygonOffsetJoinType JoinType = Geometry::EPolygonOffsetJoinType::Round;

	const Geometry::EPolygonOffsetEndType EndType = bInClosedPath
		? Geometry::EPolygonOffsetEndType::Joined
		: Geometry::EPolygonOffsetEndType::Round;

	return Geometry::PolygonsOffset(InThickness, OutPolygons, OutPolygons, bCopyInputOnFailure, MiterLimit, JoinType, EndType, OffsetMaxStepsPerRadian);
}

void AddPolygonsGeometry(const FGeometryBuilder& InBuilder, TConstArrayView<Geometry::FGeneralPolygon2d> InPolygons, const FLinearColor& InColor, int32 InPrimitiveIndex, const TCHAR* InDebugName)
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
		UE_LOG(LogDoodle, Verbose, TEXT("The %s of the primitive at index %d was left undrawn as its polygons could not be triangulated"), InDebugName, InPrimitiveIndex);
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

FGeometrySize GetPolylineGeometrySize(int32 InPointCount, const FPolylineStyle& InStyle)
{
	if (InPointCount <= 0 || InStyle.BrushSize <= 0.f)
	{
		return FGeometrySize();
	}

	FGeometrySize Size;

	const FGeometrySize CapSize = GetRoundCapGeometrySize(InStyle.BrushSize * 0.5f);
	Size.VertexCount += CapSize.VertexCount * 2;
	Size.TriangleCount += CapSize.TriangleCount * 2;

	if (InPointCount > 1)
	{
		const int32 SegmentCount    = InPointCount - 1;
		const int32 JoinCount       = InPointCount - 2; // every interior point joins two segments
		const int32 ArcSegmentCount = GetSemiCircleSegmentCount(InStyle.BrushSize * 0.5f);

		// Each segment carries its own normal, so it shares no vertices with its neighbours
		Size.VertexCount += SegmentCount * 4;
		Size.TriangleCount += SegmentCount * 2;

		// A join adds its pivot and the arc's interior vertices; the arc ends on the segments' own vertices
		Size.VertexCount += JoinCount * ArcSegmentCount;
		Size.TriangleCount += JoinCount * ArcSegmentCount;

		// A join only spends the share of a half circle it sweeps, which the points alone do not say
		if (JoinCount > 0)
		{
			Size.Bound = EGeometrySizeBound::UpperBound;
		}
	}

	return Size;
}

void BuildPolylineGeometry(const FGeometryBuilder& InBuilder, TConstArrayView<FVector2f> InPoints, const FPolylineStyle& InStyle)
{
	if (InPoints.IsEmpty() || InStyle.BrushSize <= 0.f)
	{
		return;
	}

	const float BrushHalfSize = InStyle.BrushSize * 0.5f;

	// Single point is just two round caps joined together.
	if (InPoints.Num() == 1)
	{
		const FVector2f CapDirection = FVector2f(1.f, 0.f);
		BuildRoundCapGeometry(InBuilder, InPoints[0], CapDirection, BrushHalfSize, InStyle.Color);
		BuildRoundCapGeometry(InBuilder, InPoints[0], -CapDirection, BrushHalfSize, InStyle.Color);
		return;
	}

	const int32 SegmentCount = InPoints.Num() - 1;

	TArray<FVector2f> SegmentNormals;
	ComputePolylineSegmentNormals(SegmentNormals, InPoints);

	// Keeps track of the first vertex index that got added to treat that as the relative index 0.
	int32 VertexOffset = INDEX_NONE;

	// Quad per segment
	for (int32 SegmentIndex = 0; SegmentIndex < SegmentCount; ++SegmentIndex)
	{
		const FVector2f Start  = InPoints[SegmentIndex];
		const FVector2f End    = InPoints[SegmentIndex + 1];
		const FVector2f Offset = SegmentNormals[SegmentIndex] * BrushHalfSize;

		const int32 StartTopVertex = InBuilder.AddVertex(Start + Offset, InStyle.Color);
		InBuilder.AddVertex(Start - Offset, InStyle.Color);
		InBuilder.AddVertex(End + Offset, InStyle.Color);
		InBuilder.AddVertex(End - Offset, InStyle.Color);

		if (VertexOffset == INDEX_NONE)
		{
			VertexOffset = StartTopVertex;
		}
	}

	for (int32 SegmentIndex = 0; SegmentIndex < SegmentCount; ++SegmentIndex)
	{
		const int32 StartTopVertex = VertexOffset + 4 * SegmentIndex;
		const int32 StartBotVertex = StartTopVertex + 1;
		const int32 EndTopVertex   = StartTopVertex + 2;
		const int32 EndBotVertex   = StartTopVertex + 3;

		InBuilder.AddTriangle(StartTopVertex, EndTopVertex, EndBotVertex);
		InBuilder.AddTriangle(StartTopVertex, EndBotVertex, StartBotVertex);
	}

	// Fill the wedge each turn opens on its outer side
	for (int32 JoinIndex = 1; JoinIndex < SegmentCount; ++JoinIndex)
	{
		const FVector2f Point = InPoints[JoinIndex];
		const FVector2f IncomingNormal = SegmentNormals[JoinIndex - 1];
		const FVector2f OutgoingNormal = SegmentNormals[JoinIndex];
		const float Angle = FMath::Acos(FMath::Clamp(FVector2f::DotProduct(IncomingNormal, OutgoingNormal), -1.f, 1.f));

		// A join that does not turn leaves the segments' own corners already touching, so it needs no wedge
		const int32 ArcSegmentCount = GetJoinArcSegmentCount(Angle, BrushHalfSize);
		if (ArcSegmentCount <= 0)
		{
			continue;
		}

		const float Cross = FVector2f::CrossProduct(IncomingNormal, OutgoingNormal);
		const float TurnSign = FMath::IsNearlyZero(Cross) ? 1.f : FMath::Sign(Cross);

		const FVector2f OuterIncomingNormal = IncomingNormal * -TurnSign;
		const float SweepAngle = Angle * TurnSign;

		const int32 OuterVertexOffset = TurnSign < 0.f ? 0 : 1;
		const int32 IncomingOuterVertex = VertexOffset + 4 * (JoinIndex - 1) + 2 + OuterVertexOffset;
		const int32 OutgoingOuterVertex = VertexOffset + 4 * JoinIndex + OuterVertexOffset;

		const int32 PivotVertex = InBuilder.AddVertex(Point, InStyle.Color);

		int32 PreviousArcVertex = IncomingOuterVertex;
		for (int32 ArcSegmentIndex = 1; ArcSegmentIndex <= ArcSegmentCount; ++ArcSegmentIndex)
		{
			int32 CurrentArcVertex;
			if (ArcSegmentIndex == ArcSegmentCount)
			{
				CurrentArcVertex = OutgoingOuterVertex;
			}
			else
			{
				const float Theta = SweepAngle * (static_cast<float>(ArcSegmentIndex) / static_cast<float>(ArcSegmentCount));
				const float SinTheta = FMath::Sin(Theta);
				const float CosTheta = FMath::Cos(Theta);

				const FVector2f ArcDirection(
					OuterIncomingNormal.X * CosTheta - OuterIncomingNormal.Y * SinTheta,
					OuterIncomingNormal.X * SinTheta + OuterIncomingNormal.Y * CosTheta
				);
				CurrentArcVertex = InBuilder.AddVertex(Point + ArcDirection * BrushHalfSize, InStyle.Color);
			}

			// The arc sweeps with the turn, so mirror the order to wind the wedge like the quads
			if (TurnSign < 0.f)
			{
				InBuilder.AddTriangle(PivotVertex, PreviousArcVertex, CurrentArcVertex);
			}
			else
			{
				InBuilder.AddTriangle(PivotVertex, CurrentArcVertex, PreviousArcVertex);
			}

			PreviousArcVertex = CurrentArcVertex;
		}
	}

	// Add round cap on each end
	const int32 LastIndex = InPoints.Num() - 1;
	const FVector2f FirstNormal = SegmentNormals[0];
	const FVector2f LastNormal = SegmentNormals.Last();

	BuildRoundCapGeometry(InBuilder, InPoints[0], FVector2f(-FirstNormal.Y, FirstNormal.X), BrushHalfSize, InStyle.Color);
	BuildRoundCapGeometry(InBuilder, InPoints[LastIndex], FVector2f(LastNormal.Y, -LastNormal.X), BrushHalfSize, InStyle.Color);
}

} // UE::Doodle
