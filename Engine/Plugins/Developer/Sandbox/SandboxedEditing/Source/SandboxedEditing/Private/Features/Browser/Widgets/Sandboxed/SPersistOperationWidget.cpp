// Copyright Epic Games, Inc. All Rights Reserved.

#include "SPersistOperationWidget.h"

#include "Features/Browser/ViewModels/FileState/FileStateItemUtils.h"
#include "Features/Browser/ViewModels/FileState/StaticFileStateViewModel.h"
#include "Features/Browser/ViewModels/Persist/PersistOperationViewModel.h"
#include "FileState/Columns/ActionFileStateColumn.h"
#include "FileState/Columns/PathFileStateColumn.h"
#include "FileState/Columns/PersistFileStateColumn.h"
#include "FileState/SFileStateListView.h"
#include "SPositiveActionButton.h"
#include "Features/Browser/ViewModels/FileState/FileStateColumnRegistry.h"
#include "Styling/AppStyle.h"
#include "Types/GatheredFileChanges.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "SPersistWidget"

namespace UE::SandboxedEditing
{
void SPersistOperationWidget::Construct(const FArguments& InArgs, const TSharedRef<FPersistOperationViewModel>& InViewModel)
{
	ViewModel = InViewModel;
	
	const FFileStateColumnRegistry Columns = GetColumnsForPersist(ViewModel.ToSharedRef());
	const TSharedRef<FStaticFileStateViewModel> FileStateViewModel = MakeShared<FStaticFileStateViewModel>(
		Columns.ColumnBehaviors, 
		MakeItemsFromFileChanges(ViewModel->GetPersistableFiles())
		);
	
	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		[
			SNew(SVerticalBox)

			+SVerticalBox::Slot()
			.Padding(5.f)
			[
				SNew(SBorder)
				[
					SNew(SFileStateListView, FileStateViewModel)
					.ColumnFactories(Columns.ColumnFactories)
				]
			]

			+SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Bottom)
			.Padding(5.f)
			[
				MakeButtonArea()
			]
		]
	];
}

TSharedRef<SWidget> SPersistOperationWidget::MakeButtonArea()
{
	return SNew(SUniformGridPanel)
		.SlotPadding(FAppStyle::GetMargin("StandardDialog.SlotPadding"))
		.MinDesiredSlotWidth(FAppStyle::GetFloat("StandardDialog.MinDesiredSlotWidth"))
		.MinDesiredSlotHeight(FAppStyle::GetFloat("StandardDialog.MinDesiredSlotHeight"))
		+SUniformGridPanel::Slot(0,0)
		[
			SNew(SPositiveActionButton)
			.Text(LOCTEXT("PersistButton", "Persist"))
			.IsEnabled(this, &SPersistOperationWidget::IsPersistButtonEnabled)
			.OnClicked(this, &SPersistOperationWidget::OnClickPersist)
		]
		+SUniformGridPanel::Slot(1,0)
		[
			SNew(SButton)
			.HAlign(HAlign_Center)
			.ContentPadding(FAppStyle::GetMargin("StandardDialog.ContentPadding"))
			.Text(LOCTEXT("CancelButton", "Cancel"))
			.OnClicked(this, &SPersistOperationWidget::OnClickCancel)
		];
}

bool SPersistOperationWidget::IsPersistButtonEnabled() const
{
	return ViewModel->AreAnyFilesMarkedForPersist();
}

FReply SPersistOperationWidget::OnClickPersist() const
{
	ViewModel->ConfirmPersist();
	return FReply::Handled();
}

FReply SPersistOperationWidget::OnClickCancel() const
{
	ViewModel->CancelPersist();
	return FReply::Handled();
}
}

#undef LOCTEXT_NAMESPACE