// Copyright Epic Games, Inc. All Rights Reserved.

#include "Primitives/DoodleArrow.h"
#include "Algo/IsSorted.h"

namespace UE::Doodle
{

void FDoodleArrows::AddArrow(FArrow InArrow)
{
	AddArrows(MakeArrayView(&InArrow, 1));
}

void FDoodleArrows::AddArrows(TConstArrayView<FArrow> InArrows)
{
	EnsureValidNum();

	const int32 CurrentNum = Num();
	const int32 ReserveNum = CurrentNum + InArrows.Num();

	Starts.Reserve(ReserveNum);
	Ends.Reserve(ReserveNum);
	Properties.Reserve(ReserveNum);
	ReserveStyles(ReserveNum);
	ReserveDescs(ReserveNum);
	ReserveSceneTransforms(ReserveNum);

	for (const FArrow& Arrow : InArrows)
	{
		Starts.Add(Arrow.Start);
		Ends.Add(Arrow.End);
		Properties.Add(Arrow.Properties);
		AddStyle(Arrow.BrushStyle);
		AddDesc(Arrow.Desc);
		AddSceneTransform(Arrow.SceneTransform);
	}
}

void FDoodleArrows::Append(FDoodleArrows&& InOther)
{
	if (this == &InOther)
	{
		return;
	}

	EnsureValidNum();
	InOther.EnsureValidNum();

	Starts.Append(MoveTemp(InOther.Starts));
	Ends.Append(MoveTemp(InOther.Ends));
	Properties.Append(MoveTemp(InOther.Properties));
	AppendStyles(MoveTemp(InOther.BrushStyles));
	AppendDescs(MoveTemp(InOther.Descs));
	AppendSceneTransforms(MoveTemp(InOther.SceneTransforms));

	InOther.Empty();
}

void FDoodleArrows::Remove(TConstArrayView<int32> InIndices)
{
	EnsureValidNum();
	checkSlow(Algo::IsSorted(InIndices));

	constexpr EAllowShrinking AllowShrinking = EAllowShrinking::No;

	for (int32 Index : ReverseIterate(InIndices))
	{
		if (!Starts.IsValidIndex(Index))
		{
			continue;
		}

		Starts.RemoveAtSwap(Index, AllowShrinking);
		Ends.RemoveAtSwap(Index, AllowShrinking);
		Properties.RemoveAtSwap(Index, AllowShrinking);

		RemoveStyleSwap(Index, AllowShrinking);
		RemoveDescSwap(Index, AllowShrinking);
		RemoveSceneTransformSwap(Index, AllowShrinking);
	}

	Starts.Shrink();
	Ends.Shrink();
	Properties.Shrink();

	ShrinkStyles();
	ShrinkDescs();
	ShrinkSceneTransforms();
}

bool FDoodleArrows::EnsureValidNum() const
{
	return ensureMsgf(Starts.Num() == Ends.Num()
		&& Starts.Num() == Properties.Num()
		&& Starts.Num() == BrushStyles.Num()
		&& Starts.Num() == Descs.Num()
		&& Starts.Num() == SceneTransforms.Num(), TEXT("Unexpected array number mismatch!"));
}

void FDoodleArrows::Empty()
{
	Starts.Empty();
	Ends.Empty();
	Properties.Empty();
	EmptyStyles();
	EmptyDescs();
	EmptySceneTransforms();
}

} // UE::Doodle
