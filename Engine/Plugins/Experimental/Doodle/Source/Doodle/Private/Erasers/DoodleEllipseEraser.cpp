// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Erasers/DoodleEllipseEraser.h"
#include "Algo/IsSorted.h"
#include "DoodleUtils.h"

namespace UE::Doodle
{

int32 FDoodleEllipseErasers::AddEraser(const FGuid& InId, FVector2f InCenter, FVector2f InRadius, const FEraserStyle& InStyle)
{
	EnsureValidNum();

	const int32 Index = Centers.Add(InCenter);
	Radii.Add(InRadius);
	AddDesc(InId, InStyle);
	return Index;
}

void FDoodleEllipseErasers::AddPlacement(int32 InEraserIndex, const FGuid& InPrimitiveId, FVector2f InPrimitiveOffset)
{
	EnsureValidNum();

	TEraserPlacementsProvider::AddPlacement(InEraserIndex, InPrimitiveId, InPrimitiveOffset);
}

void FDoodleEllipseErasers::Reserve(int32 InNum, int32 InPlacementNum)
{
	Centers.Reserve(InNum);
	Radii.Reserve(InNum);
	ReserveDescs(InNum);
	ReservePlacements(InPlacementNum);
}

void FDoodleEllipseErasers::Append(FDoodleEllipseErasers&& InOther)
{
	if (this == &InOther)
	{
		return;
	}

	EnsureValidNum();
	InOther.EnsureValidNum();

	AppendPlacements(MoveTemp(InOther.Placements), Num());
	Centers.Append(MoveTemp(InOther.Centers));
	Radii.Append(MoveTemp(InOther.Radii));
	AppendDescs(MoveTemp(InOther.Descs));

	InOther.Empty();
}

void FDoodleEllipseErasers::Remove(TConstArrayView<int32> InPlacementIndices)
{
	EnsureValidNum();
	checkSlow(Algo::IsSorted(InPlacementIndices));

	TArray<int32> EraserIndices;
	RemovePlacements(InPlacementIndices, EraserIndices);

	RemoveGroupsSafe(Centers, 1, EraserIndices);
	RemoveGroupsSafe(Radii, 1, EraserIndices);
	RemoveDescs(EraserIndices);

	Centers.Shrink();
	Radii.Shrink();
	ShrinkDescs();
	ShrinkPlacements();
}

SIZE_T FDoodleEllipseErasers::GetAllocatedSize() const
{
	return Centers.GetAllocatedSize()
		+ Radii.GetAllocatedSize()
		+ GetDescsAllocatedSize()
		+ GetPlacementsAllocatedSize();
}

bool FDoodleEllipseErasers::EnsureValidNum() const
{
	return ensureMsgf(Num() == Radii.Num()
		&& Num() == Descs.Num()
		&& HasValidDescNum()
		&& HasValidPlacementNum(), TEXT("Unexpected array number mismatch!"));
}

void FDoodleEllipseErasers::Empty()
{
	Centers.Empty();
	Radii.Empty();
	EmptyDescs();
	EmptyPlacements();
}

} // UE::Doodle
