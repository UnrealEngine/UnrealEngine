// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "DoodleBrushStyle.h"
#include "DoodlePrimitive.h"
#include "DoodleSceneTransform.h"
#include "Math/Vector2D.h"
#include "DoodleArrow.generated.h"

#define UE_API DOODLE_API

namespace UE::Doodle
{

UENUM()
enum class EDoodleArrowProperties : uint8
{
	None = 0,
	Bidirectional = 1 << 0,
};
ENUM_CLASS_FLAGS(EDoodleArrowProperties);

/** Mirrors the composition of an arrow in FDoodleArrows. Only used when adding. */
struct FArrow
{
	/** Start point of the arrow */
	FVector2f Start = FVector2f::ZeroVector;

	/** End point of the arrow */
	FVector2f End = FVector2f::ZeroVector;

	/** Arrow properties (e.g. if bidirectional) */
	EDoodleArrowProperties Properties = EDoodleArrowProperties::None;

	/** Brush style (size, color, etc.) of the arrow */
	FBrushStyle BrushStyle;

	/** Common data of the primitive */
	FPrimitiveDesc Desc;

	/** Scene transform of the primitive, applied to its geometry rather than baked into it */
	FPrimitiveSceneTransform SceneTransform;
};

/**
 * Struct of arrays of arrow data.
 * Each array (including the arrays in FDoodleBrushStyles, FDoodlePrimitiveDescs and FDoodleSceneTransforms) have the same number of elements, where an arrow is composed by an entry at a given index of each array.
 */
USTRUCT()
struct FDoodleArrows
#if CPP
	: public TBrushStylesProvider<FDoodleArrows>
	, public TPrimitiveDescsProvider<FDoodleArrows>
	, public TSceneTransformsProvider<FDoodleArrows>
#endif
{
	GENERATED_BODY()

	UE_API void AddArrow(FArrow InArrow);
	UE_API void AddArrows(TConstArrayView<FArrow> InArrows);
	UE_API void Append(FDoodleArrows&& InOther);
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

	TConstArrayView<EDoodleArrowProperties> GetProperties() const
	{
		return Properties;
	}
	TArrayView<EDoodleArrowProperties> GetPropertiesMutable()
	{
		return Properties;
	}

private:
	bool EnsureValidNum() const;
	void Empty();

	/** Start points of the arrows in local view box space */
	UPROPERTY()
	TArray<FVector2f> Starts;

	/** End points of the arrows in local view box space */
	UPROPERTY()
	TArray<FVector2f> Ends;

	/** Properties of the arrows */
	UPROPERTY()
	TArray<EDoodleArrowProperties> Properties;

	/** Brush styles (size, color, etc.) of the arrows */
	UPROPERTY()
	FDoodleBrushStyles BrushStyles;

	/** Core data of the primitives */
	UPROPERTY()
	FDoodlePrimitiveDescs Descs;

	/** Scene transform data of the primitives */
	UPROPERTY()
	FDoodleSceneTransforms SceneTransforms;

	friend TBrushStylesProvider<FDoodleArrows>;
	friend TPrimitiveDescsProvider<FDoodleArrows>;
	friend TSceneTransformsProvider<FDoodleArrows>;
};

} // UE::Doodle

#undef UE_API
