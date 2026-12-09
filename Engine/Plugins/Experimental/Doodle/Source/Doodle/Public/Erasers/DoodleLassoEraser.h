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
#include "DoodleLassoEraser.generated.h"

#define UE_API DOODLE_API

namespace UE::Doodle
{

struct FDoodleErasers;

/**
 * Struct of arrays of lasso erasers. Each eraser erases a filled lasso from the primitives it is placed on.
 * Each array in Descs has one element per eraser. 'Strokes' has the points of each eraser, without stroke scales.
 * The arrays in Placements have one element per placement.
 */
USTRUCT()
struct FDoodleLassoErasers
#if CPP
	: public TStrokesProvider<FDoodleLassoErasers>
	, public TEraserDescsProvider<FDoodleLassoErasers>
	, public TEraserPlacementsProvider<FDoodleLassoErasers>
#endif
{
	GENERATED_BODY()

	int32 Num() const
	{
		return Descs.Num();
	}

	/** Adds an eraser of the lasso along the given points, with the given id and style, and returns its index. The points are in view box space. */
	UE_API int32 AddEraser(const FGuid& InId, TConstArrayView<FVector2f> InPoints, const FEraserStyle& InStyle);

	/** Adds a placement of the eraser at the given index on the primitive with the given id and offset */
	UE_API void AddPlacement(int32 InEraserIndex, const FGuid& InPrimitiveId, FVector2f InPrimitiveOffset);

	/** Reserves room for the given total numbers of erasers, points and placements */
	UE_API void Reserve(int32 InNum, int32 InPointNum, int32 InPlacementNum);

	UE_API void Append(FDoodleLassoErasers&& InOther);

	/** Removes the placements at the given sorted indices, and the erasers that no placement uses anymore */
	UE_API void Remove(TConstArrayView<int32> InPlacementIndices);

	/** Returns the number of bytes allocated by the arrays of the erasers */
	UE_API SIZE_T GetAllocatedSize() const;

private:
	bool EnsureValidNum() const;
	void Empty();

	/** Points of the lassos, in view box space */
	UPROPERTY()
	FDoodleStrokes Strokes;

	/** Ids and styles of the erasers */
	UPROPERTY()
	FDoodleEraserDescs Descs;

	/** Placements of the erasers on primitives */
	UPROPERTY()
	FDoodleEraserPlacements Placements;

	friend TStrokesProvider<FDoodleLassoErasers>;
	friend FDoodleErasers;
	friend TEraserDescsProvider<FDoodleLassoErasers>;
	friend TEraserPlacementsProvider<FDoodleLassoErasers>;
};

} // UE::Doodle

#undef UE_API
