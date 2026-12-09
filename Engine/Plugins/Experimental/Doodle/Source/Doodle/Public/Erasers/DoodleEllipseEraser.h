// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "DoodleEraserDesc.h"
#include "DoodleEraserPlacement.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"
#include "DoodleEllipseEraser.generated.h"

#define UE_API DOODLE_API

namespace UE::Doodle
{

struct FDoodleErasers;

/**
 * Struct of arrays of ellipse erasers. Each eraser erases a filled ellipse from the primitives it is placed on.
 * Each array (including the arrays in Descs) has one element per eraser. The arrays in Placements have one element per placement.
 */
USTRUCT()
struct FDoodleEllipseErasers
#if CPP
	: public TEraserDescsProvider<FDoodleEllipseErasers>
	, public TEraserPlacementsProvider<FDoodleEllipseErasers>
#endif
{
	GENERATED_BODY()

	int32 Num() const
	{
		return Centers.Num();
	}

	TConstArrayView<FVector2f> GetCenters() const
	{
		return Centers;
	}
	TArrayView<FVector2f> GetCentersMutable()
	{
		return Centers;
	}

	TConstArrayView<FVector2f> GetRadii() const
	{
		return Radii;
	}
	TArrayView<FVector2f> GetRadiiMutable()
	{
		return Radii;
	}

	/** Adds an eraser of the given ellipse, with the given id and style, and returns its index. The center is in view box space. */
	UE_API int32 AddEraser(const FGuid& InId, FVector2f InCenter, FVector2f InRadius, const FEraserStyle& InStyle);

	/** Adds a placement of the eraser at the given index on the primitive with the given id and offset */
	UE_API void AddPlacement(int32 InEraserIndex, const FGuid& InPrimitiveId, FVector2f InPrimitiveOffset);

	/** Reserves room for the given total numbers of erasers and placements */
	UE_API void Reserve(int32 InNum, int32 InPlacementNum);

	UE_API void Append(FDoodleEllipseErasers&& InOther);

	/** Removes the placements at the given sorted indices, and the erasers that no placement uses anymore */
	UE_API void Remove(TConstArrayView<int32> InPlacementIndices);

	/** Returns the number of bytes allocated by the arrays of the erasers */
	UE_API SIZE_T GetAllocatedSize() const;

private:
	bool EnsureValidNum() const;
	void Empty();

	/** Centers of the ellipses, in view box space */
	UPROPERTY()
	TArray<FVector2f> Centers;

	/** Radii of the ellipses */
	UPROPERTY()
	TArray<FVector2f> Radii;

	/** Ids and styles of the erasers */
	UPROPERTY()
	FDoodleEraserDescs Descs;

	/** Placements of the erasers on primitives */
	UPROPERTY()
	FDoodleEraserPlacements Placements;

	friend FDoodleErasers;
	friend TEraserDescsProvider<FDoodleEllipseErasers>;
	friend TEraserPlacementsProvider<FDoodleEllipseErasers>;
};

} // UE::Doodle

#undef UE_API
