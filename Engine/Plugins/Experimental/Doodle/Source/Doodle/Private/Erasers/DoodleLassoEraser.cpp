// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Erasers/DoodleLassoEraser.h"
#include "Algo/IsSorted.h"

namespace UE::Doodle
{

int32 FDoodleLassoErasers::AddEraser(const FGuid& InId, TConstArrayView<FVector2f> InPoints, const FEraserStyle& InStyle)
{
	EnsureValidNum();

	const int32 Index = Num();
	AddStroke(FStroke{ .Points = TArray<FVector2f>(InPoints) });
	AddDesc(InId, InStyle);
	return Index;
}

void FDoodleLassoErasers::AddPlacement(int32 InEraserIndex, const FGuid& InPrimitiveId, FVector2f InPrimitiveOffset)
{
	EnsureValidNum();

	TEraserPlacementsProvider::AddPlacement(InEraserIndex, InPrimitiveId, InPrimitiveOffset);
}

void FDoodleLassoErasers::Reserve(int32 InNum, int32 InPointNum, int32 InPlacementNum)
{
	// Lasso erasers keep no stroke scales
	ReserveStrokes(InNum, InPointNum, GetAllStrokeScales().Num());
	ReserveDescs(InNum);
	ReservePlacements(InPlacementNum);
}

void FDoodleLassoErasers::Append(FDoodleLassoErasers&& InOther)
{
	if (this == &InOther)
	{
		return;
	}

	EnsureValidNum();
	InOther.EnsureValidNum();

	AppendPlacements(MoveTemp(InOther.Placements), Num());
	AppendStrokes(MoveTemp(InOther.Strokes));
	AppendDescs(MoveTemp(InOther.Descs));

	InOther.Empty();
}

void FDoodleLassoErasers::Remove(TConstArrayView<int32> InPlacementIndices)
{
	EnsureValidNum();
	checkSlow(Algo::IsSorted(InPlacementIndices));

	TArray<int32> EraserIndices;
	RemovePlacements(InPlacementIndices, EraserIndices);

	RemoveStrokes(EraserIndices);
	RemoveDescs(EraserIndices);

	ShrinkStrokes();
	ShrinkDescs();
	ShrinkPlacements();
}

SIZE_T FDoodleLassoErasers::GetAllocatedSize() const
{
	return GetStrokesAllocatedSize()
		+ GetDescsAllocatedSize()
		+ GetPlacementsAllocatedSize();
}

bool FDoodleLassoErasers::EnsureValidNum() const
{
	return ensureMsgf(Num() == Strokes.Num() && HasValidDescNum() && HasValidPlacementNum(), TEXT("Unexpected array number mismatch!"));
}

void FDoodleLassoErasers::Empty()
{
	EmptyStrokes();
	EmptyDescs();
	EmptyPlacements();
}

} // UE::Doodle
