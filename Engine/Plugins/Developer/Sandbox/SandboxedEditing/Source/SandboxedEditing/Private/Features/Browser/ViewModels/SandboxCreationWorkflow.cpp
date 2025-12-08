// Copyright Epic Games, Inc. All Rights Reserved.

#include "SandboxCreationWorkflow.h"

#include "Framework/Models/CreateSandboxArgs.h"
#include "Framework/Models/SandboxSystemModel.h"

namespace UE::SandboxedEditing
{
FSandboxCreationWorkflow::FSandboxCreationWorkflow(const TSharedRef<FSandboxSystemModel>& InModel)
	: Model(InModel)
{}

void FSandboxCreationWorkflow::Confirm()
{
	if (!CanConfirm())
	{
		return;
	}
	
	if (!Model->CreateNewSandbox(FCreateSandboxArgs(Name, Description)))
	{
		return;
	}
	
	OnWorkflowEndedDelegate.Broadcast();
}

void FSandboxCreationWorkflow::Cancel()
{
	OnWorkflowEndedDelegate.Broadcast();
}

bool FSandboxCreationWorkflow::CanConfirm(FText* OutReason) const
{
	return IsValidName(Name, OutReason) && Model->CanCreateNewSandbox(Name, OutReason);
}

void FSandboxCreationWorkflow::SetName(const FString& InNewName)
{
	Name = InNewName;
}

bool FSandboxCreationWorkflow::IsValidName(const FString& InName, FText* OutReason) const
{
	return Model->CanCreateNewSandbox(InName, OutReason);
}

void FSandboxCreationWorkflow::SetDescription(const FString& InNewDescription)
{
	Description = InNewDescription;
}
}
