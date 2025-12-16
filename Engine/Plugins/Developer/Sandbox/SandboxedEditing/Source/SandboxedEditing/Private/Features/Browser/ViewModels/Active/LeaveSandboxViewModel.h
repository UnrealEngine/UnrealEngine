// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"
#include "Delegates/DelegateCombinations.h"
#include "Features/Browser/ViewModels/Workflows/LeaveWithDirtyPackagesWorkflow.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

namespace UE::SandboxedEditing
{
class FSandboxSystemModel;

DECLARE_MULTICAST_DELEGATE_OneParam(FLeaveWithDirtyPackagesWorkflowDelegate, FLeaveWithDirtyPackagesWorkflow&);

/** Manages leaving a sandbox. */
class FLeaveSandboxViewModel : public FNoncopyable
{
public:
	
	explicit FLeaveSandboxViewModel(const TSharedRef<FSandboxSystemModel> InModel);

	/** Leaves the active sandbox. */
	void LeaveSandbox();
	/** @return Whether the sandbox can be left */
	bool CanLeaveSandbox(FText* OutReason = nullptr) const; 
	
	/** @return Gets the current workflow */
	FLeaveWithDirtyPackagesWorkflow* GetLeaveWithDirtyPackageWorkflow() const { return LeaveWithDirtyPackagesWorkflow.Get(); }
	
	/** Invoked when the user should be asked about what to do with dirty packages. */
	FLeaveWithDirtyPackagesWorkflowDelegate& OnCreateLeaveWithDirtyPackageWorkflow() { return OnCreateLeaveWithDirtyPackageWorkflowDelegate; }
	
private:
	
	/** The model used to interact with the sandbox system. */
	const TSharedRef<FSandboxSystemModel> Model;

	/** Handles dirty packages when leaving. */
	TUniquePtr<FLeaveWithDirtyPackagesWorkflow> LeaveWithDirtyPackagesWorkflow;
	
	/** Invoked when the user should be asked about what to do with dirty packages. */
	FLeaveWithDirtyPackagesWorkflowDelegate OnCreateLeaveWithDirtyPackageWorkflowDelegate;
	
	/** Invoked when LeaveWithDirtyPackagesWorkflow finishes. */
	void OnDirtyPackagesHandled(FLeaveWithDirtyPackagesWorkflow::EWorkflowResult InResult);
};
}
