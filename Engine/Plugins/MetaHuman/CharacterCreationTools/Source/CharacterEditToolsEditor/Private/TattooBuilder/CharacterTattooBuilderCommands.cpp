// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TattooBuilder/CharacterTattooBuilderCommands.h"

#include "Framework/Commands/UICommandInfo.h"
#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "CharacterTattooBuilderCommands"

const FName FCharacterTattooBuilderCommands::ContextName = TEXT("TattooBuilder");

FCharacterTattooBuilderCommands::FCharacterTattooBuilderCommands()
	: TCommands<FCharacterTattooBuilderCommands>(
		ContextName,
		NSLOCTEXT("Contexts", "TattooBuilder", "Tattoo Builder"),
		NAME_None,
		FAppStyle::GetAppStyleSetName())
{
}

void FCharacterTattooBuilderCommands::RegisterCommands()
{
	// The default chords are the only place the Tattoo Builder's keys are spelled out.
	UI_COMMAND(DeleteLayer, "Delete Layer", "Remove the selected tattoo layer.", EUserInterfaceActionType::Button,
		FInputChord(EKeys::Delete), FInputChord(EKeys::BackSpace));
	UI_COMMAND(DuplicateLayer, "Duplicate Layer", "Duplicate the selected tattoo layer and select the copy.", EUserInterfaceActionType::Button,
		FInputChord(EModifierKey::Control, EKeys::D));
	UI_COMMAND(FitView, "Fit Canvas", "Fit the UV atlas to the canvas (reset zoom and pan).", EUserInterfaceActionType::Button,
		FInputChord(EKeys::F));
	UI_COMMAND(CancelGesture, "Cancel Drag", "Cancel the drag in progress on the UV canvas or the opacity slider.", EUserInterfaceActionType::Button,
		FInputChord(EKeys::Escape));
	UI_COMMAND(GrowLayer, "Grow Layer", "Scale the selected tattoo layer up by the configured step (canvas and viewport).", EUserInterfaceActionType::Button,
		FInputChord(EKeys::W));
	UI_COMMAND(ShrinkLayer, "Shrink Layer", "Scale the selected tattoo layer down by the configured step (canvas and viewport).", EUserInterfaceActionType::Button,
		FInputChord(EKeys::S));
	UI_COMMAND(RotateLayerLeft, "Rotate Layer Left", "Rotate the selected tattoo layer by the configured step (canvas and viewport).", EUserInterfaceActionType::Button,
		FInputChord(EKeys::A));
	UI_COMMAND(RotateLayerRight, "Rotate Layer Right", "Rotate the selected tattoo layer back by the configured step (canvas and viewport).", EUserInterfaceActionType::Button,
		FInputChord(EKeys::D));
	UI_COMMAND(MoveLayerUp, "Move Layer Up", "Move the selected tattoo layer up by the configured step (canvas and viewport).", EUserInterfaceActionType::Button,
		FInputChord(EKeys::Up));
	UI_COMMAND(MoveLayerDown, "Move Layer Down", "Move the selected tattoo layer down by the configured step (canvas and viewport).", EUserInterfaceActionType::Button,
		FInputChord(EKeys::Down));
	UI_COMMAND(MoveLayerLeft, "Move Layer Left", "Move the selected tattoo layer left by the configured step (canvas and viewport).", EUserInterfaceActionType::Button,
		FInputChord(EKeys::Left));
	UI_COMMAND(MoveLayerRight, "Move Layer Right", "Move the selected tattoo layer right by the configured step (canvas and viewport).", EUserInterfaceActionType::Button,
		FInputChord(EKeys::Right));
	UI_COMMAND(ToggleHideOutfit, "Hide Outfit", "Hide or show the character's outfit in the viewport while placing tattoos.", EUserInterfaceActionType::ToggleButton,
		FInputChord());
	UI_COMMAND(ToggleFootprints, "Show Footprints", "Show or hide the surface stamps' footprints on the UV canvas.", EUserInterfaceActionType::ToggleButton,
		FInputChord());
}

TArray<TSharedPtr<FUICommandInfo>> FCharacterTattooBuilderCommands::GetViewportCommands() const
{
	TArray<TSharedPtr<FUICommandInfo>> Result;
	for (const TSharedPtr<FUICommandInfo>& Command : { GrowLayer, ShrinkLayer, RotateLayerLeft, RotateLayerRight, MoveLayerUp, MoveLayerDown, MoveLayerLeft, MoveLayerRight, CancelGesture,
		ToggleHideOutfit, DeleteLayer, DuplicateLayer })
	{
		if (Command.IsValid()
			&& (Command->GetActiveChord(EMultipleKeyBindingIndex::Primary)->IsValidChord() || Command->GetActiveChord(EMultipleKeyBindingIndex::Secondary)->IsValidChord()))
		{
			Result.Add(Command);
		}
	}
	return Result;
}

#undef LOCTEXT_NAMESPACE
