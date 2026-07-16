// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigConstraintsCommands.h"

#include "ControlRigEditorStyle.h"

#define LOCTEXT_NAMESPACE "FControlRigConstraintsCommands"

FControlRigConstraintsCommands::FControlRigConstraintsCommands()
	: TCommands<FControlRigConstraintsCommands>(
		TEXT("ControlRigConstraints"),
		LOCTEXT("Description", "Commands relevant to the control rig constraints editor"),
		NAME_None,
		FControlRigEditorStyle::Get().GetStyleSetName()
		)
{}

void FControlRigConstraintsCommands::RegisterCommands()
{
	UI_COMMAND(SwapChildrenAndParent, "Swap Child and Parent",
		"Swap the constraint's parent and child. When there are multiple children, the last child is swapped with the parent.",
		EUserInterfaceActionType::Button,
		FInputChord(EModifierKey::Control | EModifierKey::Alt | EModifierKey::Shift, EKeys::S));

	UI_COMMAND(CreateConstraint, "Add Constraint",
		"Create the constraint from the configured parent and children.",
		EUserInterfaceActionType::Button,
		FInputChord(EModifierKey::Control | EModifierKey::Alt | EModifierKey::Shift, EKeys::A));

	UI_COMMAND(PickChildrenFromSelection, "Pick Children From Selection",
		"Set the constraint's children to the current viewport selection.",
		EUserInterfaceActionType::Button,
		FInputChord(EModifierKey::Control | EModifierKey::Alt | EModifierKey::Shift, EKeys::One));

	UI_COMMAND(PickParentFromSelection, "Pick Parent From Selection",
		"Set the constraint's parent to the current viewport selection.",
		EUserInterfaceActionType::Button,
		FInputChord(EModifierKey::Control | EModifierKey::Alt | EModifierKey::Shift, EKeys::Two));

	UI_COMMAND(SetAutoModeNone, "No Auto Mode",
		"Disable auto-fill; pick the child and parent manually.",
		EUserInterfaceActionType::RadioButton,
		FInputChord(EModifierKey::Control | EModifierKey::Alt | EModifierKey::Shift, EKeys::Q));

	UI_COMMAND(SetAutoChild, "Auto Child",
		"Selecting controls / actors fills the constraint's children.",
		EUserInterfaceActionType::RadioButton,
		FInputChord(EModifierKey::Control | EModifierKey::Alt | EModifierKey::Shift, EKeys::W));

	UI_COMMAND(SetAutoParent, "Auto Parent",
		"Selecting a single control / actor fills the constraint's parent.",
		EUserInterfaceActionType::RadioButton,
		FInputChord(EModifierKey::Control | EModifierKey::Alt | EModifierKey::Shift, EKeys::E));

	UI_COMMAND(SetAutoCycle, "Cycle",
		"Each new selection becomes the parent; the previously selected target becomes the child.",
		EUserInterfaceActionType::RadioButton,
		FInputChord(EModifierKey::Control | EModifierKey::Alt | EModifierKey::Shift, EKeys::R));
}

#undef LOCTEXT_NAMESPACE
