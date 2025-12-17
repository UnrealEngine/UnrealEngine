// Copyright Epic Games, Inc. All Rights Reserved.

#include "LeaveSandboxViewModel.h"

#include "Framework/Models/SandboxSystemModel.h"
#include "Types/GatheredFileChanges.h"

namespace UE::SandboxedEditing
{
FLeaveSandboxViewModel::FLeaveSandboxViewModel(
	const TSharedRef<FSandboxSystemModel> InModel
	)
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
		LeaveWithDirtyPackagesWorkflow = MakeUnique<FAskUserAboutDirtyPackagesWorkflow>(
			Model, 
			FAskUserAboutDirtyPackagesWorkflow::FOnCleanupWorkflow::CreateRaw(this, &FLeaveSandboxViewModel::OnDirtyPackagesHandled)
			);
		OnCreateLeaveWithDirtyPackageWorkflowDelegate.Broadcast(*LeaveWithDirtyPackagesWorkflow);
		return;
	}
}

bool FLeaveSandboxViewModel::CanLeaveSandbox(FText* OutReason) const
{
	return !LeaveWithDirtyPackagesWorkflow && Model->IsAllowedToLeaveSandbox(OutReason);
}

void FLeaveSandboxViewModel::OnDirtyPackagesHandled(FAskUserAboutDirtyPackagesWorkflow::EWorkflowResult InResult)
{
	LeaveWithDirtyPackagesWorkflow.Reset();
	
	if (InResult == FAskUserAboutDirtyPackagesWorkflow::EWorkflowResult::Success)
	{
		// Proceed with the leave operation.
		LeaveSandbox();
	}
}
}
