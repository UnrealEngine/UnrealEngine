// Copyright Epic Games, Inc. All Rights Reserved.

#include "UI/Behaviour/Builtin/Path/SRCBehaviorSetAssetByPathNewElementRow.h"

#include "DragAndDrop/DecoratedDragDropOp.h"
#include "Styles/SlateBrushTemplates.h"
#include "Styling/RemoteControlStyles.h"
#include "UI/Behaviour/Builtin/Path/RCBehaviorSetAssetByPathModelNew.h"
#include "UI/RemoteControlPanelStyle.h"

#define LOCTEXT_NAMESPACE "SRCBehaviorPanelRow"

/*
* ~ FRCBehaviorSetAssetByPathNewElementDragDrop ~
* Facilitates drag-drop operation
*/
class FRCBehaviorSetAssetByPathNewElementDragDrop final : public FDecoratedDragDropOp
{
public:
	DRAG_DROP_OPERATOR_TYPE(FRCBehaviorSetAssetByPathNewElementDragDrop, FDecoratedDragDropOp)

	explicit FRCBehaviorSetAssetByPathNewElementDragDrop(int32 InIndex)
		: Index(InIndex)
	{
		MouseCursor = EMouseCursor::GrabHandClosed;
	}

	int32 GetIndex() const
	{
		return Index;
	}

private:
	int32 Index;
};

void SRCBehaviorSetAssetByPathNewElementRow::Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTableView, TSharedRef<FRCSetAssetByPathBehaviorModelNew> InSetAssetByPathBehaviorModelNew, RCBehaviorSetAssetByPathNewElementListItem InElementItem)
{
	ElementItem = InElementItem;
	SetAssetByPathBehaviorModelNewWeak = InSetAssetByPathBehaviorModelNew;

	SetCursor(EMouseCursor::GrabHand);

	const FRCPanelStyle* RCPanelStyle = &FRemoteControlPanelStyle::Get()->GetWidgetStyle<FRCPanelStyle>("RemoteControlPanel.MinorPanel");

	STableRow::Construct(
		STableRow::FArguments()
		.Padding(0.f)
		.OnDragDetected(this, &SRCBehaviorSetAssetByPathNewElementRow::OnRowDragDetected)
		.OnCanAcceptDrop(this, &SRCBehaviorSetAssetByPathNewElementRow::CanAcceptDrop)
		.OnAcceptDrop(this, &SRCBehaviorSetAssetByPathNewElementRow::OnAcceptDrop)
		.ShowWires(false)
		.Content()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			.AutoWidth()
			.Padding(4.f, 0.f)
			[
				SNew(SImage)
				.Image(FSlateBrushTemplates::DragHandle())
			]

			+ SHorizontalBox::Slot()
			[
				InElementItem->Widget
			]
		],
		InOwnerTableView
	);
}

int32 SRCBehaviorSetAssetByPathNewElementRow::GetElementIndex() const
{
	return ElementItem->Index;
}

TOptional<EItemDropZone> SRCBehaviorSetAssetByPathNewElementRow::CanAcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone, RCBehaviorSetAssetByPathNewElementListItem InItem)
{
	if (!SetAssetByPathBehaviorModelNewWeak.IsValid() || !ElementItem.IsValid())
	{
		return {};
	}

	TSharedPtr<FRCBehaviorSetAssetByPathNewElementDragDrop> PathBehaviorElementDragDrop = InDragDropEvent.GetOperationAs<FRCBehaviorSetAssetByPathNewElementDragDrop>();

	if (!PathBehaviorElementDragDrop.IsValid())
	{
		return {};
	}

	if (ElementItem->Index == PathBehaviorElementDragDrop->GetIndex())
	{
		return {};
	}

	return InDropZone;
}

FReply SRCBehaviorSetAssetByPathNewElementRow::OnAcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone, RCBehaviorSetAssetByPathNewElementListItem InItem)
{
	if (!ElementItem.IsValid())
	{
		return FReply::Handled();
	}

	TSharedPtr<FRCSetAssetByPathBehaviorModelNew> SetAssetByPathBehaviorModelNew = SetAssetByPathBehaviorModelNewWeak.Pin();

	if (!SetAssetByPathBehaviorModelNew.IsValid())
	{
		return FReply::Handled();
	}

	TSharedPtr<FRCBehaviorSetAssetByPathNewElementDragDrop> PathBehaviorElementDragDrop = InDragDropEvent.GetOperationAs<FRCBehaviorSetAssetByPathNewElementDragDrop>();

	if (!PathBehaviorElementDragDrop.IsValid())
	{
		return FReply::Handled();
	}

	if (ElementItem->Index == PathBehaviorElementDragDrop->GetIndex())
	{
		return FReply::Handled();
	}

	SetAssetByPathBehaviorModelNew->ReorderElementItems(ElementItem->Index, InDropZone, PathBehaviorElementDragDrop->GetIndex());

	return FReply::Handled();
}

FReply SRCBehaviorSetAssetByPathNewElementRow::OnRowDragDetected(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	TSharedPtr<FRCSetAssetByPathBehaviorModelNew> SetAssetByPathBehaviorModelNew = SetAssetByPathBehaviorModelNewWeak.Pin();

	if (!SetAssetByPathBehaviorModelNew.IsValid())
	{
		return FReply::Unhandled();
	}

	if (!InMouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
	{
		return FReply::Unhandled();
	}

	TSharedRef<FRCBehaviorSetAssetByPathNewElementDragDrop> PathBehaviorElementDragDrop = MakeShared<FRCBehaviorSetAssetByPathNewElementDragDrop>(ElementItem->Index);
	return FReply::Handled().BeginDragDrop(PathBehaviorElementDragDrop);
}

#undef LOCTEXT_NAMESPACE
