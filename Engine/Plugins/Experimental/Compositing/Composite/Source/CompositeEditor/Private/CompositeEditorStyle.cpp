// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeEditorStyle.h"

#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"

FCompositeEditorStyle& FCompositeEditorStyle::Get()
{
	static FCompositeEditorStyle Instance;
	return Instance;
}

void FCompositeEditorStyle::Register()
{
	FSlateStyleRegistry::RegisterSlateStyle(Get());
}

void FCompositeEditorStyle::Unregister()
{
	FSlateStyleRegistry::UnRegisterSlateStyle(Get());
}

FCompositeEditorStyle::FCompositeEditorStyle()
	: FSlateStyleSet("CompositeEditorStyle")
{
	const FVector2D Icon16x16(16.0f, 16.0f);
	const FVector2D Icon20x20(20.0f, 20.0f);
	const FVector2D Icon64x64(64.0f, 64.0f);

	FSlateStyleSet::SetContentRoot(FPaths::EngineContentDir() / TEXT("Editor/Slate/"));
	
	Set("CompositeEditor.Composure", new IMAGE_BRUSH_SVG("Starship/Common/ComposureCompositing", Icon16x16));
	
    Set("CompositeEditor.Passes.Media", new IMAGE_BRUSH_SVG("Starship/AssetIcons/MediaPlayer_16", Icon16x16));
	Set("CompositeEditor.Passes.Scene", new IMAGE_BRUSH_SVG("Starship/Common/Levels", Icon16x16));
	Set("CompositeEditor.Passes.Layer", new IMAGE_BRUSH_SVG("Starship/Common/Layers", Icon16x16));
}
