// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ExampleCharacterFXEditorStyle.h"
#include "ExampleCharacterFXEditorCommands.h"
#include "Styling/SlateTypes.h"
#include "Styling/CoreStyle.h"
#include "EditorStyleSet.h"
#include "Styling/SlateStyleMacros.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"

const FName FExampleCharacterFXEditorStyle::StyleName("ExampleCharacterFXEditorStyle");

FString FExampleCharacterFXEditorStyle::InContent(const FString& RelativePath, const TCHAR* Extension)
{
	static FString ContentDir = IPluginManager::Get().FindPlugin(TEXT("ExampleCharacterFXEditor"))->GetContentDir();
	FString Path = (ContentDir / RelativePath) + Extension;
	return Path;
}

#define RootToPluginContentDir FExampleCharacterFXEditorStyle::InContent

FExampleCharacterFXEditorStyle::FExampleCharacterFXEditorStyle()
	: FSlateStyleSet(StyleName)
{
	// Used FUVEditorStyle and FModelingToolsEditorModeStyle and as models

	// Some standard icon sizes used elsewhere in the editor
	const FVector2D Icon28x28(28.0f, 28.0f);
	const FVector2D Icon120(120.0f, 120.0f);

	// Icon sizes used in this style set
	const FVector2f ViewportToolbarIconSize = CoreStyleConstants::Icon16x16;
	const FVector2f ToolbarIconSize = CoreStyleConstants::Icon20x20;

	FString ContentDir = IPluginManager::Get().FindPlugin(TEXT("ExampleCharacterFXEditor"))->GetContentDir();
	SetContentRoot(ContentDir);
	SetCoreContentRoot(FPaths::EngineContentDir() / TEXT("Slate"));

	FString PropertyNameString = "ExampleCharacterFXEditor." + FExampleCharacterFXEditorCommands::BeginAttributeEditorToolIdentifier;
	Set(*PropertyNameString, new IMAGE_PLUGIN_BRUSH("Icons/AttributeEditor_40x", ToolbarIconSize));

	FSlateStyleRegistry::RegisterSlateStyle(*this);
}

FExampleCharacterFXEditorStyle::~FExampleCharacterFXEditorStyle()
{
	FSlateStyleRegistry::UnRegisterSlateStyle(*this);
}

FExampleCharacterFXEditorStyle& FExampleCharacterFXEditorStyle::Get()
{
	static FExampleCharacterFXEditorStyle Inst;
	return Inst;
}

#undef RootToPluginContentDir
