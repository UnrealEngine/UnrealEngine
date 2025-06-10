// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextStyle.h"
#include "Brushes/SlateBoxBrush.h"
#include "Styling/SlateStyleRegistry.h"
#include "Brushes/SlateImageBrush.h"
#include "Styling/CoreStyle.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Styling/SlateTypes.h"
#include "Misc/Paths.h"
#include "Styling/StyleColors.h"
#include "Styling/SlateStyleMacros.h"


FAnimNextStyle::FAnimNextStyle()
	: FSlateStyleSet(TEXT("AnimNextStyle"))
{
	const FString EngineSlateContentDir = FPaths::EngineContentDir() / TEXT("Slate");
	const FString EngineEditorSlateContentDir = FPaths::EngineContentDir() / TEXT("Editor/Slate");
	SetCoreContentRoot(EngineSlateContentDir);

	const FString AnimNextPluginContentDir = FPaths::EnginePluginsDir() / TEXT("Experimental/AnimNext/Resources");
	SetContentRoot(AnimNextPluginContentDir);

	const FTextBlockStyle& NormalText = FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText");
	const FComboButtonStyle& ComboButtonStyle = FCoreStyle::Get().GetWidgetStyle<FComboButtonStyle>("ComboButton");

	// Trait details labels
	Set("AnimNext.TraitDetails.Label", FTextBlockStyle(NormalText)
		.SetFont(FAppStyle::GetFontStyle(TEXT("PropertyWindow.BoldFont")))
		.SetFontSize(7));

	Set("AnimNext.TraitDetails.Background", new FSlateRoundedBoxBrush(FStyleColors::Hover, 6.f));

	// Add trait combo button
	const FButtonStyle AddButtonStyle = FButtonStyle()
		.SetNormal(FSlateRoundedBoxBrush(FStyleColors::Hover, 3.0f))
		.SetHovered(FSlateRoundedBoxBrush(FStyleColors::Primary, 3.0f))
		.SetPressed(FSlateRoundedBoxBrush(FStyleColors::Primary, 3.0f))
		.SetNormalForeground(FStyleColors::Transparent)
		.SetHoveredForeground(FStyleColors::Hover)
		.SetPressedForeground(FStyleColors::Foreground)
		.SetNormalPadding(FMargin(6, 2, 6, 2))
		.SetPressedPadding(FMargin(6, 3, 6, 1));

	Set("AnimNext.TraitDetails.AddButton", FComboButtonStyle(ComboButtonStyle).SetButtonStyle(AddButtonStyle));
}

void FAnimNextStyle::Register()
{
	FSlateStyleRegistry::RegisterSlateStyle(Get());
}

void FAnimNextStyle::Unregister()
{
	FSlateStyleRegistry::UnRegisterSlateStyle(Get());
}

FAnimNextStyle& FAnimNextStyle::Get()
{
	static FAnimNextStyle Instance;
	return Instance;
}
