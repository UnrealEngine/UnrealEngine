// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCalibrationGeneratorStyle.h"

#include "Brushes/SlateImageBrush.h"
#include "Math/Vector2D.h"
#include "Misc/Paths.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateTypes.h"
#include "Styling/CoreStyle.h"

#include "Interfaces/IPluginManager.h"

FMetaHumanCalibrationGeneratorStyle::FMetaHumanCalibrationGeneratorStyle()
	: FSlateStyleSet("MetaHumanCalibrationGeneratorStyle")
{
	SetContentRoot(IPluginManager::Get().FindPlugin(UE_PLUGIN_NAME)->GetContentDir());

	// Scrubber
	Set("MetaHumanCalibrationGeneratorWindow.Scrubber", FSliderStyle()
		.SetNormalBarImage(FSlateColorBrush(FColor::White))
		.SetDisabledBarImage(FSlateColorBrush(FLinearColor::Gray))
		.SetNormalThumbImage(IMAGE_BRUSH("Icons/Scrubber", FVector2D(3.0f, 12.0f)))
		.SetHoveredThumbImage(IMAGE_BRUSH("Icons/Scrubber", FVector2D(3.0f, 12.0f)))
		.SetDisabledThumbImage(IMAGE_BRUSH("Icons/Scrubber", FVector2D(3.0f, 12.0f)))
		.SetBarThickness(3.0f)
	);

	FSlateStyleRegistry::RegisterSlateStyle(*this);
}

FMetaHumanCalibrationGeneratorStyle::~FMetaHumanCalibrationGeneratorStyle()
{
	FSlateStyleRegistry::UnRegisterSlateStyle(*this);
}
