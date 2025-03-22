// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNavigationToolHBias.h"
#include "ScopedTransaction.h"
#include "Tools/NavigationTool/Items/NavigationToolItemUtils.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/NavigationTool.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Widgets/SNavigationToolTreeRow.h"
#include "TrackEditors/SubTrackEditorBase.h"
#include "Widgets/Input/SSpinBox.h"

#define LOCTEXT_NAMESPACE "SNavigationToolHBias"

namespace UE::Sequencer::NavigationTool
{

void SNavigationToolHBias::Construct(const FArguments& InArgs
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
	if (!SequenceItem)
	{
		EmptyContent();
		return;
	}

	UMovieSceneSubSection* const SubSection = SequenceItem->GetSubSection();
	if (!IsValid(SubSection))
	{
		EmptyContent();
		return;
	}

	ChildSlot
		[
			SNew(SSpinBox<int32>)
			.Justification(ETextJustify::Center)
			.Style(&FAppStyle::Get(), TEXT("Sequencer.NavigationTool.SpinBox"))
			.Value(this, &SNavigationToolHBias::GetValue)
			.OnValueChanged(this, &SNavigationToolHBias::OnValueChanged)
			.OnValueCommitted(this, &SNavigationToolHBias::OnValueCommitted)
			.OnBeginSliderMovement(this, &SNavigationToolHBias::OnBeginSliderMovement)
			.OnEndSliderMovement(this, &SNavigationToolHBias::OnEndSliderMovement)
		];
}

int32 SNavigationToolHBias::GetValue() const
{
	UMovieSceneSubSection* const SubSection = Cast<UMovieSceneSubSection>(GetSequenceItemSubSection(WeakItem.Pin()));
	if (!IsValid(SubSection))
	{
		return 0;
	}

	return SubSection->Parameters.HierarchicalBias;
}

void SNavigationToolHBias::OnValueChanged(const int32 InNewValue)
{
	OnValueCommitted(InNewValue, ETextCommit::Default);
}

void SNavigationToolHBias::OnValueCommitted(const int32 InNewValue, const ETextCommit::Type InCommitType)
{
	UMovieSceneSubSection* const SubSection = Cast<UMovieSceneSubSection>(GetSequenceItemSubSection(WeakItem.Pin()));
	if (!IsValid(SubSection))
	{
		return;
	}

	if (InNewValue == SubSection->Parameters.HierarchicalBias)
	{
		return;
	}

	const bool bShouldTransact = !UndoTransaction.IsValid() && (InCommitType == ETextCommit::OnEnter);
	const FScopedTransaction Transaction(GetTransactionText(), bShouldTransact);

	SubSection->Modify();
	SubSection->Parameters.HierarchicalBias = InNewValue;
}

void SNavigationToolHBias::OnBeginSliderMovement()
{
	if (!UndoTransaction.IsValid())
	{
		UndoTransaction = MakeUnique<FScopedTransaction>(GetTransactionText());
	}
}

void SNavigationToolHBias::OnEndSliderMovement(const int32 InNewValue)
{
	UndoTransaction.Reset();
}

FText SNavigationToolHBias::GetTransactionText() const
{
	return LOCTEXT("SetSequenceHBiasTransaction", "Set Sequence HBias");
}

}

#undef LOCTEXT_NAMESPACE
