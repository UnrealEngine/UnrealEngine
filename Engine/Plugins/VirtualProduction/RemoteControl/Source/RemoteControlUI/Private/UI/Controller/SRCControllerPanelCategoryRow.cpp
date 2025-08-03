// Copyright Epic Games, Inc. All Rights Reserved.

#include "SRCControllerPanelCategoryRow.h"
#include "Controller/RCController.h"
#include "Controller/RCControllerUtilities.h"
#include "Controller/RCCustomControllerUtilities.h"
#include "RemoteControlPreset.h"
#include "ScopedTransaction.h"
#include "SRCControllerPanelList.h"
#include "UI/Controller/RCCategoryModel.h"
#include "UI/Controller/SRCControllerPanel.h"
#include "UI/RCUIHelpers.h"
#include "UI/SRCPanelExposedEntity.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Views/SExpanderArrow.h"

#define LOCTEXT_NAMESPACE "SRCControllerPanelCategoryRow"

void SRCControllerPanelCategoryRow::Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTableView,
	TSharedRef<SRCControllerPanelList> InControllerPanelList, FRCControllerPanelListItem InCategoryItem)
{
	CategoryItem = InCategoryItem;
	ControllerPanelListWeak = InControllerPanelList.ToWeakPtr();

	TSharedPtr<FRCCategoryModel> CategoryModel = GetCategory();

	STableRow::Construct(
		STableRow::FArguments()
		.Style(InArgs._Style)
		.Padding(0.f)
		.OnCanAcceptDrop(this, &SRCControllerPanelCategoryRow::CanAcceptDrop)
		.OnAcceptDrop(this, &SRCControllerPanelCategoryRow::OnAcceptDrop)
		.ShowWires(true)
		.Content()
		[
			SNew(SBox)
			.Padding(4.5f)
			[
				CategoryModel.IsValid() 
					? CategoryModel->GetNameWidget()
					: SNullWidget::NullWidget
			]
		],
		InOwnerTableView
	);
}

TSharedPtr<FRCCategoryModel> SRCControllerPanelCategoryRow::GetCategory() const
{
	if (TSharedPtr<SRCControllerPanelList> ControllerPanelList = ControllerPanelListWeak.Pin())
	{
		return ControllerPanelList->FindCategoryItemByListItem(CategoryItem);
	}

	return {};
}

TOptional<EItemDropZone> SRCControllerPanelCategoryRow::CanAcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone, FRCControllerPanelListItem InItem)
{
	TSharedPtr<FRCCategoryModel> CategoryModel = GetCategory();
	if (!CategoryModel.IsValid())
	{
		return TOptional<EItemDropZone>();
	}

	const TSharedPtr<SRCControllerPanelList> ControllerPanelList = ControllerPanelListWeak.Pin();
	if (!ControllerPanelList.IsValid())
	{
		return TOptional<EItemDropZone>();
	}

	// Fetch the Exposed Entities
	URemoteControlPreset* const Preset = ControllerPanelList->GetPreset();
	if (!Preset)
	{
		return TOptional<EItemDropZone>();
	}

	// Dragging Categorys onto Categorys (Reordering). Only allow Above/Below re-ordering (no-onto support)
	if (TSharedPtr<FRCControllerPanelDragDrop> ControllerDragDrop = InDragDropEvent.GetOperationAs<FRCControllerPanelDragDrop>())
	{
		if (!ControllerDragDrop->GetItems().Contains(CategoryItem))
		{
			return InDropZone;
		}
	}

	return TOptional<EItemDropZone>();
}

FReply SRCControllerPanelCategoryRow::OnAcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone, FRCControllerPanelListItem InItem)
{
	TSharedPtr<FRCCategoryModel> CategoryModel = GetCategory();
	if (!CategoryModel.IsValid())
	{
		return FReply::Unhandled();
	}

	const TSharedPtr<SRCControllerPanelList> ControllerPanelList = ControllerPanelListWeak.Pin();
	if (!ControllerPanelList.IsValid())
	{
		return FReply::Unhandled();
	}

	ControllerPanelList->bIsAnyControllerItemEligibleForDragDrop = false;

	URemoteControlPreset* Preset = ControllerPanelList->GetPreset();
	if (!Preset)
	{
		return FReply::Unhandled();
	}

	if (TSharedPtr<FRCControllerPanelDragDrop> ControllerDragDrop = InDragDropEvent.GetOperationAs<FRCControllerPanelDragDrop>())
	{
		FScopedTransaction Transaction(LOCTEXT("ReorderControllers", "Reorder Controllers"));

		if (!ControllerPanelList->ReorderItems(ControllerDragDrop->GetItems(), CategoryItem, InDropZone))
		{
			Transaction.Cancel();
		}

		return FReply::Handled();
	}

	return FReply::Unhandled();
}

FReply SRCControllerPanelCategoryRow::OnDragDetected(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	if (FSuperRowType::OnDragDetected(InMyGeometry, InMouseEvent).IsEventHandled())
	{
		return FReply::Handled();
	}

	const TSharedPtr<SRCControllerPanelList> ControllerPanelList = ControllerPanelListWeak.Pin();
	if (!ControllerPanelList.IsValid())
	{
		return FReply::Unhandled();
	}

	if (InMouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
	{
		TSharedRef<FRCControllerPanelDragDrop> ControllerDragDrop = MakeShared<FRCControllerPanelDragDrop>(ControllerPanelList->GetSelectedItems());
		return FReply::Handled().BeginDragDrop(ControllerDragDrop);
	}
	return FReply::Unhandled();
}

FReply SRCControllerPanelCategoryRow::OnMouseButtonDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	if (TSharedPtr<FRCCategoryModel> CategoryModel = GetCategory())
	{
		CategoryModel->EnterNameEditingMode();
		return FReply::Handled();
	}

	return FSuperRowType::OnMouseButtonDoubleClick(InMyGeometry, InMouseEvent);
}

#undef LOCTEXT_NAMESPACE
