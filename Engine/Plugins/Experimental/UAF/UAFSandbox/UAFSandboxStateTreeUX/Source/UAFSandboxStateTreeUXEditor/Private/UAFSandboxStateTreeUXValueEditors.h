// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Guid.h"
#include "Templates/SharedPointer.h"
#include "UAFSandboxStateTreeUXModel.h"

class FDragDropOperation;
class FStateTreeViewModel;
class SWidget;
class UStateTreeState;
struct FStateTreeEditorNode;

namespace UE::Workspace
{
	class IWorkspaceEditor;
}

/**
 * The pieces of a row that read and write a node's values in place: the row's label, its inline editor,
 * and the pickers and drops that create function, variable and Set Variable nodes by name.
 */
namespace UE::UAF::StateTreeUX
{
	/** "Speed" for a compare condition on Speed, else the node's own description. */
	FText GetConditionRowText(const FStateTreeViewModel& ViewModel, const FStateTreeEditorNode& Condition);

	/** "Set Gait" for a Set Variable task, else the node's own description. */
	FText GetTaskRowText(const FStateTreeViewModel& ViewModel, const FStateTreeEditorNode& Task);

	/** Operator and compare value for a float, integer or enum compare; null when the row has nothing to edit (a bool's tick is its test). */
	TSharedPtr<SWidget> MakeConditionValueEditor(UStateTreeState& State, const FStateTreeEditorNode& Condition);

	/** The value a Set Variable task writes; null for other tasks. */
	TSharedPtr<SWidget> MakeTaskValueEditor(UStateTreeState& State, const FStateTreeEditorNode& Task);

	/** "Enter condition" / "Transition condition" menu: Variables, Functions that return bool, then other condition types. */
	TSharedRef<SWidget> MakeConditionPickerMenu(const FStateTreeViewModel& ViewModel, UStateTreeState& State, const FGuid& TransitionID);

	/** "Choose" menu for a phase box: Functions, variables to set, then other task types. */
	TSharedRef<SWidget> MakeTaskPickerMenu(const FStateTreeViewModel& ViewModel, UStateTreeState& State, ETaskPhase Phase);

	/** The asset list behind the animation slot's pencil, filtered to what a UAF animation task can play. */
	TSharedRef<SWidget> MakeAnimationAssetPicker(UStateTreeState& State);

	/**
	 * A variable or function dropped from the UAF panels onto a Conditions box (TransitionID set for a transition's).
	 * Refusals are explained in a toast. @return true when something was added.
	 */
	/** Whether the variable or function being dragged can become a condition (a testable variable or a bool function). */
	bool CanDropLibraryItemAsCondition(const FDragDropOperation& Operation, const TSharedPtr<UE::Workspace::IWorkspaceEditor>& WorkspaceEditor);

	/** Whether the variable or function being dragged can become a task (a settable variable, or any function). */
	bool CanDropLibraryItemAsTask(const FDragDropOperation& Operation, const TSharedPtr<UE::Workspace::IWorkspaceEditor>& WorkspaceEditor);

	bool DropLibraryItemOnConditions(UStateTreeState& State, const FGuid& TransitionID, const FDragDropOperation& Operation, const TSharedPtr<UE::Workspace::IWorkspaceEditor>& WorkspaceEditor);

	/** A variable (becomes a Set task) or function (becomes a call) dropped onto a phase box. */
	bool DropLibraryItemOnPhase(UStateTreeState& State, ETaskPhase Phase, const FDragDropOperation& Operation, const TSharedPtr<UE::Workspace::IWorkspaceEditor>& WorkspaceEditor);
}
