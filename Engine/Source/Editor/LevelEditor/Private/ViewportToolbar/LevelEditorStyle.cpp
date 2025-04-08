// Copyright Epic Games, Inc. All Rights Reserved.
#include "LevelEditorStyle.h"

#include "Styling/AppStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/ToolBarStyle.h"

FLevelEditorStyle::FLevelEditorStyle()
	: FSlateStyleSet("LevelEditorStyle")
{
	SetParentStyleName(FAppStyle::GetAppStyleSetName());
		
	// Toolbar styles involve many "nested" styles. For example, "ViewportToolbar.Raised" or "ViewportToolbar.Button.Start".
	// If the level viewport toolbar just used a new style name, all of these sub-styles would need to be redefined as well.
	// Using a style set with a parent allows for customization of some styles while falling back to the parent for others.
	
	// Create a special viewport toolbar style for the level editor. To accomodate the persistent top-right min/max
	// button, we put the overflow wrap button at index -3. This adds the wrap button to the left of the min/max
	// button, keeping it in the far-right position even as toolbar size is constrained.
	FToolBarStyle ToolBarStyle = GetParentStyle()->GetWidgetStyle<FToolBarStyle>("ViewportToolbar");
	ToolBarStyle.SetWrapButtonIndex(-3);
	
	Set("ViewportToolbar", ToolBarStyle);
	
	FSlateStyleRegistry::RegisterSlateStyle(*this);
}

FLevelEditorStyle::~FLevelEditorStyle()
{
	FSlateStyleRegistry::UnRegisterSlateStyle(*this);
}

FLevelEditorStyle& FLevelEditorStyle::Get()
{
	static FLevelEditorStyle Instance;
	return Instance;
}