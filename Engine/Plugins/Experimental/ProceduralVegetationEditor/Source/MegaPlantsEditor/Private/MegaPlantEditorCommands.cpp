// Copyright Epic Games, Inc. All Rights Reserved.

#include "MegaPlantEditorCommands.h"
#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "MegaPlantPCGEditorCommands"

FMegaPlantEditorCommands::FMegaPlantEditorCommands()
	: TCommands<FMegaPlantEditorCommands>(
		"MegaPlantPCGEditor",
		NSLOCTEXT("Contexts", "MegaPlantPCGEditor", "MegaPlant Editor"),
		NAME_None,
		FAppStyle::GetAppStyleSetName())
{
}

void FMegaPlantEditorCommands::RegisterCommands()
{
	UI_COMMAND(Export, "Export", "Export outputs.", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::E));
}

#undef LOCTEXT_NAMESPACE
