// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/MVC/TweenMouseSlidingController.h"

#include "HAL/IConsoleManager.h"
#include "Misc/Attribute.h"
#include "TweeningUtilsCommands.h"
#include "TweeningUtilsStyle.h"
#include "Widgets/TweenSliderStyle.h"
#include "Widgets/MVC/Models/TweenModel.h"

namespace UE::TweeningUtilsEditor
{
static TAutoConsoleVariable<float> CVarOverrideTweenSliderWidth(
	TEXT("CurveEditor.SliderMouseWidth"),
	-1.f,
	TEXT("Specify positive value to override the sliding width. Non-positive will result in the default being used.")
	);
	
FTweenMouseSlidingController::FTweenMouseSlidingController(
	TAttribute<float> InMaxSlideWidthAttr,
	const TSharedRef<FTweenModel>& InModel,
	const TSharedRef<FUICommandList>& InCommandList,
	TSharedPtr<FUICommandInfo> InDragSliderCommand
	)
	: FMouseSlidingController(
		TAttribute<float>::CreateLambda([Attr = MoveTemp(InMaxSlideWidthAttr)]()
		{
			const float CVarOverride = CVarOverrideTweenSliderWidth.GetValueOnGameThread();
			return CVarOverride <= 0.f ? Attr.Get() : CVarOverride;
		}),
		InCommandList, MoveTemp(InDragSliderCommand)
		)
	, TweenModel(InModel)
{
	OnStartSliding().AddSP(TweenModel, &FTweenModel::StartBlendOperation);
	OnStopSliding().AddRaw(this, &FTweenMouseSlidingController::OnSliderEndMove);
	OnUpdateSliding().AddRaw(this, &FTweenMouseSlidingController::OnSliderMove);
}

FTweenMouseSlidingController::FTweenMouseSlidingController(const TSharedRef<FTweenModel>& InModel, const TSharedRef<FUICommandList>& InCommandList)
	: FTweenMouseSlidingController(
		FTweeningUtilsStyle::Get().GetWidgetStyle<FTweenSliderStyle>("TweenSlider").BarDimensions.X,
		InModel,
		InCommandList,
		FTweeningUtilsCommands::Get().DragAnimSliderTool
	)
{}

void FTweenMouseSlidingController::OnSliderEndMove()
{
	CurrentSliderPosition.Reset();
	TweenModel->StopBlendOperation();
}
	
void FTweenMouseSlidingController::OnSliderMove(float InValue)
{
	CurrentSliderPosition = InValue;
	TweenModel->BlendValues(InValue);
}
}
