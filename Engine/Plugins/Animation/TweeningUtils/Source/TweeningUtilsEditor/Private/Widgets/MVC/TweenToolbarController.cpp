// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/MVC/TweenToolbarController.h"

#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Math/Abstraction/ITweenFunctionContainer.h"
#include "Math/Color.h"
#include "TweeningUtilsCommands.h"
#include "Widgets/MVC/Models/FunctionBasedTweenModel.h"
#include "Widgets/MVC/STweenView.h"

namespace UE::TweeningUtilsEditor
{
FTweenToolbarController::FTweenToolbarController(
	const TSharedRef<FFunctionBasedTweenModel>& InModel,
	const TSharedRef<FUICommandList>& InCommandList,
	const TSharedRef<ITweenFunctionContainer>& InTweenFunctions
	)
	: TweenModel(InModel)
	, CommandList(InCommandList)
	, TweenFunctions(InTweenFunctions)
{
	// Function changing commands
	TweenFunctions->ForEachFunction([this](const TSharedRef<ITweenFunction>& InFunction)
	{
		CommandList->MapAction(TweenFunctions->GetCommandForFunction(
			InFunction),
			FUIAction(
			   FExecuteAction::CreateRaw(this, &FTweenToolbarController::SetBlendFunction, InFunction.ToSharedPtr()),
			   {},
			   FIsActionChecked::CreateRaw(this, &FTweenToolbarController::IsBlendFunctionSelected, InFunction.ToSharedPtr())
			)
		);
	});

	InCommandList->MapAction(FTweeningUtilsCommands::Get().ToggleOvershootMode,
		FUIAction(
			FExecuteAction::CreateRaw(this, &FTweenToolbarController::ToggleOvershootMode),
			FCanExecuteAction(),
			FIsActionChecked::CreateRaw(this, &FTweenToolbarController::IsOvershootModeEnabled)
			)
);
}

FTweenToolbarController::~FTweenToolbarController()
{
	// Function changing commands
	TweenFunctions->ForEachFunction([this](const TSharedRef<ITweenFunction>& InFunction)
	{
		CommandList->UnmapAction(TweenFunctions->GetCommandForFunction(InFunction));
	});
	
	CommandList->UnmapAction(FTweeningUtilsCommands::Get().ToggleOvershootMode);
}

void FTweenToolbarController::AddToToolbar(FToolBarBuilder& ToolBarBuilder, TAttribute<TOptional<float>> InOverrideSliderPosition) const
{
	ToolBarBuilder.SetLabelVisibility(EVisibility::Visible);
	ToolBarBuilder.AddComboButton(
	   FUIAction(),
	   FOnGetContent::CreateRaw(this, &FTweenToolbarController::MakeTweenModeMenu),
	   TAttribute<FText>::CreateRaw(this, &FTweenToolbarController::GetLabelForComboBox),
	   TAttribute<FText>::CreateRaw(this, &FTweenToolbarController::GetToolTipForComboBox),
	   TAttribute<FSlateIcon>::CreateRaw(this, &FTweenToolbarController::GetIconForComboBox)
	   );
	ToolBarBuilder.SetLabelVisibility(EVisibility::Collapsed);
		
	ToolBarBuilder.AddWidget(
		SNew(STweenView, TweenModel)
		.SliderIcon(TAttribute<const FSlateBrush*>::CreateRaw(this, &FTweenToolbarController::GetIconForSlider))
		.SliderColor(TAttribute<FLinearColor>::CreateRaw(this, &FTweenToolbarController::GetColorForSlider))
		.OverrideSliderPosition(MoveTemp(InOverrideSliderPosition))
		);
	ToolBarBuilder.AddToolBarButton(FTweeningUtilsCommands::Get().ToggleOvershootMode);
}

TSharedRef<SWidget> FTweenToolbarController::MakeTweenModeMenu() const
{
	FMenuBuilder MenuBuilder(true, CommandList);

	TweenFunctions->ForEachFunction([this, &MenuBuilder](const TSharedRef<ITweenFunction>& InFunction)
	{
		MenuBuilder.AddMenuEntry(TweenFunctions->GetCommandForFunction(InFunction));
	});

	return MenuBuilder.MakeWidget();
}

FText FTweenToolbarController::GetLabelForComboBox() const
{
	return TweenFunctions->GetLabelForFunction(TweenModel->GetTweenFunction());
}

FText FTweenToolbarController::GetToolTipForComboBox() const
{
	return TweenFunctions->GetToolTipForFunction(TweenModel->GetTweenFunction());
}

FSlateIcon FTweenToolbarController::GetIconForComboBox() const
{
	return TweenFunctions->GetCommandForFunction(TweenModel->GetTweenFunction())->GetIcon();
}

void FTweenToolbarController::SetBlendFunction(TSharedPtr<ITweenFunction> InFunction) const
{
	const TSharedRef<ITweenFunction> FunctionRef = InFunction.ToSharedRef();
	TweenModel->SetTweenFunction(FunctionRef);
	OnTweenFunctionChangedDelegate.Broadcast(FunctionRef);
}

bool FTweenToolbarController::IsBlendFunctionSelected(TSharedPtr<ITweenFunction> InFunction) const
{
	return TweenModel->GetTweenFunction() == InFunction;
}

void FTweenToolbarController::ToggleOvershootMode() const
{
	TweenModel->SetScaleMode(
	   TweenModel->GetScaleMode() == ETweenScaleMode::Normalized ? ETweenScaleMode::Overshoot : ETweenScaleMode::Normalized
	   );
}

bool FTweenToolbarController::IsOvershootModeEnabled() const
{
	return TweenModel->GetScaleMode() == ETweenScaleMode::Overshoot;
}

const FSlateBrush* FTweenToolbarController::GetIconForSlider() const
{
	return TweenFunctions->GetIconForFunction(TweenModel->GetTweenFunction());
}

FLinearColor FTweenToolbarController::GetColorForSlider() const
{
	return TweenFunctions->GetColorForFunction(TweenModel->GetTweenFunction());
}
}
