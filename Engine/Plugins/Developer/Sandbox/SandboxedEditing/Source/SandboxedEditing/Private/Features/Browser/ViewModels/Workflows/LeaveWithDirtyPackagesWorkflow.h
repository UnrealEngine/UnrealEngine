// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"
#include "Templates/UnrealTemplate.h"

namespace UE::SandboxedEditing
{
class FSandboxSystemModel;

class FLeaveWithDirtyPackagesWorkflow : public FNoncopyable
{
public:
	
	enum class EWorkflowResult { Success, Error, Cancelled };
	DECLARE_DELEGATE_OneParam(FOnCleanupWorkflow, EWorkflowResult)
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnEndWorkflow, EWorkflowResult)
	
	explicit FLeaveWithDirtyPackagesWorkflow(const TSharedRef<FSandboxSystemModel>& InSandboxModel, FOnCleanupWorkflow InCleanupWorkflowDelegate);
	
	/** Discards all dirty packages, and reloads them. */
	void RevertDirtyPackages();
	
	/** Saves all dirty packages. */
	void SaveDirtyPackages();
	
	/** Cancels this workflow */
	void Cancel();
	
	/** Invoked when this workflow ends. */
	FOnEndWorkflow& OnWorkflowEnded() { return OnWorkflowEndedDelegate; } 
	
private:
	
	/** The shared sandbox model. */
	const TSharedRef<FSandboxSystemModel> SandboxModel;
	
	/** Cleanup delegate invoked after OnWorkflowEndedDelegate. */
	const FOnCleanupWorkflow CleanupWorkflowDelegate;
	/** Invoked when this workflow ends. */
	FOnEndWorkflow OnWorkflowEndedDelegate;
	
	void BroadcastEndWorkflowDelegates(EWorkflowResult InResult);
};
}

