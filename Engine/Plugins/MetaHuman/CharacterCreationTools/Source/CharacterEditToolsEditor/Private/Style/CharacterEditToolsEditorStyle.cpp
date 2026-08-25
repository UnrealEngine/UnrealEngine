// Copyright Epic Games, Inc. All Rights Reserved.

#include "Style/CharacterEditToolsEditorStyle.h"

// Core
#include "Misc/Paths.h"

// Projects
#include "Interfaces/IPluginManager.h"

// SlateCore
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/StyleColors.h"

FCharacterEditToolsEditorStyle::FCharacterEditToolsEditorStyle()
	: FSlateStyleSet{ TEXT("CharacterEditToolsStyle") }
{
	// Icon assets live in this plugin's content; host editors reuse this set instead of copying them.
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(UE_PLUGIN_NAME);
	if (ensure(Plugin.IsValid()))
	{
		SetContentRoot(Plugin->GetContentDir());
	}
	
	// NOTE: core root deliberately points at Editor/Slate (not the shared Engine/Slate tree) so
	// CORE_*_SVG macros below can reach Starship editor icons, e.g. Starship/Common/TransformMove_16.
	SetCoreContentRoot(FPaths::EngineContentDir() / TEXT("Editor/Slate"));

	const FVector2D Icon16{ 16.0, 16.0 };

	// Shared tool/command icons, referenced by the shared commands as FSlateIcon(GetStyleSetName(), "<Key>").
	// Copy (not alias) so this style set owns and safely deletes its own brush instance.
	Set(TEXT("CharacterEditTools.PreviewMaterial"), new FSlateBrush(*FAppStyle::GetBrush("ClassIcon.Material")));
	Set(TEXT("CharacterEditTools.Materials"), new IMAGE_BRUSH_SVG("UI/Icons/Ribbon_Materials", Icon16));
	Set(TEXT("CharacterEditTools.HeadAndBody"), new IMAGE_BRUSH_SVG("UI/Icons/Ribbon_HeadAndBody", Icon16));
	Set(TEXT("CharacterEditTools.Eyes"), new IMAGE_BRUSH_SVG("UI/Icons/Tool_Materials_Eyes", Icon16));
	Set(TEXT("CharacterEditTools.Makeup"), new IMAGE_BRUSH_SVG("UI/Icons/Tool_Materials_Makeup", Icon16));
	Set(TEXT("CharacterEditTools.Skin"), new IMAGE_BRUSH_SVG("UI/Icons/Tool_Materials_Skin", Icon16));
	Set(TEXT("CharacterEditTools.Sculpt"), new IMAGE_BRUSH_SVG("UI/Icons/Tool_Head_Sculpt", Icon16));
	Set(TEXT("CharacterEditTools.Move"), new CORE_IMAGE_BRUSH_SVG("Starship/Common/TransformMove_16", Icon16));
	Set(TEXT("CharacterEditTools.BodyType"), new IMAGE_BRUSH_SVG("UI/Icons/Tool_Body_Type", Icon16));

	Set(TEXT("CharacterEditTools.Wardrobe.StateOverlay"), new FSlateRoundedBoxBrush(FLinearColor(0.0f, 0.0f, 0.0f, 0.6f), 4.0f));
	Set(TEXT("CharacterEditTools.Wardrobe.StateOverlayBackground"), FLinearColor(0.5f, 0.5f, 0.5f, 0.6f));
	Set(TEXT("CharacterEditTools.Wardrobe.StateOverlayIconSize"), 12.f);
	Set(TEXT("CharacterEditTools.Wardrobe.WornState"), new IMAGE_BRUSH_SVG("UI/Icons/Tool_Wardrobe_Active", Icon16));
	Set(TEXT("CharacterEditTools.Wardrobe.PreparedState"), new FSlateBrush(*FAppStyle::Get().GetBrush("Icons.Success")));
	Set(TEXT("CharacterEditTools.Wardrobe.PreparedTint"), FStyleColors::White.GetSpecifiedColor());
	Set(TEXT("CharacterEditTools.Wardrobe.WornTint"), FStyleColors::White.GetSpecifiedColor());
	Set(TEXT("CharacterEditTools.Wardrobe.UnwornTileTint"), FStyleColors::White.GetSpecifiedColor());
	Set(TEXT("CharacterEditTools.Wardrobe.SectionBodyMaxHeight"), 320.f);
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
