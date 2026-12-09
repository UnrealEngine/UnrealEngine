// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Erasers/DoodleLineEraser.h"
#include "Algo/IsSorted.h"
#include "DoodleUtils.h"

namespace UE::Doodle
{

TConstArrayView<FVector2f> FDoodleLineErasers::GetPoints(int32 InIndex) const
{
	return GetGroupedViewSafe(TConstArrayView<FVector2f>(Points), 2, InIndex);
}

int32 FDoodleLineErasers::AddEraser(const FGuid& InId, FVector2f InStart, FVector2f InEnd, const FEraserStyle& InStyle)
{
	EnsureValidNum();

	const int32 Index = Num();
	Points.Add(InStart);
	Points.Add(InEnd);
	AddDesc(InId, InStyle);
	return Index;
}

void FDoodleLineErasers::AddPlacement(int32 InEraserIndex, const FGuid& InPrimitiveId, FVector2f InPrimitiveOffset)
{
	EnsureValidNum();

	TEraserPlacementsProvider::AddPlacement(InEraserIndex, InPrimitiveId, InPrimitiveOffset);
}

void FDoodleLineErasers::Reserve(int32 InNum, int32 InPlacementNum)
{
	Points.Reserve(InNum * 2);
	ReserveDescs(InNum);
	ReservePlacements(InPlacementNum);
}

void FDoodleLineErasers::Append(FDoodleLineErasers&& InOther)
{
	if (this == &InOther)
	{
		return;
	}

	EnsureValidNum();
	InOther.EnsureValidNum();

	AppendPlacements(MoveTemp(InOther.Placements), Num());
	Points.Append(MoveTemp(InOther.Points));
	AppendDescs(MoveTemp(InOther.Descs));

	InOther.Empty();
}

void FDoodleLineErasers::Remove(TConstArrayView<int32> InPlacementIndices)
{
	EnsureValidNum();
	checkSlow(Algo::IsSorted(InPlacementIndices));

	TArray<int32> EraserIndices;
	RemovePlacements(InPlacementIndices, EraserIndices);

	RemoveGroupsSafe(Points, 2, EraserIndices);
	RemoveDescs(EraserIndices);

	Points.Shrink();
	ShrinkDescs();
	ShrinkPlacements();
}

SIZE_T FDoodleLineErasers::GetAllocatedSize() const
{
	return Points.GetAllocatedSize()
		+ GetDescsAllocatedSize()
		+ GetPlacementsAllocatedSize();
}

bool FDoodleLineErasers::EnsureValidNum() const
{
	return ensureMsgf(Points.Num() == Num() * 2 && HasValidDescNum() && HasValidPlacementNum(), TEXT("Unexpected array number mismatch!"));
}

void FDoodleLineErasers::Empty()
{
	Points.Empty();
	EmptyDescs();
	EmptyPlacements();
}

} // UE::Doodle
