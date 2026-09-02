// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "DoodleBrushStyle.h"
#include "DoodlePrimitive.h"
#include "DoodleSceneTransform.h"
#include "Math/Vector2D.h"
#include "DoodleFreeLine.generated.h"

#define UE_API DOODLE_API

namespace UE::Doodle
{

/** Mirrors the composition of a free line in FDoodleFreeLines. Only used when adding. */
struct FFreeLine
{
	/** Points in the free line in local view box space */
	TArray<FVector2f> Points;

	/** Brush style (size, color, etc.) of the free line */
	FBrushStyle BrushStyle;

	/** Common data of the primitive */
	FPrimitiveDesc Desc;

	/** Scene transform of the primitive, applied to its geometry rather than baked into it */
	FPrimitiveSceneTransform SceneTransform;
};

/**
 * Struct of arrays of free line data.
 * Each array (including the arrays in BrushStyles, Descs and SceneTransforms) except 'Points' have the same number of elements,
 * where a line is composed by an entry at a given index of each array.
 * 'Points' will contain all the points of all lines, where the range of points for a line is determined by the index of the line in 'PointRanges'.
 */
USTRUCT()
struct FDoodleFreeLines
#if CPP
	: public TBrushStylesProvider<FDoodleFreeLines>
	, public TPrimitiveDescsProvider<FDoodleFreeLines>
	, public TSceneTransformsProvider<FDoodleFreeLines>
#endif
{
	GENERATED_BODY()

	int32 Num() const
	{
		return PointRanges.Num();
	}

	TConstArrayView<int32> GetPointRanges() const
	{
		return PointRanges;
	}
	TArrayView<int32> GetPointRangesMutable()
	{
		return PointRanges;
	}

	TConstArrayView<FVector2f> GetAllPoints() const
	{
		return Points;
	}
	TArrayView<FVector2f> GetAllPointsMutable()
	{
		return Points;
	}

	UE_API TConstArrayView<FVector2f> GetPoints(int32 InIndex) const;
	UE_API TArrayView<FVector2f> GetPointsMutable(int32 InIndex);

	/** Adds a free line with the given parameters. Returns the index to the added primitive */
	UE_API int32 AddFreeLine(FFreeLine InFreeLine);
	/** Adds free lines with the given parameters. Returns the index to the first added primitive, or INDEX_NONE if called with an empty array. */
	UE_API int32 AddFreeLines(const TArray<FFreeLine>& InFreeLines);
	/** Adds free lines with the given parameters. Returns the index to the first added primitive, or INDEX_NONE if called with an empty array. */
	UE_API int32 AddFreeLines(TArray<FFreeLine>&& InFreeLines);
	UE_API void Append(FDoodleFreeLines&& InOther);
	UE_API void Remove(TConstArrayView<int32> InIndices);

	/** Appends a single point to the free line at the given index */
	UE_INTERNAL UE_API void AddPoint(int32 InIndex, FVector2f InPoint);

	/** Replaces all points of the free line at the given index, resizing the point range as needed */
	UE_INTERNAL UE_API void SetPoints(int32 InIndex, TConstArrayView<FVector2f> InPoints);

protected:
	bool EnsureValidNum() const;
	void Empty();

	/**
	 * Indices to the starting points of the lines.
	 * The end range of the line is determined by the next element in this array.
	 * E.g. if the PointRanges are (0, 5, 9, 11) then the effective point ranges evaluate to:
	 * [0, 5), [5, 9), [9, 11), [11, PointsNum).
	 * These indices map to the 'Points' array.
	 */
	UPROPERTY()
	TArray<int32> PointRanges;

	/** All the points used by all the lines */
	UPROPERTY()
	TArray<FVector2f> Points;

	/** Brush styles (size, color, etc.) of the lines */
	UPROPERTY()
	FDoodleBrushStyles BrushStyles;

	/** Core data of the primitives */
	UPROPERTY()
	FDoodlePrimitiveDescs Descs;

	/** Scene transform data of the primitives */
	UPROPERTY()
	FDoodleSceneTransforms SceneTransforms;

	friend TBrushStylesProvider<FDoodleFreeLines>;
	friend TPrimitiveDescsProvider<FDoodleFreeLines>;
	friend TSceneTransformsProvider<FDoodleFreeLines>;
};

} // UE::Doodle

#undef UE_API
