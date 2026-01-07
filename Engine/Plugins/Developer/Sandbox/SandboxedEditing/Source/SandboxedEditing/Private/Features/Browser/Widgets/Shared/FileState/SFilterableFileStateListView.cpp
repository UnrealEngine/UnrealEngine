// Copyright Epic Games, Inc. All Rights Reserved.

#include "SFilterableFileStateListView.h"

#include "SFileStateFilters.h"
#include "Components/VerticalBox.h"
#include "Features/Browser/ViewModels/FileState/FilterFileStateViewModel.h"
#include "Features/Browser/Widgets/Shared/FileState/SFileStateListView.h"

namespace UE::SandboxedEditing
{
void SFilterableFileStateListView::Construct(
	const FArguments& InArgs, 
	const TSharedRef<IFileStateViewModel>& InFileActionsViewModel, 
	const TSharedRef<FFilterFileStateViewModel>& InFilterViewModel
	)
{
	ChildSlot
	[
		SNew(SVerticalBox)

		+SVerticalBox::Slot()
		.AutoHeight()
		.Padding(1.f)
		[
			SNew(SFileStateFilters, InFilterViewModel)
		]

		+SVerticalBox::Slot()
		.FillHeight(1.f)
		.Padding(1.f)
		[
			SNew(SBorder)
			[
				SNew(SFileStateListView, InFileActionsViewModel)
				.ColumnFactories(InArgs._ColumnFactories)
				.HighlightText_Lambda([InFilterViewModel]{ return InFilterViewModel->GetSearchText(); })
			]
		]
	];
}
}
