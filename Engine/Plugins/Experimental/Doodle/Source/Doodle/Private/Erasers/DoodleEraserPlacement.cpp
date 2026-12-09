// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Erasers/DoodleEraserPlacement.h"
#include "Containers/BitArray.h"
#include "DoodleUtils.h"

namespace UE::Doodle
{

void FDoodleEraserPlacements::AddPlacement(int32 InEraserIndex, const FGuid& InPrimitiveId, FVector2f InPrimitiveOffset)
{
	EraserIndices.Add(InEraserIndex);
	PrimitiveIds.Add(InPrimitiveId);
	PrimitiveOffsets.Add(InPrimitiveOffset);
}

void FDoodleEraserPlacements::ReservePlacements(int32 InNum)
{
	EraserIndices.Reserve(InNum);
	PrimitiveIds.Reserve(InNum);
	PrimitiveOffsets.Reserve(InNum);
}

void FDoodleEraserPlacements::AppendPlacements(FDoodleEraserPlacements&& InOther, int32 InEraserIndexOffset)
{
	EraserIndices.Reserve(EraserIndices.Num() + InOther.EraserIndices.Num());
	for (const int32 EraserIndex : InOther.EraserIndices)
	{
		EraserIndices.Add(EraserIndex + InEraserIndexOffset);
	}

	PrimitiveIds.Append(MoveTemp(InOther.PrimitiveIds));
	PrimitiveOffsets.Append(MoveTemp(InOther.PrimitiveOffsets));
}

void FDoodleEraserPlacements::RemovePlacements(TConstArrayView<int32> InSortedIndices, int32 InEraserCount, TArray<int32>& OutEraserIndicesToRemove)
{
	RemoveGroupsSafe(EraserIndices, 1, InSortedIndices);
	RemoveGroupsSafe(PrimitiveIds, 1, InSortedIndices);
	RemoveGroupsSafe(PrimitiveOffsets, 1, InSortedIndices);

	TBitArray<> IsEraserPlaced(false, InEraserCount);
	for (const int32 EraserIndex : EraserIndices)
	{
		if (IsEraserPlaced.IsValidIndex(EraserIndex))
		{
			IsEraserPlaced[EraserIndex] = true;
		}
	}

	OutEraserIndicesToRemove.Reset();
	const int32 PlacedEraserCount = IsEraserPlaced.CountSetBits();
	if (PlacedEraserCount == InEraserCount)
	{
		return;
	}
	OutEraserIndicesToRemove.Reserve(InEraserCount - PlacedEraserCount);

	// Each eraser left moves down by the number of erasers removed before it
	TArray<int32> KeptEraserIndices;
	KeptEraserIndices.SetNum(InEraserCount);
	int32 KeptEraserCount = 0;
	for (int32 EraserIndex = 0; EraserIndex < InEraserCount; ++EraserIndex)
	{
		KeptEraserIndices[EraserIndex] = KeptEraserCount;
		if (IsEraserPlaced[EraserIndex])
		{
			++KeptEraserCount;
		}
		else
		{
			OutEraserIndicesToRemove.Add(EraserIndex);
		}
	}

	for (int32& EraserIndex : EraserIndices)
	{
		if (KeptEraserIndices.IsValidIndex(EraserIndex))
		{
			EraserIndex = KeptEraserIndices[EraserIndex];
		}
	}
}

void FDoodleEraserPlacements::ShrinkPlacements()
{
	EraserIndices.Shrink();
	PrimitiveIds.Shrink();
	PrimitiveOffsets.Shrink();
}

void FDoodleEraserPlacements::EmptyPlacements()
{
	EraserIndices.Empty();
	PrimitiveIds.Empty();
	PrimitiveOffsets.Empty();
}

SIZE_T FDoodleEraserPlacements::GetPlacementsAllocatedSize() const
{
	return EraserIndices.GetAllocatedSize()
		+ PrimitiveIds.GetAllocatedSize()
		+ PrimitiveOffsets.GetAllocatedSize();
}

bool FDoodleEraserPlacements::HasValidNum() const
{
	return Num() == PrimitiveIds.Num()
		&& Num() == PrimitiveOffsets.Num();
}

} // UE::Doodle
