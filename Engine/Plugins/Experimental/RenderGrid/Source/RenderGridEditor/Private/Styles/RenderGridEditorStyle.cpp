// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Styles/RenderGridEditorStyle.h"

#include "Brushes/SlateBorderBrush.h"
#include "Brushes/SlateImageBrush.h"
#include "Framework/Application/SlateApplication.h"
#include "Interfaces/IPluginManager.h"
#include "Styling/SlateStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"


TSharedPtr<FSlateStyleSet> UE::RenderGrid::Private::FRenderGridEditorStyle::StyleInstance = nullptr;


const ISlateStyle& UE::RenderGrid::Private::FRenderGridEditorStyle::Get()
{
	return *StyleInstance;
}

void UE::RenderGrid::Private::FRenderGridEditorStyle::Initialize()
{
	if (!StyleInstance.IsValid())
	{
		StyleInstance = Create();
		FSlateStyleRegistry::RegisterSlateStyle(*StyleInstance);
	}
}

void UE::RenderGrid::Private::FRenderGridEditorStyle::Shutdown()
{
	FSlateStyleRegistry::UnRegisterSlateStyle(*StyleInstance);
	ensure(StyleInstance.IsUnique());
	StyleInstance.Reset();
}

void UE::RenderGrid::Private::FRenderGridEditorStyle::ReloadTextures()
{
	if (FSlateApplication::IsInitialized())
	{
		if (FSlateRenderer* SlateRenderer = FSlateApplication::Get().GetRenderer())
		{
			SlateRenderer->ReloadTextureResources();
		}
	}
}

FName UE::RenderGrid::Private::FRenderGridEditorStyle::GetStyleSetName()
{
	static FName StyleSetName(TEXT("RenderGridEditorStyle"));
	return StyleSetName;
}

const FLinearColor& UE::RenderGrid::Private::FRenderGridEditorStyle::GetColor(FName PropertyName, const ANSICHAR* Specifier)
{
	return StyleInstance->GetColor(PropertyName, Specifier);
}


const FSlateBrush* UE::RenderGrid::Private::FRenderGridEditorStyle::GetBrush(FName PropertyName, const ANSICHAR* Specifier)
{
	return StyleInstance->GetBrush(PropertyName, Specifier);
}

#define RootToContentDir Style->RootToContentDir
#define RootToCoreContentDir Style->RootToCoreContentDir

TSharedRef<FSlateStyleSet> UE::RenderGrid::Private::FRenderGridEditorStyle::Create()
{
	TSharedRef<FSlateStyleSet> Style = MakeShared<FSlateStyleSet>("RenderGridEditor");

	TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("RenderGrid"));
	check(Plugin.IsValid());
	if (Plugin.IsValid())
	{
		Style->SetContentRoot(FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources")));
	}

	Style->Set("ClassIcon.RenderGrid", new IMAGE_BRUSH_SVG("Icons/RenderGrid_16", CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.RenderGridBlueprint", new IMAGE_BRUSH_SVG("Icons/RenderGrid_16", CoreStyleConstants::Icon16x16));
	Style->Set("ClassThumbnail.RenderGrid", new IMAGE_BRUSH_SVG("Icons/RenderGrid_64", CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.RenderGridBlueprint", new IMAGE_BRUSH_SVG("Icons/RenderGrid_64", CoreStyleConstants::Icon64x64));

	Style->Set("Invisible",
		FButtonStyle()
		.SetNormal(FSlateNoResource())
		.SetHovered(FSlateNoResource())
		.SetPressed(FSlateNoResource())
		.SetNormalPadding(FMargin())
		.SetPressedPadding(FMargin())
	);
	Style->Set("HoverHintOnly",
		FButtonStyle()
		.SetNormal(FSlateNoResource())
		.SetHovered(CORE_BOX_BRUSH("Common/ButtonHoverHint", FMargin(4/16.0f), FLinearColor(1,1,1,0.05f)))
		.SetPressed(CORE_BOX_BRUSH("Common/ButtonHoverHint", FMargin(4/16.0f), FLinearColor(1,1,1,0.15f)))
		.SetNormalPadding(FMargin())
		.SetPressedPadding(FMargin())
	);

	return Style;
}

#undef RootToContentDir
#undef RootToCoreContentDir

