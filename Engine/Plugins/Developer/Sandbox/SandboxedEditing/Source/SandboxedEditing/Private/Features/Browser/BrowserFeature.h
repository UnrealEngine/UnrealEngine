// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Commands/BrowserCommandBindings.h"
#include "NotificationViews/LeaveWithDirtyPackagesNotificationView.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "ViewModels/BrowserViewModels.h"

class SDockTab;
class FSpawnTabArgs;

namespace UE::SandboxedEditing
{
class FActiveSandboxDetailsViewModel;
class FActiveSandboxTrackerViewModel;
class FSandboxControlsViewModel;
class FSandboxListViewModel;
class FSandboxSystemModel;
class SSandboxedEditingRoot;

/** Summons a nomad tab through which the user can browse sandboxes. */
class FBrowserFeature : public FNoncopyable
{
public:
	
	/**
	 * @param InSandboxModel Model that interacts with the core sandbox system.
	 * @param InExternalSandboxViewModel View model to let us know when an external sandbox is active.
	 */
	explicit FBrowserFeature(
		const TSharedRef<FSandboxSystemModel>& InSandboxModel, 
		const TSharedRef<FileSandboxUI::IExternalSandboxActiveViewModel>& InExternalSandboxViewModel
		);
	~FBrowserFeature();
	
	/** Summons the browser tab. */
	void SummonUI() const;
	
private:
	
	/** The shared sandbox model. */
	const TSharedRef<FSandboxSystemModel> SandboxModel;
	
	/** The columns used by the browser widget. */
	const TMap<FName, FSandboxColumnInfo> BrowserColumns;
	/** Holds all view models relevant for the browser. */
	const FBrowserViewModels ViewModels;
	
	/** Binds user commands to models.*/
	const TSharedRef<FBrowserCommandBindings> CommandBindings;
	
	/** Displays editor notifications (toaster, dialogue, etc.) for when the user tries to leave the sandbox with in-memory changes. */
	FLeaveWithDirtyPackagesNotificationView LeaveWithDirtyPackagesView;
	
	void RegisterTabSpawner();
	void UnregisterTabSpawner();
	TSharedRef<SDockTab> SpawnBrowserTab(const FSpawnTabArgs& InArgs);
};
}


