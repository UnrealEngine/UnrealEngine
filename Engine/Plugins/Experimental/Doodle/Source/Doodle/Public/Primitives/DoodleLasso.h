// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "DoodleBrushStyle.h"
#include "DoodlePrimitive.h"
#include "DoodleSceneTransform.h"
#include "Math/Vector2D.h"
#include "DoodleLasso.generated.h"

#define UE_API DOODLE_API

namespace UE::Doodle
{

/** Mirrors the composition of a lasso in FDoodleLassos. Only used when adding. */
struct FLasso
{
	/** Points in the lasso in local view box space */
	TArray<FVector2f> Points;

	/** Fill opacity of the lasso. If zero or negative, no fill will be applied. */
	float FillOpacity = 0.f;

	/** Brush style (size, color, etc.) of the lasso */
	FBrushStyle BrushStyle;

	/** Common data of the primitive */
	FPrimitiveDesc Desc;

	/** Scene transform of the primitive, applied to its geometry rather than baked into it */
	FPrimitiveSceneTransform SceneTransform;
};

/**
 * Struct of arrays of lasso data.
 * Each array (including the arrays in BrushStyles, Descs and SceneTransforms) except 'Points' have the same number of elements,
 * where a lasso is composed by an entry at a given index of each array.
 * 'Points' will contain all the points of all lassos, where the range of points for a lasso is determined by the index of the lasso in 'PointRanges'.
 */
USTRUCT()
struct FDoodleLassos
#if CPP
	: public TBrushStylesProvider<FDoodleLassos>
	, public TPrimitiveDescsProvider<FDoodleLassos>
	, public TSceneTransformsProvider<FDoodleLassos>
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

	TConstArrayView<float> GetFillOpacities() const
	{
		return FillOpacities;
	}
	TArrayView<float> GetFillOpacitiesMutable()
	{
		return FillOpacities;
	}

	UE_API TConstArrayView<FVector2f> GetPoints(int32 InIndex) const;
	UE_API TArrayView<FVector2f> GetPointsMutable(int32 InIndex);

	/** Adds a lasso with the given parameters. Returns the index to the added primitive */
	UE_API int32 AddLasso(FLasso InLasso);
	/** Adds lassos with the given parameters. Returns the index to the first added primitive, or INDEX_NONE if called with an empty array. */
	UE_API int32 AddLassos(const TArray<FLasso>& InLassos);
	/** Adds lassos with the given parameters. Returns the index to the first added primitive, or INDEX_NONE if called with an empty array. */
	UE_API int32 AddLassos(TArray<FLasso>&& InLassos);
	UE_API void Append(FDoodleLassos&& InOther);
	UE_API void Remove(TConstArrayView<int32> InIndices);

	/** Appends a single point to the lasso at the given index */
	UE_INTERNAL UE_API void AddPoint(int32 InIndex, FVector2f InPoint);

	/** Replaces all points of the lasso at the given index, resizing the point range as needed */
	UE_INTERNAL UE_API void SetPoints(int32 InIndex, TConstArrayView<FVector2f> InPoints);

protected:
	bool EnsureValidNum() const;
	void Empty();

	/**
	 * Indices to the starting points of the lassos.
	 * The end range of the lasso is determined by the next element in this array.
	 * E.g. if the PointRanges are (0, 5, 9, 11) then the effective point ranges evaluate to:
	 * [0, 5), [5, 9), [9, 11), [11, PointsNum).
	 * These indices map to the 'Points' array.
	 */
	UPROPERTY()
	TArray<int32> PointRanges;

	/** All the points used by all the lassos */
	UPROPERTY()
	TArray<FVector2f> Points;

	/** Fill opacities of the lassos. 0 or negative opacity disables fill. */
	UPROPERTY()
	TArray<float> FillOpacities;

	/** Brush styles (size, color, etc.) of the lassos */
	UPROPERTY()
	FDoodleBrushStyles BrushStyles;

	/** Core data of the primitives */
	UPROPERTY()
	FDoodlePrimitiveDescs Descs;

	/** Scene transform data of the primitives */
	UPROPERTY()
	FDoodleSceneTransforms SceneTransforms;

	friend TBrushStylesProvider<FDoodleLassos>;
	friend TPrimitiveDescsProvider<FDoodleLassos>;
	friend TSceneTransformsProvider<FDoodleLassos>;
};

} // UE::Doodle

#undef UE_API
