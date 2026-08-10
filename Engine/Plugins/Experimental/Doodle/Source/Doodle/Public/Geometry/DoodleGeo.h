// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DoodleView.h"
#include "Containers/ContainersFwd.h"
#include "HAL/Platform.h"
#include "Math/Color.h"
#include "Math/MathFwd.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

#define UE_API DOODLE_API

namespace UE::Doodle
{

struct FDoodleBrushStyles;

/**
 * What the counts of an FGeometrySize say about the geometry that gets built from them.
 * Ordered from weakest (least ideal) to strongest (most ideal).
 */
enum class EGeometrySizeBound : uint8
{
	/**
	 * The geometry size is an estimate and the geometry building may use less or more than this.
	 * This is the weakest bound, used when an exact or upper bound size cannot be known ahead of time.
	 */
	Estimate,
	/**
	 * The geometry size is an upper bound to what the geometry building logic will actually use.
	 * Used for complex shapes with a known upper bound.
	 */
	UpperBound,
	/**
	 * The returned geometry size is expected to match exactly to what is built.
	 * This is the strongest bound and should be used where possible.
	 */
	Exact,
};

/** Used to determine how many vertices and triangles the geometry will be using */
struct FGeometrySize
{
	int32 VertexCount = 0;
	int32 TriangleCount = 0;

	/** What the counts above mean about the geometry */
	EGeometrySizeBound Bound = EGeometrySizeBound::Exact;

	/** Adds the counts of another size to these, and takes the weaker bound of the two. */
	UE_API void Accumulate(const FGeometrySize& InOther);
};

/** Allows primitives to generate vertices and index buffers generically */
struct FGeometryBuilder
{
	/**
	 * Called to add a vertex for the geometry. Should only add one vertex and return the index for that vertex.
	 * Subsequent calls are required to return indices in increasing in order.
	 * e.g. If first call returns X, second call must return X + 1.
	 */
	TFunctionRef<int32(FVector2f Point, FLinearColor Color)> AddVertex;

	/** Called to add the triangle that comprises the 3 given indices */
	TFunctionRef<void(int32 Index0, int32 Index1, int32 Index2)> AddTriangle;
};

/** Additional options to build the geometry */
struct FGeometryOptions
{
	UE_API bool Equals(const FGeometryOptions& InOther) const;

	/** This is a preview / temporary scene (e.g. shapes drawings in progress)*/
	bool bPreview = false;
};

/**
 * Makes a version of view transform, but only with properties that affect geometry in a way that differs from transforming existing geometry.
 * E.g. moving or zooming the viewport only requires scaling and offsetting the existing generated geometry without building new geometry.
 */
UE_API FViewTransform MakeGeometryTransform(const FViewTransform& InViewTransform);

/** Hashes a span of points */
UE_API uint32 HashPoints(TConstArrayView<FVector2f> InPoints);

/** Hashes the brush style at the given index */
UE_API uint32 HashBrushStyle(const FDoodleBrushStyles& InBrushStyles, int32 InIndex);

/** Gets the number of vertices and triangles a single round cap of the given radius will need */
UE_API FGeometrySize GetRoundCapGeometrySize(float InRadius);

/**
 * Appends a semicircular round cap to a line geometry
 * @param InBuilder the builder to use for the geometry
 * @param InCenter the circle center (though only drawing half the circle)
 * @param InDirection the direction of the semicircle is facing (the direction from the flat edge to arc). Not required to be normalized.
 * @param InRadius the radius of the round cap (in line geometry, this should be half the brush size)
 * @param InColor the color to use
 */
UE_API void BuildRoundCapGeometry(const FGeometryBuilder& InBuilder, FVector2f InCenter, FVector2f InDirection, float InRadius, FLinearColor InColor);

/** Style a polyline is stroked with */
struct FPolylineStyle
{
	/** Color given to every vertex the stroke produces */
	FLinearColor Color = FLinearColor::White;

	/** Width of the stroke, centered on the polyline's points */
	float BrushSize = 0.f;
};

/** Gets the number of vertices and triangles stroking a polyline of the given point count will need */
UE_API FGeometrySize GetPolylineGeometrySize(int32 InPointCount, const FPolylineStyle& InStyle);

/**
 * Strokes a polyline into a triangle strip of the style's brush size, centered on the given points.
 *
 * Each point is offset along its own normal, so where the polyline turns tightly enough for those offsets to
 * cross the triangles overlap rather than resolving into a single outline. Callers that need the union of the
 * stroke, rather than the triangles that cover it, have to resolve that themselves.
 */
UE_API void BuildPolylineGeometry(const FGeometryBuilder& InBuilder, TConstArrayView<FVector2f> InPoints, const FPolylineStyle& InStyle);

/** Gets the fill color given a border color with a given alpha */
UE_API FLinearColor GetFillColor(const FLinearColor& InBorderColor, float InAlpha);

} // UE::Doodle

#undef UE_API
