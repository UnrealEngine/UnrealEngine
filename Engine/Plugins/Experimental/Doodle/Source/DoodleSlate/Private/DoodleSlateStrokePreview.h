// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "HAL/Platform.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Math/Vector2D.h"
#include "Templates/Function.h"

class FRDGBuilder;
class FRDGTexture;

namespace UE::Doodle
{

struct FSlateSceneDrawParams;

/** One point of the stroke preview, in the geometry space of the scene. Its layout matches what DoodleStrokePreview.usf reads. */
struct FSlateStrokePreviewPoint
{
	FVector2f Position = FVector2f::ZeroVector;
	float Radius = 0.f;
	float Opacity = 1.f;
};

/** One tile of the stroke preview. Its layout matches what DoodleStrokePreview.usf reads. */
struct FSlateStrokePreviewTile
{
	/** Tile coordinates */
	FIntPoint Cell = FIntPoint::ZeroValue;

	/** Index of the tile's first segment */
	uint32 FirstSegment = 0;

	/** Number of the tile's segments */
	uint32 SegmentCount = 0;

	/** Highest opacity of the tile's segments */
	float MaxOpacity = 0.f;
};

/** Data that a stroke preview pass draws */
struct FSlateStrokePreviewDraw
{
	/** Points of the stroke */
	TConstArrayView<FSlateStrokePreviewPoint> Points;

	/** Tiles that the stroke can change */
	TConstArrayView<FSlateStrokePreviewTile> Tiles;

	/** Index of the start point of each tile's segments, one tile after the other */
	TConstArrayView<uint32> TileSegments;

	/** Width of a tile, in geometry space */
	float TileSize = 1.f;

	/** Color of the stroke */
	FLinearColor Color = FLinearColor::White;
};

/**
 * Draws a stroke as its geometry would look. A change costs as much as the points that changed, however long the stroke is.
 * It is used only on the render thread.
 */
class FSlateStrokePreview
{
public:
	/** Replaces the points from the given index on, and sets the stroke's color and brush size. The brush size is in geometry space. */
	void UpdateStroke_RenderThread(int32 InFirstChangedPoint, TConstArrayView<FSlateStrokePreviewPoint> InPoints, const FLinearColor& InColor, float InBrushSize);

	/** Removes the stroke */
	void Clear_RenderThread();

	/** Returns true if there is a stroke to draw */
	bool HasStroke_RenderThread() const;

	/** Adds a pass drawing the stroke into the target, placed as the scene's geometry is placed by the draw params */
	void AddPass_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InTargetTexture, const FSlateSceneDrawParams& InDrawParams, float InDisplayGamma);

private:
	/** Returns the number of segments. A stroke of one point has one segment from that point to itself. */
	int32 GetSegmentCount() const;

	/** Calls the function with each tile that the segment can change, maybe more than once */
	void ForEachSegmentTile(int32 InSegment, TFunctionRef<void(const FIntPoint& InTile)> InFunction) const;

	/** Takes the segments from the given one on out of their tiles */
	void RemoveSegments(int32 InFirstSegment);

	/** Puts the segments from the given one on into their tiles */
	void AddSegments(int32 InFirstSegment);

	/** Puts every segment into new tiles for pixels of the given size, in geometry space */
	void PlaceTiles(float InPixelSize);

	/** Points of the stroke */
	TArray<FSlateStrokePreviewPoint> Points;

	/** Color of the stroke */
	FLinearColor Color = FLinearColor::White;

	/** Brush size of the stroke, in geometry space */
	float BrushSize = 0.f;

	/** Width of a tile, in geometry space */
	float TileSize = 1.f;

	/** Distance past a segment's disks within which it was put into tiles, in geometry space */
	float TileMargin = 0.f;

	/** Largest pixel size that the tiles hold every segment for, in geometry space. It is 0 while no segment is in a tile. */
	float PlacedPixelSize = 0.f;

	/** Segments that can change each tile, in order */
	TMap<FIntPoint, TArray<uint32>> SegmentsByTile;

	/** Tiles to draw, one for each tile with segments */
	TArray<FSlateStrokePreviewTile> DrawTiles;

	/** Segments of the tiles to draw, one tile after the other */
	TArray<uint32> DrawTileSegments;

	/** Indicates whether the tiles to draw match the current segments of each tile */
	bool bDrawTilesCurrent = false;
};

} // UE::Doodle
