// Copyright Epic Games, Inc. All Rights Reserved.


#include "SolarisEditorStyle.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Styling/SlateTypes.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"
#include "Brushes/SlateImageBrush.h"
#include "Framework/Application/SlateApplication.h"
#include "Interfaces/IPluginManager.h"

TSharedPtr<FSlateStyleSet> FSolarisEditorStyle::SolarisEditorStyleInstance = nullptr;

const FName FSolarisEditorStyle::BuildScriptsIconStyleName = "SolarisEditor.BuildScripts";
const FName FSolarisEditorStyle::BuildScriptsLoadingIconStyleName = "SolarisEditor.BuildScriptsLoading";
const FName FSolarisEditorStyle::BuildScriptsLoadingBaseIconStyleName = "SolarisEditor.BuildScriptsLoadingBase";
const FName FSolarisEditorStyle::BuildScriptsLoadingSpinnerIconStyleName = "SolarisEditor.BuildScriptsLoadingSpinner";
const FName FSolarisEditorStyle::BuildScriptsSuccessIconStyleName = "SolarisEditor.BuildScriptsSuccess";
const FName FSolarisEditorStyle::BuildScriptsWarningIconStyleName = "SolarisEditor.BuildScriptsWarning";
const FName FSolarisEditorStyle::BuildScriptsErrorIconStyleName = "SolarisEditor.BuildScriptsError";
const FName FSolarisEditorStyle::BuildScriptsEditsNotCompiledIconStyleName = "SolarisEditor.BuildScriptsEditsNotCompiled";
const FName FSolarisEditorStyle::EditIconStyleName = "SolarisEditor.EditIcon";
const FName FSolarisEditorStyle::OpenInVerseIcon = "SolarisEditor.OpenInVerse";
const FName FSolarisEditorStyle::VerseIcon = "SolarisEditor.VerseIcon";
const FName FSolarisEditorStyle::VerseExplorer = "SolarisEditor.VerseExplorer";
const FName FSolarisEditorStyle::VerseLog = "SolarisEditor.VerseLog";
const FName FSolarisEditorStyle::VerseVarBackground = "SolarisEditor.VerseVarBackground";
const FName FSolarisEditorStyle::VerseErrorOutline = "SolarisEditor.VerseErrorOutline";

void FSolarisEditorStyle::Shutdown()
{
	if (SolarisEditorStyleInstance.IsValid())
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*SolarisEditorStyleInstance);
		ensure(SolarisEditorStyleInstance.IsUnique());
		SolarisEditorStyleInstance.Reset();
	}
}

void FSolarisEditorStyle::ReloadTextures()
{
	FSlateApplication::Get().GetRenderer()->ReloadTextureResources();
}

const ISlateStyle& FSolarisEditorStyle::Get()
{
	if (!SolarisEditorStyleInstance.IsValid())
	{
		SolarisEditorStyleInstance = Create();
		FSlateStyleRegistry::RegisterSlateStyle(*SolarisEditorStyleInstance);
	}
	return *SolarisEditorStyleInstance;
}

FName FSolarisEditorStyle::GetStyleSetName()
{
	static FName StyleSetName(TEXT("SolarisEditorStyle"));
	return StyleSetName;
}

#define IMAGE_BRUSH( RelativePath, ... ) FSlateImageBrush( Style->RootToContentDir( RelativePath, TEXT(".png") ), __VA_ARGS__ )
#define IMAGE_BRUSH_SVG( RelativePath, ... ) FSlateVectorImageBrush( Style->RootToContentDir( RelativePath, TEXT(".svg") ), __VA_ARGS__ )

TSharedRef<FSlateStyleSet> FSolarisEditorStyle::Create()
{
	TSharedRef<FSlateStyleSet> Style = MakeShareable(new FSlateStyleSet(FSolarisEditorStyle::GetStyleSetName()));

	Style->SetContentRoot(IPluginManager::Get().FindPlugin(TEXT("Solaris"))->GetBaseDir() / TEXT("Resources"));
	
	Style->Set(FSolarisEditorStyle::BuildScriptsIconStyleName, new IMAGE_BRUSH_SVG("Icons/Icon_BuildScripts", CoreStyleConstants::Icon20x20));
	Style->Set(FSolarisEditorStyle::BuildScriptsLoadingIconStyleName, new IMAGE_BRUSH_SVG("Icons/Icon_BuildScriptsLoading", CoreStyleConstants::Icon20x20));
	Style->Set(FSolarisEditorStyle::BuildScriptsLoadingBaseIconStyleName, new IMAGE_BRUSH_SVG("Icons/Icon_BuildScriptsLoadingBase", CoreStyleConstants::Icon20x20));
	Style->Set(FSolarisEditorStyle::BuildScriptsLoadingSpinnerIconStyleName, new IMAGE_BRUSH_SVG("Icons/Icon_BuildScriptsLoadingSpinner", CoreStyleConstants::Icon10x10));
	Style->Set(FSolarisEditorStyle::BuildScriptsSuccessIconStyleName, new IMAGE_BRUSH_SVG("Icons/Icon_BuildScriptsSuccess", CoreStyleConstants::Icon20x20));
	Style->Set(FSolarisEditorStyle::BuildScriptsWarningIconStyleName, new IMAGE_BRUSH_SVG("Icons/Icon_BuildScriptsWarning", CoreStyleConstants::Icon20x20));
	Style->Set(FSolarisEditorStyle::BuildScriptsErrorIconStyleName, new IMAGE_BRUSH_SVG("Icons/Icon_BuildScriptsError", CoreStyleConstants::Icon20x20));
	Style->Set(FSolarisEditorStyle::BuildScriptsEditsNotCompiledIconStyleName, new IMAGE_BRUSH_SVG("Icons/Icon_BuildScriptsEditsNotCompiled", CoreStyleConstants::Icon20x20));
	Style->Set(FSolarisEditorStyle::EditIconStyleName, new IMAGE_BRUSH_SVG("Icons/Icon_Edit", CoreStyleConstants::Icon20x20));
	Style->Set(FSolarisEditorStyle::OpenInVerseIcon, new IMAGE_BRUSH_SVG("Icons/Icon_OpenInVerse", CoreStyleConstants::Icon20x20));
	Style->Set(FSolarisEditorStyle::VerseIcon, new IMAGE_BRUSH_SVG("Icons/Icon_Verse", CoreStyleConstants::Icon20x20));
	Style->Set(FSolarisEditorStyle::VerseExplorer, new IMAGE_BRUSH_SVG("Icons/Icon_VerseExplorer", CoreStyleConstants::Icon20x20));
	Style->Set(FSolarisEditorStyle::VerseLog, new IMAGE_BRUSH_SVG("Icons/Icon_VerseLog", CoreStyleConstants::Icon20x20));
	Style->Set(FSolarisEditorStyle::VerseVarBackground, new FSlateRoundedBoxBrush(FStyleColors::Hover, FStyleColors::Secondary, 1.0f));
	Style->Set(FSolarisEditorStyle::VerseErrorOutline, new FSlateRoundedBoxBrush(FStyleColors::Transparent, 4.0f, FStyleColors::Error, 3.0f));
	
	return Style;
}

#undef IMAGE_BRUSH
#undef IMAGE_BRUSH_SVG
