// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class IDetailsView;
class SHorizontalBox;
struct FConstrainable;

namespace UE::ControlRigEditor
{
class FActorPickingViewModel;
class FConstraintCreationViewModel;
class FConstraintsAutoModeViewModel;
class FPickConstraintTargetWorkflow;

/**
 * Effectively displays a vertical layout of:
 * - Create Constraint section: base info child, parent, creation time (frame), constraint type. 
 * - Constraint Options sections: shows more constraint options depending on the selected constraint type.
 * - Add constraint button
 * 
 * This is partially implemented by using a IDetailsView.
 */
class SConstraintCreationForm : public SCompoundWidget
{
public:
	
	SLATE_BEGIN_ARGS(SConstraintCreationForm) {}
	SLATE_END_ARGS()

	void Construct(
		const FArguments& InArgs,
		const TSharedRef<FConstraintCreationViewModel>& InViewModel,
		const TSharedRef<FConstraintsAutoModeViewModel>& InAutoModeViewModel,
		const TSharedRef<FActorPickingViewModel>& InActorPickingViewModel
		);

private:

	/** Manages the logic for this widget. */
	TSharedPtr<FConstraintCreationViewModel> ViewModel;

	/** Drives the auto mode buttons injected into the main details view. */
	TSharedPtr<FConstraintsAutoModeViewModel> AutoModeViewModel;

	/** Fills the child / parent targets from the selection; passed to the target picker customizations. */
	TSharedPtr<FActorPickingViewModel> ActorPickingViewModel;

	/** Drives picking a child target in the viewport when the Add Constraint button is used without a child set. */
	TSharedPtr<FPickConstraintTargetWorkflow> ChildPickerWorkflow;

	/** Displays the Create Constraint and Constraint Options sections. */
	TSharedPtr<IDetailsView> MainDetailsView;
	/** Displays the constraint options. */
	TSharedPtr<IDetailsView> OptionsDetailsView;
	
	/** Creates the details views. */
	void SetUpDetailsViews();
	void RegisterConstraintTypeCustomizations() const;
	
	/** Refrehses OptionsDetailsView. */
	void RefreshConstraintOptions() const;

	/** Builds the bottom button row: the Swap button followed by the Add Constraint button. */
	TSharedRef<SHorizontalBox> MakeButtonsRow();

	/** Handles clicking the Add Constraint button: creates the constraint when a child is set, otherwise starts the child picker. */
	FReply OnCreateConstraintClicked() const;
	/** @return Whether a constraint can currently be added (a parent has been set). Drives the button's enabled state. */
	bool CanCreateConstraint() const;
	/** @return The tooltip describing what the Add Constraint button will do in the current state. */
	FText GetCreateConstraintTooltip() const;

	/** Handles clicking the Swap button: exchanges the parent with the (last) child. */
	FReply OnSwapTargetsClicked() const;
	/** @return Whether the parent and child can currently be swapped. Drives the Swap button's enabled state. */
	bool CanSwapTargets() const;
	/** @return The tooltip describing what the Swap button does in the current state. */
	FText GetSwapTargetsTooltip() const;
	/** Creates the constraint from a child picked in the viewport (does not store the child in the options object). */
	void OnChildPicked(const FConstrainable& InChild) const;
};
}


