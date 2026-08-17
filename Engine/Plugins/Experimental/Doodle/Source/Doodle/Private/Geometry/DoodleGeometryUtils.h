// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Curve/GeneralPolygon2.h"
#include "Geometry/DoodleGeo.h"
#include "Math/Color.h"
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

/**
 * Builds a geometry that 'thickens' the given points in a path.
 * @param InPoints the points forming the path to thicken
 * @param InThickness the amount of thickness to apply
 * @param bInClosedPath whether the points should be in a closed loop. If false, the open ends will have round end caps
 * @param OutPolygons the resulting polygons.
 * @return true if the offset succeeded.
 */
bool OffsetPath(TConstArrayView<FVector2f> InPoints, double InThickness, bool bInClosedPath, TArray<Geometry::FGeneralPolygon2d>& OutPolygons);

/** Triangulates the given polygons and adds the result to the geometry. */
void AddPolygonsGeometry(const FGeometryBuilder& InBuilder, TConstArrayView<Geometry::FGeneralPolygon2d> InPolygons, const FLinearColor& InColor, int32 InPrimitiveIndex, const TCHAR* InDebugName);

/** Style a polyline is stroked with */
struct FPolylineStyle
{
	/** Color given to every vertex the stroke produces */
	FLinearColor Color = FLinearColor::White;
	/** Width of the stroke, centered on the polyline's points */
	float BrushSize = 0.f;
};
/**
 * Gets the number of vertices and triangles stroking a polyline of the given point count will need.
 * Exact up to two points. Beyond that an upper bound, as each join's arc scales with how far it turns.
 */
FGeometrySize GetPolylineGeometrySize(int32 InPointCount, const FPolylineStyle& InStyle);

/** Strokes a polyline into quads of the style's brush size, centered on the given points. It returns geometry with overlapping quads so resolving these overlaps needs to be done separately. */
void BuildPolylineGeometry(const FGeometryBuilder& InBuilder, TConstArrayView<FVector2f> InPoints, const FPolylineStyle& InStyle);

} // UE::Doodle
