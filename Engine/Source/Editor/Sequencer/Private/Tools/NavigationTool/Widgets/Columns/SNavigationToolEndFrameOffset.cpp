// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNavigationToolEndFrameOffset.h"
#include "Sequencer.h"
#include "Tools/NavigationTool/Items/NavigationToolItemUtils.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Widgets/SNavigationToolTreeRow.h"
#include "TrackEditors/SubTrackEditorBase.h"
#include "Widgets/Input/SSpinBox.h"

using namespace UE::Sequencer::NavigationTool;

#define LOCTEXT_NAMESPACE "SNavigationToolEndFrameOffset"

void SNavigationToolEndFrameOffset::Construct(const FArguments& InArgs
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

FName SNavigationToolEndFrameOffset::GetStyleName() const
{
	return TEXT("Sequencer.NavigationTool.SpinBox");
}

double SNavigationToolEndFrameOffset::GetFrameTimeValue() const
{
	UMovieSceneSubSection* const SubSection = Cast<UMovieSceneSubSection>(GetSequenceItemSubSection(WeakItem.Pin()));
	if (IsValid(SubSection))
	{
		return SubSection->Parameters.EndFrameOffset.Value;
	}
	return 0.;
}

void SNavigationToolEndFrameOffset::OnFrameTimeValueCommitted(const double InNewValue, const ETextCommit::Type InCommitType)
{
	UMovieSceneSubSection* const SubSection = Cast<UMovieSceneSubSection>(GetSequenceItemSubSection(WeakItem.Pin()));
	if (!IsValid(SubSection))
	{
		return;
	}

	if (InNewValue == SubSection->Parameters.EndFrameOffset.Value)
	{
		return;
	}

	const bool bShouldTransact = !UndoTransaction.IsValid() && (InCommitType == ETextCommit::OnEnter);
	const FScopedTransaction Transaction(GetTransactionText(), bShouldTransact);

	SubSection->Modify();
	SubSection->Parameters.EndFrameOffset = static_cast<int32>(InNewValue);
}

FText SNavigationToolEndFrameOffset::GetTransactionText() const
{
	return LOCTEXT("SetEndFrameOffsetTransaction", "Set End Frame Offset");
}

#undef LOCTEXT_NAMESPACE
