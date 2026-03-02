// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkeletalMeshModelingToolsStyle.h"

#include "Styling/AppStyle.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateTypes.h"
#include "Styling/StyleColors.h"

FSkeletalMeshModelingToolsStyle::FSkeletalMeshModelingToolsStyle() 
	: FSlateStyleSet("SkeletalMeshModelingToolsStyle")
{
	FCheckBoxStyle BaseCheckBoxStyle = FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox");
	Set("SkeletalMeshModelingTools.ToggleButtonCheckbox", 
		BaseCheckBoxStyle
		.SetUncheckedImage(FSlateRoundedBoxBrush(FStyleColors::Header, 4.0f, FStyleColors::Input, 1.0f))
		.SetUncheckedHoveredImage(FSlateRoundedBoxBrush(FStyleColors::Hover, 4.0f, FStyleColors::Input, 1.0f))
		.SetUncheckedPressedImage(FSlateRoundedBoxBrush(FStyleColors::Hover, 4.0f, FStyleColors::Input, 1.0f))
		.SetCheckedImage(FSlateRoundedBoxBrush(FStyleColors::Primary, 4.0f, FStyleColors::Input, 1.0f))
		.SetCheckedHoveredImage(FSlateRoundedBoxBrush(FStyleColors::PrimaryHover, 4.0f, FStyleColors::Input, 1.0f))
		.SetCheckedPressedImage(FSlateRoundedBoxBrush(FStyleColors::PrimaryHover, 4.0f, FStyleColors::Input, 1.0f))
		.SetPadding(FMargin(16, 6))
	);
}

FSkeletalMeshModelingToolsStyle& FSkeletalMeshModelingToolsStyle::Get()
{
	static FSkeletalMeshModelingToolsStyle Instance;
	return Instance;
}

void FSkeletalMeshModelingToolsStyle::Register()
{
	FSlateStyleRegistry::RegisterSlateStyle(Get());
}

void FSkeletalMeshModelingToolsStyle::Unregister()
{
	FSlateStyleRegistry::UnRegisterSlateStyle(Get());
}
