// Copyright Epic Games, Inc. All Rights Reserved.

#include "Primitives/DoodleLine.h"
#include "Algo/IsSorted.h"

namespace UE::Doodle
{

void FDoodleLines::AddLine(FLine InLine)
{
	AddLines(MakeArrayView(&InLine, 1));
}

void FDoodleLines::AddLines(TConstArrayView<FLine> InLines)
{
	EnsureValidNum();

	const int32 CurrentNum = Num();
	const int32 ReserveNum = CurrentNum + InLines.Num();

	Starts.Reserve(ReserveNum);
	Ends.Reserve(ReserveNum);
	ReserveStyles(ReserveNum);
	ReserveDescs(ReserveNum);
	ReserveSceneTransforms(ReserveNum);

	for (const FLine& Line : InLines)
	{
		Starts.Add(Line.Start);
		Ends.Add(Line.End);
		AddStyle(Line.BrushStyle);
		AddDesc(Line.Desc);
		AddSceneTransform(Line.SceneTransform);
	}
}

void FDoodleLines::Append(FDoodleLines&& InOther)
{
	if (this == &InOther)
	{
		return;
	}

	EnsureValidNum();
	InOther.EnsureValidNum();

	Starts.Append(MoveTemp(InOther.Starts));
	Ends.Append(MoveTemp(InOther.Ends));
	AppendStyles(MoveTemp(InOther.BrushStyles));
	AppendDescs(MoveTemp(InOther.Descs));
	AppendSceneTransforms(MoveTemp(InOther.SceneTransforms));

	InOther.Empty();
}

void FDoodleLines::Remove(TConstArrayView<int32> InIndices)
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
		RemoveStyleSwap(Index, AllowShrinking);
		RemoveDescSwap(Index, AllowShrinking);
		RemoveSceneTransformSwap(Index, AllowShrinking);
	}

	Starts.Shrink();
	Ends.Shrink();
	ShrinkStyles();
	ShrinkDescs();
	ShrinkSceneTransforms();
}

bool FDoodleLines::EnsureValidNum() const
{
	return ensureMsgf(Starts.Num() == Ends.Num()
		&& Starts.Num() == BrushStyles.Num()
		&& Starts.Num() == Descs.Num()
		&& Starts.Num() == SceneTransforms.Num(), TEXT("Unexpected array number mismatch!"));
}

void FDoodleLines::Empty()
{
	Starts.Empty();
	Ends.Empty();
	EmptyStyles();
	EmptyDescs();
	EmptySceneTransforms();
}

} // UE::Doodle
