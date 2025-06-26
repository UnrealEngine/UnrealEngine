// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SScoreRatingComponent.h"
#include "Styles/LevelSequenceEditorStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SCheckBox.h"

#define LOCTEXT_NAMESPACE "SScoreRatingComponent"

SLATE_IMPLEMENT_WIDGET(SScoreRatingComponent)
void SScoreRatingComponent::PrivateRegisterAttributes(FSlateAttributeInitializer& AttributeInitializer)
{
	SLATE_ADD_MEMBER_ATTRIBUTE_DEFINITION_WITH_NAME(AttributeInitializer, "IconAttribute", IconAttribute, EInvalidateWidgetReason::Layout);
	SLATE_ADD_MEMBER_ATTRIBUTE_DEFINITION_WITH_NAME(AttributeInitializer, "IsCheckedAttribute", IsCheckedAttribute, EInvalidateWidgetReason::Layout);
}

SScoreRatingComponent::SScoreRatingComponent() :
	IconAttribute(*this),
	IsCheckedAttribute(*this)
{

}

void SScoreRatingComponent::Construct(const FArguments& InArgs)
{
	OnHoverStarted = InArgs._OnHoverStarted;
	OnHoverFinished = InArgs._OnHoverFinished;
	OnCheckStateChanged = InArgs._OnCheckStateChanged;
	IconAttribute.Assign(*this, InArgs._Icon);
	IsCheckedAttribute.Assign(*this, InArgs._IsChecked);

	ChildSlot
		[
			SNew(SCheckBox)
				.Padding(FMargin(0.0f))
				.Style(&FLevelSequenceEditorStyle::Get()->GetWidgetStyle<FCheckBoxStyle>("ScoreRatingComponent"))
				.IsChecked_Lambda([&IsChecked = this->IsCheckedAttribute]() -> ECheckBoxState { return IsChecked.Get() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged(FOnCheckStateChanged::CreateLambda([this, &OnCheckStateChanged = this->OnCheckStateChanged](ECheckBoxState State) 
					{
						OnCheckStateChanged.ExecuteIfBound(State == ECheckBoxState::Checked); 
					}))
				[
					SNew(SImage)
						.ColorAndOpacity(FSlateColor::UseForeground())
						.Image(InArgs._Icon.Get())
				]
		];
}

void SScoreRatingComponent::OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	SCompoundWidget::OnMouseEnter(MyGeometry, MouseEvent);
	OnHoverStarted.ExecuteIfBound();
}

void SScoreRatingComponent::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	SCompoundWidget::OnMouseLeave(MouseEvent);
	OnHoverFinished.ExecuteIfBound();
}

#undef LOCTEXT_NAMESPACE
