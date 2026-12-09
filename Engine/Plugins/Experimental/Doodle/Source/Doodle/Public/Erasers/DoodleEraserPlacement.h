// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"
#include "DoodleEraserPlacement.generated.h"

#define UE_API DOODLE_API

namespace UE::Doodle
{

/**
 * Contains the placements of the erasers of one eraser container. Each placement applies one eraser to one primitive.
 * Each array has one element per placement.
 */
USTRUCT()
struct FDoodleEraserPlacements
{
	GENERATED_BODY()

	int32 Num() const
	{
		return EraserIndices.Num();
	}

	TConstArrayView<int32> GetEraserIndices() const
	{
		return EraserIndices;
	}

	TConstArrayView<FGuid> GetPrimitiveIds() const
	{
		return PrimitiveIds;
	}

	TConstArrayView<FVector2f> GetPrimitiveOffsets() const
	{
		return PrimitiveOffsets;
	}
	TArrayView<FVector2f> GetPrimitiveOffsetsMutable()
	{
		return PrimitiveOffsets;
	}

private:
	/** Adds a placement of the eraser at the given index on the primitive with the given id and offset */
	UE_API void AddPlacement(int32 InEraserIndex, const FGuid& InPrimitiveId, FVector2f InPrimitiveOffset);

	/** Reserves room for the given total number of placements */
	UE_API void ReservePlacements(int32 InNum);

	/** Appends other placements to these. Their eraser indices are moved up by the given number. */
	UE_API void AppendPlacements(FDoodleEraserPlacements&& InOther, int32 InEraserIndexOffset);

	/**
	 * Removes the placements at the given sorted indices, preserving the order of the remaining ones. Invalid indices are skipped.
	 * Gets the sorted indices of the erasers, out of the given number, that no placement uses anymore. The eraser indices of the remaining placements are changed to match the erasers left once those are removed.
	 */
	UE_API void RemovePlacements(TConstArrayView<int32> InSortedIndices, int32 InEraserCount, TArray<int32>& OutEraserIndicesToRemove);

	/** Shrinks the arrays in this structure */
	UE_API void ShrinkPlacements();

	/** Empties the arrays in this structure */
	UE_API void EmptyPlacements();

	/** Returns the number of bytes allocated by the arrays in this structure */
	UE_API SIZE_T GetPlacementsAllocatedSize() const;

	/** Returns whether every array has one element per placement */
	UE_API bool HasValidNum() const;

	/** Index of the eraser of each placement */
	UPROPERTY()
	TArray<int32> EraserIndices;

	/** Id of the primitive each placement erases from */
	UPROPERTY()
	TArray<FGuid> PrimitiveIds;

	/** Offset of each placement's primitive when it was erased, in view box space. An eraser's points minus this offset are relative to the primitive's offset. */
	UPROPERTY()
	TArray<FVector2f> PrimitiveOffsets;

	template<typename InErasers>
	friend struct TEraserPlacementsProvider;
};

/** Provides getters for the placements of an eraser container, and protected functions for safely manipulating the arrays in the FDoodleEraserPlacements struct */
template<typename InErasers>
struct TEraserPlacementsProvider
{
	const FDoodleEraserPlacements& GetPlacements() const
	{
		return static_cast<const InErasers*>(this)->Placements;
	}
	FDoodleEraserPlacements& GetPlacementsMutable()
	{
		return static_cast<InErasers*>(this)->Placements;
	}

protected:
	void AddPlacement(int32 InEraserIndex, const FGuid& InPrimitiveId, FVector2f InPrimitiveOffset)
	{
		GetPlacementsMutable().AddPlacement(InEraserIndex, InPrimitiveId, InPrimitiveOffset);
	}

	void ReservePlacements(int32 InNum)
	{
		GetPlacementsMutable().ReservePlacements(InNum);
	}

	void AppendPlacements(FDoodleEraserPlacements&& InOther, int32 InEraserIndexOffset)
	{
		GetPlacementsMutable().AppendPlacements(MoveTemp(InOther), InEraserIndexOffset);
	}

	void RemovePlacements(TConstArrayView<int32> InSortedIndices, TArray<int32>& OutEraserIndicesToRemove)
	{
		GetPlacementsMutable().RemovePlacements(InSortedIndices, static_cast<const InErasers*>(this)->Num(), OutEraserIndicesToRemove);
	}

	void ShrinkPlacements()
	{
		GetPlacementsMutable().ShrinkPlacements();
	}

	void EmptyPlacements()
	{
		GetPlacementsMutable().EmptyPlacements();
	}

	SIZE_T GetPlacementsAllocatedSize() const
	{
		return GetPlacements().GetPlacementsAllocatedSize();
	}

	bool HasValidPlacementNum() const
	{
		return GetPlacements().HasValidNum();
	}
};

} // UE::Doodle

#undef UE_API
