// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ObjectMixerEditorStyle.h"

#include "Brushes/SlateImageBrush.h"
#include "Framework/Application/SlateApplication.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"
#include "Rendering/SlateRenderer.h"

TSharedPtr<FSlateStyleSet> FObjectMixerEditorStyle::StyleInstance = nullptr;

void FObjectMixerEditorStyle::Initialize()
{
	if (!StyleInstance.IsValid())
	{
		StyleInstance = Create();
		FSlateStyleRegistry::RegisterSlateStyle(*StyleInstance);
	}
}

void FObjectMixerEditorStyle::Shutdown()
{
	FSlateStyleRegistry::UnRegisterSlateStyle(*StyleInstance);
	ensure(StyleInstance.IsUnique());
	StyleInstance.Reset();
}

void FObjectMixerEditorStyle::ReloadTextures()
{
	FSlateApplication::Get().GetRenderer()->ReloadTextureResources();
}

const ISlateStyle& FObjectMixerEditorStyle::Get()
{
	return *StyleInstance;
}

const FName& FObjectMixerEditorStyle::GetStyleSetName() const
{
	static FName StyleName(TEXT("ObjectMixerEditor"));
	return StyleName;
}

const FSlateBrush* FObjectMixerEditorStyle::GetBrush(const FName PropertyName, const ANSICHAR* Specifier, const ISlateStyle* RequestingStyle) const
{
	return StyleInstance->GetBrush(PropertyName, Specifier);
}

#define RootToContentDir Style->RootToContentDir

TSharedRef< FSlateStyleSet > FObjectMixerEditorStyle::Create()
{
	TSharedRef<FSlateStyleSet> Style = MakeShared<FSlateStyleSet>("ObjectMixerEditor");
	
	TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("ObjectMixer"));
	if (ensure(Plugin.IsValid()))
	{
		Style->SetContentRoot(FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources")));
	}

	Style->SetCoreContentRoot(FPaths::EngineContentDir() / TEXT("Slate"));

	// Icons
	Style->Set("ObjectMixer.ToolbarButton", new IMAGE_BRUSH_SVG("Icons/ObjectMixer", CoreStyleConstants::Icon40x40));
	Style->Set("ObjectMixer.ToolbarButton.Small", new IMAGE_BRUSH_SVG("Icons/ObjectMixer", CoreStyleConstants::Icon20x20));
	
	Style->Set("ObjectMixer.Solo", new IMAGE_BRUSH_SVG("Icons/Solo", CoreStyleConstants::Icon16x16));
	Style->Set("ObjectMixer.SoloHoverOff", new IMAGE_BRUSH_SVG("Icons/DashSmall", CoreStyleConstants::Icon16x16));
	
	return Style;
}

#undef RootToContentDir
