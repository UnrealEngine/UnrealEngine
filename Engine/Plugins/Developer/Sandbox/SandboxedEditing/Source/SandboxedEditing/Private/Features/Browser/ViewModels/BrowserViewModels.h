// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Active/ActiveSandboxDetailsViewModel.h"
#include "Active/ActiveSandboxTrackerViewModel.h"
#include "Leaving/LeaveSandboxViewModel.h"
#include "List/FilterSandboxViewModel.h"
#include "List/SandboxListViewModel.h"
#include "SandboxControlsViewModel.h"
#include "SandboxMetaDataViewModel.h"
#include "Templates/SharedPointer.h"

namespace UE::FileSandboxUI
{
class IExternalSandboxActiveViewModel;
}

namespace UE::SandboxedEditing
{
/** Holds all view models used by the root UI. Make sharing view models easier. */
struct FBrowserViewModels
{
	/** The columns used by the browser widget. */
	const TMap<FName, TArray<FSandboxColumnInfo>> BrowserColumns;
	
	/** Knows how to filter sandbox items. */
	const TSharedRef<FFilterSandboxViewModel> FilterSandboxViewModel;
	/** Knows about the items that are displayed in the browser. */
	const TSharedRef<FSandboxListViewModel> ListViewModel;
	
	/** Handles actions that the user performs on the sandboxes via the UI. */
	const TSharedRef<FSandboxControlsViewModel> ControlsViewModel;
	/** Handles changing metadata of a sandbox. */
	const TSharedRef<FSandboxMetaDataViewModel> MetaDataViewModel;
	
	/** Handles leaving an active sandbox. */
	const TSharedRef<FLeaveSandboxViewModel> LeaveViewModel;
	/** Used for widgets to switch states when the active sandbox changes. */
	const TSharedRef<FActiveSandboxTrackerViewModel> ActiveSandboxTrackerViewModel;
	/** Used for widgets that display info about the currently active sandbox. */
	const TSharedRef<FActiveSandboxDetailsViewModel> ActiveSandboxDetailsViewModel;
	/** Knows about when an extern sandbox is being displayed. */
	const TSharedRef<FileSandboxUI::IExternalSandboxActiveViewModel> ExternalSandboxViewModel;
	
	explicit FBrowserViewModels(
		TMap<FName, TSharedRef<ISandboxColumnBehavior>> InColumns, 
		const TSharedRef<FSandboxSystemModel>& InModel,
		const TSharedRef<FileSandboxUI::IExternalSandboxActiveViewModel>& InExternalSandboxViewModel
		)
		: FilterSandboxViewModel(MakeShared<FFilterSandboxViewModel>([&InColumns]
			{
				TArray<TSharedRef<ISandboxColumnBehavior>> Columns;
				InColumns.GenerateValueArray(Columns);
				return Columns;
			}()))
		, ListViewModel(MakeShared<FSandboxListViewModel>(InModel, FilterSandboxViewModel, MoveTemp(InColumns)))
		, ControlsViewModel(MakeShared<FSandboxControlsViewModel>(InModel))
		, MetaDataViewModel(MakeShared<FSandboxMetaDataViewModel>(InModel))
		, LeaveViewModel(MakeShared<FLeaveSandboxViewModel>(InModel))
		, ActiveSandboxTrackerViewModel(MakeShared<FActiveSandboxTrackerViewModel>(InModel))
		, ActiveSandboxDetailsViewModel(MakeShared<FActiveSandboxDetailsViewModel>(InModel, LeaveViewModel))
		, ExternalSandboxViewModel(InExternalSandboxViewModel)
	{}
};
}
