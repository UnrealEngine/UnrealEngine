// Copyright Epic Games, Inc. All Rights Reserved.

#include "LeaveSandboxViewModel.h"

#include "Features/Browser/ViewModels/Workflows/LeaveWithDirtyPackagesWorkflow.h"
#include "Framework/Models/SandboxSystemModel.h"

namespace UE::SandboxedEditing
{
FLeaveSandboxViewModel::FLeaveSandboxViewModel(const TSharedRef<FSandboxSystemModel> InModel)
	: Model(InModel)
{}

void FLeaveSandboxViewModel::LeaveSandbox()
{
	if (!CanLeaveSandbox())
	{
		return;
	}
	
	if (Model->CanLeaveSandboxWithoutFurtherActions())
	{
		Model->LeaveSandbox();
		return;
	}
	
	const TArray<UPackage*> DirtyPackages = Model->GetInMemoryChanges();
	if (!DirtyPackages.IsEmpty())
	{
		LeaveWithDirtyPackagesWorkflow = MakeUnique<FLeaveWithDirtyPackagesWorkflow>(
			Model, 
			FLeaveWithDirtyPackagesWorkflow::FOnCleanupWorkflow::CreateRaw(this, &FLeaveSandboxViewModel::OnDirtyPackagesHandled)
			);
		OnCreateLeaveWithDirtyPackageWorkflowDelegate.Broadcast(*LeaveWithDirtyPackagesWorkflow);
	}
	
	// TODO: In the future, add logic for persisting active sandbox changes here.
}

bool FLeaveSandboxViewModel::CanLeaveSandbox(FText* OutReason) const
{
	return !LeaveWithDirtyPackagesWorkflow && Model->IsAllowedToLeaveSandbox(OutReason);
}

void FLeaveSandboxViewModel::OnDirtyPackagesHandled(FLeaveWithDirtyPackagesWorkflow::EWorkflowResult InResult)
{
	LeaveWithDirtyPackagesWorkflow.Reset();
	
	if (InResult == FLeaveWithDirtyPackagesWorkflow::EWorkflowResult::Success)
	{
		LeaveSandbox();
	}
}
}
