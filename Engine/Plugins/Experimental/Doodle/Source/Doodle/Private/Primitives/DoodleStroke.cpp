// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Primitives/DoodleStroke.h"
#include "Algo/AllOf.h"
#include "Algo/IsSorted.h"
#include "DoodleUtils.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include <type_traits>

namespace UE::Doodle
{
namespace Private
{
namespace
{

/** Returns true if every value is 1 */
bool AreAllOne(TConstArrayView<float> InValues)
{
	return Algo::AllOf(InValues,
		[](float InValue)
		{
			return InValue == 1.f;
		});
}

/** Returns true if a stroke should store the given point values. Values that are neither empty nor one per point raise an ensure. */
bool ShouldStorePointValues(TConstArrayView<float> InValues, int32 InPointCount, const TCHAR* InValueName)
{
	if (InValues.Num() != InPointCount)
	{
		ensureMsgf(InValues.IsEmpty(), TEXT("Doodle stroke: the given stroke %s (count: %d) mismatch points (count: %d)."
			" They must be either empty, or match points in size. Defaulting to 1 at every point.")
			, InValueName
			, InValues.Num()
			, InPointCount);

		return false;
	}

	// Values all at 1 draw the same as none
	return !AreAllOne(InValues);
}

template<typename T>
bool IsViewOf(TConstArrayView<T> InView, const TArray<T>& InArray)
{
	return !InView.IsEmpty()
		&& InView.GetData() >= InArray.GetData()
		&& InView.GetData() < InArray.GetData() + InArray.Num();
}

/** End of the range at the given index: the next range's start, or the array's end */
int32 GetRangeEnd(TConstArrayView<int32> InRanges, int32 InIndex, int32 InRangedNum)
{
	return InRanges.IsValidIndex(InIndex + 1) ? InRanges[InIndex + 1] : InRangedNum;
}

/** Returns true if the ranges are in ascending order and stay within the given number of ranged elements */
bool AreRangesValid(TConstArrayView<int32> InRanges, int32 InRangedNum)
{
	if (InRanges.IsEmpty())
	{
		return true;
	}

	return InRanges[0] >= 0
		&& InRanges.Last() <= InRangedNum
		&& Algo::IsSorted(InRanges);
}

/** Shifts every range after the given index by the given count */
void ShiftRangesAfter(TArray<int32>& InOutRanges, int32 InIndex, int32 InDelta)
{
	if (InDelta == 0)
	{
		return;
	}

	for (int32 RangeIndex = InIndex + 1; RangeIndex < InOutRanges.Num(); ++RangeIndex)
	{
		InOutRanges[RangeIndex] += InDelta;
	}
}

/** Inserts the given number of values of 1 at the given index */
void InsertOnes(TArray<float>& InOutValues, int32 InIndex, int32 InCount)
{
	InOutValues.InsertDefaulted(InIndex, InCount);
	for (int32 Offset = 0; Offset < InCount; ++Offset)
	{
		InOutValues[InIndex + Offset] = 1.f;
	}
}

/** Replaces the given number of values at the index with the new values, or with values of 1 if there are none */
void ReplaceValues(TArray<float>& InOutValues, int32 InIndex, int32 InRemoveCount, TConstArrayView<float> InNewValues, int32 InNewCount)
{
	InOutValues.RemoveAt(InIndex, InRemoveCount, EAllowShrinking::No);
	if (InNewValues.IsEmpty())
	{
		InsertOnes(InOutValues, InIndex, InNewCount);
	}
	else
	{
		InOutValues.Insert(InNewValues.GetData(), InNewValues.Num(), InIndex);
	}
}

/** Moves the given number of elements from the source index to the target index. The target index must not be after the source index. */
template<typename T> requires std::is_trivially_copyable_v<T>
void MoveElementsDown(TArray<T>& InOutArray, int32 InTargetIndex, int32 InSourceIndex, int32 InCount)
{
	checkSlow(InTargetIndex <= InSourceIndex && InCount >= 0 && InSourceIndex + InCount <= InOutArray.Num());

	if (InTargetIndex != InSourceIndex && InCount > 0)
	{
		FMemory::Memmove(InOutArray.GetData() + InTargetIndex, InOutArray.GetData() + InSourceIndex, InCount * sizeof(T));
	}
}

} // Anonymous namespace
} // Private

TConstArrayView<FVector2f> FDoodleStrokes::GetPoints(int32 InIndex) const
{
	return GetSlicedViewSafe(TConstArrayView<FVector2f>(Points), PointRanges, InIndex);
}

TArrayView<FVector2f> FDoodleStrokes::GetPointsMutable(int32 InIndex)
{
	return GetSlicedViewSafe(TArrayView<FVector2f>(Points), PointRanges, InIndex);
}

TConstArrayView<float> FDoodleStrokes::GetStrokeScales(int32 InIndex) const
{
	return GetSlicedViewSafe(TConstArrayView<float>(StrokeScales), StrokeRanges, InIndex);
}

TConstArrayView<float> FDoodleStrokes::GetStrokeOpacities(int32 InIndex) const
{
	if (StrokeOpacities.IsEmpty())
	{
		return {};
	}
	return GetSlicedViewSafe(TConstArrayView<float>(StrokeOpacities), StrokeRanges, InIndex);
}

void FDoodleStrokes::AddStroke(FStroke&& InStroke)
{
	const int32 PointCount = InStroke.Points.Num();

	const TConstArrayView<float> StrokeScalesToAdd = Private::ShouldStorePointValues(InStroke.Scales, PointCount, TEXT("scales"))
		? TConstArrayView<float>(InStroke.Scales)
		: TConstArrayView<float>();

	const TConstArrayView<float> StrokeOpacitiesToAdd = Private::ShouldStorePointValues(InStroke.Opacities, PointCount, TEXT("opacities"))
		? TConstArrayView<float>(InStroke.Opacities)
		: TConstArrayView<float>();

	PointRanges.Add(Points.Num());
	StrokeRanges.Add(StrokeScales.Num());
	Points.Append(MoveTemp(InStroke.Points));

	SetScalesAndOpacities(StrokeRanges.Num() - 1, StrokeScalesToAdd, StrokeOpacitiesToAdd, PointCount);
}

void FDoodleStrokes::ReserveStrokes(int32 InStrokeNum, int32 InPointNum, int32 InStrokeScaleNum)
{
	PointRanges.Reserve(InStrokeNum);
	StrokeRanges.Reserve(InStrokeNum);
	Points.Reserve(InPointNum);
	StrokeScales.Reserve(InStrokeScaleNum);
	if (!StrokeOpacities.IsEmpty())
	{
		StrokeOpacities.Reserve(InStrokeScaleNum);
	}
}

void FDoodleStrokes::AppendStrokes(FDoodleStrokes&& InOther)
{
	// Once either side has opacities, they stay as long as the scales
	if (!StrokeOpacities.IsEmpty() || !InOther.StrokeOpacities.IsEmpty())
	{
		AddMissingStrokeOpacities();
		InOther.AddMissingStrokeOpacities();
	}

	const int32 PointNum = Points.Num();
	for (int32& PointRange : InOther.PointRanges)
	{
		PointRange += PointNum;
	}

	const int32 StrokeScaleNum = StrokeScales.Num();
	for (int32& StrokeRange : InOther.StrokeRanges)
	{
		StrokeRange += StrokeScaleNum;
	}

	PointRanges.Append(MoveTemp(InOther.PointRanges));
	Points.Append(MoveTemp(InOther.Points));
	StrokeRanges.Append(MoveTemp(InOther.StrokeRanges));
	StrokeScales.Append(MoveTemp(InOther.StrokeScales));
	StrokeOpacities.Append(MoveTemp(InOther.StrokeOpacities));
}

void FDoodleStrokes::RemoveStrokes(TConstArrayView<int32> InSortedIndices)
{
	const int32 StrokeNum = PointRanges.Num();
	const int32 PointNum = Points.Num();
	const int32 StrokeScaleNum = StrokeScales.Num();

	ensureMsgf(Private::AreRangesValid(PointRanges, PointNum) && Private::AreRangesValid(StrokeRanges, StrokeScaleNum)
		, TEXT("Doodle stroke: the point or stroke scale ranges are out of order or outside their arrays. The strokes are removed with the ranges clamped."));

	if (!ensureMsgf(StrokeOpacities.IsEmpty() || StrokeOpacities.Num() == StrokeScaleNum
		, TEXT("Doodle stroke: the stroke opacities don't match the stroke scales. Every stroke is left at its brush opacity.")))
	{
		StrokeOpacities.Empty();
	}

	const bool bHasStrokeOpacities = !StrokeOpacities.IsEmpty();

	int32 NextIndex = 0;
	int32 WriteStroke = 0;
	int32 WritePoint = 0;
	int32 WriteStrokeScale = 0;
	int32 PointEnd = 0;
	int32 StrokeScaleEnd = 0;

	for (int32 ReadStroke = 0; ReadStroke < StrokeNum; ++ReadStroke)
	{
		// Each range is clamped to its array and to the range before it, so that bad ranges can't move memory outside the arrays
		const int32 PointStart = FMath::Clamp(PointRanges[ReadStroke], PointEnd, PointNum);
		PointEnd = FMath::Clamp(Private::GetRangeEnd(PointRanges, ReadStroke, PointNum), PointStart, PointNum);

		const int32 StrokeScaleStart = FMath::Clamp(StrokeRanges[ReadStroke], StrokeScaleEnd, StrokeScaleNum);
		StrokeScaleEnd = FMath::Clamp(Private::GetRangeEnd(StrokeRanges, ReadStroke, StrokeScaleNum), StrokeScaleStart, StrokeScaleNum);

		while (NextIndex < InSortedIndices.Num() && InSortedIndices[NextIndex] < ReadStroke)
		{
			++NextIndex;
		}

		if (NextIndex < InSortedIndices.Num() && InSortedIndices[NextIndex] == ReadStroke)
		{
			continue;
		}

		const int32 PointCount = PointEnd - PointStart;
		const int32 StrokeScaleCount = StrokeScaleEnd - StrokeScaleStart;

		Private::MoveElementsDown(Points, WritePoint, PointStart, PointCount);
		Private::MoveElementsDown(StrokeScales, WriteStrokeScale, StrokeScaleStart, StrokeScaleCount);
		if (bHasStrokeOpacities)
		{
			Private::MoveElementsDown(StrokeOpacities, WriteStrokeScale, StrokeScaleStart, StrokeScaleCount);
		}

		PointRanges[WriteStroke] = WritePoint;
		StrokeRanges[WriteStroke] = WriteStrokeScale;

		WritePoint += PointCount;
		WriteStrokeScale += StrokeScaleCount;
		++WriteStroke;
	}

	PointRanges.SetNum(WriteStroke, EAllowShrinking::No);
	StrokeRanges.SetNum(WriteStroke, EAllowShrinking::No);
	Points.SetNum(WritePoint, EAllowShrinking::No);
	StrokeScales.SetNum(WriteStrokeScale, EAllowShrinking::No);
	// Once the last stroke with other opacities is gone, opacities of 1 draw the same as none
	if (bHasStrokeOpacities)
	{
		StrokeOpacities.SetNum(WriteStrokeScale, EAllowShrinking::No);
		if (Private::AreAllOne(StrokeOpacities))
		{
			StrokeOpacities.Empty();
		}
	}
}

void FDoodleStrokes::ShrinkStrokes()
{
	PointRanges.Shrink();
	Points.Shrink();
	StrokeRanges.Shrink();
	StrokeScales.Shrink();
	StrokeOpacities.Shrink();
}

void FDoodleStrokes::EmptyStrokes()
{
	PointRanges.Empty();
	Points.Empty();
	StrokeRanges.Empty();
	StrokeScales.Empty();
	StrokeOpacities.Empty();
}

SIZE_T FDoodleStrokes::GetStrokesAllocatedSize() const
{
	return PointRanges.GetAllocatedSize()
		+ Points.GetAllocatedSize()
		+ StrokeRanges.GetAllocatedSize()
		+ StrokeScales.GetAllocatedSize()
		+ StrokeOpacities.GetAllocatedSize();
}

void FDoodleStrokes::ResetStrokes(TArray<int32>&& InPointRanges, TArray<FVector2f>&& InPoints)
{
	PointRanges = MoveTemp(InPointRanges);
	Points = MoveTemp(InPoints);
	StrokeRanges.Init(0, PointRanges.Num());
	StrokeScales.Empty();
	StrokeOpacities.Empty();
}

void FDoodleStrokes::AddPoint(int32 InIndex, FVector2f InPoint, TOptional<float> InStrokeScale, TOptional<float> InStrokeOpacity)
{
	if (!ensure(PointRanges.IsValidIndex(InIndex)))
	{
		return;
	}

	EnsureValidStrokeScales();

	const int32 PointStart = PointRanges[InIndex];
	const int32 PointEnd = Private::GetRangeEnd(PointRanges, InIndex, Points.Num());
	if (!ensure(PointStart >= 0 && PointStart <= PointEnd && PointEnd <= Points.Num()))
	{
		return;
	}

	const int32 StrokeScaleEnd = Private::GetRangeEnd(StrokeRanges, InIndex, StrokeScales.Num());
	const bool bHasStrokeScales = StrokeScaleEnd > StrokeRanges[InIndex];

	// A stroke without scales and opacities gets them once a point is not at 1
	const float StrokeScale = InStrokeScale.Get(1.f);
	const float StrokeOpacity = InStrokeOpacity.Get(1.f);
	if (bHasStrokeScales || StrokeScale != 1.f || StrokeOpacity != 1.f)
	{
		const bool bHasStrokeOpacities = !StrokeOpacities.IsEmpty() || StrokeOpacity != 1.f;
		if (bHasStrokeOpacities)
		{
			AddMissingStrokeOpacities();
		}

		const int32 EarlierPointCount = bHasStrokeScales ? 0 : PointEnd - PointStart;

		Private::InsertOnes(StrokeScales, StrokeScaleEnd, EarlierPointCount);
		StrokeScales.Insert(StrokeScale, StrokeScaleEnd + EarlierPointCount);

		if (bHasStrokeOpacities)
		{
			Private::InsertOnes(StrokeOpacities, StrokeScaleEnd, EarlierPointCount);
			StrokeOpacities.Insert(StrokeOpacity, StrokeScaleEnd + EarlierPointCount);
		}

		Private::ShiftRangesAfter(StrokeRanges, InIndex, EarlierPointCount + 1);
	}

	Points.Insert(InPoint, PointEnd);
	Private::ShiftRangesAfter(PointRanges, InIndex, 1);
}

void FDoodleStrokes::SetPoints(int32 InIndex, TConstArrayView<FVector2f> InPoints, TConstArrayView<float> InStrokeScales, TConstArrayView<float> InStrokeOpacities)
{
	if (!ensure(PointRanges.IsValidIndex(InIndex)))
	{
		return;
	}

	// The given views can point into the member arrays, which the edits below move. Copy them first.
	TArray<FVector2f> PointsCopy;
	if (Private::IsViewOf(InPoints, Points))
	{
		PointsCopy = TArray<FVector2f>(InPoints);
		InPoints = PointsCopy;
	}

	TArray<float> StrokeScalesCopy;
	if (Private::IsViewOf(InStrokeScales, StrokeScales) || Private::IsViewOf(InStrokeScales, StrokeOpacities))
	{
		StrokeScalesCopy = TArray<float>(InStrokeScales);
		InStrokeScales = StrokeScalesCopy;
	}

	TArray<float> StrokeOpacitiesCopy;
	if (Private::IsViewOf(InStrokeOpacities, StrokeScales) || Private::IsViewOf(InStrokeOpacities, StrokeOpacities))
	{
		StrokeOpacitiesCopy = TArray<float>(InStrokeOpacities);
		InStrokeOpacities = StrokeOpacitiesCopy;
	}

	EnsureValidStrokeScales();

	const int32 PointStart = PointRanges[InIndex];
	const int32 PointEnd = Private::GetRangeEnd(PointRanges, InIndex, Points.Num());
	const int32 StrokeScaleStart = StrokeRanges[InIndex];
	const int32 StrokeScaleEnd = Private::GetRangeEnd(StrokeRanges, InIndex, StrokeScales.Num());
	if (!ensure(PointStart >= 0 && PointStart <= PointEnd && PointEnd <= Points.Num()
		&& StrokeScaleStart >= 0 && StrokeScaleStart <= StrokeScaleEnd && StrokeScaleEnd <= StrokeScales.Num()))
	{
		return;
	}

	Points.RemoveAt(PointStart, PointEnd - PointStart, EAllowShrinking::No);
	if (!InPoints.IsEmpty())
	{
		Points.Insert(InPoints.GetData(), InPoints.Num(), PointStart);
	}
	Private::ShiftRangesAfter(PointRanges, InIndex, InPoints.Num() - (PointEnd - PointStart));

	const TConstArrayView<float> NewStrokeScales = Private::ShouldStorePointValues(InStrokeScales, InPoints.Num(), TEXT("scales"))
		? InStrokeScales
		: TConstArrayView<float>();

	const TConstArrayView<float> NewStrokeOpacities = Private::ShouldStorePointValues(InStrokeOpacities, InPoints.Num(), TEXT("opacities"))
		? InStrokeOpacities
		: TConstArrayView<float>();

	SetScalesAndOpacities(InIndex, NewStrokeScales, NewStrokeOpacities, InPoints.Num());
}

bool FDoodleStrokes::AreStrokeScalesValid() const
{
	if (StrokeRanges.Num() != PointRanges.Num() || !Algo::IsSorted(StrokeRanges))
	{
		return false;
	}

	if (!StrokeOpacities.IsEmpty() && StrokeOpacities.Num() != StrokeScales.Num())
	{
		return false;
	}

	if (StrokeRanges.IsEmpty())
	{
		return StrokeScales.IsEmpty();
	}

	if (StrokeRanges[0] != 0 || StrokeRanges.Last() > StrokeScales.Num())
	{
		return false;
	}

	for (int32 Index = 0; Index < StrokeRanges.Num(); ++Index)
	{
		const int32 PointCount = Private::GetRangeEnd(PointRanges, Index, Points.Num()) - PointRanges[Index];
		const int32 StrokeScaleCount = Private::GetRangeEnd(StrokeRanges, Index, StrokeScales.Num()) - StrokeRanges[Index];
		if (StrokeScaleCount != 0 && StrokeScaleCount != PointCount)
		{
			return false;
		}
	}
	return true;
}

void FDoodleStrokes::EnsureValidStrokeScales()
{
	// Opacities that don't match the scales are dropped alone, so the scales stay
	if (!ensureMsgf(StrokeOpacities.IsEmpty() || StrokeOpacities.Num() == StrokeScales.Num(), TEXT("The stroke opacities do not match the stroke scales. Every stroke is left at its brush opacity.")))
	{
		StrokeOpacities.Empty();
	}

	if (!ensureMsgf(AreStrokeScalesValid(), TEXT("The stroke scales and opacities do not range over the strokes. Every stroke is left at its brush size and opacity.")))
	{
		StrokeRanges.Init(0, PointRanges.Num());
		StrokeScales.Empty();
		StrokeOpacities.Empty();
	}
}

void FDoodleStrokes::SetScalesAndOpacities(int32 InIndex, TConstArrayView<float> InStrokeScales, TConstArrayView<float> InStrokeOpacities, int32 InPointCount)
{
	const bool bHasStrokeOpacities = !StrokeOpacities.IsEmpty() || !InStrokeOpacities.IsEmpty();
	if (bHasStrokeOpacities)
	{
		AddMissingStrokeOpacities();
	}

	const int32 StrokeScaleStart = StrokeRanges[InIndex];
	const int32 StrokeScaleCount = Private::GetRangeEnd(StrokeRanges, InIndex, StrokeScales.Num()) - StrokeScaleStart;

	// A stroke with scales or opacities has both, so that they share its range
	const bool bHasValues = !InStrokeScales.IsEmpty() || !InStrokeOpacities.IsEmpty();
	const int32 NewStrokeScaleCount = bHasValues ? InPointCount : 0;

	Private::ReplaceValues(StrokeScales, StrokeScaleStart, StrokeScaleCount, InStrokeScales, NewStrokeScaleCount);
	if (bHasStrokeOpacities)
	{
		Private::ReplaceValues(StrokeOpacities, StrokeScaleStart, StrokeScaleCount, InStrokeOpacities, NewStrokeScaleCount);
	}
	Private::ShiftRangesAfter(StrokeRanges, InIndex, NewStrokeScaleCount - StrokeScaleCount);
}

void FDoodleStrokes::AddMissingStrokeOpacities()
{
	if (StrokeOpacities.IsEmpty())
	{
		// The scales can reserve room for later strokes, and the opacities grow with them
		StrokeOpacities.Init(1.f, StrokeScales.Num());
		StrokeOpacities.Reserve(StrokeScales.Max());
	}
}

} // UE::Doodle
