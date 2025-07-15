// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SLevelSequenceFavoriteRating.h"
#include "MetaData/MovieSceneShotMetaData.h"
#include "Styles/LevelSequenceEditorStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/SScoreRating.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SCheckBox.h"

#define LOCTEXT_NAMESPACE "SLevelSequenceFavoriteRating"

void SLevelSequenceFavoriteRating::Construct(const FArguments& InArgs)
{
	WeakLevelSequence = InArgs._LevelSequence;

	ChildSlot
		[
			SNew(SHorizontalBox)

				// Thumbs down
				+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SCheckBox)
							.Padding(FMargin(0.0, 0.0, 8.0, 0.0))
							.Style(&FLevelSequenceEditorStyle::Get()->GetWidgetStyle<FCheckBoxStyle>("NoGoodWidget"))
							.ToolTipText(LOCTEXT("MarkLevelSequenceAsNoGoodTooltip", "Mark as No Good"))
							.IsChecked_Lambda([&WeakLevelSequence = this->WeakLevelSequence]()->ECheckBoxState
								{
									bool bValue = false;
									if (UMovieSceneShotMetaData* MetaData = WeakLevelSequence.IsValid() ? WeakLevelSequence.Pin()->FindMetaData<UMovieSceneShotMetaData>() : nullptr)
									{
										bValue = MetaData->GetIsNoGood().IsSet() ? MetaData->GetIsNoGood().GetValue() : false;
									}
									return bValue ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
								})
							.OnCheckStateChanged(FOnCheckStateChanged::CreateLambda([&WeakLevelSequence = this->WeakLevelSequence](ECheckBoxState State)
								{
									if (UMovieSceneShotMetaData* MetaData = WeakLevelSequence.IsValid() ? WeakLevelSequence.Pin()->FindOrAddMetaData<UMovieSceneShotMetaData>() : nullptr)
									{
										MetaData->SetIsNoGood(State == ECheckBoxState::Checked);
									}
								}))
							[
								SNew(SImage)
									.ColorAndOpacity(FSlateColor::UseForeground())
									.Image(FLevelSequenceEditorStyle::Get()->GetBrush("LevelSequenceEditor.ThumbsDown"))
							]
					]

				// Flagged
				+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SCheckBox)
							.Padding(FMargin(8.0, 0.0, 16.0, 0.0))
							.Style(&FLevelSequenceEditorStyle::Get()->GetWidgetStyle<FCheckBoxStyle>("FlaggedWidget"))
							.ToolTipText(LOCTEXT("FlagLevelSequenceTooltip", "Flag"))
							.IsChecked_Lambda([&WeakLevelSequence = this->WeakLevelSequence]()->ECheckBoxState
								{
									bool bValue = false;
									if (UMovieSceneShotMetaData* MetaData = WeakLevelSequence.IsValid() ? WeakLevelSequence.Pin()->FindMetaData<UMovieSceneShotMetaData>() : nullptr)
									{
										bValue = MetaData->GetIsFlagged().IsSet() ? MetaData->GetIsFlagged().GetValue() : false;
									}
									return bValue ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
								})
							.OnCheckStateChanged(FOnCheckStateChanged::CreateLambda([&WeakLevelSequence = this->WeakLevelSequence](ECheckBoxState State)
								{
									if (UMovieSceneShotMetaData* MetaData = WeakLevelSequence.IsValid() ? WeakLevelSequence.Pin()->FindOrAddMetaData<UMovieSceneShotMetaData>() : nullptr)
									{
										MetaData->SetIsFlagged(State == ECheckBoxState::Checked);
									}
								}))
							[
								SNew(SImage)
									.ColorAndOpacity(FSlateColor::UseForeground())
									.Image(FLevelSequenceEditorStyle::Get()->GetBrush("LevelSequenceEditor.Flag"))
							]
					]

				// Rating
				+ SHorizontalBox::Slot()
					.AutoWidth()
					.HAlign(HAlign_Right)
					[
						SNew(SScoreRating)
							.MaxScore(3)
							.OnScoreChanged_Lambda([&WeakLevelSequence = this->WeakLevelSequence](int32 NewScore)
								{
									if (UMovieSceneShotMetaData* MetaData = WeakLevelSequence.IsValid() ? WeakLevelSequence.Pin()->FindOrAddMetaData<UMovieSceneShotMetaData>() : nullptr)
									{
										if (NewScore > 0)
										{
											MetaData->SetFavoriteRating(NewScore);
										}
										else
										{
											MetaData->ClearFavoriteRating();
										}
									}
								})
							.Score_Lambda([&WeakLevelSequence = this->WeakLevelSequence]() -> int32
								{
									UMovieSceneShotMetaData* MetaData = WeakLevelSequence.IsValid() ? WeakLevelSequence.Pin()->FindMetaData<UMovieSceneShotMetaData>() : nullptr;
									return MetaData && MetaData->GetFavoriteRating().IsSet() ? MetaData->GetFavoriteRating().GetValue() : 0;
								})

					]
		];
}

#undef LOCTEXT_NAMESPACE
