// Copyright Epic Games, Inc. All Rights Reserved.

#include "BrowserCommandBindings.h"

#include "BrowserCommands.h"
#include "Features/Browser/ViewModels/BrowserViewModels.h"
#include "Features/Browser/ViewModels/SandboxControlsViewModel.h"
#include "Features/Browser/ViewModels/Active/ActiveSandboxTrackerViewModel.h"
#include "Framework/Commands/GenericCommands.h"

namespace UE::SandboxedEditing
{
FBrowserCommandBindings::FBrowserCommandBindings(const FBrowserViewModels& InViewModels)
	: ControlsViewModel(InViewModels.ControlsViewModel)
	, ActiveSandboxViewModel(InViewModels.ActiveSandboxDetailsViewModel)
	, CommandList(MakeShared<FUICommandList>())
{
	FBrowserCommands::Register();
	
	FBrowserCommands& BrowserCommands = FBrowserCommands::Get();
	CommandList->MapAction(BrowserCommands.CreateNewSandbox, 
		FExecuteAction::CreateSP(ControlsViewModel, &FSandboxControlsViewModel::StartCreationWorkflow), 
		FCanExecuteAction::CreateSP(ControlsViewModel, &FSandboxControlsViewModel::CanStartCreationWorkflow)
	);
	CommandList->MapAction(BrowserCommands.Cancel, FExecuteAction::CreateRaw(this, &FBrowserCommandBindings::HandleCancel));
	CommandList->MapAction(BrowserCommands.LeaveSandbox, 
		FExecuteAction::CreateRaw(this, &FBrowserCommandBindings::HandleLeaveSandbox),
		FCanExecuteAction::CreateRaw(this, &FBrowserCommandBindings::CanLeaveSandbox)
		);
}

FBrowserCommandBindings::~FBrowserCommandBindings()
{
	FBrowserCommands::Unregister();
}

void FBrowserCommandBindings::HandleCancel() const
{
	if (FSandboxCreationWorkflow* CreationWorkflow = ControlsViewModel->GetCurrentCreationWorkflow())
	{
		CreationWorkflow->Cancel();
	}
}

void FBrowserCommandBindings::HandleLeaveSandbox()
{
	if (CanLeaveSandbox())
	{
		ActiveSandboxViewModel->LeaveSandbox();
	}
}

bool FBrowserCommandBindings::CanLeaveSandbox()
{
	return ActiveSandboxViewModel->HasActiveSandbox();
}
}
