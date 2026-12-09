// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Erasers/DoodleTriangleEraser.h"
#include "Algo/IsSorted.h"
#include "DoodleUtils.h"

namespace UE::Doodle
{

TConstArrayView<FVector2f> FDoodleTriangleErasers::GetPoints(int32 InIndex) const
{
	return GetGroupedViewSafe(TConstArrayView<FVector2f>(Points), 3, InIndex);
}

int32 FDoodleTriangleErasers::AddEraser(const FGuid& InId, TConstArrayView<FVector2f> InPoints, const FEraserStyle& InStyle)
{
	if (!ensure(InPoints.Num() == 3))
	{
		return INDEX_NONE;
	}

	EnsureValidNum();

	const int32 Index = Num();
	Points.Append(InPoints);
	AddDesc(InId, InStyle);
	return Index;
}

void FDoodleTriangleErasers::AddPlacement(int32 InEraserIndex, const FGuid& InPrimitiveId, FVector2f InPrimitiveOffset)
{
	EnsureValidNum();

	TEraserPlacementsProvider::AddPlacement(InEraserIndex, InPrimitiveId, InPrimitiveOffset);
}

void FDoodleTriangleErasers::Reserve(int32 InNum, int32 InPlacementNum)
{
	Points.Reserve(InNum * 3);
	ReserveDescs(InNum);
	ReservePlacements(InPlacementNum);
}

void FDoodleTriangleErasers::Append(FDoodleTriangleErasers&& InOther)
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

void FDoodleTriangleErasers::Remove(TConstArrayView<int32> InPlacementIndices)
{
	EnsureValidNum();
	checkSlow(Algo::IsSorted(InPlacementIndices));

	TArray<int32> EraserIndices;
	RemovePlacements(InPlacementIndices, EraserIndices);

	RemoveGroupsSafe(Points, 3, EraserIndices);
	RemoveDescs(EraserIndices);

	Points.Shrink();
	ShrinkDescs();
	ShrinkPlacements();
}

SIZE_T FDoodleTriangleErasers::GetAllocatedSize() const
{
	return Points.GetAllocatedSize()
		+ GetDescsAllocatedSize()
		+ GetPlacementsAllocatedSize();
}

bool FDoodleTriangleErasers::EnsureValidNum() const
{
	return ensureMsgf(Points.Num() == Num() * 3 && HasValidDescNum() && HasValidPlacementNum(), TEXT("Unexpected array number mismatch!"));
}

void FDoodleTriangleErasers::Empty()
{
	Points.Empty();
	EmptyDescs();
	EmptyPlacements();
}

} // UE::Doodle
