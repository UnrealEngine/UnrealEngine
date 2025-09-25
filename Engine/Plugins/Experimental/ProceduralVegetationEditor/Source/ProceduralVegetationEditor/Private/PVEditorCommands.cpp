// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVEditorCommands.h"

#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "PVEditorCommands"

FPVEditorCommands::FPVEditorCommands()
	: TCommands<FPVEditorCommands>(
		"PVPCGEditor",
		LOCTEXT("ContextDesc", "Procedural Vegetation Editor"),
		NAME_None,
		FAppStyle::GetAppStyleSetName())
{
}

void FPVEditorCommands::RegisterCommands()
{
	UI_COMMAND(Export, "Export", "Export outputs.", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::E));
	UI_COMMAND(ShowMannequin, "Mannequin", "Show/Hide Mannequin", EUserInterfaceActionType::ToggleButton, FInputChord(EModifierKey::Control, EKeys::M));
	UI_COMMAND(ShowScaleVisualization, "Scale Visualization", "Show/Hide Scale Visualization", EUserInterfaceActionType::ToggleButton, FInputChord(EModifierKey::Control, EKeys::V));
}

#undef LOCTEXT_NAMESPACE
