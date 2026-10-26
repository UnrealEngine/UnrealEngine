// Copyright Epic Games, Inc. All Rights Reserved.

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
	return LOCTEXT("SettingsDescription", "Spacing and feature switches for the Format Graph command (F by default; rebind it under Keyboard Shortcuts). Changes apply on the next format.");
}

#undef LOCTEXT_NAMESPACE
