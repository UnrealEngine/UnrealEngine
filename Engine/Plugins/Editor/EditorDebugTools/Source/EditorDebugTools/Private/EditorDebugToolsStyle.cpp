// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditorDebugToolsStyle.h"
#include "Brushes/SlateImageBrush.h"
#include "Styling/SlateStyleRegistry.h"
#include "Interfaces/IPluginManager.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleMacros.h"

TSharedPtr< FSlateStyleSet > FEditorDebugToolsStyle::StyleInstance = NULL;

#define RootToPluginContentDir Style->RootToContentDir

void FEditorDebugToolsStyle::Initialize()
{
	if (!StyleInstance.IsValid())
	{
		StyleInstance = Create();
		FSlateStyleRegistry::RegisterSlateStyle(*StyleInstance);
	}
}

void FEditorDebugToolsStyle::Shutdown()
{
	FSlateStyleRegistry::UnRegisterSlateStyle(*StyleInstance);
	ensure(StyleInstance.IsUnique());
	StyleInstance.Reset();
}

FName FEditorDebugToolsStyle::GetStyleSetName()
{
	static FName StyleSetName(TEXT("EditorDebugToolsStyle"));
	return StyleSetName;
}

TSharedRef< FSlateStyleSet > FEditorDebugToolsStyle::Create()
{
	TSharedRef< FSlateStyleSet > Style = MakeShareable(new FSlateStyleSet("EditorDebugToolsStyle"));
	Style->SetContentRoot(IPluginManager::Get().FindPlugin("EditorDebugTools")->GetBaseDir() / TEXT("Resources/Slate"));

	// Gamma reference.
	Style->Set("GammaReference", new IMAGE_PLUGIN_BRUSH("GammaReference", FVector2f(256, 128)));

	return Style;
}



const ISlateStyle& FEditorDebugToolsStyle::Get()
{
	return *StyleInstance;
}

#undef RootToPluginContentDir
