// Copyright Epic Games, Inc. All Rights Reserved.

#include "PersistSandboxViewModel.h"

#include "PersistWorkflowUserChoice.h"

namespace UE::SandboxedEditing
{
FPersistSandboxViewModel::FPersistSandboxViewModel(const TSharedRef<FSandboxSystemModel>& InModel)
	: Model(InModel)
{}

bool FPersistSandboxViewModel::StartPersistWorkflow(FileSandboxCore::FGatheredFileChanges InFileChanges)
{
	if (CanStartPersistWorkflow())
	{
		ActivePersistWorkflow = MakeUnique<FPersistSandboxWorkflow>(Model, MoveTemp(InFileChanges),
			FPersistSandboxWorkflow::FCleanupWorkflow::CreateRaw(this, &FPersistSandboxViewModel::OnCleanupPersistWorkflow)
			);
		OnStartPersistWorkflowDelegate.Broadcast(*ActivePersistWorkflow);
		return true;
	}
	
	return false;
}

bool FPersistSandboxViewModel::CanStartPersistWorkflow() const
{
	return !ActivePersistWorkflow.IsValid();
}

void FPersistSandboxViewModel::OnCleanupPersistWorkflow(const FPersistWorkflowUserChoice& InPersistResult)
{
	if (InPersistResult.UserAction == EPersistWorkflowAction::Persist)
	{
		Model->PersistFiles(*InPersistResult.FilesToPersist);
	}
	
	ActivePersistWorkflow.Reset();
	OnEndPersistWorkflowDelegate.Broadcast(InPersistResult.UserAction);
}
}
