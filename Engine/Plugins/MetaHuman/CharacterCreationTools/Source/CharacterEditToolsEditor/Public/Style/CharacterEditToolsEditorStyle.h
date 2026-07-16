// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// SlateCore
#include "Styling/SlateStyle.h"

#define UE_API CHARACTEREDITTOOLSEDITOR_API

/**
 * Shared Slate style set for tool/command icons. Icons use stable, context-independent keys
 * (e.g. "CharacterEditTools.Eyes") so consuming plugins reuse them without copying assets.
 */
class FCharacterEditToolsEditorStyle : public FSlateStyleSet
{
public:

	static UE_API const FCharacterEditToolsEditorStyle& Get();

	static UE_API void Register();
	static UE_API void Unregister();

private:

	FCharacterEditToolsEditorStyle();
};

#undef UE_API
