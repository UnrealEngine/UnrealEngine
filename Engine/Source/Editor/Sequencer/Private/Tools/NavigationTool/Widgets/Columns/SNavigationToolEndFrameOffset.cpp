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

	auto EmptyContent = [this]()
	{
		ChildSlot
		[
			SNullWidget::NullWidget
		];
	};

	if (!WeakItem.IsValid() || !WeakView.IsValid())
	{
		EmptyContent();
		return;
	}

	const FNavigationToolSequence* const SequenceItem = WeakItem.Pin()->CastTo<FNavigationToolSequence>();
	if (!SequenceItem || !IsValid(SequenceItem->GetSubSection()))
	{
		EmptyContent();
		return;
	}

	ChildSlot
		[
			SNew(SSpinBox<int32>)
			.Justification(ETextJustify::Center)
			.Style(&FAppStyle::Get(), TEXT("Sequencer.NavigationTool.SpinBox"))
			.Value(this, &SNavigationToolEndFrameOffset::GetValue)
			.OnValueChanged(this, &SNavigationToolEndFrameOffset::OnValueChanged)
			.OnValueCommitted(this, &SNavigationToolEndFrameOffset::OnValueCommitted)
			.OnBeginSliderMovement(this, &SNavigationToolEndFrameOffset::OnBeginSliderMovement)
			.OnEndSliderMovement(this, &SNavigationToolEndFrameOffset::OnEndSliderMovement)
		];
}

int32 SNavigationToolEndFrameOffset::GetValue() const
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

	const FFrameNumber Offset = ConvertFrameTime(SubSection->Parameters.EndFrameOffset.Value
		, Sequencer->GetFocusedTickResolution()
		, Sequencer->GetFocusedDisplayRate()).FrameNumber;
	return Offset.Value;
}

void SNavigationToolEndFrameOffset::OnValueChanged(const int32 InNewValue)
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

	const FFrameNumber Offset = ConvertFrameTime(SubSection->Parameters.EndFrameOffset.Value
		, Sequencer->GetFocusedDisplayRate()
		, Sequencer->GetFocusedTickResolution()).FrameNumber;

	const FScopedTransaction Transaction(GetTransactionText(), !UndoTransaction.IsValid());

	SubSection->Modify();
	SubSection->Parameters.EndFrameOffset = Offset;
}

void SNavigationToolEndFrameOffset::OnValueCommitted(const int32 InNewValue, const ETextCommit::Type InCommitType)
{
	OnValueChanged(InNewValue);
}

void SNavigationToolEndFrameOffset::OnBeginSliderMovement()
{
	if (!UndoTransaction.IsValid())
	{
		UndoTransaction = MakeUnique<FScopedTransaction>(GetTransactionText());
	}
}

void SNavigationToolEndFrameOffset::OnEndSliderMovement(const int32 InNewValue)
{
	UndoTransaction.Reset();
}

FText SNavigationToolEndFrameOffset::GetTransactionText() const
{
	return LOCTEXT("SetSequenceEndFrameOffsetTransaction", "Set Sequence End Frame Offset");
}

#undef LOCTEXT_NAMESPACE
