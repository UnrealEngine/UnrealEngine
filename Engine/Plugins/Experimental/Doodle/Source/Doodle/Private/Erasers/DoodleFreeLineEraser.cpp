// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Erasers/DoodleFreeLineEraser.h"
#include "Algo/IsSorted.h"
#include "DoodleUtils.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

/** Returns the given number of values from the given first one, or an empty view if they don't all fit */
template<typename T>
TConstArrayView<T> GetRun(TConstArrayView<T> InValues, int32 InFirst, int32 InCount)
{
	if (InFirst < 0 || InCount < 0 || InFirst + InCount > InValues.Num())
	{
		return TConstArrayView<T>();
	}
	return InValues.Slice(InFirst, InCount);
}

} // Anonymous namespace
} // Private

TConstArrayView<FVector2f> FDoodleFreeLineErasers::GetPlacementPoints(int32 InPlacementIndex) const
{
	if (!ensure(IsValidPlacementIndex(InPlacementIndex)))
	{
		return TConstArrayView<FVector2f>();
	}

	const TConstArrayView<FVector2f> Points = GetPoints(Placements.GetEraserIndices()[InPlacementIndex]);
	const TConstArrayView<FVector2f> RunPoints = Private::GetRun(Points, PlacementFirstPoints[InPlacementIndex], PlacementPointCounts[InPlacementIndex]);
	ensure(RunPoints.Num() == PlacementPointCounts[InPlacementIndex]);
	return RunPoints;
}

TConstArrayView<float> FDoodleFreeLineErasers::GetPlacementStrokeScales(int32 InPlacementIndex) const
{
	if (!ensure(IsValidPlacementIndex(InPlacementIndex)))
	{
		return TConstArrayView<float>();
	}

	const TConstArrayView<float> StrokeScales = GetStrokeScales(Placements.GetEraserIndices()[InPlacementIndex]);
	return Private::GetRun(StrokeScales, PlacementFirstPoints[InPlacementIndex], PlacementPointCounts[InPlacementIndex]);
}

bool FDoodleFreeLineErasers::IsValidPlacementIndex(int32 InPlacementIndex) const
{
	return Placements.GetEraserIndices().IsValidIndex(InPlacementIndex)
		&& PlacementFirstPoints.IsValidIndex(InPlacementIndex)
		&& PlacementPointCounts.IsValidIndex(InPlacementIndex);
}

int32 FDoodleFreeLineErasers::AddEraser(const FGuid& InId, TConstArrayView<FVector2f> InPoints, TConstArrayView<float> InScales, const FEraserStyle& InStyle)
{
	EnsureValidNum();

	const int32 Index = Num();
	AddStroke(FStroke{ .Points = TArray<FVector2f>(InPoints), .Scales = TArray<float>(InScales) });
	AddDesc(InId, InStyle);
	return Index;
}

void FDoodleFreeLineErasers::AddPlacement(int32 InEraserIndex, const FGuid& InPrimitiveId, FVector2f InPrimitiveOffset, int32 InFirstPoint, int32 InPointCount)
{
	EnsureValidNum();

	TEraserPlacementsProvider::AddPlacement(InEraserIndex, InPrimitiveId, InPrimitiveOffset);
	PlacementFirstPoints.Add(InFirstPoint);
	PlacementPointCounts.Add(InPointCount);
}

void FDoodleFreeLineErasers::Reserve(int32 InNum, int32 InPointNum, int32 InPlacementNum)
{
	// The number of stroke scales isn't known, because a stroke whose scales are all 1 keeps none
	ReserveStrokes(InNum, InPointNum, GetAllStrokeScales().Num());
	ReserveDescs(InNum);
	ReservePlacements(InPlacementNum);
	PlacementFirstPoints.Reserve(InPlacementNum);
	PlacementPointCounts.Reserve(InPlacementNum);
}

void FDoodleFreeLineErasers::Append(FDoodleFreeLineErasers&& InOther)
{
	if (this == &InOther)
	{
		return;
	}

	EnsureValidNum();
	InOther.EnsureValidNum();

	AppendPlacements(MoveTemp(InOther.Placements), Num());
	PlacementFirstPoints.Append(MoveTemp(InOther.PlacementFirstPoints));
	PlacementPointCounts.Append(MoveTemp(InOther.PlacementPointCounts));
	AppendStrokes(MoveTemp(InOther.Strokes));
	AppendDescs(MoveTemp(InOther.Descs));

	InOther.Empty();
}

void FDoodleFreeLineErasers::Remove(TConstArrayView<int32> InPlacementIndices)
{
	EnsureValidNum();
	checkSlow(Algo::IsSorted(InPlacementIndices));

	TArray<int32> EraserIndices;
	RemovePlacements(InPlacementIndices, EraserIndices);
	RemoveGroupsSafe(PlacementFirstPoints, 1, InPlacementIndices);
	RemoveGroupsSafe(PlacementPointCounts, 1, InPlacementIndices);

	RemoveStrokes(EraserIndices);
	RemoveDescs(EraserIndices);

	ShrinkStrokes();
	ShrinkDescs();
	ShrinkPlacements();
	PlacementFirstPoints.Shrink();
	PlacementPointCounts.Shrink();
}

SIZE_T FDoodleFreeLineErasers::GetAllocatedSize() const
{
	return GetStrokesAllocatedSize()
		+ GetDescsAllocatedSize()
		+ GetPlacementsAllocatedSize()
		+ PlacementFirstPoints.GetAllocatedSize()
		+ PlacementPointCounts.GetAllocatedSize();
}

bool FDoodleFreeLineErasers::EnsureValidNum() const
{
	return ensureMsgf(Num() == Strokes.Num()
		&& HasValidDescNum()
		&& HasValidPlacementNum()
		&& PlacementFirstPoints.Num() == Placements.Num()
		&& PlacementPointCounts.Num() == Placements.Num(), TEXT("Unexpected array number mismatch!"));
}

void FDoodleFreeLineErasers::Empty()
{
	EmptyStrokes();
	EmptyDescs();
	EmptyPlacements();
	PlacementFirstPoints.Empty();
	PlacementPointCounts.Empty();
}

void FDoodleFreeLineErasers::ResetErasers(FDoodleStrokes&& InStrokes, TArray<FGuid>&& InIds, TConstArrayView<FGuid> InPrimitiveIds, TArray<float>&& InBrushSizes, TArray<float>&& InOpacities, TArray<float>&& InHardnesses)
{
	Empty();

	Strokes = MoveTemp(InStrokes);
	ResetDescs(MoveTemp(InIds), MoveTemp(InBrushSizes), MoveTemp(InOpacities), MoveTemp(InHardnesses));
	EnsureValidStrokeScales();

	// The points are already relative to their primitive's offset, so each placement has no offset
	const int32 PlacementCount = FMath::Min(Num(), InPrimitiveIds.Num());
	Reserve(Num(), Strokes.GetAllPoints().Num(), PlacementCount);
	for (int32 EraserIndex = 0; EraserIndex < PlacementCount; ++EraserIndex)
	{
		AddPlacement(EraserIndex, InPrimitiveIds[EraserIndex], FVector2f::ZeroVector, 0, GetPoints(EraserIndex).Num());
	}

	EnsureValidNum();
}

} // UE::Doodle
