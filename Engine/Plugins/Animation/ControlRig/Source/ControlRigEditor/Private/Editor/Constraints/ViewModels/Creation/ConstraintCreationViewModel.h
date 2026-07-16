// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"
#include "Editor/Constraints/Data/ConstraintCreationMainOptionsObject.h"
#include "Editor/Constraints/Data/DuplicateConstraintWarning.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/WeakObjectPtr.h"

struct FConstrainable;

namespace UE::ControlRigEditor
{
/** Broadcast when a constraint creation is rejected because the child already has a constraint of that type. */
DECLARE_MULTICAST_DELEGATE_OneParam(FOnDuplicateConstraintAttempted, const FDuplicateConstraintWarning&);

/** View model for the creation form. */
class FConstraintCreationViewModel : public FNoncopyable
{
public:

	explicit FConstraintCreationViewModel(UControlRig_ConstraintCreationMainOptionsObject* InOptionsObject);
	~FConstraintCreationViewModel();
	
	/** @return The object the view should display for the main options (child, parent, frame options, and constraint type) */
	UObject* GetMainOptionsObject() { return GetConstraintCreationOptions(); }
	
	/** @return The object the view should display for additional options. The object returned depends on the constraint type set up in the main options object. */
	UObject* GetConstraintOptionsObject();
	
	/** @return Invoked to let the view know that the result of GetConstraintOptionsObject may have changed (i.e. needs to redisplay it). */
	FSimpleMulticastDelegate& OnRefreshConstraintOptionsObject() { return OnRefreshConstraintOptionsObjectDelegate; }

	/** @return Broadcast after one or more constraints have been created from the form (i.e. the user clicked "Add Constraint"). */
	FSimpleMulticastDelegate& OnConstraintCreated() { return OnConstraintCreatedDelegate; }

	/** @return Broadcast when a constraint was not created because the child already has a constraint of that type. */
	FOnDuplicateConstraintAttempted& OnDuplicateConstraintAttempted() { return OnDuplicateConstraintAttemptedDelegate; }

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

	/** @return true if a constraint can be created straight from the configured options (both a parent and a child are set). */
	bool CanCreateConstraintFromChildren() const;
	/** Creates a constraint according to the options set in the options objects. */
	void CreateConstraintFromChildren();
	/** Creates a constraint using InChild as the child, leaving the options object's Child untouched. */
	void CreateConstraint(const FConstrainable& InChild);

private:

	/** Invoked to let the view know that the result of GetConstraintOptionsObject may have changed (i.e. needs to redisplay it). */
	FSimpleMulticastDelegate OnRefreshConstraintOptionsObjectDelegate;

	/** Broadcast after one or more constraints have been created from the form. */
	FSimpleMulticastDelegate OnConstraintCreatedDelegate;

	/** Broadcast when a constraint creation is rejected as a duplicate. */
	FOnDuplicateConstraintAttempted OnDuplicateConstraintAttemptedDelegate;

	/** The options object this view model edits. */
	TWeakObjectPtr<UControlRig_ConstraintCreationMainOptionsObject> OptionsObject;

	/** @return The main options. */
	UControlRig_ConstraintCreationMainOptionsObject* GetConstraintCreationOptions();
	const UControlRig_ConstraintCreationMainOptionsObject* GetConstraintCreationOptions() const;

	/** Creates a constraint from InChildActor to the configured parent, using the configured type and sequencer options. */
	void CreateConstraintFromChildActor(AActor* InChildActor);

	void BroadcastRefreshConstraintOptions() { OnRefreshConstraintOptionsObjectDelegate.Broadcast(); }
};
}


