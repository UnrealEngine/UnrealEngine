// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Filters/Filters/NavigationToolFilter_Marks.h"
#include "Filters/SequencerFilterBar.h"
#include "Tools/NavigationTool/Filters/NavigationToolFilterCommands.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"

#define LOCTEXT_NAMESPACE "NavigationToolFilter_Marks"

namespace UE::Sequencer::NavigationTool
{

using namespace UE::Sequencer;

FNavigationToolFilter_Marks::FNavigationToolFilter_Marks(INavigationToolFilterBar& InFilterInterface, TSharedPtr<FFilterCategory> InCategory)
	: FNavigationToolFilter(InFilterInterface, MoveTemp(InCategory))
{
}

FText FNavigationToolFilter_Marks::GetDefaultToolTipText() const
{
	return LOCTEXT("NavigationToolFilter_MarksToolTip", "Show only sequences that contain marked frames");
}

TSharedPtr<FUICommandInfo> FNavigationToolFilter_Marks::GetToggleCommand() const
{
	return FNavigationToolFilterCommands::Get().ToggleFilter_Marks;
}

FText FNavigationToolFilter_Marks::GetDisplayName() const
{
	return LOCTEXT("NavigationToolFilter_Marks", "Marks");
}

FSlateIcon FNavigationToolFilter_Marks::GetIcon() const
{
	return FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("AnimTimeline.SectionMarker"));
}

FString FNavigationToolFilter_Marks::GetName() const
{
	return StaticName();
}

bool FNavigationToolFilter_Marks::PassesFilter(FNavigationToolFilterType InItem) const
{
	const FNavigationToolSequence* const SequenceItem = InItem->CastTo<FNavigationToolSequence>();
	if (!SequenceItem)
	{
		return false;
	}

	UMovieSceneSequence* const Sequence = SequenceItem->GetSequence();
	if (!IsValid(Sequence))
	{
		return false;
	}

	UMovieScene* const MovieScene = Sequence->GetMovieScene();
	if (!IsValid(MovieScene))
	{
		return false;
	}

	return MovieScene->GetMarkedFrames().Num() > 0;
}

}

#undef LOCTEXT_NAMESPACE
