// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AskUserAboutDirtyPackagesView.h"
#include "AskUserToPersistView.h"
#include "PersistSandboxView.h"
#include "RenameWorkflowView.h"
#include "Templates/SharedPointer.h"

namespace UE::SandboxedEditing
{
class FLeaveSandboxViewModel;

/** 
 * Holds the views for notifications that happen in Sandboxed Editing.
 * @note Only contains "explicit" views. Of course, widgets, e.g. SSandboxedEditingRoot, implicitly classify as views. Those are not held here though.
 */
struct FBrowserViews
{
	/** When leaving with in-memory changes, this displays a toaster. */
	const TSharedRef<FAskUserAboutDirtyPackagesView> AskUserAboutDirtyPackagesView;
	
	/** When leaving, this asks the user whether they want to persist files. */
	const TSharedRef<FAskUserToPersistView> AskUserToPersistView;
	
	/** Visualizes FPersistSandboxWorkflow. */
	const TSharedRef<FPersistSandboxView> PersistSandboxView;
	
	/** Displays a notification when a sandbox is renamed. */
	const TSharedRef<FRenameWorkflowView> RenameWorkflowView;
	
	explicit FBrowserViews(
		const TSharedRef<FSandboxControlsViewModel>& InControlsViewModel, 
		const TSharedRef<FPersistSandboxViewModel>& InPersistViewModel, 
		const TSharedRef<FLeaveSandboxViewModel>& InLeaveViewModel
		)
		: AskUserAboutDirtyPackagesView(MakeShared<FAskUserAboutDirtyPackagesView>(InLeaveViewModel))
		, AskUserToPersistView(MakeShared<FAskUserToPersistView>(InLeaveViewModel))
		, PersistSandboxView(MakeShared<FPersistSandboxView>(InPersistViewModel))
		, RenameWorkflowView(MakeShared<FRenameWorkflowView>(InControlsViewModel))
	{}
};
}
