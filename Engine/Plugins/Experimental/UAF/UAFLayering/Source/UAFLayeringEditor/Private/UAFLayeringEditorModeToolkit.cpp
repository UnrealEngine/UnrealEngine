// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFLayeringEditorModeToolkit.h"

#define LOCTEXT_NAMESPACE "FUAFLayeringEditorModeToolkit"

FName FUAFLayeringEditorModeToolkit::GetToolkitFName() const
{
	return FName("UAFLayeringEditorModeToolkit");
}

FText FUAFLayeringEditorModeToolkit::GetBaseToolkitName() const
{
	return LOCTEXT("ToolkitName", "UAF Layering Mode Toolkit");
}

void FUAFLayeringEditorModeToolkit::RequestModeUITabs()
{
	// Empty implementation to avoid spawning empty mode tab
}

#undef LOCTEXT_NAMESPACE // "FUAFLayeringEditorModeToolkit"
