// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/MVC/STweenView.h"

#include "Styling/AppStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/MVC/Models/TweenModel.h"
#include "Widgets/STweenSlider.h"

namespace UE::TweeningUtilsEditor
{
void STweenView::Construct(const FArguments& InArgs, const TSharedRef<FTweenModel>& InTweenModel)
{
	check(InArgs._SliderIcon.IsSet() || InArgs._SliderIcon.IsBound());
	check(InArgs._SliderColor.IsSet() || InArgs._SliderColor.IsBound());
	
	TweenModel = InTweenModel;

	// STweenView is placed in toolbars.
	// We want STweenSlider's foreground color to be the same as that of the SComboButton from which you pick functions for color consistency.
	// Effectively, FComboButtons in the toolbar use this style color.
	SetForegroundColor(FAppStyle::GetSlateColor("DefaultForeground"));
	
	ChildSlot
	[
		SNew(SBox)
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Center) 
		[
			SNew(STweenSlider)
			.SliderIcon(InArgs._SliderIcon)
			.SliderColor(InArgs._SliderColor)
			.OverrideSliderPosition(InArgs._OverrideSliderPosition)
			.ScaleRenderMode(this, &STweenView::GetBarRenderMode)
			.OnSliderDragStarted(this, &STweenView::OnDragStarted)
			.OnSliderDragEnded(this, &STweenView::OnDragEnded)
			.OnSliderValueDragged(this, &STweenView::OnDragValueUpdated)
			.OnPointValuePicked(this, &STweenView::OnPointPicked)
			.MapSliderValueToBlendValue(this, &STweenView::MapSliderValueToBlendValue)
		]
	];
}

ETweenScaleMode STweenView::GetBarRenderMode() const
{
	return TweenModel->GetScaleMode();
}

void STweenView::OnDragStarted()
{
	TweenModel->StartBlendOperation();
}

void STweenView::OnDragEnded()
{
	TweenModel->StopBlendOperation();
}

void STweenView::OnDragValueUpdated(float Value)
{
	TweenModel->BlendValues(Value);
}

void STweenView::OnPointPicked(float Value)
{
	TweenModel->BlendOneOff(Value);
}

float STweenView::MapSliderValueToBlendValue(float Value)
{
	return TweenModel->ScaleBlendValue(Value);
}
}
