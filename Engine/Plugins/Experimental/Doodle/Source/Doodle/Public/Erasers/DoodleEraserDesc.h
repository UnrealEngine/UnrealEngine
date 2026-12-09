// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Misc/Guid.h"
#include "DoodleEraserDesc.generated.h"

#define UE_API DOODLE_API

namespace UE::Doodle
{

/** Opacity and hardness of an eraser */
struct FEraserTip
{
	/** Opacity that one stroke erases at most, from 0 to 1 */
	float Opacity = 1.f;

	/** Fraction of the radius that erases at full opacity, from 0 to 1. Past it, the opacity fades to nothing at the edge. */
	float Hardness = 1.f;

	/** Returns whether the tip erases fully, with a hard edge */
	UE_API bool IsHard() const;

	/** Gets the fraction of the radius that the tip erases fully. It is negative when the tip erases nothing fully. */
	UE_API float GetFullEraseScale() const;
};

/** Style of an eraser */
struct FEraserStyle
{
	/** Width at full pressure, in the view box space of the scene */
	float Size = 0.f;

	/** Opacity and hardness of the eraser */
	FEraserTip Tip;

	/** Gets the depth inside a box's edges over which the eraser fades in. It is zero at full hardness. */
	UE_API float GetBoxFadeDepth() const;
};

/** Contains the id and style of each eraser of one eraser container */
USTRUCT()
struct FDoodleEraserDescs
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

	TConstArrayView<float> GetBrushSizes() const
	{
		return BrushSizes;
	}
	TArrayView<float> GetBrushSizesMutable()
	{
		return BrushSizes;
	}

	/** Returns the style of the eraser at the given index */
	UE_API FEraserStyle GetStyle(int32 InIndex) const;

private:
	/** Adds the desc of an eraser with the given id and style */
	UE_API void AddDesc(const FGuid& InId, const FEraserStyle& InStyle);

	/** Reserves room for the given total number of erasers */
	UE_API void ReserveDescs(int32 InNum);

	/** Appends other eraser descs to this */
	UE_API void AppendDescs(FDoodleEraserDescs&& InOther);

	/** Removes the descs at the given sorted indices, preserving the order of the remaining elements. Invalid indices are skipped. */
	UE_API void RemoveDescs(TConstArrayView<int32> InSortedIndices);

	/** Shrinks the arrays in this structure */
	UE_API void ShrinkDescs();

	/** Empties the arrays in this struct */
	UE_API void EmptyDescs();

	/** Returns the number of bytes allocated by the arrays in this struct */
	UE_API SIZE_T GetDescsAllocatedSize() const;

	/** Replaces every desc with the given arrays. If the opacities or the hardnesses don't have one per eraser, they are all 1. */
	UE_API void ResetDescs(TArray<FGuid>&& InIds, TArray<float>&& InBrushSizes, TArray<float>&& InOpacities, TArray<float>&& InHardnesses);

	/** Returns whether every array has one element per eraser */
	UE_API bool HasValidNum() const;

	/** Id of each eraser */
	UPROPERTY()
	TArray<FGuid> Ids;

	/** Widths of the erasers in view box space */
	UPROPERTY()
	TArray<float> BrushSizes;

	/** Opacity of each eraser */
	UPROPERTY()
	TArray<float> Opacities;

	/** Fraction of each eraser's radius that erases at full opacity */
	UPROPERTY()
	TArray<float> Hardnesses;

	template<typename InErasers>
	friend struct TEraserDescsProvider;
};

/** Provides getters for the eraser descs, and protected functions for safely manipulating the arrays in the FDoodleEraserDescs struct */
template<typename InErasers>
struct TEraserDescsProvider
{
	const FDoodleEraserDescs& GetDescs() const
	{
		return static_cast<const InErasers*>(this)->Descs;
	}
	FDoodleEraserDescs& GetDescsMutable()
	{
		return static_cast<InErasers*>(this)->Descs;
	}

	TConstArrayView<FGuid> GetIds() const
	{
		return GetDescs().GetIds();
	}

	TConstArrayView<float> GetBrushSizes() const
	{
		return GetDescs().GetBrushSizes();
	}
	TArrayView<float> GetBrushSizesMutable()
	{
		return GetDescsMutable().GetBrushSizesMutable();
	}

	/** Returns the style of the eraser at the given index */
	FEraserStyle GetStyle(int32 InIndex) const
	{
		return GetDescs().GetStyle(InIndex);
	}

protected:
	void AddDesc(const FGuid& InId, const FEraserStyle& InStyle)
	{
		GetDescsMutable().AddDesc(InId, InStyle);
	}

	void ReserveDescs(int32 InNum)
	{
		GetDescsMutable().ReserveDescs(InNum);
	}

	void AppendDescs(FDoodleEraserDescs&& InOther)
	{
		GetDescsMutable().AppendDescs(MoveTemp(InOther));
	}

	void RemoveDescs(TConstArrayView<int32> InSortedIndices)
	{
		GetDescsMutable().RemoveDescs(InSortedIndices);
	}

	void ShrinkDescs()
	{
		GetDescsMutable().ShrinkDescs();
	}

	void EmptyDescs()
	{
		GetDescsMutable().EmptyDescs();
	}

	SIZE_T GetDescsAllocatedSize() const
	{
		return GetDescs().GetDescsAllocatedSize();
	}

	void ResetDescs(TArray<FGuid>&& InIds, TArray<float>&& InBrushSizes, TArray<float>&& InOpacities, TArray<float>&& InHardnesses)
	{
		GetDescsMutable().ResetDescs(MoveTemp(InIds), MoveTemp(InBrushSizes), MoveTemp(InOpacities), MoveTemp(InHardnesses));
	}

	bool HasValidDescNum() const
	{
		return GetDescs().HasValidNum();
	}
};

} // UE::Doodle

#undef UE_API
