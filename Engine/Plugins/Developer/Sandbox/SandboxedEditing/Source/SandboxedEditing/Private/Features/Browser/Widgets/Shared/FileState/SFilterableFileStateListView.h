// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Features/Browser/ViewModels/FileState/FileStateColumns.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::SandboxedEditing
{
class FFilterFileStateViewModel;
class IFileStateViewModel;

/** Vertical arrangement of a filter section (search bar) and SFileStateListView. */
class SFilterableFileStateListView : public SCompoundWidget
{
public:
	
	SLATE_BEGIN_ARGS(SFilterableFileStateListView){}
		/** Used to build the columns. */
		SLATE_ARGUMENT(FFileStateColumnFactoryMap, ColumnFactories)

		/** The text to display when there are no changes to display. */
		SLATE_ARGUMENT(FText, NoChangesText)
	SLATE_END_ARGS()

	void Construct(
		const FArguments& InArgs, 
		const TSharedRef<IFileStateViewModel>& InFileActionsViewModel, 
		const TSharedRef<FFilterFileStateViewModel>& InFilterViewModel
		);
	
private:
	
	/** Used to generate the override overlay text. */
	TSharedPtr<IFileStateViewModel> FileActionViewModel;
	/** Used to generate the override overlay text. */
	TSharedPtr<FFilterFileStateViewModel> FilterViewModel;
	
	/** @return Text indicating that all items are filtered out, or empty. */
	FText GetOverrideOverlayText() const;
};
}

