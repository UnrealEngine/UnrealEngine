// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "DoodleBrushStyle.h"
#include "DoodlePrimitive.h"
#include "DoodleSceneTransform.h"
#include "Math/Vector2D.h"
#include "DoodleLine.generated.h"

#define UE_API DOODLE_API

namespace UE::Doodle
{

/** Mirrors the composition of a straight line in FDoodleLines. Only used when adding. */
struct FLine
{
	/** Start point of the line */
	FVector2f Start = FVector2f::ZeroVector;

	/** End point of the line */
	FVector2f End = FVector2f::ZeroVector;

	/** Brush style (size, color, etc.) of the line */
	FBrushStyle BrushStyle;

	/** Common data of the primitive */
	FPrimitiveDesc Desc;

	/** Scene transform of the primitive, applied to its geometry rather than baked into it */
	FPrimitiveSceneTransform SceneTransform;
};

/**
 * Struct of arrays of straight line data.
 * Each array (including the arrays in FDoodleBrushStyles, FDoodlePrimitiveDescs and FDoodleSceneTransforms) have the same number of elements, where a straight line is composed by an entry at a given index of each array.
 */
USTRUCT()
struct FDoodleLines
#if CPP
	: public TBrushStylesProvider<FDoodleLines>
	, public TPrimitiveDescsProvider<FDoodleLines>
	, public TSceneTransformsProvider<FDoodleLines>
#endif
{
	GENERATED_BODY()

	UE_API void AddLine(FLine InLine);
	UE_API void AddLines(TConstArrayView<FLine> InLines);
	UE_API void Append(FDoodleLines&& InOther);
	UE_API void Remove(TConstArrayView<int32> InIndices);

	int32 Num() const
	{
		return Starts.Num();
	}

	TConstArrayView<FVector2f> GetStarts() const
	{
		return Starts;
	}
	TArrayView<FVector2f> GetStartsMutable()
	{
		return Starts;
	}

	TConstArrayView<FVector2f> GetEnds() const
	{
		return Ends;
	}
	TArrayView<FVector2f> GetEndsMutable()
	{
		return Ends;
	}

protected:
	bool EnsureValidNum() const;
	void Empty();

	/** Start points of the lines in local view box space */
	UPROPERTY()
	TArray<FVector2f> Starts;

	/** End points of the lines in local view box space */
	UPROPERTY()
	TArray<FVector2f> Ends;

	/** Brush styles (size, color, etc.) of the lines */
	UPROPERTY()
	FDoodleBrushStyles BrushStyles;

	/** Core data of the primitives */
	UPROPERTY()
	FDoodlePrimitiveDescs Descs;

	/** Scene transform data of the primitives */
	UPROPERTY()
	FDoodleSceneTransforms SceneTransforms;

	friend TBrushStylesProvider<FDoodleLines>;
	friend TPrimitiveDescsProvider<FDoodleLines>;
	friend TSceneTransformsProvider<FDoodleLines>;
};

} // UE::Doodle

#undef UE_API
