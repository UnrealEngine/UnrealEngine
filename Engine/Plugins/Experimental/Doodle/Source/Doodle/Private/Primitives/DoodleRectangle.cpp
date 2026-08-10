// Copyright Epic Games, Inc. All Rights Reserved.

#include "Primitives/DoodleRectangle.h"
#include "Algo/IsSorted.h"

namespace UE::Doodle
{

void FDoodleRectangles::AddRectangle(FRectangle InRectangle)
{
	AddRectangles(MakeArrayView(&InRectangle, 1));
}

void FDoodleRectangles::AddRectangles(TConstArrayView<FRectangle> InRectangles)
{
	EnsureValidNum();

	const int32 CurrentNum = Num();
	const int32 ReserveNum = CurrentNum + InRectangles.Num();

	ReserveDescs(ReserveNum);
	Points.Reserve(ReserveNum);
	Sizes.Reserve(ReserveNum);
	FillOpacities.Reserve(ReserveNum);
	ReserveStyles(ReserveNum);
	ReserveSceneTransforms(ReserveNum);

	for (const FRectangle& Rectangle : InRectangles)
	{
		AddDesc(Rectangle.Desc);
		Points.Add(Rectangle.Point);
		Sizes.Add(Rectangle.Size);
		FillOpacities.Add(Rectangle.FillOpacity);
		AddStyle(Rectangle.BrushStyle);
		AddSceneTransform(Rectangle.SceneTransform);
	}
}

void FDoodleRectangles::Append(FDoodleRectangles&& InOther)
{
	if (this == &InOther)
	{
		return;
	}

	EnsureValidNum();
	InOther.EnsureValidNum();

	Points.Append(MoveTemp(InOther.Points));
	Sizes.Append(MoveTemp(InOther.Sizes));
	FillOpacities.Append(MoveTemp(InOther.FillOpacities));
	AppendStyles(MoveTemp(InOther.BrushStyles));
	AppendDescs(MoveTemp(InOther.Descs));
	AppendSceneTransforms(MoveTemp(InOther.SceneTransforms));

	InOther.Empty();
}

void FDoodleRectangles::Remove(TConstArrayView<int32> InIndices)
{
	EnsureValidNum();
	checkSlow(Algo::IsSorted(InIndices));

	constexpr EAllowShrinking AllowShrinking = EAllowShrinking::No;

	for (int32 Index : ReverseIterate(InIndices))
	{
		if (!Points.IsValidIndex(Index))
		{
			continue;
		}

		Points.RemoveAtSwap(Index, AllowShrinking);
		Sizes.RemoveAtSwap(Index, AllowShrinking);
		FillOpacities.RemoveAtSwap(Index, AllowShrinking);
		RemoveStyleSwap(Index, AllowShrinking);
		RemoveDescSwap(Index, AllowShrinking);
		RemoveSceneTransformSwap(Index, AllowShrinking);
	}

	Points.Shrink();
	Sizes.Shrink();
	FillOpacities.Shrink();
	ShrinkStyles();
	ShrinkDescs();
	ShrinkSceneTransforms();
}

bool FDoodleRectangles::EnsureValidNum() const
{
	return ensureMsgf(Points.Num() == Sizes.Num()
		&& Points.Num() == FillOpacities.Num()
		&& Points.Num() == BrushStyles.Num()
		&& Points.Num() == Descs.Num()
		&& Points.Num() == SceneTransforms.Num(), TEXT("Unexpected array number mismatch!"));
}

void FDoodleRectangles::Empty()
{
	Points.Empty();
	Sizes.Empty();
	FillOpacities.Empty();
	EmptyStyles();
	EmptyDescs();
	EmptySceneTransforms();
}

} // UE::Doodle
