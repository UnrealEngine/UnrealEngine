// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Geometry/DoodleGeoEraser.h"
#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "Algo/BinarySearch.h"
#include "Algo/Sort.h"
#include "Async/ParallelFor.h"
#include "Containers/Array.h"
#include "Containers/BitArray.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Curve/GeneralPolygon2.h"
#include "DoodleScene.h"
#include "DoodleView.h"
#include "Erasers/DoodleEraser.h"
#include "Geometry/DoodleGeo.h"
#include "Geometry/DoodleGeoEllipse.h"
#include "Geometry/DoodleGeoPolygon.h"
#include "Geometry/DoodleGeoScene.h"
#include "Geometry/DoodleGeoStroke.h"
#include "Math/Box2D.h"
#include "Math/IntPoint.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "Polygon2.h"
#include "Polyline.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Templates/Function.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

/** Distance from a point to a segment's path, and the segment's radius at the closest point */
struct FEraseSegmentProjection
{
	float Distance = 0.f;
	float Radius = 0.f;
};

/** Projects the given point on the path of the segment between the given points */
FEraseSegmentProjection ProjectOnEraseSegment(const FGeometryErasePoint& InStart, const FGeometryErasePoint& InEnd, FVector2f InPoint)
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
	return FEraseSegmentProjection
		{
			.Distance = FVector2f::Distance(InPoint, InStart.Position + Segment * ProjectionAlpha),
			.Radius = FMath::Lerp(InStart.Radius, InEnd.Radius, ProjectionAlpha),
		};
}

/** Returns whether the segment between the given points erases the point. DoodleErase.ush must test samples the same way. */
bool DoesSegmentErase(const FGeometryErasePoint& InStart, const FGeometryErasePoint& InEnd, FVector2f InPoint)
{
	const FEraseSegmentProjection Projection = ProjectOnEraseSegment(InStart, InEnd, InPoint);
	return Projection.Distance <= Projection.Radius;
}

/** Returns whether the segment between the given points erases all of the convex polygon */
bool DoesSegmentEraseWholePolygon(const FGeometryErasePoint& InStart, const FGeometryErasePoint& InEnd, TConstArrayView<FVector2f> InPolygon)
{
	// Before the segment's start, between its ends and past its end, the distance to the path less the radius is convex.
	// So it is highest at a corner of the polygon, or where an edge goes from one of those parts into another.
	const FVector2f Segment = InEnd.Position - InStart.Position;
	const float LengthSquared = Segment.SizeSquared();
	for (int32 Index = 0; Index < InPolygon.Num(); ++Index)
	{
		const FVector2f& Start = InPolygon[Index];
		const FVector2f& End = InPolygon[Index + 1 < InPolygon.Num() ? Index + 1 : 0];
		if (!DoesSegmentErase(InStart, InEnd, Start))
		{
			return false;
		}

		// How far along the segment the edge's ends are, times its length. The segment starts at zero and ends at its length squared.
		const float StartAlong = FVector2f::DotProduct(Start - InStart.Position, Segment);
		const float EndAlong = FVector2f::DotProduct(End - InStart.Position, Segment);
		for (const float Line : { 0.f, LengthSquared })
		{
			const bool bStartBefore = StartAlong < Line;
			const bool bEndBefore = EndAlong < Line;
			if (bStartBefore != bEndBefore)
			{
				const FVector2f Crossing = FMath::Lerp(Start, End, (StartAlong - Line) / (StartAlong - EndAlong));
				if (!DoesSegmentErase(InStart, InEnd, Crossing))
				{
					return false;
				}
			}
		}
	}
	return true;
}

/** Returns whether the point is inside the triangle with the given corners. DoodleErase.ush must test samples the same way. */
bool IsPointInTriangle(FVector2f InA, FVector2f InB, FVector2f InC, FVector2f InPoint)
{
	// Points this close outside an edge count as inside, so that triangles that share an edge leave no gap between them
	constexpr float EdgeTolerance = 1e-3f;

	const float DoubleArea = FVector2f::CrossProduct(InB - InA, InC - InA);
	if (DoubleArea == 0.f)
	{
		return false;
	}

	// The corners can turn either way
	const float Winding = DoubleArea > 0.f ? 1.f : -1.f;

	auto IsInsideEdge = [Winding, InPoint](FVector2f InStart, FVector2f InEnd)
		{
			const FVector2f Edge = InEnd - InStart;
			return Winding * FVector2f::CrossProduct(Edge, InPoint - InStart) >= -EdgeTolerance * Edge.Size();
		};

	return IsInsideEdge(InA, InB)
		&& IsInsideEdge(InB, InC)
		&& IsInsideEdge(InC, InA);
}

/** Gets the distance from the point to the triangle with the given corners. It is zero inside the triangle. */
float GetTriangleDistance(FVector2f InA, FVector2f InB, FVector2f InC, FVector2f InPoint)
{
	if (IsPointInTriangle(InA, InB, InC, InPoint))
	{
		return 0.f;
	}

	auto GetEdgeDistance = [InPoint](FVector2f InStart, FVector2f InEnd)
		{
			return ProjectOnEraseSegment(FGeometryErasePoint{ .Position = InStart }, FGeometryErasePoint{ .Position = InEnd }, InPoint).Distance;
		};

	return FMath::Min3(GetEdgeDistance(InA, InB), GetEdgeDistance(InB, InC), GetEdgeDistance(InC, InA));
}

/** Gets double the polygon's area. It is negative when the vertices turn clockwise. */
float GetDoubleArea(TConstArrayView<FVector2f> InPolygon)
{
	float DoubleArea = 0.f;
	for (int32 Index = 2; Index < InPolygon.Num(); ++Index)
	{
		DoubleArea += FVector2f::CrossProduct(InPolygon[Index - 1] - InPolygon[0], InPolygon[Index] - InPolygon[0]);
	}
	return DoubleArea;
}

/** Returns whether the segment passes through the inside of the convex polygon, rather than only along its edges or outside it */
bool DoesSegmentCrossPolygon(FVector2f InStart, FVector2f InEnd, TConstArrayView<FVector2f> InPolygon)
{
	// A segment has to reach this far inside the polygon to cross it, so that one along an edge doesn't count
	constexpr float EdgeTolerance = 1e-3f;

	const float Winding = GetDoubleArea(InPolygon) >= 0.f ? 1.f : -1.f;
	const FVector2f Segment = InEnd - InStart;

	// EnterAlpha and ExitAlpha bound the part of the segment inside the polygon, as fractions of its length
	float EnterAlpha = 0.f;
	float ExitAlpha = 1.f;

	for (int32 Index = 0; Index < InPolygon.Num(); ++Index)
	{
		const FVector2f& EdgeStart = InPolygon[Index];
		const FVector2f Edge = InPolygon[Index + 1 < InPolygon.Num() ? Index + 1 : 0] - EdgeStart;
		const float EdgeLength = Edge.Size();
		if (EdgeLength <= 0.f)
		{
			continue;
		}

		// StartInside is how far inside the edge the segment's start is. InsideChange is how much that changes along the segment.
		const float StartInside = Winding * FVector2f::CrossProduct(Edge, InStart - EdgeStart) / EdgeLength - EdgeTolerance;
		const float InsideChange = Winding * FVector2f::CrossProduct(Edge, Segment) / EdgeLength;

		if (InsideChange == 0.f)
		{
			if (StartInside <= 0.f)
			{
				return false;
			}
			continue;
		}

		const float Alpha = -StartInside / InsideChange;
		if (InsideChange > 0.f)
		{
			EnterAlpha = FMath::Max(EnterAlpha, Alpha);
		}
		else
		{
			ExitAlpha = FMath::Min(ExitAlpha, Alpha);
		}

		if (EnterAlpha >= ExitAlpha)
		{
			return false;
		}
	}
	return true;
}

/** Gets how much one soft or partial stroke leaves visible at a point, from 0 to 1. The fraction is the point's distance divided by the stroke's radius there. It must match DoodleEraseStroke.ush. */
float GetStrokeVisibility(float InFraction, const FEraserTip& InTip)
{
	// DoodleEraseStroke.ush also widens the fade to at least a pixel
	constexpr float MinFade = 1e-4f;
	const float Fade = FMath::Max(1.f - InTip.Hardness, MinFade);
	return 1.f - InTip.Opacity * (1.f - FMath::SmoothStep(1.f - Fade, 1.f, InFraction));
}

/** Gets the distance from the point to the nearest edge of the box between the given corners. It is negative outside the box. */
float GetBoxEdgeDistance(FVector2f InMin, FVector2f InMax, FVector2f InPoint)
{
	const FVector2f Inside = FVector2f::Min(InPoint - InMin, InMax - InPoint);
	return FMath::Min(Inside.X, Inside.Y);
}

/** Gets how much one box stroke of the given opacity leaves visible at a point, from 0 to 1. The box fades in from its edges over the given depth. It must match DoodleErase.ush. */
float GetBoxVisibility(float InEdgeDistance, float InFadeDepth, float InOpacity)
{
	// DoodleErase.ush also widens the fade to at least a pixel
	return 1.f - InOpacity * FMath::SmoothStep(0.f, InFadeDepth, InEdgeDistance);
}

/** A segment, with the radius it erases fully at each end */
struct FFullEraseSegment
{
	FGeometryErasePoint Start;
	FGeometryErasePoint End;
};

/** Triangles of one area stroke at full opacity that one cell lists */
struct FFullEraseArea
{
	/** Returns whether the area erases all of the convex polygon with the given middle point */
	bool DoesEraseWholePolygon(TConstArrayView<FVector2f> InPolygon, FVector2f InMiddle) const
	{
		// A polygon that no outline edge crosses is all inside the area or all outside it
		if (!IsPointErased(InMiddle))
		{
			return false;
		}

		for (int32 Edge = 0; Edge + 1 < OutlineEdges.Num(); Edge += 2)
		{
			if (DoesSegmentCrossPolygon(OutlineEdges[Edge], OutlineEdges[Edge + 1], InPolygon))
			{
				return false;
			}
		}
		return true;
	}

	/** Returns whether the area erases the point */
	bool IsPointErased(FVector2f InPoint) const
	{
		for (int32 Corner = 0; Corner + 2 < Corners.Num(); Corner += 3)
		{
			if (IsPointInTriangle(Corners[Corner], Corners[Corner + 1], Corners[Corner + 2], InPoint))
			{
				return true;
			}
		}
		return false;
	}

	/** Sets OutlineEdges to the edges that only one triangle has */
	void FindOutlineEdges()
	{
		struct FEdge
		{
			FVector2f First;
			FVector2f Second;
			int32 Triangle = 0;
			bool bReversed = false;
		};

		auto IsBefore = [](FVector2f InA, FVector2f InB)
			{
				return InA.X < InB.X || (InA.X == InB.X && InA.Y < InB.Y);
			};

		// Each edge keeps its ends in one order, so the copies of an edge sort next to each other
		TArray<FEdge, TInlineAllocator<24>> Edges;
		Edges.Reserve(Corners.Num());
		for (int32 Corner = 0; Corner + 2 < Corners.Num(); Corner += 3)
		{
			for (int32 Side = 0; Side < 3; ++Side)
			{
				const FVector2f Start = Corners[Corner + Side];
				const FVector2f End = Corners[Corner + (Side + 1) % 3];
				if (IsBefore(End, Start))
				{
					Edges.Add(FEdge{ .First = End, .Second = Start, .Triangle = Corner, .bReversed = true });
				}
				else
				{
					Edges.Add(FEdge{ .First = Start, .Second = End, .Triangle = Corner });
				}
			}
		}

		Algo::Sort(Edges,
			[&IsBefore](const FEdge& InA, const FEdge& InB)
			{
				if (InA.First != InB.First)
				{
					return IsBefore(InA.First, InB.First);
				}
				return IsBefore(InA.Second, InB.Second);
			});

		auto IsSameEdge = [](const FEdge& InA, const FEdge& InB)
			{
				return InA.First == InB.First && InA.Second == InB.Second;
			};

		OutlineEdges.Reset(Corners.Num() * 2);
		for (int32 GroupStart = 0; GroupStart < Edges.Num();)
		{
			bool bShared = false;
			int32 GroupEnd = GroupStart + 1;
			while (GroupEnd < Edges.Num() && IsSameEdge(Edges[GroupEnd], Edges[GroupStart]))
			{
				bShared = bShared || Edges[GroupEnd].Triangle != Edges[GroupStart].Triangle;
				++GroupEnd;
			}

			if (!bShared)
			{
				for (int32 Index = GroupStart; Index < GroupEnd; ++Index)
				{
					const FEdge& Edge = Edges[Index];
					if (Edge.bReversed)
					{
						OutlineEdges.Add(Edge.Second);
						OutlineEdges.Add(Edge.First);
					}
					else
					{
						OutlineEdges.Add(Edge.First);
						OutlineEdges.Add(Edge.Second);
					}
				}
			}
			GroupStart = GroupEnd;
		}
	}

	/** Index of the area's stroke */
	int32 Stroke = INDEX_NONE;

	/** Corners of the triangles, three in a row for each triangle */
	TArray<FVector2f, TInlineAllocator<24>> Corners;

	/** Ends of the triangles' outline edges, two in a row for each edge */
	TArray<FVector2f, TInlineAllocator<16>> OutlineEdges;
};

struct FErasePolygon
{
	/** Corners of the polygon, in order around it */
	TArray<FVector2f, TInlineAllocator<8>> Vertices;
};
/** Returns the part of the convex polygon where the dot product with the given direction is at most the given limit */
FErasePolygon ClipToHalfPlane(TConstArrayView<FVector2f> InPolygon, FVector2f InDirection, float InLimit)
{
	FErasePolygon Clipped;
	for (int32 Index = 0; Index < InPolygon.Num(); ++Index)
	{
		const FVector2f& Start = InPolygon[Index];
		const FVector2f& End = InPolygon[Index + 1 < InPolygon.Num() ? Index + 1 : 0];

		const float StartSide = FVector2f::DotProduct(Start, InDirection) - InLimit;
		const float EndSide = FVector2f::DotProduct(End, InDirection) - InLimit;
		const bool bStartInside = StartSide <= 0.f;
		const bool bEndInside = EndSide <= 0.f;

		if (bStartInside)
		{
			Clipped.Vertices.Add(Start);
		}

		if (bStartInside != bEndInside)
		{
			Clipped.Vertices.Add(FMath::Lerp(Start, End, StartSide / (StartSide - EndSide)));
		}
	}
	return Clipped;
}

/** Returns whether the given segments and areas erase all of the convex polygon. Gaps narrower than about three times the given size can be missed. */
bool IsPolygonErasedByStrokes(TConstArrayView<FFullEraseSegment> InSegments, TConstArrayView<FFullEraseArea> InAreas, TConstArrayView<FVector2f> InPolygon, float InMinPartSize)
{
	FBox2f Bounds(ForceInit);
	FVector2f Middle = FVector2f::ZeroVector;
	for (const FVector2f& Vertex : InPolygon)
	{
		Bounds += Vertex;
		Middle += Vertex / static_cast<float>(InPolygon.Num());
	}
	const FVector2f Center = Bounds.GetCenter();
	const float HalfDiagonal = Bounds.GetExtent().Size();

	TArray<FFullEraseSegment, TInlineAllocator<32>> Reaching;
	for (const FFullEraseSegment& Segment : InSegments)
	{
		if (ProjectOnEraseSegment(Segment.Start, Segment.End, Center).Distance > FMath::Max(Segment.Start.Radius, Segment.End.Radius) + HalfDiagonal)
		{
			continue;
		}

		if (DoesSegmentEraseWholePolygon(Segment.Start, Segment.End, InPolygon))
		{
			return true;
		}

		Reaching.Add(Segment);
	}

	// A part that crosses the edge between two triangles of an area is inside neither of them alone, so an area is tested as a whole
	for (const FFullEraseArea& Area : InAreas)
	{
		if (Area.DoesEraseWholePolygon(InPolygon, Middle))
		{
			return true;
		}
	}

	// A corner or the middle that no segment or area erases is shown
	auto IsErased = [&Reaching, &InAreas](const FVector2f& InPoint)
		{
			const bool bErasedBySegment = Algo::AnyOf(Reaching,
				[&InPoint](const FFullEraseSegment& InSegment)
				{
					return DoesSegmentErase(InSegment.Start, InSegment.End, InPoint);
				});

			if (bErasedBySegment)
			{
				return true;
			}

			return Algo::AnyOf(InAreas,
				[&InPoint](const FFullEraseArea& InArea)
				{
					return InArea.IsPointErased(InPoint);
				});
		};

	if (!IsErased(Middle) || !Algo::AllOf(InPolygon, IsErased))
	{
		return false;
	}

	// No one segment or area erases all of the polygon, so its parts are tested. A part this small is taken as erased.
	if (Bounds.GetSize().GetMax() <= InMinPartSize)
	{
		return true;
	}

	for (int32 Quarter = 0; Quarter < 4; ++Quarter)
	{
		// The low or the high half along each axis
		const float SideX = (Quarter & 1) ? -1.f : 1.f;
		const float SideY = (Quarter & 2) ? -1.f : 1.f;
		const FErasePolygon Part = ClipToHalfPlane(ClipToHalfPlane(InPolygon, FVector2f(SideX, 0.f), SideX * Center.X).Vertices, FVector2f(0.f, SideY), SideY * Center.Y);

		// A part too small to hold a gap is skipped
		if (FMath::Abs(GetDoubleArea(Part.Vertices)) > FMath::Square(InMinPartSize) && !IsPolygonErasedByStrokes(Reaching, InAreas, Part.Vertices, InMinPartSize))
		{
			return false;
		}
	}
	return true;
}

/** Sets the closed outline through the given corners as the mesh's brush path */
void SetClosedBrushPath(FEraseAreaMesh& OutMesh, TConstArrayView<FVector2f> InCorners)
{
	OutMesh.BrushPath.Reserve(InCorners.Num() + 1);
	OutMesh.BrushPath.Append(InCorners);
	OutMesh.BrushPath.Add(InCorners[0]);
}

/** Builds the convex polygon with the given corners into the mesh, as its fill and the brush path along its outline */
void BuildConvexAreaMesh(FEraseAreaMesh& OutMesh, TConstArrayView<FVector2f> InCorners)
{
	if (InCorners.Num() < 3)
	{
		return;
	}

	OutMesh.Vertices = InCorners;
	OutMesh.Triangles.Reserve(InCorners.Num() - 2);
	for (int32 Corner = 1; Corner + 1 < InCorners.Num(); ++Corner)
	{
		OutMesh.Triangles.Add(FGeometryPrimitiveMesh::FTriangle{ .A = 0, .B = Corner, .C = Corner + 1 });
	}

	SetClosedBrushPath(OutMesh, InCorners);
}

/**
 * Builds the ellipse with the given center and radii into the mesh, as its fill and the brush path along its outline.
 * The outline has the points that the ellipse gets when drawn at the given scale.
 */
void BuildEllipseAreaMesh(FEraseAreaMesh& OutMesh, FVector2f InCenter, FVector2f InRadius, FVector2f InScale)
{
	GetEllipseOutline(OutMesh.Vertices, InCenter, InRadius, InScale);
	const int32 CornerCount = OutMesh.Vertices.Num();
	if (CornerCount == 0)
	{
		return;
	}

	SetClosedBrushPath(OutMesh, OutMesh.Vertices);

	// Fanning from the center keeps each boundary cell's list of triangles short
	const int32 Center = OutMesh.Vertices.Add(InCenter);
	OutMesh.Triangles.Reserve(CornerCount);
	for (int32 Corner = 0; Corner < CornerCount; ++Corner)
	{
		const int32 NextCorner = Corner + 1 < CornerCount ? Corner + 1 : 0;
		OutMesh.Triangles.Add(FGeometryPrimitiveMesh::FTriangle{ .A = Corner, .B = NextCorner, .C = Center });
	}
}

/** Builds the fill of the lasso with the given points into the mesh, and the brush path along it */
void BuildLassoAreaMesh(FEraseAreaMesh& OutMesh, TConstArrayView<FVector2f> InPoints)
{
	if (!HasValidPath(InPoints))
	{
		return;
	}

	SetClosedBrushPath(OutMesh, InPoints);

	// A lasso of two points has a brush path but no fill
	if (InPoints.Num() < 3)
	{
		return;
	}

	auto AddVertex = [&OutMesh](FVector2f InPoint)->int32
		{
			return OutMesh.Vertices.Add(InPoint);
		};

	auto SetVertexGroup = [](EVertexGroup InGroup)
		{
		};

	auto AddTriangle = [&OutMesh](int32 Index0, int32 Index1, int32 Index2)
		{
			OutMesh.Triangles.Add(FGeometryPrimitiveMesh::FTriangle
				{
					.A = Index0,
					.B = Index1,
					.C = Index2,
				});
		};

	const FGeometryBuilder Builder
		{
			.AddVertex = AddVertex,
			.SetVertexGroup = SetVertexGroup,
			.AddTriangle = AddTriangle,
		};

	TArray<FVector2d> FillVertices;
	FillVertices.Reserve(InPoints.Num());
	for (const FVector2f& Point : InPoints)
	{
		FillVertices.Add(FVector2d(Point));
	}

	OutMesh.Vertices.Reserve(InPoints.Num());
	OutMesh.Triangles.Reserve(GetTriangulationTriangleCount(InPoints.Num()));

	const Geometry::FGeneralPolygon2d FillPolygon(Geometry::FPolygon2d(MoveTemp(FillVertices)));
	AddPolygonsGeometry(Builder, MakeConstArrayView(&FillPolygon, 1), EVertexGroup::Fill, /*InPrimitiveIndex*/INDEX_NONE, TEXT("lasso eraser"));
}

/** Builds the lasso eraser at the given index into the mesh */
void BuildEraserAreaMesh(FEraseAreaMesh& OutMesh, const FDoodleLassoErasers& InErasers, int32 InIndex)
{
	BuildLassoAreaMesh(OutMesh, InErasers.GetPoints(InIndex));
}

/** Builds the ellipse eraser at the given index into the mesh */
void BuildEraserAreaMesh(FEraseAreaMesh& OutMesh, const FDoodleEllipseErasers& InErasers, int32 InIndex)
{
	BuildEllipseAreaMesh(OutMesh, InErasers.GetCenters()[InIndex], InErasers.GetRadii()[InIndex], FVector2f::UnitVector);
}

/** Builds the triangle eraser at the given index into the mesh */
void BuildEraserAreaMesh(FEraseAreaMesh& OutMesh, const FDoodleTriangleErasers& InErasers, int32 InIndex)
{
	BuildConvexAreaMesh(OutMesh, InErasers.GetPoints(InIndex));
}

/** Returns the shared mesh of the eraser at the given index. Without one, builds the eraser's mesh into the given mesh and returns that. */
template<typename InErasersType>
const FEraseAreaMesh& GetEraserAreaMesh(const InErasersType& InErasers, int32 InEraserIndex, const FSharedEraseAreaMeshes& InSharedMeshes, FEraseAreaMesh& OutOwnMesh)
{
	const int32 MeshIndex = InSharedMeshes.MeshIndices.IsValidIndex(InEraserIndex) ? InSharedMeshes.MeshIndices[InEraserIndex] : INDEX_NONE;
	if (MeshIndex != INDEX_NONE)
	{
		return InSharedMeshes.Meshes[MeshIndex];
	}

	OutOwnMesh = FEraseAreaMesh();
	BuildEraserAreaMesh(OutOwnMesh, InErasers, InEraserIndex);
	return OutOwnMesh;
}

/** Builds one mesh for each eraser of the container that the given placements of several primitives use. The given function picks the container's placements. */
template<typename InErasersType>
void BuildSharedAreaMeshes(FSharedEraseAreaMeshes& OutMeshes, const InErasersType& InErasers, TConstArrayView<FPrimitiveEraserIndices> InPrimitiveErasers, TFunctionRef<TConstArrayView<int32>(const FPrimitiveEraserIndices&)> InGetPlacementIndices)
{
	OutMeshes = FSharedEraseAreaMeshes();

	int32 PlacementCount = 0;
	for (const FPrimitiveEraserIndices& Erasers : InPrimitiveErasers)
	{
		PlacementCount += InGetPlacementIndices(Erasers).Num();
	}

	if (PlacementCount == 0)
	{
		return;
	}

	const TConstArrayView<int32> PlacementEraserIndices = InErasers.GetPlacements().GetEraserIndices();
	OutMeshes.MeshIndices.Init(INDEX_NONE, InErasers.Num());

	TArray<int32> EraserIndices;
	EraserIndices.Reserve(FMath::Min(PlacementCount, InErasers.Num()));
	for (const FPrimitiveEraserIndices& Erasers : InPrimitiveErasers)
	{
		for (const int32 PlacementIndex : InGetPlacementIndices(Erasers))
		{
			const int32 EraserIndex = PlacementEraserIndices[PlacementIndex];
			if (OutMeshes.MeshIndices[EraserIndex] == INDEX_NONE)
			{
				OutMeshes.MeshIndices[EraserIndex] = EraserIndices.Add(EraserIndex);
			}
		}
	}

	OutMeshes.Meshes.SetNum(EraserIndices.Num());
	ParallelFor(TEXT("UE::Doodle::BuildSharedAreaMeshes"), EraserIndices.Num(), /*MinBatchSize*/1,
		[&OutMeshes, &EraserIndices, &InErasers](int32 InMeshIndex)
		{
			BuildEraserAreaMesh(OutMeshes.Meshes[InMeshIndex], InErasers, EraserIndices[InMeshIndex]);
		}
		, EParallelForFlags::Unbalanced);
}

/** Entries that new erasers add to the cells of one primitive's erase data, and the cells each entry reaches */
struct FNewEraseEntries
{
	FNewEraseEntries(const FGeometryPrimitiveErase& InGrid, TArray<int32>& InOutCellCounts, TBitArray<>& InOutIsCellErased, int32 InFirstStroke, const FSharedEraserMeshes& InSharedMeshes)
		: Grid(InGrid)
		, CellCounts(InOutCellCounts)
		, IsCellErased(InOutIsCellErased)
		, SharedMeshes(InSharedMeshes)
		, FirstStroke(InFirstStroke)
		, HalfDiagonal(UE_HALF_SQRT_2 * InGrid.CellSize)
	{
	}

	/** Adds the entries of the given erasers of one primitive near the given bounds */
	void AddErasers(const FDoodleErasers& InErasers, const FPrimitiveEraserIndices& InEraserIndices, const FBox2f& InPrimitiveBounds)
	{
		int32 PointCount = 0;
		for (const int32 PlacementIndex : InEraserIndices.FreeLines)
		{
			PointCount += InErasers.FreeLines.GetPlacementPoints(PlacementIndex).Num();
		}

		const int32 ShapeCount = InEraserIndices.Lines.Num() + InEraserIndices.Lassos.Num() + InEraserIndices.Ellipses.Num() + InEraserIndices.Rectangles.Num() + InEraserIndices.Triangles.Num();
		Points.Reserve(PointCount + InEraserIndices.FreeLines.Num());
		Entries.Reserve(PointCount);
		ReachedCellEnds.Reserve(PointCount);
		Strokes.Reserve(InEraserIndices.FreeLines.Num() + ShapeCount);

		AddLines(InErasers.Lines, InEraserIndices.Lines, InPrimitiveBounds);
		AddPaths(InErasers.FreeLines, InEraserIndices.FreeLines, InPrimitiveBounds);
		AddAreas(InErasers.Lassos, InEraserIndices.Lassos, SharedMeshes.Lassos, InPrimitiveBounds);
		AddAreas(InErasers.Ellipses, InEraserIndices.Ellipses, SharedMeshes.Ellipses, InPrimitiveBounds);
		AddBoxes(InErasers.Rectangles, InEraserIndices.Rectangles);
		AddAreas(InErasers.Triangles, InEraserIndices.Triangles, SharedMeshes.Triangles, InPrimitiveBounds);
	}

	/** Points of the new entries. Two segments that follow each other share a point. A triangle has three points of its own, and a box two. */
	TArray<FGeometryErasePoint> Points;

	/** Tip of each new stroke */
	TArray<FEraserTip> Strokes;

	/** Each new entry as a cell lists it, except that point indices count from the first new point */
	TArray<int32> Entries;

	/** Cells each new entry reaches, one entry after another */
	TArray<int32> ReachedCells;

	/** End in ReachedCells of the cells of each new entry */
	TArray<int32> ReachedCellEnds;

	/** True if the new entries reach a cell that isn't erased, or erase one */
	bool bChangesCells = false;

private:
	/** Adds the entries of the line erasers' placements at the given indices, each as a stroke of its own */
	void AddLines(const FDoodleLineErasers& InErasers, TConstArrayView<int32> InPlacementIndices, const FBox2f& InPrimitiveBounds)
	{
		const FDoodleEraserPlacements& Placements = InErasers.GetPlacements();
		for (const int32 PlacementIndex : InPlacementIndices)
		{
			const int32 EraserIndex = Placements.GetEraserIndices()[PlacementIndex];
			const FEraserStyle Style = InErasers.GetStyle(EraserIndex);
			const int32 Stroke = AddStroke(Style.Tip);

			AddPath(InErasers.GetPoints(EraserIndex), TConstArrayView<float>(), -Placements.GetPrimitiveOffsets()[PlacementIndex], Style, InPrimitiveBounds, Stroke);
		}
	}

	/** Adds the entries of the path erasers' placements at the given indices. Placements in a row whose erasers have the same id are one stroke. */
	void AddPaths(const FDoodleFreeLineErasers& InErasers, TConstArrayView<int32> InPlacementIndices, const FBox2f& InPrimitiveBounds)
	{
		const TConstArrayView<FGuid> EraserIds = InErasers.GetIds();
		const FDoodleEraserPlacements& Placements = InErasers.GetPlacements();
		const FGuid* PreviousEraserId = nullptr;
		int32 Stroke = INDEX_NONE;
		for (const int32 PlacementIndex : InPlacementIndices)
		{
			const int32 EraserIndex = Placements.GetEraserIndices()[PlacementIndex];
			const FEraserStyle Style = InErasers.GetStyle(EraserIndex);

			// One drag gives a primitive a run for each time it crosses it. They are one stroke, so their fades don't add up where they overlap.
			if (!PreviousEraserId || *PreviousEraserId != EraserIds[EraserIndex])
			{
				Stroke = AddStroke(Style.Tip);
			}
			PreviousEraserId = &EraserIds[EraserIndex];

			const FVector2f Shift = -Placements.GetPrimitiveOffsets()[PlacementIndex];
			AddPath(InErasers.GetPlacementPoints(PlacementIndex), InErasers.GetPlacementStrokeScales(PlacementIndex), Shift, Style, InPrimitiveBounds, Stroke);
		}
	}

	/** Adds the entries of the area erasers' placements at the given indices, each as a stroke of its own, with the meshes the erasers share */
	template<typename InErasersType>
	void AddAreas(const InErasersType& InErasers, TConstArrayView<int32> InPlacementIndices, const FSharedEraseAreaMeshes& InSharedMeshes, const FBox2f& InPrimitiveBounds)
	{
		const FDoodleEraserPlacements& Placements = InErasers.GetPlacements();
		FEraseAreaMesh OwnMesh;
		for (const int32 PlacementIndex : InPlacementIndices)
		{
			const int32 EraserIndex = Placements.GetEraserIndices()[PlacementIndex];
			const FEraserStyle Style = InErasers.GetStyle(EraserIndex);
			const int32 Stroke = AddStroke(Style.Tip);

			const FEraseAreaMesh& Mesh = GetEraserAreaMesh(InErasers, EraserIndex, InSharedMeshes, OwnMesh);
			AddArea(Mesh, -Placements.GetPrimitiveOffsets()[PlacementIndex], Style, InPrimitiveBounds, Stroke);
		}
	}

	/** Adds the entries of the rectangle erasers' placements at the given indices, each as a stroke of its own */
	void AddBoxes(const FDoodleRectangleErasers& InErasers, TConstArrayView<int32> InPlacementIndices)
	{
		const FDoodleEraserPlacements& Placements = InErasers.GetPlacements();
		for (const int32 PlacementIndex : InPlacementIndices)
		{
			const int32 EraserIndex = Placements.GetEraserIndices()[PlacementIndex];
			const FEraserStyle Style = InErasers.GetStyle(EraserIndex);
			const int32 Stroke = AddStroke(Style.Tip);

			const FVector2f Point = InErasers.GetPoints()[EraserIndex] - Placements.GetPrimitiveOffsets()[PlacementIndex];
			const FVector2f OtherCorner = Point + InErasers.GetSizes()[EraserIndex];
			AddBox(FVector2f::Min(Point, OtherCorner), FVector2f::Max(Point, OtherCorner), Style, Stroke);
		}
	}

	/** Adds the segments of a path, moved by the given shift, that come near the primitive. Cells set in the given bits don't list them. */
	void AddPath(TConstArrayView<FVector2f> InPoints, TConstArrayView<float> InStrokeScales, FVector2f InShift, const FEraserStyle& InStyle, const FBox2f& InPrimitiveBounds, int32 InStroke, const TBitArray<>* InIsCellCovered = nullptr)
	{
		const float BrushRadius = InStyle.Size * 0.5f;
		if (InPoints.IsEmpty() || BrushRadius <= 0.f)
		{
			return;
		}

		const float FullEraseScale = InStyle.Tip.GetFullEraseScale();

		auto MakePoint = [&InPoints, &InStrokeScales, InShift, BrushRadius, InStroke](int32 InPointIndex)
			{
				const float StrokeScale = InStrokeScales.IsValidIndex(InPointIndex) ? InStrokeScales[InPointIndex] : 1.f;
				return FGeometryErasePoint
					{
						.Position = InPoints[InPointIndex] + InShift,
						.Radius = BrushRadius * StrokeScale,
						.Stroke = InStroke,
					};
			};

		// Index into InPoints of the last point added, so that a segment going on from the one before shares its start
		int32 LastAddedPointIndex = INDEX_NONE;

		auto AddSegmentNearPrimitive = [this, &InPrimitiveBounds, &MakePoint, &LastAddedPointIndex, FullEraseScale, InIsCellCovered](int32 InStartIndex, int32 InEndIndex)
			{
				const FGeometryErasePoint Start = MakePoint(InStartIndex);
				const FGeometryErasePoint End = MakePoint(InEndIndex);

				FBox2f SegmentBounds(ForceInit);
				SegmentBounds += Start.Position;
				SegmentBounds += End.Position;
				SegmentBounds = SegmentBounds.ExpandBy(FMath::Max(Start.Radius, End.Radius));

				if (!SegmentBounds.Intersect(InPrimitiveBounds))
				{
					return;
				}

				if (LastAddedPointIndex != InStartIndex)
				{
					Points.Add(Start);
				}

				const int32 StartPoint = Points.Num() - 1;
				Points.Add(End);
				LastAddedPointIndex = InEndIndex;

				AddSegment(StartPoint, FullEraseScale, InIsCellCovered);
			};

		// A single point erases as a disk, with a segment that ends where it starts
		if (InPoints.Num() == 1)
		{
			AddSegmentNearPrimitive(0, 0);
			return;
		}

		for (int32 PointIndex = 0; PointIndex + 1 < InPoints.Num(); ++PointIndex)
		{
			AddSegmentNearPrimitive(PointIndex, PointIndex + 1);
		}
	}

	/**
	 * Adds the segment that starts at the given index in Points, with the fraction of its radius that erases fully. The scale is negative when the segment erases nothing fully.
	 * Cells set in the given bits don't list the segment.
	 */
	void AddSegment(int32 InStart, float InFullEraseScale, const TBitArray<>* InIsCellCovered)
	{
		const FGeometryErasePoint& StartPoint = Points[InStart];
		const FGeometryErasePoint& EndPoint = Points[InStart + 1];

		const float MaxRadius = FMath::Max(StartPoint.Radius, EndPoint.Radius);

		// The radius is negative when the stroke erases nothing fully
		const float MinFullEraseRadius = FMath::Min(StartPoint.Radius, EndPoint.Radius) * InFullEraseScale;

		ForEachCellNearSegment(StartPoint, EndPoint, MaxRadius,
			[this, MinFullEraseRadius, InIsCellCovered](int32 InCell, float InDistance)
			{
				if (InIsCellCovered && (*InIsCellCovered)[InCell])
				{
					return;
				}

				ReachCell(InCell);

				// A cell within the narrower radius is erased all over
				if (InDistance + HalfDiagonal <= MinFullEraseRadius)
				{
					IsCellErased[InCell] = true;
				}
			});

		FinishEntry(InStart);
	}

	/** Adds the entries of the box between the given corners, which fades in from its edges over the eraser's fade depth */
	void AddBox(FVector2f InMin, FVector2f InMax, const FEraserStyle& InStyle, int32 InStroke)
	{
		FIntPoint First;
		FIntPoint Last;
		GetCellRange(InMin, InMax, First, Last);
		if (First.X > Last.X || First.Y > Last.Y)
		{
			return;
		}

		// The cells from CoreMin to CoreMax are all inside the part of the box past the fade.
		// The shader fades the box over at least one pixel. The core is inset by one more unit, which is at least one pixel at a zoom of 1 or more.
		const float FadeDepth = InStyle.GetBoxFadeDepth();
		const float CoreInset = FadeDepth + 1.f;
		const FVector2f GridCoreMin = (InMin + CoreInset - Grid.Origin) / Grid.CellSize;
		const FVector2f GridCoreMax = (InMax - CoreInset - Grid.Origin) / Grid.CellSize;
		const FIntPoint CoreMin(FMath::Max(FMath::CeilToInt(GridCoreMin.X), First.X), FMath::Max(FMath::CeilToInt(GridCoreMin.Y), First.Y));
		const FIntPoint CoreMax(FMath::Min(FMath::FloorToInt(GridCoreMax.X) - 1, Last.X), FMath::Min(FMath::FloorToInt(GridCoreMax.Y) - 1, Last.Y));

		// At full opacity the cells past the fade are erased. Below full opacity they list one entry that covers them. The other cells list the box.
		const bool bFullOpacity = InStyle.Tip.GetFullEraseScale() >= 0.f;
		for (int32 Y = CoreMin.Y; Y <= CoreMax.Y; ++Y)
		{
			for (int32 X = CoreMin.X; X <= CoreMax.X; ++X)
			{
				CoverCell(Y * Grid.Width + X, bFullOpacity);
			}
		}

		if (HasReachedCells())
		{
			FinishEntry(FGeometryPrimitiveErase::CoverEntry | InStroke);
		}

		for (int32 Y = First.Y; Y <= Last.Y; ++Y)
		{
			for (int32 X = First.X; X <= Last.X; ++X)
			{
				const bool bInCore = X >= CoreMin.X && X <= CoreMax.X && Y >= CoreMin.Y && Y <= CoreMax.Y;
				if (!bInCore)
				{
					ReachCell(Y * Grid.Width + X);
				}
			}
		}

		if (HasReachedCells())
		{
			const int32 FirstPoint = Points.Add(FGeometryErasePoint{ .Position = InMin, .Radius = FadeDepth, .Stroke = InStroke });
			Points.Add(FGeometryErasePoint{ .Position = InMax, .Radius = FadeDepth, .Stroke = InStroke });
			FinishEntry(FGeometryPrimitiveErase::BoxEntry | FirstPoint);
		}
	}

	/** Adds the entries of the fill and the brush path of the given mesh, moved by the given shift */
	void AddArea(const FEraseAreaMesh& InMesh, FVector2f InShift, const FEraserStyle& InStyle, const FBox2f& InPrimitiveBounds, int32 InStroke)
	{
		// The fill goes first. Once a pixel is inside it, the shader skips the stroke's other entries.
		TBitArray<> IsCellCovered;
		if (!InMesh.Triangles.IsEmpty())
		{
			AddFill(InMesh, InShift, InStyle, InStroke, IsCellCovered);
		}

		// The brush along the outline gives the shape its border and its soft edge. It is part of the same stroke, so its fade doesn't add to the fill's.
		// Cells all inside the fill already erase as much as the stroke can, so the path leaves them out.
		if (!InMesh.BrushPath.IsEmpty())
		{
			AddPath(InMesh.BrushPath, TConstArrayView<float>(), InShift, InStyle, InPrimitiveBounds, InStroke, IsCellCovered.IsEmpty() ? nullptr : &IsCellCovered);
		}
	}

	/** Adds the entries of the fill of the given mesh, moved by the given shift, and marks the cells that are all inside it */
	void AddFill(const FEraseAreaMesh& InMesh, FVector2f InShift, const FEraserStyle& InStyle, int32 InStroke, TBitArray<>& OutIsCellCovered)
	{
		// The fill's outline lies on the brush path. Cells near it list the triangles that reach them. Every other cell is all inside the fill or all outside it.
		TBitArray<> IsCellFound(false, Grid.Width * Grid.Height);
		TArray<int32> BoundaryCells;
		for (int32 PointIndex = 0; PointIndex + 1 < InMesh.BrushPath.Num(); ++PointIndex)
		{
			const FGeometryErasePoint Start{ .Position = InMesh.BrushPath[PointIndex] + InShift };
			const FGeometryErasePoint End{ .Position = InMesh.BrushPath[PointIndex + 1] + InShift };
			ForEachCellNearSegment(Start, End, /*MaxRadius*/0.f,
				[&IsCellFound, &BoundaryCells](int32 InCell, float InDistance)
				{
					if (!IsCellFound[InCell])
					{
						IsCellFound[InCell] = true;
						BoundaryCells.Add(InCell);
					}
				});
		}

		// The outline doesn't touch a cell that isn't on the boundary, so its center tells whether all of it is inside.
		// At full opacity the inside cells are erased. Below full opacity they list one entry that covers them.
		const bool bFullOpacity = InStyle.Tip.GetFullEraseScale() >= 0.f;
		for (const FGeometryPrimitiveMesh::FTriangle& Triangle : InMesh.Triangles)
		{
			ForEachCellCenterInTriangle(InMesh.Vertices[Triangle.A] + InShift, InMesh.Vertices[Triangle.B] + InShift, InMesh.Vertices[Triangle.C] + InShift,
				[this, &IsCellFound, bFullOpacity](int32 InCell)
				{
					if (!IsCellFound[InCell])
					{
						IsCellFound[InCell] = true;
						CoverCell(InCell, bFullOpacity);
					}
				});
		}

		if (HasReachedCells())
		{
			FinishEntry(FGeometryPrimitiveErase::CoverEntry | InStroke);
		}

		// Without the boundary cells, the found cells are the ones all inside the fill
		for (const int32 Cell : BoundaryCells)
		{
			IsCellFound[Cell] = false;
		}
		OutIsCellCovered = MoveTemp(IsCellFound);

		if (BoundaryCells.IsEmpty())
		{
			return;
		}

		// Sorting puts the boundary cells of each row together, in order along the row
		Algo::Sort(BoundaryCells);
		TArray<int32> RowStarts;
		RowStarts.SetNumZeroed(Grid.Height + 1);
		for (const int32 Cell : BoundaryCells)
		{
			++RowStarts[Cell / Grid.Width + 1];
		}
		for (int32 Row = 0; Row < Grid.Height; ++Row)
		{
			RowStarts[Row + 1] += RowStarts[Row];
		}

		for (const FGeometryPrimitiveMesh::FTriangle& Triangle : InMesh.Triangles)
		{
			const FVector2f A = InMesh.Vertices[Triangle.A] + InShift;
			const FVector2f B = InMesh.Vertices[Triangle.B] + InShift;
			const FVector2f C = InMesh.Vertices[Triangle.C] + InShift;

			FIntPoint First;
			FIntPoint Last;
			GetCellRange(FVector2f::Min(FVector2f::Min(A, B), C) - HalfDiagonal, FVector2f::Max(FVector2f::Max(A, B), C) + HalfDiagonal, First, Last);

			for (int32 Y = First.Y; Y <= Last.Y; ++Y)
			{
				const TConstArrayView<int32> Row = TConstArrayView<int32>(BoundaryCells).Slice(RowStarts[Y], RowStarts[Y + 1] - RowStarts[Y]);
				const int32 RowMinCell = Y * Grid.Width + First.X;
				const int32 RowMaxCell = Y * Grid.Width + Last.X;

				for (const int32 Cell : Row.RightChop(Algo::LowerBound(Row, RowMinCell)))
				{
					if (Cell > RowMaxCell)
					{
						break;
					}

					// Every point of a cell is within half its diagonal of its center
					const FVector2f Center = Grid.Origin + (FVector2f(static_cast<float>(Cell % Grid.Width), static_cast<float>(Y)) + 0.5f) * Grid.CellSize;
					if (GetTriangleDistance(A, B, C, Center) > HalfDiagonal)
					{
						continue;
					}

					ReachCell(Cell);
				}
			}

			if (HasReachedCells())
			{
				const int32 FirstPoint = Points.Add(FGeometryErasePoint{ .Position = A, .Stroke = InStroke });
				Points.Add(FGeometryErasePoint{ .Position = B, .Stroke = InStroke });
				Points.Add(FGeometryErasePoint{ .Position = C, .Stroke = InStroke });
				FinishEntry(FGeometryPrimitiveErase::TriangleEntry | FirstPoint);
			}
		}
	}

	/** Calls the given function for each cell that the segment, widened by the given radius, can reach, with the distance from the cell's center to the segment's path */
	void ForEachCellNearSegment(const FGeometryErasePoint& InStart, const FGeometryErasePoint& InEnd, float InMaxRadius, TFunctionRef<void(int32 InCell, float InDistance)> InFunc) const
	{
		FIntPoint First;
		FIntPoint Last;
		GetCellRange(FVector2f::Min(InStart.Position, InEnd.Position) - InMaxRadius, FVector2f::Max(InStart.Position, InEnd.Position) + InMaxRadius, First, Last);

		for (int32 Y = First.Y; Y <= Last.Y; ++Y)
		{
			for (int32 X = First.X; X <= Last.X; ++X)
			{
				// Every point of a cell is within half its diagonal of its center.
				// The segment can be wider near some points than near the center, so the wider end's radius is used.
				const FVector2f Center = Grid.Origin + (FVector2f(static_cast<float>(X), static_cast<float>(Y)) + 0.5f) * Grid.CellSize;
				const float Distance = ProjectOnEraseSegment(InStart, InEnd, Center).Distance;
				if (Distance <= InMaxRadius + HalfDiagonal)
				{
					InFunc(Y * Grid.Width + X, Distance);
				}
			}
		}
	}

	/** Calls the given function for each cell whose center is inside the triangle with the given corners, or very close to it */
	void ForEachCellCenterInTriangle(FVector2f InA, FVector2f InB, FVector2f InC, TFunctionRef<void(int32 InCell)> InFunc) const
	{
		// Triangles that share an edge through a center both find it
		const float Tolerance = Grid.CellSize * 1e-3f;

		const float MinY = FMath::Min3(InA.Y, InB.Y, InC.Y) - Tolerance;
		const float MaxY = FMath::Max3(InA.Y, InB.Y, InC.Y) + Tolerance;

		// A cell's center is half a cell past its corner
		const int32 FirstRow = FMath::Max(FMath::CeilToInt((MinY - Grid.Origin.Y) / Grid.CellSize - 0.5f), 0);
		const int32 LastRow = FMath::Min(FMath::FloorToInt((MaxY - Grid.Origin.Y) / Grid.CellSize - 0.5f), Grid.Height - 1);

		const FVector2f Corners[3] = { InA, InB, InC };
		for (int32 Row = FirstRow; Row <= LastRow; ++Row)
		{
			const float CenterY = Grid.Origin.Y + (static_cast<float>(Row) + 0.5f) * Grid.CellSize;

			// The triangle covers this span of the line through the row's centers
			float RowMinX = TNumericLimits<float>::Max();
			float RowMaxX = TNumericLimits<float>::Lowest();
			for (int32 Side = 0; Side < 3; ++Side)
			{
				const FVector2f& Start = Corners[Side];
				const FVector2f& End = Corners[(Side + 1) % 3];
				if (FMath::Min(Start.Y, End.Y) - Tolerance > CenterY || FMath::Max(Start.Y, End.Y) + Tolerance < CenterY)
				{
					continue;
				}

				if (Start.Y == End.Y)
				{
					RowMinX = FMath::Min3(RowMinX, Start.X, End.X);
					RowMaxX = FMath::Max3(RowMaxX, Start.X, End.X);
					continue;
				}

				const float Alpha = FMath::Clamp((CenterY - Start.Y) / (End.Y - Start.Y), 0.f, 1.f);
				const float X = FMath::Lerp(Start.X, End.X, Alpha);
				RowMinX = FMath::Min(RowMinX, X);
				RowMaxX = FMath::Max(RowMaxX, X);
			}

			if (RowMinX > RowMaxX)
			{
				continue;
			}

			const int32 FirstColumn = FMath::Max(FMath::CeilToInt((RowMinX - Tolerance - Grid.Origin.X) / Grid.CellSize - 0.5f), 0);
			const int32 LastColumn = FMath::Min(FMath::FloorToInt((RowMaxX + Tolerance - Grid.Origin.X) / Grid.CellSize - 0.5f), Grid.Width - 1);
			for (int32 Column = FirstColumn; Column <= LastColumn; ++Column)
			{
				InFunc(Row * Grid.Width + Column);
			}
		}
	}

	/** Gets the first and last cell along each axis that the box between the given corners touches, clamped to the grid. The range is empty when the box is outside the grid. */
	void GetCellRange(FVector2f InMin, FVector2f InMax, FIntPoint& OutFirst, FIntPoint& OutLast) const
	{
		const FVector2f GridMin = (InMin - Grid.Origin) / Grid.CellSize;
		const FVector2f GridMax = (InMax - Grid.Origin) / Grid.CellSize;
		OutFirst = FIntPoint(FMath::Max(FMath::FloorToInt(GridMin.X), 0), FMath::Max(FMath::FloorToInt(GridMin.Y), 0));
		OutLast = FIntPoint(FMath::Min(FMath::FloorToInt(GridMax.X), Grid.Width - 1), FMath::Min(FMath::FloorToInt(GridMax.Y), Grid.Height - 1));
	}

	/** Adds the given tip as a new stroke, and returns the stroke's index in the erase data */
	int32 AddStroke(const FEraserTip& InTip)
	{
		return FirstStroke + Strokes.Add(InTip);
	}

	/** Adds the given cell to the cells the entry being added reaches */
	void ReachCell(int32 InCell)
	{
		// Reaching a cell that is already erased changes nothing
		bChangesCells |= !IsCellErased[InCell];
		ReachedCells.Add(InCell);
		++CellCounts[InCell];
	}

	/** Erases the given cell at full opacity. Below full opacity, adds it to the cells the entry being added reaches. */
	void CoverCell(int32 InCell, bool bInFullOpacity)
	{
		if (bInFullOpacity)
		{
			bChangesCells |= !IsCellErased[InCell];
			IsCellErased[InCell] = true;
		}
		else
		{
			ReachCell(InCell);
		}
	}

	/** Returns whether the entry being added reaches a cell */
	bool HasReachedCells() const
	{
		const int32 EntryFirstCell = ReachedCellEnds.IsEmpty() ? 0 : ReachedCellEnds.Last();
		return ReachedCells.Num() > EntryFirstCell;
	}

	/** Adds the given entry, which reaches the cells reached since the last entry */
	void FinishEntry(int32 InEntry)
	{
		Entries.Add(InEntry);
		ReachedCellEnds.Add(ReachedCells.Num());
	}

	const FGeometryPrimitiveErase& Grid;
	TArray<int32>& CellCounts;
	TBitArray<>& IsCellErased;
	const FSharedEraserMeshes& SharedMeshes;
	int32 FirstStroke = 0;
	float HalfDiagonal = 0.f;
};

} // Anonymous namespace
} // Private

void BuildSharedEraserMeshes(FSharedEraserMeshes& OutMeshes, const FDoodleErasers& InErasers, TConstArrayView<FPrimitiveEraserIndices> InPrimitiveErasers)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UE::Doodle::BuildSharedEraserMeshes);

	Private::BuildSharedAreaMeshes(OutMeshes.Lassos, InErasers.Lassos, InPrimitiveErasers,
		[](const FPrimitiveEraserIndices& InIndices)
		{
			return InIndices.Lassos;
		});

	Private::BuildSharedAreaMeshes(OutMeshes.Ellipses, InErasers.Ellipses, InPrimitiveErasers,
		[](const FPrimitiveEraserIndices& InIndices)
		{
			return InIndices.Ellipses;
		});

	Private::BuildSharedAreaMeshes(OutMeshes.Triangles, InErasers.Triangles, InPrimitiveErasers,
		[](const FPrimitiveEraserIndices& InIndices)
		{
			return InIndices.Triangles;
		});
}

bool HasLineLength(TConstArrayView<FVector2f> InPoints)
{
	return InPoints.Num() == 2 && InPoints[0] != InPoints[1];
}

bool HasRectangleArea(FVector2f InSize)
{
	return InSize.X != 0.f && InSize.Y != 0.f;
}

bool HasEllipseArea(FVector2f InRadius)
{
	return InRadius.X > 0.f && InRadius.Y > 0.f;
}

bool HasTriangleArea(TConstArrayView<FVector2f> InPoints)
{
	return InPoints.Num() == 3 && FVector2f::CrossProduct(InPoints[1] - InPoints[0], InPoints[2] - InPoints[0]) != 0.f;
}

void GetLassoEraserPoints(TArray<FVector2f>& OutPoints, const FDoodleLassos& InLassos, int32 InIndex)
{
	constexpr float ClusterTolerance = 0.f;
	constexpr float SimplifyTolerance = 0.125f;

	UE::Geometry::TPolyline<float, 2> Polyline(TArray<FVector2f>(InLassos.GetPoints(InIndex)));
	Polyline.Simplify(ClusterTolerance, SimplifyTolerance);

	OutPoints = Polyline.GetVertices();
	if (!HasValidPath(OutPoints))
	{
		OutPoints.Reset();
		return;
	}

	const FVector2f Offset = InLassos.GetOffsets()[InIndex];
	for (FVector2f& Point : OutPoints)
	{
		Point += Offset;
	}
}

TSharedPtr<const FGeometryPrimitiveErase> BuildPrimitiveErase(const FBox2f& InBounds, const FDoodleErasers& InErasers, const FPrimitiveEraserIndices& InEraserIndices, const FSharedEraserMeshes& InSharedMeshes, const TSharedPtr<const FGeometryPrimitiveErase>& InEarlier, const FPrimitiveEraserIndices& InNewEraserIndices)
{
	if (!InBounds.bIsValid)
	{
		return nullptr;
	}

	if (InEraserIndices.IsEmpty())
	{
		return nullptr;
	}

	// Cells are about TargetCellSize wide, so a pixel tests few segments. There are at most MaxCellsAlongAxis along each side.
	constexpr float TargetCellSize = 4.f;
	constexpr int32 MaxCellsAlongAxis = 256;
	const FVector2f Extent = InBounds.GetSize();

	const TSharedRef<FGeometryPrimitiveErase> Erase = MakeShared<FGeometryPrimitiveErase>();
	Erase->Origin = InBounds.Min;
	Erase->CellSize = FMath::Max(TargetCellSize, Extent.GetMax() / MaxCellsAlongAxis);
	Erase->Width = FMath::Max(FMath::CeilToInt(Extent.X / Erase->CellSize), 1);
	Erase->Height = FMath::Max(FMath::CeilToInt(Extent.Y / Erase->CellSize), 1);

	const int32 CellCount = Erase->Width * Erase->Height;

	// Earlier data over other cells can't be added to, so every eraser is read again
	const FGeometryPrimitiveErase* Earlier = InEarlier.Get();
	if (Earlier && (Earlier->Origin != Erase->Origin || Earlier->CellSize != Erase->CellSize || Earlier->Width != Erase->Width || Earlier->Height != Erase->Height))
	{
		Earlier = nullptr;
	}

	// The earlier cells keep their lists, and the new entries go after them
	TArray<int32> CellCounts;
	CellCounts.SetNumZeroed(CellCount);
	TBitArray<> IsCellErased(false, CellCount);
	if (Earlier)
	{
		for (int32 Cell = 0; Cell < CellCount; ++Cell)
		{
			if (Earlier->IsCellErased(Cell))
			{
				IsCellErased[Cell] = true;
			}
			else
			{
				CellCounts[Cell] = Earlier->GetCellEntries(Cell).Num();
			}
		}
	}

	const int32 FirstNewStroke = Earlier ? Earlier->Strokes.Num() : 0;
	Private::FNewEraseEntries New(*Erase, CellCounts, IsCellErased, FirstNewStroke, InSharedMeshes);
	New.AddErasers(InErasers, Earlier ? InNewEraserIndices : InEraserIndices, InBounds);

	if (!New.bChangesCells)
	{
		return Earlier ? InEarlier : nullptr;
	}

	// The new points go after the earlier ones
	TArray<FGeometryErasePoint>& Points = Erase->Points;
	const int32 FirstNewPoint = Earlier ? Earlier->Points.Num() : 0;
	Points.Reserve(FirstNewPoint + New.Points.Num());
	if (Earlier)
	{
		Points.Append(Earlier->Points);
	}
	Points.Append(New.Points);

	Erase->Strokes.Reserve(FirstNewStroke + New.Strokes.Num());
	if (Earlier)
	{
		Erase->Strokes.Append(Earlier->Strokes);
	}
	Erase->Strokes.Append(New.Strokes);

	// An erased cell needs no list
	Erase->CellStarts.SetNum(CellCount + 1);
	TArray<int32> NextEntries;
	NextEntries.SetNum(CellCount);
	int32 EntryCount = 0;
	for (int32 Cell = 0; Cell < CellCount; ++Cell)
	{
		const bool bErased = IsCellErased[Cell];
		Erase->CellStarts[Cell] = static_cast<uint32>(EntryCount) | (bErased ? FGeometryPrimitiveErase::ErasedCell : 0u);
		NextEntries[Cell] = EntryCount;
		EntryCount += bErased ? 0 : CellCounts[Cell];
	}
	Erase->CellStarts[CellCount] = static_cast<uint32>(EntryCount);

	Erase->Entries.SetNum(EntryCount);
	if (Earlier)
	{
		for (int32 Cell = 0; Cell < CellCount; ++Cell)
		{
			if (!IsCellErased[Cell])
			{
				for (const int32 Entry : Earlier->GetCellEntries(Cell))
				{
					Erase->Entries[NextEntries[Cell]++] = Entry;
				}
			}
		}
	}

	int32 FirstReachedCell = 0;
	for (int32 NewEntryIndex = 0; NewEntryIndex < New.Entries.Num(); ++NewEntryIndex)
	{
		// Only the entries that hold a point index count from the first new point
		int32 Entry = New.Entries[NewEntryIndex];
		if (FGeometryPrimitiveErase::GetEntryKind(Entry) != FGeometryPrimitiveErase::CoverEntry)
		{
			Entry += FirstNewPoint;
		}

		for (const int32 Cell : TConstArrayView<int32>(New.ReachedCells).Slice(FirstReachedCell, New.ReachedCellEnds[NewEntryIndex] - FirstReachedCell))
		{
			if (!IsCellErased[Cell])
			{
				Erase->Entries[NextEntries[Cell]++] = Entry;
			}
		}
		FirstReachedCell = New.ReachedCellEnds[NewEntryIndex];
	}

	// A cell that its entries cover together is erased too, and needs no list. Only the cells the new entries reach can have changed.
	TBitArray<> IsCellChecked(false, CellCount);
	bool bErasedTogether = false;
	for (const int32 Cell : New.ReachedCells)
	{
		if (!IsCellChecked[Cell] && !IsCellErased[Cell])
		{
			IsCellChecked[Cell] = true;
			const FVector2f CellMin = Erase->Origin + FVector2f(static_cast<float>(Cell % Erase->Width), static_cast<float>(Cell / Erase->Width)) * Erase->CellSize;
			const FVector2f Corners[4] = { CellMin, CellMin + FVector2f(Erase->CellSize, 0.f), CellMin + FVector2f(Erase->CellSize), CellMin + FVector2f(0.f, Erase->CellSize) };
			if (IsPolygonErased(*Erase, Cell, Corners))
			{
				IsCellErased[Cell] = true;
				bErasedTogether = true;
			}
		}
	}

	// Moves the remaining lists down over the dropped ones
	if (bErasedTogether)
	{
		int32 FirstEntry = 0;
		int32 NextEntry = 0;
		for (int32 Cell = 0; Cell < CellCount; ++Cell)
		{
			const int32 EndEntry = static_cast<int32>(Erase->CellStarts[Cell + 1] & ~FGeometryPrimitiveErase::ErasedCell);
			Erase->CellStarts[Cell] = static_cast<uint32>(NextEntry) | (IsCellErased[Cell] ? FGeometryPrimitiveErase::ErasedCell : 0u);
			for (int32 Entry = FirstEntry; Entry < EndEntry && !IsCellErased[Cell]; ++Entry)
			{
				Erase->Entries[NextEntry++] = Erase->Entries[Entry];
			}
			FirstEntry = EndEntry;
		}
		Erase->CellStarts[CellCount] = static_cast<uint32>(NextEntry);
		Erase->Entries.SetNum(NextEntry);
	}

	// Points that no cell lists an entry of are dropped. The points of a listed entry stay next to each other.
	TBitArray<> IsPointListed(false, Points.Num());
	for (const int32 Entry : Erase->Entries)
	{
		const int32 Kind = FGeometryPrimitiveErase::GetEntryKind(Entry);
		if (Kind == FGeometryPrimitiveErase::CoverEntry)
		{
			continue;
		}

		const int32 Start = FGeometryPrimitiveErase::GetEntryIndex(Entry);
		const int32 PointCount = Kind == FGeometryPrimitiveErase::TriangleEntry ? 3 : 2;
		for (int32 Offset = 0; Offset < PointCount; ++Offset)
		{
			IsPointListed[Start + Offset] = true;
		}
	}

	TArray<int32> ListedPointIndices;
	ListedPointIndices.SetNum(Points.Num());
	int32 ListedPointCount = 0;
	for (int32 PointIndex = 0; PointIndex < Points.Num(); ++PointIndex)
	{
		ListedPointIndices[PointIndex] = ListedPointCount;
		if (IsPointListed[PointIndex])
		{
			Points[ListedPointCount++] = Points[PointIndex];
		}
	}
	Points.SetNum(ListedPointCount);

	// Strokes that no point or cover entry uses are removed too. Then the data has the same strokes whether it was built all at once or step by step, though their order can differ.
	TBitArray<> IsStrokeUsed(false, Erase->Strokes.Num());
	for (const FGeometryErasePoint& Point : Points)
	{
		IsStrokeUsed[Point.Stroke] = true;
	}
	for (const int32 Entry : Erase->Entries)
	{
		if (FGeometryPrimitiveErase::GetEntryKind(Entry) == FGeometryPrimitiveErase::CoverEntry)
		{
			IsStrokeUsed[FGeometryPrimitiveErase::GetEntryIndex(Entry)] = true;
		}
	}

	TArray<int32> KeptStrokeIndices;
	TArray<FEraserTip> KeptStrokes;

	KeptStrokeIndices.Init(INDEX_NONE, Erase->Strokes.Num());
	KeptStrokes.Reserve(Erase->Strokes.Num());

	for (int32 StrokeIndex = 0; StrokeIndex < Erase->Strokes.Num(); ++StrokeIndex)
	{
		if (IsStrokeUsed[StrokeIndex])
		{
			KeptStrokeIndices[StrokeIndex] = KeptStrokes.Add(Erase->Strokes[StrokeIndex]);
		}
	}

	for (FGeometryErasePoint& Point : Points)
	{
		Point.Stroke = KeptStrokeIndices[Point.Stroke];
	}

	for (int32& Entry : Erase->Entries)
	{
		const int32 Kind = FGeometryPrimitiveErase::GetEntryKind(Entry);
		const int32 Index = FGeometryPrimitiveErase::GetEntryIndex(Entry);
		Entry = Kind | (Kind == FGeometryPrimitiveErase::CoverEntry ? KeptStrokeIndices[Index] : ListedPointIndices[Index]);
	}

	Erase->Strokes = MoveTemp(KeptStrokes);
	return Erase;
}

void BuildEraseArea(FEraseArea& OutArea, const FDoodleScene& InShapes, const FViewTransform& InViewTransform)
{
	OutArea = FEraseArea();
	OutArea.BrushPaths.Reserve(InShapes.Lines.Num() + InShapes.Lassos.Num() + InShapes.Ellipses.Num() + InShapes.Triangles.Num());
	OutArea.Boxes.Reserve(InShapes.Rectangles.Num());

	auto AddMesh = [&OutArea](FEraseAreaMesh&& InMesh)
		{
			OutArea.TriangleCorners.Reserve(OutArea.TriangleCorners.Num() + InMesh.Triangles.Num() * 3);
			for (const FGeometryPrimitiveMesh::FTriangle& Triangle : InMesh.Triangles)
			{
				OutArea.TriangleCorners.Add(InMesh.Vertices[Triangle.A]);
				OutArea.TriangleCorners.Add(InMesh.Vertices[Triangle.B]);
				OutArea.TriangleCorners.Add(InMesh.Vertices[Triangle.C]);
			}

			if (!InMesh.BrushPath.IsEmpty())
			{
				OutArea.BrushPaths.Add(MoveTemp(InMesh.BrushPath));
			}
		};

	// Each shape is placed by its own offset
	auto GetPlacedPoints = [](TConstArrayView<FVector2f> InPoints, FVector2f InOffset)
		{
			TArray<FVector2f> Points(InPoints);
			for (FVector2f& Point : Points)
			{
				Point += InOffset;
			}
			return Points;
		};

	// Shapes with no length or area erase nothing
	const FDoodleLines& Lines = InShapes.Lines;
	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		const TConstArrayView<FVector2f> Points = Lines.GetPoints(Index);
		if (!HasLineLength(Points))
		{
			continue;
		}

		OutArea.BrushPaths.Add(GetPlacedPoints(Points, Lines.GetOffsets()[Index]));
	}

	// The preview and the hit test use the same lasso points as the erasers that a commit adds
	const FDoodleLassos& Lassos = InShapes.Lassos;
	TArray<FVector2f> LassoPoints;
	for (int32 Index = 0; Index < Lassos.Num(); ++Index)
	{
		GetLassoEraserPoints(LassoPoints, Lassos, Index);
		FEraseAreaMesh Mesh;
		Private::BuildLassoAreaMesh(Mesh, LassoPoints);
		AddMesh(MoveTemp(Mesh));
	}

	// Ellipse erasers are built in viewport space without the zoom, so each outline gets the points it has there
	const FVector2f GeometryScale = MakeGeometryTransform(InViewTransform).TransformVector(FVector2f::UnitVector);
	const FDoodleEllipses& Ellipses = InShapes.Ellipses;
	for (int32 Index = 0; Index < Ellipses.Num(); ++Index)
	{
		FEraseAreaMesh Mesh;
		Private::BuildEllipseAreaMesh(Mesh, Ellipses.GetCenters()[Index] + Ellipses.GetOffsets()[Index], Ellipses.GetRadii()[Index], GeometryScale);
		AddMesh(MoveTemp(Mesh));
	}

	const FDoodleRectangles& Rectangles = InShapes.Rectangles;
	for (int32 Index = 0; Index < Rectangles.Num(); ++Index)
	{
		const FVector2f Size = Rectangles.GetSizes()[Index];
		if (!HasRectangleArea(Size))
		{
			continue;
		}

		const FVector2f Point = Rectangles.GetPoints()[Index] + Rectangles.GetOffsets()[Index];
		const FVector2f OtherCorner = Point + Size;
		OutArea.Boxes.Add(FBox2f(FVector2f::Min(Point, OtherCorner), FVector2f::Max(Point, OtherCorner)));
	}

	const FDoodleTriangles& Triangles = InShapes.Triangles;
	for (int32 Index = 0; Index < Triangles.Num(); ++Index)
	{
		if (!HasTriangleArea(Triangles.GetPoints(Index)))
		{
			continue;
		}

		FEraseAreaMesh Mesh;
		Private::BuildConvexAreaMesh(Mesh, GetPlacedPoints(Triangles.GetPoints(Index), Triangles.GetOffsets()[Index]));
		AddMesh(MoveTemp(Mesh));
	}
}

bool IsPointErased(const FGeometryPrimitiveErase& InErase, FVector2f InPoint)
{
	const int32 CellIndex = InErase.GetCellIndex(InPoint);
	if (InErase.IsCellErased(CellIndex))
	{
		return true;
	}

	for (const int32 Entry : InErase.GetCellEntries(CellIndex))
	{
		// Only strokes at full opacity erase fully
		const int32 Stroke = InErase.GetEntryStroke(Entry);
		const float FullEraseScale = InErase.Strokes[Stroke].GetFullEraseScale();
		if (FullEraseScale < 0.f)
		{
			continue;
		}

		const int32 Kind = FGeometryPrimitiveErase::GetEntryKind(Entry);
		const int32 Start = FGeometryPrimitiveErase::GetEntryIndex(Entry);
		bool bErased = false;
		if (Kind == FGeometryPrimitiveErase::SegmentEntry)
		{
			const Private::FEraseSegmentProjection Projection = Private::ProjectOnEraseSegment(InErase.Points[Start], InErase.Points[Start + 1], InPoint);
			bErased = Projection.Distance <= Projection.Radius * FullEraseScale;
		}
		else if (Kind == FGeometryPrimitiveErase::TriangleEntry)
		{
			bErased = Private::IsPointInTriangle(InErase.Points[Start].Position, InErase.Points[Start + 1].Position, InErase.Points[Start + 2].Position, InPoint);
		}
		else if (Kind == FGeometryPrimitiveErase::BoxEntry)
		{
			// A box erases fully past its fade depth
			bErased = Private::GetBoxEdgeDistance(InErase.Points[Start].Position, InErase.Points[Start + 1].Position, InPoint) >= InErase.Points[Start].Radius;
		}

		if (bErased)
		{
			return true;
		}
	}
	return false;
}

float GetPointVisibility(const FGeometryPrimitiveErase& InErase, FVector2f InPoint)
{
	// Below half of one 8-bit step, more strokes can't change what is shown. Must match DoodleErase.ush.
	constexpr float MinVisibility = 0.5f * (1.f / 255.f);
	constexpr float MinRadius = 1e-4f;

	// A cell lists the entries of each stroke next to each other. A path fades as much as its closest segment.
	// A shape with a fill also has a path along its outline, and the one that fades more counts.
	// The fades of the strokes are multiplied. A stroke is applied when the next one starts. The loop starts with a stroke of no opacity, so applying it changes nothing.
	float Visibility = 1.f;
	int32 Stroke = INDEX_NONE;
	float Fraction = 0.f;
	float AreaVisibility = 1.f;

	FEraserTip Tip;
	Tip.Opacity = 0.f;

	auto GetCurrentStrokeVisibility = [&Fraction, &AreaVisibility, &Tip]()
		{
			return FMath::Min(AreaVisibility, Private::GetStrokeVisibility(Fraction, Tip));
		};

	for (const int32 Entry : InErase.GetCellEntries(InErase.GetCellIndex(InPoint)))
	{
		if (Visibility < MinVisibility)
		{
			break;
		}

		const int32 EntryStroke = InErase.GetEntryStroke(Entry);
		const FEraserTip& EntryTip = InErase.Strokes[EntryStroke];
		if (EntryTip.IsHard())
		{
			continue;
		}

		if (EntryStroke != Stroke)
		{
			Visibility *= GetCurrentStrokeVisibility();
			Stroke = EntryStroke;
			Tip = EntryTip;
			Fraction = TNumericLimits<float>::Max();
			AreaVisibility = 1.f;
		}

		const int32 Kind = FGeometryPrimitiveErase::GetEntryKind(Entry);
		const int32 Start = FGeometryPrimitiveErase::GetEntryIndex(Entry);
		if (Kind == FGeometryPrimitiveErase::SegmentEntry)
		{
			const Private::FEraseSegmentProjection Projection = Private::ProjectOnEraseSegment(InErase.Points[Start], InErase.Points[Start + 1], InPoint);
			Fraction = FMath::Min(Fraction, Projection.Distance / FMath::Max(Projection.Radius, MinRadius));
		}
		else if (Kind == FGeometryPrimitiveErase::BoxEntry)
		{
			const float EdgeDistance = Private::GetBoxEdgeDistance(InErase.Points[Start].Position, InErase.Points[Start + 1].Position, InPoint);
			AreaVisibility = FMath::Min(AreaVisibility, Private::GetBoxVisibility(EdgeDistance, InErase.Points[Start].Radius, Tip.Opacity));
		}
		else
		{
			const bool bInside = Kind == FGeometryPrimitiveErase::CoverEntry
				|| Private::IsPointInTriangle(InErase.Points[Start].Position, InErase.Points[Start + 1].Position, InErase.Points[Start + 2].Position, InPoint);

			if (bInside)
			{
				AreaVisibility = FMath::Min(AreaVisibility, 1.f - Tip.Opacity);
			}
		}
	}

	return Visibility * GetCurrentStrokeVisibility();
}

bool IsPolygonErased(const FGeometryPrimitiveErase& InErase, int32 InCellIndex, TConstArrayView<FVector2f> InPolygon)
{
	if (InErase.IsCellErased(InCellIndex))
	{
		return true;
	}

	// Only strokes at full opacity erase fully. A path erases fully out to its radius times its hardness.
	const TConstArrayView<int32> Entries = InErase.GetCellEntries(InCellIndex);

	TArray<Private::FFullEraseSegment, TInlineAllocator<32>> Segments;
	Segments.Reserve(Entries.Num());

	TArray<Private::FFullEraseArea, TInlineAllocator<2>> Areas;

	for (const int32 Entry : Entries)
	{
		const int32 Kind = FGeometryPrimitiveErase::GetEntryKind(Entry);
		const int32 Stroke = InErase.GetEntryStroke(Entry);
		const float FullEraseScale = InErase.Strokes[Stroke].GetFullEraseScale();
		if (FullEraseScale < 0.f)
		{
			continue;
		}

		const int32 Start = FGeometryPrimitiveErase::GetEntryIndex(Entry);
		if (Kind == FGeometryPrimitiveErase::SegmentEntry)
		{
			Private::FFullEraseSegment Segment
				{
					.Start = InErase.Points[Start],
					.End = InErase.Points[Start + 1]
				};

			Segment.Start.Radius *= FullEraseScale;
			Segment.End.Radius *= FullEraseScale;
			Segments.Add(Segment);
			continue;
		}

		// The entries of one stroke are next to each other
		if (Areas.IsEmpty() || Areas.Last().Stroke != Stroke)
		{
			Areas.AddDefaulted_GetRef().Stroke = Stroke;
		}

		Private::FFullEraseArea& Area = Areas.Last();
		if (Kind == FGeometryPrimitiveErase::TriangleEntry)
		{
			Area.Corners.Add(InErase.Points[Start].Position);
			Area.Corners.Add(InErase.Points[Start + 1].Position);
			Area.Corners.Add(InErase.Points[Start + 2].Position);
		}
		else
		{
			// A box erases fully inside a smaller box, inset by its fade depth. That box is added as two triangles.
			const FVector2f Min = InErase.Points[Start].Position + InErase.Points[Start].Radius;
			const FVector2f Max = InErase.Points[Start + 1].Position - InErase.Points[Start].Radius;
			if (Min.X < Max.X && Min.Y < Max.Y)
			{
				const FVector2f MinMax(Min.X, Max.Y);
				const FVector2f MaxMin(Max.X, Min.Y);
				Area.Corners.Append({ Min, MaxMin, Max, Min, Max, MinMax });
			}
		}
	}

	for (Private::FFullEraseArea& Area : Areas)
	{
		Area.FindOutlineEdges();
	}

	// Gaps narrower than about three times this can be missed. It is a tiny part of a cell.
	const float MinPartSize = InErase.CellSize * 0.0005f;
	return Private::IsPolygonErasedByStrokes(Segments, Areas, InPolygon, MinPartSize);
}

} // UE::Doodle
