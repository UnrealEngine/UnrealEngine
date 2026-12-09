// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "DoodleEraserDesc.h"
#include "DoodleEraserPlacement.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"
#include "DoodleRectangleEraser.generated.h"

#define UE_API DOODLE_API

namespace UE::Doodle
{

struct FDoodleErasers;

/**
 * Struct of arrays of rectangle erasers. Each eraser erases a filled rectangle from the primitives it is placed on.
 * Each array (including the arrays in Descs) has one element per eraser. The arrays in Placements have one element per placement.
 */
USTRUCT()
struct FDoodleRectangleErasers
#if CPP
	: public TEraserDescsProvider<FDoodleRectangleErasers>
	, public TEraserPlacementsProvider<FDoodleRectangleErasers>
#endif
{
	GENERATED_BODY()

	int32 Num() const
	{
		return Points.Num();
	}

	TConstArrayView<FVector2f> GetPoints() const
	{
		return Points;
	}
	TArrayView<FVector2f> GetPointsMutable()
	{
		return Points;
	}

	TConstArrayView<FVector2f> GetSizes() const
	{
		return Sizes;
	}
	TArrayView<FVector2f> GetSizesMutable()
	{
		return Sizes;
	}

	/** Adds an eraser of the given rectangle, with the given id and style, and returns its index. The point is in view box space. */
	UE_API int32 AddEraser(const FGuid& InId, FVector2f InPoint, FVector2f InSize, const FEraserStyle& InStyle);

	/** Adds a placement of the eraser at the given index on the primitive with the given id and offset */
	UE_API void AddPlacement(int32 InEraserIndex, const FGuid& InPrimitiveId, FVector2f InPrimitiveOffset);

	/** Reserves room for the given total numbers of erasers and placements */
	UE_API void Reserve(int32 InNum, int32 InPlacementNum);

	UE_API void Append(FDoodleRectangleErasers&& InOther);

	/** Removes the placements at the given sorted indices, and the erasers that no placement uses anymore */
	UE_API void Remove(TConstArrayView<int32> InPlacementIndices);

	/** Returns the number of bytes allocated by the arrays of the erasers */
	UE_API SIZE_T GetAllocatedSize() const;

private:
	bool EnsureValidNum() const;
	void Empty();

	/** Corners the rectangles start at, in view box space */
	UPROPERTY()
	TArray<FVector2f> Points;

	/** Sizes of the rectangles from their corner */
	UPROPERTY()
	TArray<FVector2f> Sizes;

	/** Ids and styles of the erasers */
	UPROPERTY()
	FDoodleEraserDescs Descs;

	/** Placements of the erasers on primitives */
	UPROPERTY()
	FDoodleEraserPlacements Placements;

	friend FDoodleErasers;
	friend TEraserDescsProvider<FDoodleRectangleErasers>;
	friend TEraserPlacementsProvider<FDoodleRectangleErasers>;
};

} // UE::Doodle

#undef UE_API
