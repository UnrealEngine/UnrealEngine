// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"
#include "Framework/Models/SandboxSystemModel.h"
#include "SandboxCreationWorkflow.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"

namespace UE::SandboxedEditing
{
DECLARE_MULTICAST_DELEGATE_OneParam(FCreationWorkflowDelegate, const FSandboxCreationWorkflow&);

/**
 * Handles actions that can be performed with FSandboxListItems, such as deleting, renaming, loading.
 * 
 * These actions are primarily present on the controls widget in the form of buttons.
 * Some of them can be performed in the list view, such as deleting or renaming.
 */
class FSandboxControlsViewModel : public FNoncopyable
{
public:
	
	explicit FSandboxControlsViewModel(const TSharedRef<FSandboxSystemModel>& InModel);
	
	/** Starts a workflow for creating a new sandbox. */
	void StartCreationWorkflow();
	/** @return Whether a new sandbox creation workflow can currently be started. */
	bool CanStartCreationWorkflow() const;
	/** @return The currently active creation workflow. */
	FSandboxCreationWorkflow* GetCurrentCreationWorkflow() const { return CurrentCreationWorkflow.Get(); }

	/** @return Whether the sandbox can be loaded. */
	bool CanLoadSandbox(const FString& InSandboxRoot, FText* OutReason = nullptr) const;
	/** Loads the sandbox. */
	void LoadSandbox(const FString& InSandboxRoot);
	
	/** @return Whether the sandbox can be deleted. */
	bool CanDeleteSandbox(const FString& InSandboxRoot, FText* OutReason = nullptr) const;
	/** Deletes the sandbox. */
	void DeleteSandbox(const FString& InSandboxRoot) const;
	
	/** @return Delegate that is invoked when the creation workflow starts. */
	FCreationWorkflowDelegate& OnCreationWorkflowStarted() { return OnCreationWorkflowStartedDelegate; }
	/** @return Delegate that is invoked when the creation workflow ends. */
	FSimpleMulticastDelegate& OnCreationWorkflowEnded() { return OnCreationWorkflowEndedDelegate; }
	
private:
	
	/** The underlying model that performs the mutations. */
	const TSharedRef<FSandboxSystemModel> Model;
	
	/** Set if the user is currently in a process of creating a sandbox. */
	TUniquePtr<FSandboxCreationWorkflow> CurrentCreationWorkflow;
	
	/** Invoked when the creation workflow starts. */
	FCreationWorkflowDelegate OnCreationWorkflowStartedDelegate;
	/** Invoked when the creation workflow ends. */
	FSimpleMulticastDelegate OnCreationWorkflowEndedDelegate;
	
	/** Called by CurrentCreationWorkflow when the workflow ends. */
	void OnWorkflowEnded();
};
}

