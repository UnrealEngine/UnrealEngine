// Copyright Epic Games, Inc. All Rights Reserved.

#include "Primitives/DoodleTriangle.h"
#include "Algo/IsSorted.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

template<typename T>
TArrayView<T> GetTrianglePointsSafe(int32 InTriangleIndex, int32 InTriangleNum, TArrayView<T> InPoints)
{
	const int32 Start = InTriangleIndex * 3;
	if (ensure(FMath::IsWithin(InTriangleIndex, 0, InTriangleNum) && Start + 3 <= InPoints.Num()))
	{
		return InPoints.Slice(Start, 3);
	}
	return {};
}

} // Anonymous namespace
} // Private

TConstArrayView<FVector2f> FDoodleTriangles::GetPoints(int32 InIndex) const
{
	return Private::GetTrianglePointsSafe(InIndex, Num(), TConstArrayView<FVector2f>(Points));
}

TArrayView<FVector2f> FDoodleTriangles::GetPointsMutable(int32 InIndex)
{
	return Private::GetTrianglePointsSafe(InIndex, Num(), TArrayView<FVector2f>(Points));
}

void FDoodleTriangles::AddTriangle(FTriangle InTriangle)
{
	AddTriangles(MakeArrayView(&InTriangle, 1));
}

void FDoodleTriangles::AddTriangles(TConstArrayView<FTriangle> InTriangles)
{
	EnsureValidNum();

	const int32 CurrentNum = Num();
	const int32 ReserveNum = CurrentNum + InTriangles.Num();

	Points.Reserve(Points.Num() + InTriangles.Num() * 3);
	FillOpacities.Reserve(ReserveNum);
	ReserveStyles(ReserveNum);
	ReserveDescs(ReserveNum);
	ReserveSceneTransforms(ReserveNum);

	for (const FTriangle& Triangle : InTriangles)
	{
		Points.Add(Triangle.Points[0]);
		Points.Add(Triangle.Points[1]);
		Points.Add(Triangle.Points[2]);

		FillOpacities.Add(Triangle.FillOpacity);
		AddStyle(Triangle.BrushStyle);
		AddDesc(Triangle.Desc);
		AddSceneTransform(Triangle.SceneTransform);
	}
}

void FDoodleTriangles::Append(FDoodleTriangles&& InOther)
{
	if (this == &InOther)
	{
		return;
	}

	EnsureValidNum();
	InOther.EnsureValidNum();

	Points.Append(MoveTemp(InOther.Points));
	FillOpacities.Append(MoveTemp(InOther.FillOpacities));
	AppendStyles(MoveTemp(InOther.BrushStyles));
	AppendDescs(MoveTemp(InOther.Descs));
	AppendSceneTransforms(MoveTemp(InOther.SceneTransforms));

	InOther.Empty();
}

void FDoodleTriangles::Remove(TConstArrayView<int32> InIndices)
{
	EnsureValidNum();
	checkSlow(Algo::IsSorted(InIndices));

	constexpr EAllowShrinking AllowShrinking = EAllowShrinking::No;

	for (int32 Index : ReverseIterate(InIndices))
	{
		const int32 TriangleNum = Num();
		if (Index < 0 || Index >= TriangleNum)
		{
			continue;
		}

		const int32 TriangleStart = Index * 3;
		const int32 LastTriangleStart = (TriangleNum - 1) * 3;
		if (TriangleStart != LastTriangleStart)
		{
			Swap(Points[TriangleStart + 0], Points[LastTriangleStart + 0]);
			Swap(Points[TriangleStart + 1], Points[LastTriangleStart + 1]);
			Swap(Points[TriangleStart + 2], Points[LastTriangleStart + 2]);
		}
		Points.RemoveAt(LastTriangleStart, 3, AllowShrinking);

		FillOpacities.RemoveAtSwap(Index, AllowShrinking);
		RemoveStyleSwap(Index, AllowShrinking);
		RemoveDescSwap(Index, AllowShrinking);
		RemoveSceneTransformSwap(Index, AllowShrinking);
	}

	Points.Shrink();
	FillOpacities.Shrink();
	ShrinkStyles();
	ShrinkDescs();
	ShrinkSceneTransforms();
}

bool FDoodleTriangles::EnsureValidNum() const
{
	return ensureMsgf(Points.Num() == Descs.Num() * 3
		&& Descs.Num() == FillOpacities.Num()
		&& Descs.Num() == BrushStyles.Num()
		&& Descs.Num() == SceneTransforms.Num(), TEXT("Unexpected array number mismatch!"));
}

void FDoodleTriangles::Empty()
{
	Points.Empty();
	FillOpacities.Empty();
	EmptyStyles();
	EmptyDescs();
	EmptySceneTransforms();
}

} // UE::Doodle
