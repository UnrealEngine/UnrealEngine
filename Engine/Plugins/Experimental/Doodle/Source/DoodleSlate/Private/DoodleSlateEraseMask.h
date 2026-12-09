// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Erasers/DoodleEraserDesc.h"
#include "HAL/Platform.h"
#include "Math/IntPoint.h"
#include "Math/Vector2D.h"

class FRDGBuilder;
class FRDGTexture;

namespace UE::Doodle
{

/** One point of a path, triangle or box that the erase mask hides. It is laid out as DoodleEraseMask.usf reads it. */
struct FSlateEraseMaskPoint
{
	FVector2f Position = FVector2f::ZeroVector;
	float Radius = 0.f;
};

/** Maps the erase mask's points to the pixels of the output it is drawn for */
struct FSlateEraseMaskPlacement
{
	bool operator==(const FSlateEraseMaskPlacement&) const = default;

	/** Scale of each axis of the points, applied before the offset */
	FVector2f PointScale = FVector2f::UnitVector;

	/** Offset of the points, in pixels */
	FVector2f PointOffset = FVector2f::ZeroVector;

	/** Scale of the radii */
	float RadiusScale = 1.f;
};

/** Hides the area around a path, or inside an area, in the scenes drawn with it, as erasing would. It is used only on the render thread. */
class FSlateEraseMask
{
public:
	/** Sets how the points map to the pixels of the output */
	void SetPlacement_RenderThread(const FSlateEraseMaskPlacement& InPlacement);

	/** Replaces the points of the path the mask hides from the given index on, and sets the path's style. The mask hides one path or one area. */
	void UpdatePath_RenderThread(int32 InFirstChangedPoint, TConstArrayView<FSlateEraseMaskPoint> InPoints, const FEraserStyle& InStyle);

	/**
	 * Replaces what the mask hides with an area, and sets the area's style. The mask hides the inside of the given triangles and boxes and the area around the given brush paths.
	 * Each triangle is three corners in a row. Each box is its min and then its max corner, and the radius of its min corner is its fade depth.
	 */
	void UpdateArea_RenderThread(TArray<FSlateEraseMaskPoint>&& InTriangleCorners, TArray<FSlateEraseMaskPoint>&& InBoxes, TArray<TArray<FSlateEraseMaskPoint>>&& InBrushPaths, const FEraserStyle& InStyle);

	/** Removes the path or the area */
	void Clear_RenderThread();

	/** Returns whether the path or the area is soft */
	bool IsSoft_RenderThread() const;

	/**
	 * Gets the mask texture for an output of the given size. Returns null when the mask hides nothing.
	 * Red is the distance to the edge of the fully hidden area. Green is how much the soft part leaves visible.
	 */
	FRDGTexture* GetTexture_RenderThread(FRDGBuilder& InGraphBuilder, FIntPoint InExtent);

private:
	/** Returns whether the mask hides anything */
	bool HidesAnything() const;

	/** Corners of the area's triangles, three in a row for each */
	TArray<FSlateEraseMaskPoint> TriangleCorners;

	/** Min and then max corner of each of the area's boxes */
	TArray<FSlateEraseMaskPoint> Boxes;

	/** Path that the mask hides the area around, or the brush paths of the area */
	TArray<TArray<FSlateEraseMaskPoint>> BrushPaths;

	/** How the points map to the pixels of the output */
	FSlateEraseMaskPlacement Placement;

	/** Style of the path or the area */
	FEraserStyle Style;
};

} // UE::Doodle
