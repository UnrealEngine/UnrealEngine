// Copyright Epic Games, Inc. All Rights Reserved.

#include "Primitives/DoodleEraser.h"
#include "Algo/AnyOf.h"
#include "Containers/Set.h"

namespace UE::Doodle
{

void FDoodleErasers::AddEraser(const FGuid& InId, const FGuid& InPrimitiveId, TConstArrayView<FVector2f> InPoints, TConstArrayView<float> InScales, float InSize)
{
	EnsureValidNum();

	Ids.Add(InId);
	PrimitiveIds.Add(InPrimitiveId);
	AddStroke(FStroke{ .Points = TArray<FVector2f>(InPoints), .Scales = TArray<float>(InScales) });
	BrushSizes.Add(InSize);
}

bool FDoodleErasers::RemoveErasers(const TSet<FGuid>& InPrimitiveIds)
{
	if (InPrimitiveIds.IsEmpty() || !EnsureValidNum())
	{
		return false;
	}

	const bool bContainsPrimitiveToRemove = Algo::AnyOf(PrimitiveIds,
		[&InPrimitiveIds](const FGuid& InPrimitiveId)
		{
			return InPrimitiveIds.Contains(InPrimitiveId);
		});

	if (!bContainsPrimitiveToRemove)
	{
		return false;
	}

	{
		const int32 EraserNum = Num();

		FDoodleErasers ErasersToKeep;
		ErasersToKeep.Ids.Reserve(EraserNum);
		ErasersToKeep.PrimitiveIds.Reserve(EraserNum);
		ErasersToKeep.ReserveStrokes(EraserNum, GetAllPoints().Num(), GetAllStrokeScales().Num());
		ErasersToKeep.BrushSizes.Reserve(EraserNum);

		for (int32 Index = 0; Index < EraserNum; ++Index)
		{
			if (!InPrimitiveIds.Contains(PrimitiveIds[Index]))
			{
				ErasersToKeep.AddEraser(Ids[Index], PrimitiveIds[Index], GetPoints(Index), GetStrokeScales(Index), BrushSizes[Index]);
			}
		}

		*this = MoveTemp(ErasersToKeep);
	}

	Ids.Shrink();
	PrimitiveIds.Shrink();
	ShrinkStrokes();
	BrushSizes.Shrink();
	return true;
}

void FDoodleErasers::Append(FDoodleErasers&& InOther)
{
	if (this == &InOther)
	{
		return;
	}

	EnsureValidNum();
	InOther.EnsureValidNum();

	Ids.Append(MoveTemp(InOther.Ids));
	PrimitiveIds.Append(MoveTemp(InOther.PrimitiveIds));
	AppendStrokes(MoveTemp(InOther.Strokes));
	BrushSizes.Append(MoveTemp(InOther.BrushSizes));

	InOther.Empty();
}

SIZE_T FDoodleErasers::GetAllocatedSize() const
{
	return Ids.GetAllocatedSize()
		+ PrimitiveIds.GetAllocatedSize()
		+ GetStrokesAllocatedSize()
		+ BrushSizes.GetAllocatedSize();
}

bool FDoodleErasers::EnsureValidNum() const
{
	return ensureMsgf(Num() == PrimitiveIds.Num()
		&& Num() == Strokes.Num()
		&& Num() == BrushSizes.Num(), TEXT("Unexpected array number mismatch!"));
}

void FDoodleErasers::Empty()
{
	Ids.Empty();
	PrimitiveIds.Empty();
	EmptyStrokes();
	BrushSizes.Empty();
}

} // UE::Doodle
