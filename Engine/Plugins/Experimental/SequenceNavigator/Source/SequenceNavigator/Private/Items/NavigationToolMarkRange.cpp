// Copyright Epic Games, Inc. All Rights Reserved.

#include "Items/NavigationToolMarkRange.h"
#include "Math/UnrealMathUtility.h"
#include "MovieScene.h"

#define LOCTEXT_NAMESPACE "NavigationToolMarkRange"

namespace UE::SequenceNavigator
{

UE_SEQUENCER_DEFINE_CASTABLE(FNavigationToolMarkRange)

FNavigationToolMarkRange::FNavigationToolMarkRange(INavigationTool& InTool
	, const FNavigationToolViewModelPtr& InParentItem
	, const TSharedPtr<FNavigationToolSequence>& InParentSequenceItem
	, const int32 InMarkedFrameIndex)
	: FNavigationToolMarker(InTool, InParentItem, InParentSequenceItem, InMarkedFrameIndex)
{
}

bool FNavigationToolMarkRange::IsAllowedInTool() const
{
	const FMovieSceneMarkedFrame* const MarkedFrame = GetMarkedFrame();
	return MarkedFrame && MarkedFrame->IsRange();
}

FText FNavigationToolMarkRange::GetClassName() const
{
	return LOCTEXT("NavigationToolMarkRangeClassName", "Mark Range");
}

FFrameNumber FNavigationToolMarkRange::GetOutTime() const
{
	const FMovieSceneMarkedFrame* const MarkedFrame = GetMarkedFrame();
	return MarkedFrame ? MarkedFrame->GetEndFrame() : 0;
}

void FNavigationToolMarkRange::SetOutTime(const FFrameNumber& InTime)
{
	const FMovieSceneMarkedFrame* const MarkedFrame = GetMarkedFrame();
	if (!MarkedFrame)
	{
		return;
	}

	const FText TransactionText = LOCTEXT("SetMarkRangeEndTimeTransaction", "Set Mark Range End Time");

	ModifyMarkedFrameTime(InTime, MarkedFrame->GetEndFrame(), TransactionText
		, [InTime](FMovieSceneMarkedFrame& InMarkedFrame, const bool bInIsSliderMovement, const FFrameNumber InMinRangeLength)
		{
			const FFrameNumber StartFrame = InMarkedFrame.GetStartFrame();
			const FFrameNumber NewEnd = bInIsSliderMovement ? FMath::Max(InTime, StartFrame + InMinRangeLength) : InTime;
			InMarkedFrame.SetRange(StartFrame, NewEnd);
		});
}

FString FNavigationToolMarkRange::GetItemIdPrefix() const
{
	return TEXT("MarkRange");
}

} // namespace UE::SequenceNavigator

#undef LOCTEXT_NAMESPACE
