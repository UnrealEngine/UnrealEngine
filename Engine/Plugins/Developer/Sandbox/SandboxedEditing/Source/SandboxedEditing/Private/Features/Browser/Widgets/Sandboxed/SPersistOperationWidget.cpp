// Copyright Epic Games, Inc. All Rights Reserved.

#include "SPersistOperationWidget.h"

#include "SPositiveActionButton.h"
#include "Features/Browser/ViewModels/FileState/FileStateItem.h"
#include "Features/Browser/ViewModels/FileState/StaticFileStateViewModel.h"
#include "Features/Browser/ViewModels/Persist/PersistOperationViewModel.h"
#include "FileState/SFileStateListView.h"
#include "FileState/Columns/ActionFileStateColumn.h"
#include "FileState/Columns/PathFileStateColumn.h"
#include "FileState/Columns/PersistFileStateColumn.h"
#include "Styling/AppStyle.h"
#include "Types/GatheredFileChanges.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "SPersistWidget"

namespace UE::SandboxedEditing
{
namespace PersistOperationDetail
{
static TArray<TSharedPtr<FFileStateItem>> MakeItemsFromFileChanges(const FileSandboxCore::FGatheredFileChanges& InChanges)
{
	const TArray<FString>& NonSandboxPaths = InChanges.NonSandboxPaths;
	const TArray<FileSandboxCore::ESandboxFileChange>& FileActions = InChanges.FileActions;
	check(NonSandboxPaths.Num() == FileActions.Num());
	
	TArray<TSharedPtr<FFileStateItem>> Items;
	for (int32 Index = 0; Index < NonSandboxPaths.Num(); ++Index)
	{
		Items.Emplace(MakeShared<FFileStateItem>(NonSandboxPaths[Index], FileActions[Index]));
	}
	return Items;
}

static void MakePersistColumns(
	const TSharedRef<FPersistOperationViewModel>& InViewModel,
	TMap<FName, TSharedRef<IFileStateColumnBehavior>>& OutBehaviors, 
	TMap<FName, TSharedRef<IFileStateColumnWidgetFactory>>& OutFactories
	)
{
	const TSharedRef<FPersistFileStateColumn> CheckboxColumn = MakeShared<FPersistFileStateColumn>(InViewModel);
	const TSharedRef<FActionFileStateColumn> ActionColum = MakeShared<FActionFileStateColumn>();
	const TSharedRef<FPathFileStateColumn> PathColumn = MakeShared<FPathFileStateColumn>();
	
	OutBehaviors = TMap<FName, TSharedRef<IFileStateColumnBehavior>>
	{
		{ PersistCheckboxColumn, CheckboxColumn },
		{ FileActionColumn, ActionColum },
		{ FilePathColumn, PathColumn }
	};
	OutFactories = TMap<FName, TSharedRef<IFileStateColumnWidgetFactory>>
	{
		{ PersistCheckboxColumn, CheckboxColumn },
		{ FileActionColumn, ActionColum },
		{ FilePathColumn, PathColumn }
	};
}
}

void SPersistOperationWidget::Construct(const FArguments& InArgs, const TSharedRef<FPersistOperationViewModel>& InViewModel)
{
	ViewModel = InViewModel;
	
	TMap<FName, TSharedRef<IFileStateColumnBehavior>> ColumnBehaviors;
	TMap<FName, TSharedRef<IFileStateColumnWidgetFactory>> ColumnFactories;
	PersistOperationDetail::MakePersistColumns(ViewModel.ToSharedRef(), ColumnBehaviors, ColumnFactories);
	const TSharedRef<FStaticFileStateViewModel> FileStateViewModel = MakeShared<FStaticFileStateViewModel>(
		ColumnBehaviors, 
		PersistOperationDetail::MakeItemsFromFileChanges(ViewModel->GetPersistableFiles())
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
					.ColumnFactories(ColumnFactories)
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