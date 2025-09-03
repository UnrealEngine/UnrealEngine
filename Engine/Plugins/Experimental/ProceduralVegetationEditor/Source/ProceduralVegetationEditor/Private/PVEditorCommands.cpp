// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVEditorCommands.h"
#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "PVPCGEditorCommands"

FPVEditorCommands::FPVEditorCommands()
	: TCommands<FPVEditorCommands>(
		"PVPCGEditor",
		NSLOCTEXT("Contexts", "PVPCGEditor", "Procedural Vegetation Editor"),
		NAME_None,
		FAppStyle::GetAppStyleSetName())
{
}

void FPVEditorCommands::RegisterCommands()
{
	UI_COMMAND(Export, "Export", "Export outputs.", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::E));
}

#undef LOCTEXT_NAMESPACE
