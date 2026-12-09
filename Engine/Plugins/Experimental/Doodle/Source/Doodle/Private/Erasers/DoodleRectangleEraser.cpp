// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Erasers/DoodleRectangleEraser.h"
#include "Algo/IsSorted.h"
#include "DoodleUtils.h"

namespace UE::Doodle
{

int32 FDoodleRectangleErasers::AddEraser(const FGuid& InId, FVector2f InPoint, FVector2f InSize, const FEraserStyle& InStyle)
{
	EnsureValidNum();

	const int32 Index = Points.Add(InPoint);
	Sizes.Add(InSize);
	AddDesc(InId, InStyle);
	return Index;
}

void FDoodleRectangleErasers::AddPlacement(int32 InEraserIndex, const FGuid& InPrimitiveId, FVector2f InPrimitiveOffset)
{
	EnsureValidNum();

	TEraserPlacementsProvider::AddPlacement(InEraserIndex, InPrimitiveId, InPrimitiveOffset);
}

void FDoodleRectangleErasers::Reserve(int32 InNum, int32 InPlacementNum)
{
	Points.Reserve(InNum);
	Sizes.Reserve(InNum);
	ReserveDescs(InNum);
	ReservePlacements(InPlacementNum);
}

void FDoodleRectangleErasers::Append(FDoodleRectangleErasers&& InOther)
{
	if (this == &InOther)
	{
		return;
	}

	EnsureValidNum();
	InOther.EnsureValidNum();

	AppendPlacements(MoveTemp(InOther.Placements), Num());
	Points.Append(MoveTemp(InOther.Points));
	Sizes.Append(MoveTemp(InOther.Sizes));
	AppendDescs(MoveTemp(InOther.Descs));

	InOther.Empty();
}

void FDoodleRectangleErasers::Remove(TConstArrayView<int32> InPlacementIndices)
{
	EnsureValidNum();
	checkSlow(Algo::IsSorted(InPlacementIndices));

	TArray<int32> EraserIndices;
	RemovePlacements(InPlacementIndices, EraserIndices);

	RemoveGroupsSafe(Points, 1, EraserIndices);
	RemoveGroupsSafe(Sizes, 1, EraserIndices);
	RemoveDescs(EraserIndices);

	Points.Shrink();
	Sizes.Shrink();
	ShrinkDescs();
	ShrinkPlacements();
}

SIZE_T FDoodleRectangleErasers::GetAllocatedSize() const
{
	return Points.GetAllocatedSize()
		+ Sizes.GetAllocatedSize()
		+ GetDescsAllocatedSize()
		+ GetPlacementsAllocatedSize();
}

bool FDoodleRectangleErasers::EnsureValidNum() const
{
	return ensureMsgf(Num() == Sizes.Num()
		&& Num() == Descs.Num()
		&& HasValidDescNum()
		&& HasValidPlacementNum(), TEXT("Unexpected array number mismatch!"));
}

void FDoodleRectangleErasers::Empty()
{
	Points.Empty();
	Sizes.Empty();
	EmptyDescs();
	EmptyPlacements();
}

} // UE::Doodle
