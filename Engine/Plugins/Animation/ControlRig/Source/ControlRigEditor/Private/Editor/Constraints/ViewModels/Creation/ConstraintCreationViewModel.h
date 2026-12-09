// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/Delegate.h"
#include "Editor/Constraints/Data/ConstraintCreationMainOptionsObject.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/WeakObjectPtr.h"

class UTickableTransformConstraint;
struct FConstrainable;

namespace UE::ControlRigEditor
{
class FPickConstraintTargetWorkflow;

/** View model for the creation form. */
class FConstraintCreationViewModel : public FNoncopyable
{
public:

	explicit FConstraintCreationViewModel(UControlRig_ConstraintCreationMainOptionsObject* InOptionsObject);
	~FConstraintCreationViewModel();

	/** @return The main options object (child, parent, frame options, and constraint type). */
	UControlRig_ConstraintCreationMainOptionsObject* GetConstraintCreationOptions();
	const UControlRig_ConstraintCreationMainOptionsObject* GetConstraintCreationOptions() const;

	/** @return The per-type template constraint the view should display for additional options. Depends on the constraint type set up in the main options object. */
	UTickableTransformConstraint* GetConstraintOptionsObject();

	/** @return Invoked to let the view know that the result of GetConstraintOptionsObject may have changed (i.e. needs to redisplay it). */
	FSimpleMulticastDelegate& OnRefreshConstraintOptionsObject() { return OnRefreshConstraintOptionsObjectDelegate; }

	/** @return Broadcast after one or more constraints have been created from the form (i.e. the user clicked "Add Constraint"). */
	FSimpleMulticastDelegate& OnConstraintCreated() { return OnConstraintCreatedDelegate; }

	/** @return true if at least one of the constraint's children (the constrained objects) has been set. */
	bool AreChildrenSet() const;
	/** @return true if the constraint's parent (the object the children are constrained to) has been set. */
	bool IsParentSet() const;

	/** @return Comma-delimited display labels for the children (actor names), or empty text when no child is set. */
	FText GetChildLabel() const;
	/** @return Display label for the parent (actor name, optionally suffixed with the socket), or empty text when the parent is unset. */
	FText GetParentLabel() const;

	/** @return true if a constraint can be created using InChild as the child (a valid child actor and a parent are set). */
	bool CanConstraint(const FConstrainable& InChild) const;

	/** @return true if the parent and a child are both set, so they can be exchanged. Drives the Swap button's enabled state. */
	bool CanSwapChildrenAndParent() const;
	/** Exchanges the parent with the last child (children may hold several entries), reversing the constraint direction. */
	void SwapChildrenAndParent();

	/**
	 * @return true if a constraint can be added: a parent is set, and either a child is set or no viewport actor pick is in
	 * progress (a missing child is picked in the viewport by AddConstraint). Drives both the Add Constraint button and the
	 * CreateConstraint command.
	 */
	bool CanAddConstraint() const;
	/**
	 * Adds a constraint the way the Add Constraint button and the CreateConstraint command do: from the configured children
	 * when a child is set, otherwise by entering viewport picking and creating the constraint once a child is picked.
	 */
	void AddConstraint();

	/** Creates a constraint according to the options set in the options objects. */
	void CreateConstraintFromChildren();
	/** Creates a constraint using InChild as the child, leaving the options object's Child untouched. */
	void CreateConstraint(const FConstrainable& InChild);

#if WITH_DEV_AUTOMATION_TESTS
	/** The workflow AddConstraint uses to pick a missing child in the viewport. */
	FPickConstraintTargetWorkflow& GetChildPickerWorkflowForTesting() { return *ChildPickerWorkflow; }
#endif

private:

	/** Invoked to let the view know that the result of GetConstraintOptionsObject may have changed (i.e. needs to redisplay it). */
	FSimpleMulticastDelegate OnRefreshConstraintOptionsObjectDelegate;

	/** Broadcast after one or more constraints have been created from the form. */
	FSimpleMulticastDelegate OnConstraintCreatedDelegate;

	/** The options object this view model edits. */
	TWeakObjectPtr<UControlRig_ConstraintCreationMainOptionsObject> OptionsObject;

	/** Picks a child in the viewport when AddConstraint is used without a child set. Owned here so the button and the command share it. */
	const TUniquePtr<FPickConstraintTargetWorkflow> ChildPickerWorkflow;

	/** Creates the constraint from a child picked in the viewport (does not store the child in the options object). */
	void OnChildPicked(const FConstrainable& InChild);

	/** Creates a constraint from InChildActor to the configured parent, using the configured type and sequencer options. */
	void CreateConstraintFromChildActor(AActor* InChildActor);

	void BroadcastRefreshConstraintOptions() { OnRefreshConstraintOptionsObjectDelegate.Broadcast(); }
};
}


