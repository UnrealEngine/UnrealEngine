// Copyright Epic Games, Inc. All Rights Reserved.

#include "Style/CharacterEditToolsEditorStyle.h"

// Core
#include "Misc/Paths.h"

// Projects
#include "Interfaces/IPluginManager.h"

// SlateCore
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"

FCharacterEditToolsEditorStyle::FCharacterEditToolsEditorStyle()
	: FSlateStyleSet{ TEXT("CharacterEditToolsStyle") }
{
	// Icon assets live in this plugin's content; host editors reuse this set instead of copying them.
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(UE_PLUGIN_NAME);
	if (ensure(Plugin.IsValid()))
	{
		SetContentRoot(Plugin->GetContentDir());
	}
	
	SetCoreContentRoot(FPaths::EngineContentDir() / TEXT("Slate"));

	const FVector2D Icon16{ 16.0, 16.0 };

	// Shared tool/command icons, referenced by the shared commands as FSlateIcon(GetStyleSetName(), "<Key>").
	Set(TEXT("CharacterEditTools.Materials"), new IMAGE_BRUSH_SVG("UI/Icons/Ribbon_Materials", Icon16));
	Set(TEXT("CharacterEditTools.Eyes"), new IMAGE_BRUSH_SVG("UI/Icons/Tools_Materials_Eyes", Icon16));
	Set(TEXT("CharacterEditTools.Makeup"), new IMAGE_BRUSH_SVG("UI/Icons/Tools_Head_Model", Icon16));
	Set(TEXT("CharacterEditTools.Skin"), new IMAGE_BRUSH_SVG("UI/Icons/Tools_Materials_Skin", Icon16));
	Set(TEXT("CharacterEditTools.PreviewMaterial"), new IMAGE_BRUSH(TEXT("UI/Viewport/ViewportClayMaterial"), Icon16));
	Set(TEXT("CharacterEditTools.HeadAndBody"), new IMAGE_BRUSH_SVG("UI/Icons/Ribbon_Body", Icon16));
	Set(TEXT("CharacterEditTools.Sculpt"), new IMAGE_BRUSH_SVG("UI/Icons/Manipulator_SculptHead", Icon16));
	Set(TEXT("CharacterEditTools.Move"), new IMAGE_BRUSH(TEXT("UI/Icons/FaceMoveTool_16"), Icon16));
}

void FCharacterEditToolsEditorStyle::Register()
{
	FSlateStyleRegistry::RegisterSlateStyle(Get());
}

void FCharacterEditToolsEditorStyle::Unregister()
{
	FSlateStyleRegistry::UnRegisterSlateStyle(Get());
}

const FCharacterEditToolsEditorStyle& FCharacterEditToolsEditorStyle::Get()
{
	static FCharacterEditToolsEditorStyle Inst;
	return Inst;
}
