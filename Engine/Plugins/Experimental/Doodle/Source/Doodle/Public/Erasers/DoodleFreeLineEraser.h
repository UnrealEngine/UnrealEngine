// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "DoodleEraserDesc.h"
#include "DoodleEraserPlacement.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"
#include "Primitives/DoodleStroke.h"
#include "DoodleFreeLineEraser.generated.h"

#define UE_API DOODLE_API

namespace UE::Doodle
{

struct FDoodleErasers;

/**
 * Struct of arrays of free line erasers. Each eraser erases the area along a path from the primitives it is placed on. Each placement erases with a run of the path's points.
 * Each array (including the arrays in Strokes and Descs) except the points and stroke scales has one element per eraser.
 * The arrays in Placements, PlacementFirstPoints and PlacementPointCounts have one element per placement.
 */
USTRUCT()
struct FDoodleFreeLineErasers
#if CPP
	: public TStrokesProvider<FDoodleFreeLineErasers>
	, public TEraserDescsProvider<FDoodleFreeLineErasers>
	, public TEraserPlacementsProvider<FDoodleFreeLineErasers>
#endif
{
	GENERATED_BODY()

	int32 Num() const
	{
		return Descs.Num();
	}

	/** Returns the points of the run that the placement at the given index erases with, in view box space, or an empty view (with ensure) if out of range */
	UE_API TConstArrayView<FVector2f> GetPlacementPoints(int32 InPlacementIndex) const;

	/** Returns the stroke scales of the run that the placement at the given index erases with. It is empty when the eraser has no stroke scales, and empty (with ensure) if out of range. */
	UE_API TConstArrayView<float> GetPlacementStrokeScales(int32 InPlacementIndex) const;

	/** Adds an eraser along the given points, with the given id and style, and returns its index. The points are in view box space. The scales are either one per point or empty. */
	UE_API int32 AddEraser(const FGuid& InId, TConstArrayView<FVector2f> InPoints, TConstArrayView<float> InScales, const FEraserStyle& InStyle);

	/** Adds a placement of the eraser at the given index on the primitive with the given id and offset. The placement uses the given run of the eraser's points. */
	UE_API void AddPlacement(int32 InEraserIndex, const FGuid& InPrimitiveId, FVector2f InPrimitiveOffset, int32 InFirstPoint, int32 InPointCount);

	/** Reserves room for the given total numbers of erasers, points and placements */
	UE_API void Reserve(int32 InNum, int32 InPointNum, int32 InPlacementNum);

	UE_API void Append(FDoodleFreeLineErasers&& InOther);

	/** Removes the placements at the given sorted indices, and the erasers that no placement uses anymore */
	UE_API void Remove(TConstArrayView<int32> InPlacementIndices);

	/** Returns the number of bytes allocated by the arrays of the erasers */
	UE_API SIZE_T GetAllocatedSize() const;

private:
	bool EnsureValidNum() const;
	void Empty();

	/** Returns whether every placement array has the given index */
	bool IsValidPlacementIndex(int32 InPlacementIndex) const;

	/**
	 * Replaces every eraser with the given strokes and descs. Each eraser gets one placement on its primitive, with no offset and all of its points.
	 * If the opacities or the hardnesses don't have one per eraser, they are all 1.
	 */
	void ResetErasers(FDoodleStrokes&& InStrokes, TArray<FGuid>&& InIds, TConstArrayView<FGuid> InPrimitiveIds, TArray<float>&& InBrushSizes, TArray<float>&& InOpacities, TArray<float>&& InHardnesses);

	/** Points of the erasers, in view box space, and their stroke scales */
	UPROPERTY()
	FDoodleStrokes Strokes;

	/** Ids and styles of the erasers */
	UPROPERTY()
	FDoodleEraserDescs Descs;

	/** Placements of the erasers on primitives */
	UPROPERTY()
	FDoodleEraserPlacements Placements;

	/** Index of the first point of each placement's run in its eraser's points */
	UPROPERTY()
	TArray<int32> PlacementFirstPoints;

	/** Number of points in each placement's run */
	UPROPERTY()
	TArray<int32> PlacementPointCounts;

	friend FDoodleErasers;
	friend TStrokesProvider<FDoodleFreeLineErasers>;
	friend TEraserDescsProvider<FDoodleFreeLineErasers>;
	friend TEraserPlacementsProvider<FDoodleFreeLineErasers>;
};

} // UE::Doodle

#undef UE_API
