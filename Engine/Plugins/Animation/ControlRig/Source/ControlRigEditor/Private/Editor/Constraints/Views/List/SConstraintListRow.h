// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DragAndDrop/DecoratedDragDropOp.h"
#include "Editor/Constraints/ViewModels/List/ConstraintListItem.h"
#include "Misc/Attribute.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

class SMenuAnchor;
class STableViewBase;
class UTickableConstraint;

namespace UE::ControlRigEditor
{
class FBakeConstraintsViewModel;

/** Drag-drop payload carrying the constraint list item being reordered. */
class FConstraintListItemDragDropOp : public FDecoratedDragDropOp
{
public:
	DRAG_DROP_OPERATOR_TYPE(FConstraintListItemDragDropOp, FDecoratedDragDropOp)

	static TSharedRef<FConstraintListItemDragDropOp> New(const TSharedPtr<FConstraintListItem>& InItem);

	TSharedPtr<FConstraintListItem> GetItem() const { return Item; }

private:
	TSharedPtr<FConstraintListItem> Item;
};

class FConstraintsListViewModel;

/** Fired when the row's delete button is pressed; carries the item to delete. */
DECLARE_DELEGATE_OneParam(FOnDeleteConstraintListItem, const TSharedPtr<FConstraintListItem>& /*InItem*/);

/** Row widget for the constraints list: drag handle, the constraint relationship (SClickableConstraintRelationship), and a delete button. */
class SConstraintListRow : public STableRow<TSharedPtr<FConstraintListItem>>
{
public:

	SLATE_BEGIN_ARGS(SConstraintListRow) {}
		SLATE_EVENT(FOnCanAcceptDrop, OnCanAcceptDrop)
		SLATE_EVENT(FOnAcceptDrop, OnAcceptDrop)
		SLATE_EVENT(FOnDeleteConstraintListItem, OnDeleteItem)
		
		/** Whether this row is currently selected; forwarded to the relationship widget for its background tint. */
		SLATE_ATTRIBUTE(bool, IsSelected)

		SLATE_NAMED_SLOT(FArguments, ButtonArea)
	SLATE_END_ARGS()

	void Construct(
		const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable,
		const TSharedPtr<FConstraintListItem>& InItem, const TSharedPtr<FConstraintsListViewModel>& InViewModel
		);

	//~ Begin SWidget interface
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	//~ End SWidget interface

private:

	/** The item this row displays. */
	TSharedPtr<FConstraintListItem> Item;
	TSharedPtr<FConstraintsListViewModel> ViewModel;

	/** Anchors the right-click context menu to the row so it re-fits on screen as its deferred-sized content grows. */
	TSharedPtr<SMenuAnchor> ContextMenuAnchor;

	/** Whether this row is selected; forwarded to the relationship widget. */
	TAttribute<bool> IsSelected;

	/** Fired when the delete button is pressed. */
	FOnDeleteConstraintListItem OnDeleteItem;

	/** Builds the row content: drag handle, constraint relationship, delete button. */
	TSharedRef<SWidget> MakeRowContent(const FArguments& InArgs);
	TSharedRef<SWidget> CreateButtonArea(const FArguments& InArgs);

	/** Builds the right-click context menu for this row (edit properties, bake, compensate). */
	TSharedRef<SWidget> CreateContextMenu();
	/** Builds the inline details view of InConstraint's properties shown in the context menu's "Edit Constraint" section. */
	static TSharedRef<SWidget> CreateConstraintDetailsView(UTickableConstraint* InConstraint);
	/** Builds the inline details view of the quick-bake settings shown in the context menu's Quick Bake submenu. */
	static TSharedRef<SWidget> CreateQuickBakeSettingsView(const TSharedRef<FBakeConstraintsViewModel>& InViewModel);

	/** Row background brush; switches to a blue outline when the row is selected. */
	const FSlateBrush* GetRowBackgroundBrush() const;

	/** Opens the row's context menu, used as the edit surface for the item. */
	FReply OnEditClicked();

	/** Forwards the delete request for this row's item. */
	FReply OnDeleteClicked();
	
};
}
