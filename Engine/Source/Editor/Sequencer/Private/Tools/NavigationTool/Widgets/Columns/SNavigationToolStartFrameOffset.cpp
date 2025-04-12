// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNavigationToolStartFrameOffset.h"
#include "Sequencer.h"
#include "Tools/NavigationTool/Items/NavigationToolItemUtils.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Widgets/SNavigationToolTreeRow.h"
#include "TrackEditors/SubTrackEditorBase.h"
#include "Widgets/Input/SSpinBox.h"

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

	UMovieSceneSubSection* const SubSection = Cast<UMovieSceneSubSection>(GetSequenceItemSubSection(WeakItem.Pin()));

	if (!WeakView.IsValid() || !IsValid(SubSection))
	{
		ChildSlot
		[
			SNullWidget::NullWidget
		];

		return;
	}

	ChildSlot
		[
			SNew(SSpinBox<int32>)
			.Justification(ETextJustify::Center)
			.Style(&FAppStyle::Get(), TEXT("Sequencer.NavigationTool.SpinBox"))
			.Value(this, &SNavigationToolStartFrameOffset::GetValue)
			.OnValueChanged(this, &SNavigationToolStartFrameOffset::OnValueChanged)
			.OnValueCommitted(this, &SNavigationToolStartFrameOffset::OnValueCommitted)
			.OnBeginSliderMovement(this, &SNavigationToolStartFrameOffset::OnBeginSliderMovement)
			.OnEndSliderMovement(this, &SNavigationToolStartFrameOffset::OnEndSliderMovement)
		];
}

int32 SNavigationToolStartFrameOffset::GetValue() const
{
	const TSharedPtr<INavigationToolView> ToolView = WeakView.Pin();
	if (!ToolView.IsValid())
	{
		return 0;
	}

	const TSharedPtr<ISequencer> Sequencer = ToolView->GetSequencer();
	if (!Sequencer.IsValid())
	{
		return 0;
	}

	UMovieSceneSubSection* const SubSection = Cast<UMovieSceneSubSection>(GetSequenceItemSubSection(WeakItem.Pin()));
	if (!IsValid(SubSection))
	{
		return 0;
	}

	const FFrameNumber Offset = ConvertFrameTime(SubSection->Parameters.StartFrameOffset
		, Sequencer->GetFocusedTickResolution()
		, Sequencer->GetFocusedDisplayRate()).FrameNumber;

	return Offset.Value;
}

void SNavigationToolStartFrameOffset::OnValueChanged(const int32 InNewValue)
{
	OnValueCommitted(InNewValue, ETextCommit::Default);
}

void SNavigationToolStartFrameOffset::OnValueCommitted(const int32 InNewValue, const ETextCommit::Type InCommitType)
{
	const TSharedPtr<INavigationToolView> ToolView = WeakView.Pin();
	if (!ToolView.IsValid())
	{
		return;
	}

	const TSharedPtr<ISequencer> Sequencer = ToolView->GetSequencer();
	if (!Sequencer.IsValid())
	{
		return;
	}

	UMovieSceneSubSection* const SubSection = Cast<UMovieSceneSubSection>(GetSequenceItemSubSection(WeakItem.Pin()));
	if (!IsValid(SubSection))
	{
		return;
	}

	const FFrameNumber FrameTime = ConvertFrameTime(InNewValue
		, Sequencer->GetFocusedDisplayRate()
		, Sequencer->GetFocusedTickResolution()).FrameNumber;

	if (InNewValue == FrameTime.Value)
	{
		return;
	}

	const bool bShouldTransact = !UndoTransaction.IsValid() && (InCommitType == ETextCommit::OnEnter);
	const FScopedTransaction Transaction(GetTransactionText(), bShouldTransact);

	SubSection->Modify();
	SubSection->Parameters.StartFrameOffset = FrameTime;
}

void SNavigationToolStartFrameOffset::OnBeginSliderMovement()
{
	if (!UndoTransaction.IsValid())
	{
		UndoTransaction = MakeUnique<FScopedTransaction>(GetTransactionText());
	}
}

void SNavigationToolStartFrameOffset::OnEndSliderMovement(const int32 InNewValue)
{
	UndoTransaction.Reset();
}

FText SNavigationToolStartFrameOffset::GetTransactionText() const
{
	return LOCTEXT("SetSequenceStartFrameOffsetTransaction", "Set Sequence Start Frame Offset");
}

}

#undef LOCTEXT_NAMESPACE
