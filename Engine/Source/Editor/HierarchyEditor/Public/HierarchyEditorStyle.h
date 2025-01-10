// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Styling/SlateStyle.h"

/** Manages the style which provides resources for Hierarchy Editor widgets. */
class HIERARCHYEDITOR_API FHierarchyEditorStyle : public FSlateStyleSet
{
public:
	static void Register();
	static void Unregister();
	static void Shutdown();

	/** reloads textures used by slate renderer */
	static void ReloadTextures();

	/** @return The Slate style set for Hierarchy Editor widgets */
	static const FHierarchyEditorStyle& Get();

	static void ReinitializeStyle();

private:	
	FHierarchyEditorStyle();

	void InitHierarchyEditor();

	static TSharedPtr<FHierarchyEditorStyle> HierarchyEditorStyle;
};
