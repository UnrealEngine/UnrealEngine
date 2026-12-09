// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "DoodleEraserDesc.h"
#include "DoodleEraserPlacement.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"
#include "DoodleLineEraser.generated.h"

#define UE_API DOODLE_API

namespace UE::Doodle
{

struct FDoodleErasers;

/**
 * Struct of arrays of straight line erasers. Each eraser erases a straight line from the primitives it is placed on.
 * Each array (including the arrays in Descs) except 'Points' has one element per eraser. 'Points' has the 2 points of each eraser.
 * The arrays in Placements have one element per placement.
 */
USTRUCT()
struct FDoodleLineErasers
#if CPP
	: public TEraserDescsProvider<FDoodleLineErasers>
	, public TEraserPlacementsProvider<FDoodleLineErasers>
#endif
{
	GENERATED_BODY()

	int32 Num() const
	{
		return Descs.Num();
	}

	TConstArrayView<FVector2f> GetAllPoints() const
	{
		return Points;
	}
	TArrayView<FVector2f> GetAllPointsMutable()
	{
		return Points;
	}

	/** Returns a view over the start and end of the line at the given index, or an empty view (with ensure) if out of range */
	UE_API TConstArrayView<FVector2f> GetPoints(int32 InIndex) const;

	/** Adds an eraser of the line between the given points, with the given id and style, and returns its index. The points are in view box space. */
	UE_API int32 AddEraser(const FGuid& InId, FVector2f InStart, FVector2f InEnd, const FEraserStyle& InStyle);

	/** Adds a placement of the eraser at the given index on the primitive with the given id and offset */
	UE_API void AddPlacement(int32 InEraserIndex, const FGuid& InPrimitiveId, FVector2f InPrimitiveOffset);

	/** Reserves room for the given total numbers of erasers and placements */
	UE_API void Reserve(int32 InNum, int32 InPlacementNum);

	UE_API void Append(FDoodleLineErasers&& InOther);

	/** Removes the placements at the given sorted indices, and the erasers that no placement uses anymore */
	UE_API void Remove(TConstArrayView<int32> InPlacementIndices);

	/** Returns the number of bytes allocated by the arrays of the erasers */
	UE_API SIZE_T GetAllocatedSize() const;

private:
	bool EnsureValidNum() const;
	void Empty();

	/** Points of the lines, in view box space. For a line N, Points[2*N] is the start and Points[2*N+1] is the end. */
	UPROPERTY()
	TArray<FVector2f> Points;

	/** Ids and styles of the erasers */
	UPROPERTY()
	FDoodleEraserDescs Descs;

	/** Placements of the erasers on primitives */
	UPROPERTY()
	FDoodleEraserPlacements Placements;

	friend FDoodleErasers;
	friend TEraserDescsProvider<FDoodleLineErasers>;
	friend TEraserPlacementsProvider<FDoodleLineErasers>;
};

} // UE::Doodle

#undef UE_API
