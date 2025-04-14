// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNavigationToolStartFrameOffset.h"
#include "Sequencer.h"
#include "Tools/NavigationTool/Items/NavigationToolItemUtils.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Widgets/SNavigationToolTreeRow.h"
#include "TrackEditors/SubTrackEditorBase.h"

#define LOCTEXT_NAMESPACE "SNavigationToolStartFrameOffset"

namespace UE::Sequencer::NavigationTool
{

void SNavigationToolStartFrameOffset::Construct(const FArguments& InArgs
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

FName SNavigationToolStartFrameOffset::GetStyleName() const
{
	return TEXT("Sequencer.NavigationTool.SpinBox");
}

double SNavigationToolStartFrameOffset::GetFrameTimeValue() const
{
	const UMovieSceneSubSection* const SubSection = Cast<UMovieSceneSubSection>(GetSequenceItemSubSection(WeakItem.Pin()));
	if (IsValid(SubSection))
	{
		return SubSection->Parameters.StartFrameOffset.Value;
	}
	return 0.;
}

void SNavigationToolStartFrameOffset::OnFrameTimeValueCommitted(const double InNewValue, const ETextCommit::Type InCommitType)
{
	UMovieSceneSubSection* const SubSection = Cast<UMovieSceneSubSection>(GetSequenceItemSubSection(WeakItem.Pin()));
	if (!IsValid(SubSection))
	{
		return;
	}

	if (InNewValue == SubSection->Parameters.StartFrameOffset.Value)
	{
		return;
	}

	const bool bShouldTransact = !UndoTransaction.IsValid() && (InCommitType == ETextCommit::OnEnter);
	const FScopedTransaction Transaction(GetTransactionText(), bShouldTransact);

	SubSection->Modify();
	SubSection->Parameters.StartFrameOffset = static_cast<int32>(InNewValue);
}

FText SNavigationToolStartFrameOffset::GetTransactionText() const
{
	return LOCTEXT("SetStartFrameOffsetTransaction", "Set Start Frame Offset");
}

}

#undef LOCTEXT_NAMESPACE
