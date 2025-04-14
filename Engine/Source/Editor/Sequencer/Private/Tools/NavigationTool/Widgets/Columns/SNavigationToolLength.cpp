// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNavigationToolLength.h"
#include "ISequencer.h"
#include "Sections/MovieSceneSubSection.h"
#include "Tools/NavigationTool/Items/NavigationToolItemUtils.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Widgets/SNavigationToolTreeRow.h"

#define LOCTEXT_NAMESPACE "SNavigationToolLength"

namespace UE::Sequencer::NavigationTool
{

void SNavigationToolLength::Construct(const FArguments& InArgs
	, const FNavigationToolItemPtr& InItem
	, const TSharedRef<INavigationToolView>& InView
	, const TSharedRef<SNavigationToolTreeRow>& InRowWidget)
{
	WeakItem = InItem;
	WeakView = InView;
	WeakRowWidget = InRowWidget;

	if (!WeakItem.IsValid()
		|| !WeakView.IsValid()
		|| !WeakRowWidget.IsValid())
	{
		return;
	}

	const FNavigationToolSequence* const SequenceItem = WeakItem.Pin()->CastTo<FNavigationToolSequence>();
	if (!SequenceItem || !IsValid(SequenceItem->GetSubSection()))
	{
		return;
	}

	SNavigationToolTime::Construct(SNavigationToolTime::FArguments(), InItem, InView, InRowWidget);
}

FName SNavigationToolLength::GetStyleName() const
{
	return TEXT("Sequencer.NavigationTool.SpinBox");
}

double SNavigationToolLength::GetFrameTimeValue() const
{
	UMovieSceneSubSection* const SubSection = Cast<UMovieSceneSubSection>(GetSequenceItemSubSection(WeakItem.Pin()));
	if (IsValid(SubSection))
	{
		return SubSection->GetRange().Size<FFrameNumber>().Value;
	}
	return 0.;
}

FText SNavigationToolLength::GetTransactionText() const
{
	return LOCTEXT("SetLengthTransaction", "Set Length");
}

TSharedPtr<INumericTypeInterface<double>> SNavigationToolLength::GetNumericTypeInterface() const
{
	if (const TSharedPtr<ISequencer> Sequencer = GetSequencer())
	{
		return Sequencer->GetNumericTypeInterface(ENumericIntent::Duration);
	}
	return nullptr;
}

}

#undef LOCTEXT_NAMESPACE
