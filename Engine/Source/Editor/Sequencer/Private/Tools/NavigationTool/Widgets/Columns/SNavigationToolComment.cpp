// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNavigationToolComment.h"
#include "Tools/NavigationTool/Items/INavigationToolItem.h"
#include "Tools/NavigationTool/Items/NavigationToolItemUtils.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Widgets/SNavigationToolTreeRow.h"
#include "TrackEditors/SubTrackEditorBase.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SScrollBox.h"

#define LOCTEXT_NAMESPACE "SNavigationToolComment"

namespace UE::Sequencer::NavigationTool
{

void SNavigationToolComment::Construct(const FArguments& InArgs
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
			SNew(SEditableTextBox)
			.Text(this, &SNavigationToolComment::GetCommentText)
			.OnTextChanged(this, &SNavigationToolComment::OnCommentTextChanged)
			.OnTextCommitted(this, &SNavigationToolComment::OnCommentTextCommitted)
		];
}

SNavigationToolComment::~SNavigationToolComment()
{
}

FString SNavigationToolComment::GetMetaDataComment() const
{
	UMovieSceneMetaData* const SequenceMetaData = GetSequenceItemMetaData(WeakItem.Pin());
	if (IsValid(SequenceMetaData))
	{
		return SequenceMetaData->GetNotes();
	}
	return FString();
}

FText SNavigationToolComment::GetCommentText() const
{
	return FText::FromString(GetMetaDataComment());
}

void SNavigationToolComment::OnCommentTextChanged(const FText& InNewText)
{
	OnCommentTextCommitted(InNewText, ETextCommit::Default);
}

void SNavigationToolComment::OnCommentTextCommitted(const FText& InNewText, const ETextCommit::Type InCommitType)
{
	const FNavigationToolSequence* const SequenceItem = WeakItem.Pin()->CastTo<FNavigationToolSequence>();
	if (!SequenceItem)
	{
		return;
	}

	UMovieSceneSequence* const Sequence = SequenceItem->GetSequence();
	if (!IsValid(Sequence))
	{
		return;
	}

	UMovieSceneMetaData* const SequenceMetaData = FSubTrackEditorUtil::FindOrAddMetaData(Sequence);
	if (!IsValid(SequenceMetaData))
	{
		return;
	}

	if (InNewText.ToString().Equals(SequenceMetaData->GetNotes(), ESearchCase::CaseSensitive))
	{
		return;
	}

	const bool bShouldTransact = (InCommitType != ETextCommit::Default);
	const FScopedTransaction Transaction(GetTransactionText(), bShouldTransact);

	Sequence->Modify();
	SequenceMetaData->SetNotes(InNewText.ToString());
}

FText SNavigationToolComment::GetTransactionText() const
{
	return LOCTEXT("SetSequenceCommentTransaction", "Set Sequence Comment");
}

}

#undef LOCTEXT_NAMESPACE
