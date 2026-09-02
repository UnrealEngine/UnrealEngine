// Copyright Epic Games, Inc. All Rights Reserved.

#include "Primitives/DoodleLasso.h"
#include "Algo/Accumulate.h"
#include "Algo/IsSorted.h"
#include "DoodleUtils.h"

namespace UE::Doodle
{

TConstArrayView<FVector2f> FDoodleLassos::GetPoints(int32 InIndex) const
{
	return GetSlicedViewSafe(TConstArrayView<FVector2f>(Points), PointRanges, InIndex);
}

TArrayView<FVector2f> FDoodleLassos::GetPointsMutable(int32 InIndex)
{
	return GetSlicedViewSafe(TArrayView<FVector2f>(Points), PointRanges, InIndex);
}

int32 FDoodleLassos::AddLasso(FLasso InLasso)
{
	return AddLassos({ MoveTemp(InLasso) });
}

int32 FDoodleLassos::AddLassos(const TArray<FLasso>& InLassos)
{
	return AddLassos(TArray<FLasso>(InLassos));
}

int32 FDoodleLassos::AddLassos(TArray<FLasso>&& InLassos)
{
	if (InLassos.IsEmpty())
	{
		return INDEX_NONE;
	}

	EnsureValidNum();

	const int32 CurrentNum = Num();
	const int32 ReserveNum = CurrentNum + InLassos.Num();

	const int32 PointNum = Algo::Accumulate(InLassos, 0,
		[](int32 InNum, const FLasso& InLasso)
		{
			return InNum + InLasso.Points.Num();
		});

	PointRanges.Reserve(ReserveNum);
	Points.Reserve(Points.Num() + PointNum);
	FillOpacities.Reserve(ReserveNum);
	ReserveStyles(ReserveNum);
	ReserveDescs(ReserveNum);
	ReserveSceneTransforms(ReserveNum);

	for (FLasso& Lasso : InLassos)
	{
		PointRanges.Add(Points.Num());
		Points.Append(MoveTemp(Lasso.Points));
		FillOpacities.Add(Lasso.FillOpacity);
		AddStyle(Lasso.BrushStyle);
		AddDesc(Lasso.Desc);
		AddSceneTransform(Lasso.SceneTransform);
	}

	return CurrentNum;
}

void FDoodleLassos::Append(FDoodleLassos&& InOther)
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
	FillOpacities.Append(MoveTemp(InOther.FillOpacities));
	AppendStyles(MoveTemp(InOther.BrushStyles));
	AppendDescs(MoveTemp(InOther.Descs));
	AppendSceneTransforms(MoveTemp(InOther.SceneTransforms));

	InOther.Empty();
}

void FDoodleLassos::Remove(TConstArrayView<int32> InIndices)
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
		FillOpacities.RemoveAt(Index, AllowShrinking);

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
	FillOpacities.Shrink();
	ShrinkStyles();
	ShrinkDescs();
	ShrinkSceneTransforms();
}

void FDoodleLassos::AddPoint(int32 InIndex, FVector2f InPoint)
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

void FDoodleLassos::SetPoints(int32 InIndex, TConstArrayView<FVector2f> InPoints)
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

	// Replace the lasso's [Start, End) span with the new points.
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

bool FDoodleLassos::EnsureValidNum() const
{
	return ensureMsgf(PointRanges.Num() == FillOpacities.Num()
		&& PointRanges.Num() == BrushStyles.Num()
		&& PointRanges.Num() == Descs.Num()
		&& PointRanges.Num() == SceneTransforms.Num(), TEXT("Unexpected array number mismatch!"));
}

void FDoodleLassos::Empty()
{
	PointRanges.Empty();
	Points.Empty();
	FillOpacities.Empty();
	EmptyStyles();
	EmptyDescs();
	EmptySceneTransforms();
}

} // UE::Doodle
