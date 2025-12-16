// Copyright Epic Games, Inc. All Rights Reserved.

#include "LeaveWithDirtyPackagesWorkflow.h"

#include "Framework/Models/SandboxSystemModel.h"

namespace UE::SandboxedEditing
{
FLeaveWithDirtyPackagesWorkflow::FLeaveWithDirtyPackagesWorkflow(
	const TSharedRef<FSandboxSystemModel>& InSandboxModel, FOnCleanupWorkflow InCleanupWorkflowDelegate
	)
	: SandboxModel(InSandboxModel)
	, CleanupWorkflowDelegate(MoveTemp(InCleanupWorkflowDelegate))
{}

void FLeaveWithDirtyPackagesWorkflow::RevertDirtyPackages()
{
	const bool bSuccess = SandboxModel->RevertDirtyPackages();
	BroadcastEndWorkflowDelegates(bSuccess ? EWorkflowResult::Success : EWorkflowResult::Error);
}

void FLeaveWithDirtyPackagesWorkflow::SaveDirtyPackages()
{
	const bool bSuccess = SandboxModel->SaveDirtyPackages();
	BroadcastEndWorkflowDelegates(bSuccess ? EWorkflowResult::Success : EWorkflowResult::Error);
}

void FLeaveWithDirtyPackagesWorkflow::Cancel()
{
	BroadcastEndWorkflowDelegates(EWorkflowResult::Cancelled);
}

void FLeaveWithDirtyPackagesWorkflow::BroadcastEndWorkflowDelegates(EWorkflowResult InResult)
{
	OnWorkflowEndedDelegate.Broadcast(InResult);
	CleanupWorkflowDelegate.ExecuteIfBound(InResult);
}
}
