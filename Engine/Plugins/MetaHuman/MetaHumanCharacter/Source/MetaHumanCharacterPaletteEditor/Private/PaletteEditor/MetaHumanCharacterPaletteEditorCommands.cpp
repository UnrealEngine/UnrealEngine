// Copyright Epic Games, Inc. All Rights Reserved.

#include "PaletteEditor/MetaHumanCharacterPaletteEditorCommands.h"

#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterPaletteEditor"

FMetaHumanCharacterPaletteEditorCommands::FMetaHumanCharacterPaletteEditorCommands()
	: TCommands<FMetaHumanCharacterPaletteEditorCommands>(
		TEXT("MetaHumanCharacterPaletteEditor"),
		LOCTEXT("ContextDescription", "MetaHuman Collection Editor"),
		NAME_None,
		FAppStyle::GetAppStyleSetName()
	)
{
}

void FMetaHumanCharacterPaletteEditorCommands::RegisterCommands()
{
	// These are part of the asset editor UI
	UI_COMMAND(AutoBuildPreview, "Auto-Build for Preview", "Builds the Collection for Preview whenever an edit is made. This is useful if the Preview build is fast, as it saves having to manually build to see the results of an edit.", EUserInterfaceActionType::ToggleButton, FInputChord{});
	UI_COMMAND(BuildPreview, "Build for Preview", "Build the Collection to apply all changes made while editing. Building for Preview is faster, but the results can only be viewed in this editor and may not exactly match Production.", EUserInterfaceActionType::Button, FInputChord{});
	UI_COMMAND(BuildProduction, "Build for Production", "Build the Collection to apply all changes made while editing. The Production results are used outside of this editor.", EUserInterfaceActionType::Button, FInputChord{});
	UI_COMMAND(ViewProductionAssets, "View Production Assets", "When enabled, the preview viewport will display the results of the Production build. Otherwise it will use the Preview build.", EUserInterfaceActionType::ToggleButton, FInputChord{});
}

#undef LOCTEXT_NAMESPACE
