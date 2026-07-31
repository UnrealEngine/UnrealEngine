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

	UI_COMMAND(QuickBake, "Quick Bake",
		"Bake the selected constraints into keys over the whole sequence, using the quick bake settings.",
		EUserInterfaceActionType::Button,
		FInputChord(EModifierKey::Control | EModifierKey::Alt | EModifierKey::Shift, EKeys::B));

	UI_COMMAND(ToggleCycle, "Cycle",
		"Toggle cycle selection: each new selection becomes the parent and the previously selected target becomes the child.",
		EUserInterfaceActionType::ToggleButton,
		FInputChord(EModifierKey::Control | EModifierKey::Alt | EModifierKey::Shift, EKeys::C));

	UI_COMMAND(ToggleConstraintsVisualization, "Toggle Constraints Visualization",
		"Toggle the in-viewport visualization of the active constraints.",
		EUserInterfaceActionType::ToggleButton,
		FInputChord(EModifierKey::Control | EModifierKey::Alt | EModifierKey::Shift, EKeys::V));
}

#undef LOCTEXT_NAMESPACE
