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

	SetAssetWizardStyles();
}

void FAnimNextStyle::SetAssetWizardStyles()
{
	const FVector2D Icon16x16(16.0f, 16.0f);
	const FVector2D Icon64x64(64.0f, 64.0f);
	
	Set("AssetWizard.OpenExternal", new FSlateVectorImageBrush(RootToContentDir("Icons/Wizard/OpenExternal.svg"),Icon16x16));
	Set("AssetWizard.Template", new FSlateVectorImageBrush(RootToContentDir("Icons/Wizard/Template.svg"),Icon64x64));

	Set("AssetWizard.TemplateTag.OuterBorder", new FSlateRoundedBoxBrush(FStyleColors::AccentGray, 4.0f));
	Set("AssetWizard.TemplateTag.InnerBorder", new FSlateRoundedBoxBrush(FStyleColors::Recessed, 4.0f));

	Set("AssetWizard.TemplateFolderBackground", new FSlateRoundedBoxBrush(EStyleColor::Panel, 4.0f));
	Set("AssetWizard.TemplateFolderHoverBackground", new FSlateRoundedBoxBrush(FStyleColors::Hover, 4.0f));
	Set("AssetWizard.TemplateFolderSelectedBackground", new FSlateRoundedBoxBrush(FStyleColors::Primary, 4.0f));
	Set("AssetWizard.TemplateFolderHoverSelectedBackground", new FSlateRoundedBoxBrush(FStyleColors::PrimaryHover, 4.0f));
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
