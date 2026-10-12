// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Curve/GeneralPolygon2.h"
#include "Geometry/DoodleGeo.h"
#include "Math/Vector2D.h"

namespace UE::Doodle
{

/**
 * Defines a limit on how many vertices/ steps a round join or cap may spend per radian for a turn
 * With this limit there's a better estimate of the amount of vertices the offset path might need.
 */
constexpr double OffsetMaxStepsPerRadian = 10.0;

/** Returns an estimate number of triangles a triangulation of the given number of vertices might need. */
int32 GetTriangulationTriangleCount(int32 InVertexCount);

/** Returns true if the given points form a valid path (i.e. not all the points are the same) */
bool HasValidPath(TConstArrayView<FVector2f> InPoints);

/** Style a polyline is stroked with */
struct FPolylineStyle
{
	/** Size of the stroke */
	float BrushSize = 0.f;

	/** Scale to use with BrushSize for each point. Must match stroke points, or be empty. If empty or mismatch, no scaling will be done on brush size. */
	TConstArrayView<float> StrokeScales;
};

/**
 * Builds geometry along a path by the given points. This path is thickened by the polyline style.
 * @param InPoints the points forming the path to thicken
 * @param InStyle how wide the stroke is (in general and per point, if specified)
 * @param bInClosedPath whether the points should be in a closed loop. If false, the open ends will have round end caps
 * @param OutPolygons the resulting polygons.
 * @return true if the offset succeeded.
 */
bool OffsetPath(TConstArrayView<FVector2f> InPoints, const FPolylineStyle& InStyle, bool bInClosedPath, TArray<Geometry::FGeneralPolygon2d>& OutPolygons);

/** Triangulates the given polygons and adds the result to the geometry. */
void AddPolygonsGeometry(const FGeometryBuilder& InBuilder, TConstArrayView<Geometry::FGeneralPolygon2d> InPolygons, EVertexGroup InGroup, int32 InPrimitiveIndex, const TCHAR* InDebugName);

/**
 * Gets the number of vertices and triangles stroking a polyline of the given point count will need.
 * Exact up to two points of constant width. Otherwise an upper bound.
 */
FGeometrySize GetPolylineGeometrySize(int32 InPointCount, const FPolylineStyle& InStyle);

/**
 * Strokes a polyline into quads as wide as the style, centered on the given points. It returns geometry with overlapping quads so resolving these overlaps needs to be done separately.
 * Covers the same area OffsetPath outlines for the open path.
 */
void BuildPolylineGeometry(const FGeometryBuilder& InBuilder, TConstArrayView<FVector2f> InPoints, const FPolylineStyle& InStyle);

} // UE::Doodle
