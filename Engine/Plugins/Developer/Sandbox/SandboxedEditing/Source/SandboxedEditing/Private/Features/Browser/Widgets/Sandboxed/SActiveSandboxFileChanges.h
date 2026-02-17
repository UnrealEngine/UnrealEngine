// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Features/Browser/Commands/FileStateActions/FileStateCommandBindings.h"
#include "Features/Browser/ViewModels/FileState/FileStateColumns.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FUICommandList;

namespace UE::SandboxedEditing
{
class FActiveSandboxDetailsViewModel;
class FFilterFileStateViewModel;
class IFileStateViewModel;
class SFilterableFileStateListView;

/** Displays the file changes of the active sandbox. */
class SActiveSandboxFileChanges : public SCompoundWidget
{
public:
	
	struct FViewModels
	{
		TSharedRef<FActiveSandboxDetailsViewModel> ActiveSandboxViewModel;
		TSharedRef<IFileStateViewModel> FileActionsViewModel;
		TSharedRef<FFilterFileStateViewModel> FilterViewModel;

		explicit FViewModels(
			const TSharedRef<FActiveSandboxDetailsViewModel>& ActiveSandboxViewModel,
			const TSharedRef<IFileStateViewModel>& FileActionsViewModel,
			const TSharedRef<FFilterFileStateViewModel>& FilterViewModel
			)
			: ActiveSandboxViewModel(ActiveSandboxViewModel)
			, FileActionsViewModel(FileActionsViewModel)
			, FilterViewModel(FilterViewModel)
		{}
	};
	
	SLATE_BEGIN_ARGS(SActiveSandboxFileChanges) {}
		/** The command list to bind commands to. */
		SLATE_ARGUMENT(TSharedPtr<FUICommandList>, CommandList)
		
		/** Used to build the columns for the file actions list. */
		SLATE_ARGUMENT(FFileStateColumnFactoryMap, ColumnFactories)
	SLATE_END_ARGS()
	
	void Construct(const FArguments& InArgs, const FViewModels& InViewModels);
	
private:
	
	/** Used for binding commands. */
	TSharedPtr<FActiveSandboxDetailsViewModel> ActiveSandboxViewModel;
	
	/** Displays the file changes made in this sandbox. */
	TSharedPtr<SFilterableFileStateListView> FileActionWidget;
	
	/** Common entries for FileActionWidget. */
	TUniquePtr<FFileStateCommandBindings> FileStateCommandBindings;
	
	/** @return The context menu for FileActionWidget. */
	TSharedPtr<SWidget> MakeFileChangeContextMenu();
};
}

