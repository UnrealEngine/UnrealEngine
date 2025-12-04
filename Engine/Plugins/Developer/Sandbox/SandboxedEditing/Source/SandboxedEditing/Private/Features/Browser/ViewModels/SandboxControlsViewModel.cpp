// Copyright Epic Games, Inc. All Rights Reserved.

#include "SandboxControlsViewModel.h"

namespace UE::SandboxedEditing
{
FSandboxControlsViewModel::FSandboxControlsViewModel(const TSharedRef<FSandboxSystemModel>& InModel)
	: Model(InModel)
{}

void FSandboxControlsViewModel::StartCreationWorkflow()
{
	if (CanStartCreationWorkflow())
	{
		CurrentCreationWorkflow = MakeUnique<FSandboxCreationWorkflow>(Model);
		CurrentCreationWorkflow->OnWorkflowEnded().AddRaw(this, &FSandboxControlsViewModel::OnWorkflowEnded);
		OnCreationWorkflowStartedDelegate.Broadcast(*CurrentCreationWorkflow);
	}
}

bool FSandboxControlsViewModel::CanStartCreationWorkflow() const
{
	return CurrentCreationWorkflow == nullptr;
}

bool FSandboxControlsViewModel::CanLoadSandbox(const FString& InSandboxRoot, FText* OutReason) const
{
	return Model->CanLoadSandbox(InSandboxRoot);
}

void FSandboxControlsViewModel::LoadSandbox(const FString& InSandboxRoot)
{
	if (!CanLoadSandbox(InSandboxRoot))
	{
		return;
	}
	
	if (CurrentCreationWorkflow)
	{
		CurrentCreationWorkflow->Cancel();
	}
	
	Model->LoadSandbox(InSandboxRoot);
}

bool FSandboxControlsViewModel::CanDeleteSandbox(const FString& InSandboxRoot, FText* OutReason) const
{
	return Model->CanDeleteSandbox(InSandboxRoot, OutReason);
}

void FSandboxControlsViewModel::DeleteSandbox(const FString& InSandboxRoot) const
{
	Model->DeleteSandbox(InSandboxRoot);
}

void FSandboxControlsViewModel::OnWorkflowEnded()
{
	CurrentCreationWorkflow.Reset();
	OnCreationWorkflowEnded().Broadcast();
}
}
