// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainersFwd.h"
#include "DoodleStroke.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"
#include "DoodleEraser.generated.h"

#define UE_API DOODLE_API

namespace UE::Doodle
{

/** A path to erase from one primitive. See ErasePrimitives. */
struct FErasePath
{
	/** Id of the primitive to erase from */
	FGuid PrimitiveId;

	/** Points along the path, in the view box space of the scene */
	TArray<FVector2f> Points;

	/** Multiple of the eraser's width at each point: one per point, or empty for the eraser's width throughout */
	TArray<float> Scales;
};

/**
 * Struct of arrays of erasers. Each entry hides the area along a path of an eraser from one primitive.
 * Each array (including the arrays in Strokes) except the points and stroke scales has one element per entry.
 */
USTRUCT()
struct FDoodleErasers
#if CPP
	: public TStrokesProvider<FDoodleErasers>
#endif
{
	GENERATED_BODY()

	int32 Num() const
	{
		return Ids.Num();
	}

	TConstArrayView<FGuid> GetIds() const
	{
		return Ids;
	}

	TConstArrayView<FGuid> GetPrimitiveIds() const
	{
		return PrimitiveIds;
	}

	TConstArrayView<float> GetBrushSizes() const
	{
		return BrushSizes;
	}
	TArrayView<float> GetBrushSizesMutable()
	{
		return BrushSizes;
	}

	/** Adds an entry erasing the area along the given points from the given primitive, with the eraser of the given id and size */
	UE_API void AddEraser(const FGuid& InId, const FGuid& InPrimitiveId, TConstArrayView<FVector2f> InPoints, TConstArrayView<float> InScales, float InSize);

	/** Removes the entries of the given primitives. Returns true if any was removed. */
	UE_API bool RemoveErasers(const TSet<FGuid>& InPrimitiveIds);

	UE_API void Append(FDoodleErasers&& InOther);

	/** Returns the number of bytes allocated by the arrays of the erasers */
	UE_API SIZE_T GetAllocatedSize() const;

protected:
	bool EnsureValidNum() const;
	void Empty();

	/** Id of the eraser of each entry */
	UPROPERTY()
	TArray<FGuid> Ids;

	/** Id of the primitive each entry erases */
	UPROPERTY()
	TArray<FGuid> PrimitiveIds;

	/** Points of the entries, relative to their primitive's offset, and their stroke scales */
	UPROPERTY()
	FDoodleStrokes Strokes;

	/** Widths of the erasers in view box space */
	UPROPERTY()
	TArray<float> BrushSizes;

	friend TStrokesProvider<FDoodleErasers>;
};

} // UE::Doodle

#undef UE_API
