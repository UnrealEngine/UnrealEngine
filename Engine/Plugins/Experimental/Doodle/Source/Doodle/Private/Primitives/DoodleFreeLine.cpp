// Copyright Epic Games, Inc. All Rights Reserved.

#include "Primitives/DoodleFreeLine.h"
#include "Algo/Accumulate.h"
#include "Algo/IsSorted.h"
#include "DoodleUtils.h"

namespace UE::Doodle
{

TConstArrayView<FVector2f> FDoodleFreeLines::GetPoints(int32 InIndex) const
{
	return GetSlicedViewSafe(TConstArrayView<FVector2f>(Points), PointRanges, InIndex);
}

TArrayView<FVector2f> FDoodleFreeLines::GetPointsMutable(int32 InIndex)
{
	return GetSlicedViewSafe(TArrayView<FVector2f>(Points), PointRanges, InIndex);
}

int32 FDoodleFreeLines::AddFreeLine(FFreeLine InFreeLine)
{
	return AddFreeLines({ MoveTemp(InFreeLine) });
}

int32 FDoodleFreeLines::AddFreeLines(const TArray<FFreeLine>& InFreeLines)
{
	return AddFreeLines(TArray<FFreeLine>(InFreeLines));
}

int32 FDoodleFreeLines::AddFreeLines(TArray<FFreeLine>&& InFreeLines)
{
	if (InFreeLines.IsEmpty())
	{
		return INDEX_NONE;
	}

	EnsureValidNum();

	const int32 CurrentNum = Num();
	const int32 ReserveNum = CurrentNum + InFreeLines.Num();

	const int32 PointNum = Algo::Accumulate(InFreeLines, 0,
		[](int32 InNum, const FFreeLine& InFreeLine)
		{
			return InNum + InFreeLine.Points.Num();
		});

	PointRanges.Reserve(ReserveNum);
	Points.Reserve(Points.Num() + PointNum);
	ReserveStyles(ReserveNum);
	ReserveDescs(ReserveNum);
	ReserveSceneTransforms(ReserveNum);

	for (FFreeLine& FreeLine : InFreeLines)
	{
		PointRanges.Add(Points.Num());
		Points.Append(MoveTemp(FreeLine.Points));
		AddStyle(FreeLine.BrushStyle);
		AddDesc(FreeLine.Desc);
		AddSceneTransform(FreeLine.SceneTransform);
	}

	return CurrentNum;
}

void FDoodleFreeLines::Append(FDoodleFreeLines&& InOther)
{
	if (this == &InOther)
	{
		return;
	}

	EnsureValidNum();
	InOther.EnsureValidNum();

	const int32 PointNum = Points.Num();
	for (int32& PointRange : InOther.GetPointRangesMutable())
	{
		PointRange += PointNum;
	}

	PointRanges.Append(MoveTemp(InOther.PointRanges));
	Points.Append(MoveTemp(InOther.Points));
	AppendStyles(MoveTemp(InOther.BrushStyles));
	AppendDescs(MoveTemp(InOther.Descs));
	AppendSceneTransforms(MoveTemp(InOther.SceneTransforms));

	InOther.Empty();
}

void FDoodleFreeLines::Remove(TConstArrayView<int32> InIndices)
{
	EnsureValidNum();
	checkSlow(Algo::IsSorted(InIndices));

	constexpr EAllowShrinking AllowShrinking = EAllowShrinking::No;

	for (int32 Index : ReverseIterate(InIndices))
	{
		if (!PointRanges.IsValidIndex(Index))
		{
			continue;
		}

		const int32 PointsStart = PointRanges[Index];
		const int32 PointsEnd   = PointRanges.IsValidIndex(Index + 1) ? PointRanges[Index + 1] : Points.Num();
		const int32 PointCount  = PointsEnd - PointsStart;

		PointRanges.RemoveAt(Index, AllowShrinking);
		Points.RemoveAt(PointsStart, PointCount, AllowShrinking);

		// Fix subsequent point ranges
		for (int32 RangeIndex = Index; RangeIndex < PointRanges.Num(); ++RangeIndex)
		{
			PointRanges[RangeIndex] -= PointCount;
		}

		RemoveStyle(Index, AllowShrinking);
		RemoveDesc(Index, AllowShrinking);
		RemoveSceneTransform(Index, AllowShrinking);
	}

	PointRanges.Shrink();
	Points.Shrink();
	ShrinkStyles();
	ShrinkDescs();
	ShrinkSceneTransforms();
}

void FDoodleFreeLines::AddPoint(int32 InIndex, FVector2f InPoint)
{
	if (!ensure(PointRanges.IsValidIndex(InIndex)))
	{
		return;
	}

	const int32 InsertIndex = PointRanges.IsValidIndex(InIndex + 1)
		? PointRanges[InIndex + 1]
		: Points.Num();

	Points.Insert(InPoint, InsertIndex);

	// Shift subsequent point ranges
	for (int32 RangeIndex = InIndex + 1; RangeIndex < PointRanges.Num(); ++RangeIndex)
	{
		++PointRanges[RangeIndex];
	}
}

void FDoodleFreeLines::SetPoints(int32 InIndex, TConstArrayView<FVector2f> InPoints)
{
	if (!ensure(PointRanges.IsValidIndex(InIndex)))
	{
		return;
	}

	const int32 Start = PointRanges[InIndex];
	const int32 End   = PointRanges.IsValidIndex(InIndex + 1) ? PointRanges[InIndex + 1] : Points.Num();
	if (!ensure(Start >= 0 && Start <= End && End <= Points.Num()))
	{
		return;
	}

	const int32 OldNum = End - Start;
	const int32 NewNum = InPoints.Num();

	// Replace the line's [Start, End) span with the new points.
	Points.RemoveAt(Start, OldNum, EAllowShrinking::No);
	Points.Insert(InPoints.GetData(), NewNum, Start);

	// Shift subsequent point ranges by the change in count.
	const int32 Delta = NewNum - OldNum;
	if (Delta != 0)
	{
		for (int32 RangeIndex = InIndex + 1; RangeIndex < PointRanges.Num(); ++RangeIndex)
		{
			PointRanges[RangeIndex] += Delta;
		}
	}
}

bool FDoodleFreeLines::EnsureValidNum() const
{
	return ensureMsgf(PointRanges.Num() == BrushStyles.Num()
		&& PointRanges.Num() == Descs.Num()
		&& PointRanges.Num() == SceneTransforms.Num(), TEXT("Unexpected array number mismatch!"));
}

void FDoodleFreeLines::Empty()
{
	PointRanges.Empty();
	Points.Empty();
	EmptyStyles();
	EmptyDescs();
	EmptySceneTransforms();
}

} // UE::Doodle
