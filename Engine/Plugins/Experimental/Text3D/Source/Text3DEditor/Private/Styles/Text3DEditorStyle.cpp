// Copyright Epic Games, Inc. All Rights Reserved.

#include "Styles/Text3DEditorStyle.h"

#include "Interfaces/IPluginManager.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"

FText3DEditorStyle::FText3DEditorStyle()
	: FSlateStyleSet(UE_MODULE_NAME)
{
	const FVector2f Icon16x16(16.f, 16.f);
	
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(UE_PLUGIN_NAME);

	check(Plugin.IsValid());

	ContentRootDir = FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"));

	Set("ClassIcon.Text3DActor", new IMAGE_BRUSH("Text3DActor_16x", FVector2D (16.0f, 16.0f)));
	Set("ClassThumbnail.Text3DActor", new IMAGE_BRUSH("Text3DActor_64x", FVector2D (64.0f, 64.0f)));

	FSlateStyleRegistry::RegisterSlateStyle(*this);
}

FText3DEditorStyle::~FText3DEditorStyle()
{
	FSlateStyleRegistry::UnRegisterSlateStyle(*this);
}
