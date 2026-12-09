// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DoodleView.h"
#include "Containers/ContainersFwd.h"
#include "HAL/Platform.h"
#include "Math/Color.h"
#include "Math/MathFwd.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

#define UE_API DOODLE_API

namespace UE::Doodle
{

struct FDoodleBrushStyles;
struct FDoodleStrokes;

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

/**
 * Lists all the available groups for a vertex.
 * Declared in the order a primitive has to build them.
 * @see FGeometryBuilder::SetVertexGroup
 */
enum class EVertexGroup : uint8
{
	Stroke,
	Fill,

	MAX,
};

/** Maps a vertex group to a particular color */
struct FVertexColors
{
	FLinearColor Stroke = FLinearColor::White;
	FLinearColor Fill = FLinearColor::Transparent;
};

/**
 * A stroke point and the disk around it. A stroke is the disks swept from each point to the next, with radius and opacity changing linearly.
 * A place takes the highest opacity of the disks that cover it.
 */
struct FGeometryStrokePoint
{
	FVector2f Position = FVector2f::ZeroVector;
	float Radius = 0.f;

	/** Opacity from 0 to 1. It multiplies the opacity of the stroke color. */
	float Opacity = 1.f;
};

/** Stroke points whose disks can cover the triangles at a vertex, as one range or as a list of ranges */
struct FGeometryStrokePointRange
{
	/** Most points in one range */
	static constexpr uint32 MaxCount = 127;

	/** Returns true if the range has no points and is not a list. A vertex with an empty range is not part of a stroke with opacities. */
	bool IsEmpty() const
	{
		return Count == 0 && !bIsList;
	}

	bool operator==(const FGeometryStrokePointRange& InOther) const = default;

	/** Index of the first point, or of the list */
	uint32 First : 24 = 0;

	/** Number of points */
	uint32 Count : 7 = 0;

	/** Indicates whether First is the index of a list of ranges */
	uint32 bIsList : 1 = 0;
};

/** Ranges of stroke points that a vertex takes together, stored one after another in the listed ranges */
struct FGeometryStrokePointRangeList
{
	/** Index of the first range */
	uint32 Start = 0;

	/** Number of ranges */
	uint32 Num = 0;
};

/** Receives the opacities of the strokes a primitive builds */
struct FGeometryStrokeOpacityBuilder
{
	/** Called to add a stroke point. Returns its index among the primitive's stroke points, one more than the last. */
	TFunctionRef<int32(const FGeometryStrokePoint& StrokePoint)> AddStrokePoint;

	/**
	 * Called to add the given ranges, none of which is a list. Returns the range that gives a vertex all of them. A single range comes back as it is.
	 * Each range has at most FGeometryStrokePointRange::MaxCount points.
	 */
	TFunctionRef<FGeometryStrokePointRange(TConstArrayView<FGeometryStrokePointRange> Ranges)> AddStrokePointRanges;

	/** Called to give the following vertices the given range, which is empty or comes from AddStrokePointRanges. Vertices get no range until it is called. */
	TFunctionRef<void(FGeometryStrokePointRange Range)> SetStrokePointRange;
};

/** Allows primitives to generate vertices and index buffers generically */
struct FGeometryBuilder
{
	/**
	 * Called to add a vertex for the geometry. Should only add one vertex and return the index for that vertex.
	 * Subsequent calls are required to return indices in increasing in order.
	 * e.g. If first call returns X, second call must return X + 1.
	 *
	 * The vertex joins the group SetVertexGroup last selected, EVertexGroup::Stroke until it is called.
	 */
	TFunctionRef<int32(FVector2f Point)> AddVertex;

	/**
	 * Called to put every AddVertex that follows into the given group, starting by default on EVertexGroup::Stroke.
	 * Only call SetVertexGroup to move forwards through the groups. Calling SetVertexGroup on an earlier group is not valid.
	 */
	TFunctionRef<void(EVertexGroup Group)> SetVertexGroup;

	/** Called to add the triangle that comprises the 3 given indices */
	TFunctionRef<void(int32 Index0, int32 Index1, int32 Index2)> AddTriangle;

	/** Receives the opacities of strokes. It is null for a builder that doesn't use them. */
	const FGeometryStrokeOpacityBuilder* StrokeOpacity = nullptr;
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

/** Hashes the parts of the brush style at the given index that the built geometry depends on. */
UE_API uint32 HashBrushGeometry(const FDoodleBrushStyles& InBrushStyles, int32 InIndex);

/** Hashes the points, stroke scales and stroke opacities of the stroke at the given index */
UE_API uint32 HashStroke(const FDoodleStrokes& InStrokes, int32 InIndex);

/** Gets the number of segments used to approximate a semicircle of the given radius. */
UE_API int32 GetSemiCircleSegmentCount(float InRadius);

/** Gets the number of vertices and triangles a round cap of the given radius adds when attached onto the existing vertices of the edge it caps */
UE_API FGeometrySize GetAttachedRoundCapGeometrySize(float InRadius);

/**
 * Appends a semicircular round cap onto the existing vertices ending the edge it caps.
 * @param InBuilder the builder to use for the geometry
 * @param InCenter the circle center (though only drawing half the circle)
 * @param InDirection the direction of the semicircle is facing (the direction from the flat edge to arc). Not required to be normalized.
 * @param InRadius the radius of the round cap (in line geometry, this should be half the brush size)
 * @param InArcStartVertex the vertex where the arc starts
 * @param InArcEndVertex the vertex where the arc ends
 */
UE_API void BuildRoundCapGeometry(const FGeometryBuilder& InBuilder, FVector2f InCenter, FVector2f InDirection, float InRadius, int32 InArcStartVertex, int32 InArcEndVertex);

/** Gets the fill color given a border color with a given alpha */
UE_API FLinearColor GetFillColor(const FLinearColor& InBorderColor, float InAlpha);

} // UE::Doodle

#undef UE_API
