// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/WeakObjectPtr.h"

class AActor;
class UControlRig_ConstraintCreationMainOptionsObject;

namespace UE::ControlRigEditor
{
class FConstraintCreationViewModel;
class FConstraintsAutoModeViewModel;
class FSelectionOrderViewModel;

/**
 * Auto-fills a constraint creation target (child or parent) from the viewport control selection.
 *
 * While the auto mode is AutoChild / AutoParent, selecting exactly one control in the viewport writes that control
 * into the corresponding slot of the constraint creation options, so the user can build a constraint just by
 * selecting controls instead of opening the target picker.
 *
 * The active mode is read through a TAttribute so it can later be sourced from the persisted edition state rather
 * than the (currently temporary) member on the options object, without changing this model's interface.
 */
class FConstraintTargetAutoPickerModel : public FNoncopyable
{
public:
	
	FConstraintTargetAutoPickerModel(
		UControlRig_ConstraintCreationMainOptionsObject* InOptions,
		const TSharedRef<FConstraintsAutoModeViewModel>& InAutoModeViewModel,
		const TSharedRef<FSelectionOrderViewModel>& InSelectionOrderViewModel
		);
	~FConstraintTargetAutoPickerModel();

private:
	
	/** The constraint creation options whose child / parent this model fills. */
	TWeakObjectPtr<UControlRig_ConstraintCreationMainOptionsObject> Options;

	/** Source of the current auto mode and its change notification. */
	TSharedRef<FConstraintsAutoModeViewModel> AutoModeViewModel;

	/** Source of the selection order (and its change notification) for the AutoChild / AutoParent fills. */
	TSharedRef<FSelectionOrderViewModel> SelectionOrderViewModel;

	bool bIsMakingEdit = false;
	/**
	 * Rolling history of the most recently selected actors for Cycle mode. Unlike SelectionOrder this deliberately keeps
	 * deselected actors (so the previous target remains the child), trimmed to the two most recent selections.
	 */
	TArray<TWeakObjectPtr<AActor>> CycleOrder;

	/** Reacts to the auto mode changing by seeding the moded target(s) once from the current selection. */
	void OnAutoModeChanged();
	/**  */
	void OnChildrenChanged();

	/** Re-fills the moded target(s) when the tracked selection order changes (the order view model already coalesced it). */
	void OnSelectionOrderChanged();
	/** Re-fills the moded target(s) from the current selection (controls and actors). */
	void RefreshAutoFilledTargets();
};
}