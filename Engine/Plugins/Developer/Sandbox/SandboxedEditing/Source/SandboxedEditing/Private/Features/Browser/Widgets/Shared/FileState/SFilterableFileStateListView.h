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
	SLATE_END_ARGS()
	
	void Construct(
		const FArguments& InArgs, 
		const TSharedRef<IFileStateViewModel>& InFileActionsViewModel, 
		const TSharedRef<FFilterFileStateViewModel>& InFilterViewModel
		);
};
}

