// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BlueprintGraphFormatterSettings.h"

#define LOCTEXT_NAMESPACE "BlueprintGraphFormatter"

UBlueprintGraphFormatterSettings::UBlueprintGraphFormatterSettings()
{
}

FText UBlueprintGraphFormatterSettings::GetSectionText() const
{
	return LOCTEXT("SettingsSection", "Blueprint Graph Formatter");
}

FText UBlueprintGraphFormatterSettings::GetSectionDescription() const
{
	return LOCTEXT("SettingsDescription", "Spacing and feature switches for the Format Graph command (G by default; rebind it under Keyboard Shortcuts). Changes apply on the next format.");
}

#undef LOCTEXT_NAMESPACE
