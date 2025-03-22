// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNavigationToolOutTime.h"
#include "ScopedTransaction.h"
#include "Sequencer.h"
#include "Tools/NavigationTool/Items/NavigationToolItemUtils.h"
#include "Tools/NavigationTool/NavigationTool.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/Widgets/SNavigationToolTreeRow.h"
#include "TrackEditors/SubTrackEditorBase.h"
#include "Widgets/Input/SSpinBox.h"

#define LOCTEXT_NAMESPACE "SNavigationToolOutTime"

namespace UE::Sequencer::NavigationTool
{

void SNavigationToolOutTime::Construct(const FArguments& InArgs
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
			.Style(&FAppStyle::GetWidgetStyle<FSpinBoxStyle>(TEXT("Sequencer.NavigationTool.OutTime.SpinBox")))
			.Value(this, &SNavigationToolOutTime::GetFrameTimeValue)
			.OnValueChanged(this, &SNavigationToolOutTime::OnFrameTimeValueChanged)
			.OnValueCommitted(this, &SNavigationToolOutTime::OnFrameTimeValueCommitted)
			.OnBeginSliderMovement(this, &SNavigationToolOutTime::OnBeginSliderMovement)
			.OnEndSliderMovement(this, &SNavigationToolOutTime::OnEndSliderMovement)
		];
}

int32 SNavigationToolOutTime::GetFrameTimeValue() const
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

	const FFrameNumber FrameTime = ConvertFrameTime(SubSection->SectionRange.Value.GetUpperBoundValue()
		, Sequencer->GetFocusedTickResolution()
		, Sequencer->GetFocusedDisplayRate()).FrameNumber;

	return FrameTime.Value;
}

void SNavigationToolOutTime::OnFrameTimeValueChanged(const int32 InNewValue)
{
	OnFrameTimeValueCommitted(InNewValue, ETextCommit::Default);
}

void SNavigationToolOutTime::OnFrameTimeValueCommitted(const int32 InNewValue, const ETextCommit::Type InCommitType)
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

	const FFrameNumber NewFrameTime = ConvertFrameTime(InNewValue
		, Sequencer->GetFocusedDisplayRate()
		, Sequencer->GetFocusedTickResolution()).FrameNumber;

	if (SubSection->SectionRange.Value.GetUpperBoundValue() == NewFrameTime)
	{
		return;
	}

	const bool bShouldTransact = !UndoTransaction.IsValid() && (InCommitType == ETextCommit::OnEnter);
	const FScopedTransaction Transaction(GetTransactionText(), bShouldTransact);

	SubSection->Modify();
	SubSection->SectionRange.Value.SetUpperBoundValue(NewFrameTime);
}

void SNavigationToolOutTime::OnBeginSliderMovement()
{
	if (!UndoTransaction.IsValid())
	{
		UndoTransaction = MakeUnique<FScopedTransaction>(GetTransactionText());
	}
}

void SNavigationToolOutTime::OnEndSliderMovement(const int32 InNewValue)
{
	UndoTransaction.Reset();
}

FText SNavigationToolOutTime::GetTransactionText() const
{
	return LOCTEXT("SetSequenceOutTimeTransaction", "Set Sequence Out Time");
}

}

#undef LOCTEXT_NAMESPACE
