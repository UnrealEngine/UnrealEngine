// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNavigationToolInTime.h"
#include "Sequencer.h"
#include "Tools/NavigationTool/Items/NavigationToolItemUtils.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/NavigationTool.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Widgets/SNavigationToolTreeRow.h"
#include "TrackEditors/SubTrackEditorBase.h"
#include "Widgets/Input/SSpinBox.h"

#define LOCTEXT_NAMESPACE "SNavigationToolInTime"

namespace UE::Sequencer::NavigationTool
{

void SNavigationToolInTime::Construct(const FArguments& InArgs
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
			.Style(&FAppStyle::GetWidgetStyle<FSpinBoxStyle>(TEXT("Sequencer.NavigationTool.InTime.SpinBox")))
			.Value(this, &SNavigationToolInTime::GetFrameTimeValue)
			.OnValueChanged(this, &SNavigationToolInTime::OnFrameTimeValueChanged)
			.OnValueCommitted(this, &SNavigationToolInTime::OnFrameTimeValueCommitted)
			.OnBeginSliderMovement(this, &SNavigationToolInTime::OnBeginSliderMovement)
			.OnEndSliderMovement(this, &SNavigationToolInTime::OnEndSliderMovement)
		];
}

int32 SNavigationToolInTime::GetFrameTimeValue() const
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

	const FFrameNumber FrameTime = ConvertFrameTime(SubSection->SectionRange.Value.GetLowerBoundValue()
		, Sequencer->GetFocusedTickResolution()
		, Sequencer->GetFocusedDisplayRate()).FrameNumber;

	return FrameTime.Value;
}

void SNavigationToolInTime::OnFrameTimeValueChanged(const int32 InNewValue)
{
	OnFrameTimeValueCommitted(InNewValue, ETextCommit::Default);
}

void SNavigationToolInTime::OnFrameTimeValueCommitted(const int32 InNewValue, const ETextCommit::Type InCommitType)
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

	if (SubSection->SectionRange.Value.GetLowerBoundValue() == NewFrameTime)
	{
		return;
	}

	const bool bShouldTransact = !UndoTransaction.IsValid() && (InCommitType == ETextCommit::OnEnter);
	const FScopedTransaction Transaction(GetTransactionText(), bShouldTransact);

	SubSection->Modify();
	SubSection->SectionRange.Value.SetLowerBoundValue(NewFrameTime);
}

void SNavigationToolInTime::OnBeginSliderMovement()
{
	if (!UndoTransaction.IsValid())
	{
		UndoTransaction = MakeUnique<FScopedTransaction>(GetTransactionText());
	}
}

void SNavigationToolInTime::OnEndSliderMovement(const int32 InNewValue)
{
	UndoTransaction.Reset();
}

FText SNavigationToolInTime::GetTransactionText() const
{
	return LOCTEXT("SetSequenceInTimeTransaction", "Set Sequence In Time");
}

}

#undef LOCTEXT_NAMESPACE
