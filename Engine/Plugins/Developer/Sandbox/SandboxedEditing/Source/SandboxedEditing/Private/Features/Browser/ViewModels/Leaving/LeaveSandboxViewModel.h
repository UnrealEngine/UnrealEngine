// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AskUserAboutDirtyPackagesWorkflow.h"
#include "Delegates/Delegate.h"
#include "Delegates/DelegateCombinations.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

namespace UE::SandboxedEditing
{
class FSandboxSystemModel;
enum class EPersistWorkflowAction : uint8;

DECLARE_MULTICAST_DELEGATE_OneParam(FAskUserAboutDirtyPackagesWorkflowDelegate, FAskUserAboutDirtyPackagesWorkflow&);

/**
 * Handles the userflow of leaving a sandbox. 
 * 
 * All steps that may be performed are:
 * 1. Handle any in-memory changes to packages: either save all, or discard all.
 * 2. Ask the user to persist files changes, if any have been made.
 * 3. Persist files the user has selected.
 * 4. Leave the sandbox.
 */
class FLeaveSandboxViewModel : public FNoncopyable
{
public:
	
	explicit FLeaveSandboxViewModel(
		const TSharedRef<FSandboxSystemModel> InModel
		);

	/** Leaves the active sandbox. */
	void LeaveSandbox();
	/** @return Whether the sandbox can be left */
	bool CanLeaveSandbox(FText* OutReason = nullptr) const; 
	
	/** @return Gets the current workflow */
	FAskUserAboutDirtyPackagesWorkflow* GetLeaveWithDirtyPackageWorkflow() const { return LeaveWithDirtyPackagesWorkflow.Get(); }
	
	/** Invoked when the user should be asked about what to do with dirty packages. */
	FAskUserAboutDirtyPackagesWorkflowDelegate& OnCreateLeaveWithDirtyPackageWorkflow() { return OnCreateLeaveWithDirtyPackageWorkflowDelegate; }
	
private:
	
	/** The model used to interact with the sandbox system. */
	const TSharedRef<FSandboxSystemModel> Model;


	/** Handles dirty packages when leaving. */
	TUniquePtr<FAskUserAboutDirtyPackagesWorkflow> LeaveWithDirtyPackagesWorkflow;
	
	/** Invoked when the user should be asked about what to do with dirty packages. */
	FAskUserAboutDirtyPackagesWorkflowDelegate OnCreateLeaveWithDirtyPackageWorkflowDelegate;
	
	/** Invoked when LeaveWithDirtyPackagesWorkflow finishes. */
	void OnDirtyPackagesHandled(FAskUserAboutDirtyPackagesWorkflow::EWorkflowResult InResult);
};
}
