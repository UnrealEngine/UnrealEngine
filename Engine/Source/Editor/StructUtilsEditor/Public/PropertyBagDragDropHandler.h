// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GraphEditorDragDropAction.h"
#include "IDetailDragDropHandler.h"
#include "StructUtils/PropertyBag.h"

class IPropertyBagEdGraphDragAndDrop;

DECLARE_DELEGATE_RetVal_TwoParams(FReply, FOnPropertyBagDetailsRowDropOp, const FPropertyBagPropertyDesc&, EItemDropZone);

/** State of the drop, useful for source-is-target validation on details rows. */
enum class EPropertyBagDropState
{
	Invalid,
	Valid,
	SourceIsTarget
};

/**
 * Provides information about the source row (single property) being dragged.
 * Inherits from FGraphEditorDragDropAction to support dragging to a graph pin/node/panel.
 */
class STRUCTUTILSEDITOR_API FPropertyBagDetailsDragDropOp : public FGraphEditorDragDropAction
{
public:
	DRAG_DROP_OPERATOR_TYPE(FPropertyBagDetailsDragDropOp, FGraphEditorDragDropAction);

	/**
	 * Property Bag Details - Drop Operation Constructor
	 * @param InPropertyDesc Property description for the dropped property.
	 */
	FPropertyBagDetailsDragDropOp(const FPropertyBagPropertyDesc& InPropertyDesc);

	/**
	 * Sets the pop up widget's icon and text.
	 * @param NewDropState The state of the drop operation.
	 */
	void SetDecoration(EPropertyBagDropState NewDropState);

	// ~Begin FGraphEditorDragDropAction interface
	/** Event when the drag and drop operation changes hover targets. */
	virtual void HoverTargetChanged() override;

	/** Visibility of the cursor decorator icon. */
	virtual EVisibility GetIconVisible() const override;
	/** Visibility of the cursor decorator error icon. */
	virtual EVisibility GetErrorIconVisible() const override;

	/**
	 * The drop operation has been executed on an UEdGraphPin in an Editor Graph.
	 * @param ScreenPosition 2D screen coordinates.
	 * @param GraphPosition Local 2D graph coordinates.
	 * @return If the drop operation was handled by the graph.
	 */
	virtual FReply DroppedOnPin(const FVector2f& ScreenPosition, const FVector2f& GraphPosition) override;

	/**
	 * The drop operation has been executed on an UEdGraphNode in an Editor Graph.
	 * @param ScreenPosition 2D screen coordinates.
	 * @param GraphPosition Local 2D graph coordinates.
	 * @return If the drop operation was handled by the graph.
	 */
	virtual FReply DroppedOnNode(const FVector2f& ScreenPosition, const FVector2f& GraphPosition) override;

	/**
	 * The drop operation has been executed on an SGraphPanel in an Editor Graph.
	 * @param Panel The graph panel widget to receive the drop action.
	 * @param ScreenPosition 2D screen coordinates.
	 * @param GraphPosition Local 2D graph coordinates.
	 * @param Graph The graph owner of the target panel.
	 * @return If the drop operation was handled by the graph.
	 */
	virtual FReply DroppedOnPanel(const TSharedRef<SWidget>& Panel, const FVector2f& ScreenPosition, const FVector2f& GraphPosition, UEdGraph& Graph) override;
	// ~End FGraphEditorDragDropAction interface

	/** The property description of the dragged property. */
	const FPropertyBagPropertyDesc PropertyDesc;
	/** Cached state for the decorator. */
	EPropertyBagDropState CurrentDropState = EPropertyBagDropState::Invalid;

private:
	IPropertyBagEdGraphDragAndDrop* GetPropertyBagEdGraphDragAndDropInterface() const;
};

/** Handles drag-and-drop (as both source and target) for a single property's child widget row */
class STRUCTUTILSEDITOR_API FPropertyBagDetailsDragDropHandler : public IDetailDragDropHandler
{
public:
	/**
	 * Property Bag Details - Drag/Drop Handler Constructor
	 * @param InPropertyDesc Property description for the child row.
	 * @param InOnHandleDragDrop Custom function for handling receipt of a drop operation for this Property Bag details view.
	 */
	FPropertyBagDetailsDragDropHandler(const FPropertyBagPropertyDesc& InPropertyDesc, FOnPropertyBagDetailsRowDropOp InOnHandleDragDrop);

	/**
	 * Creates the drag and drop operation object that contains necessary information for a drag and drop operation.
	 * @return Shared pointer to the drag and drop operation.
	 */
	virtual TSharedPtr<FDragDropOperation> CreateDragDropOperation() const override;

	/**
	 * Whether the details view child row can accept a drag and drop operation. 
	 * @param DragDropSource The source dragged onto this row.
	 * @param DropZone Zone of the drop, relative to this child row.
	 * @return [Optional] Target zone, which can be overridden. False if the row will not accept.
	 */
	virtual TOptional<EItemDropZone> CanAcceptDrop(const FDragDropEvent& DragDropSource, EItemDropZone DropZone) const override;

	/**
	 * Accept and handle the drag and drop operation.
	 * @param DragDropSource The source dragged onto this row.
	 * @param DropZone Zone of the drop, relative to this child row.
	 * @return True if the operation was successful.
	 */
	virtual bool AcceptDrop(const FDragDropEvent& DragDropSource, EItemDropZone DropZone) const override;

private:
	/** CanAcceptDrop helper for Property Bag Details row cases, specifically. */
	TOptional<EItemDropZone> CanAcceptPropertyBagDetailsDrop(const TSharedPtr<FPropertyBagDetailsDragDropOp>& DragOp, EItemDropZone DropZone) const;

	/** AcceptDrop helper for Property Bag Details row cases, specifically. */
	FReply OnPropertyBagDetailsDrop(const TSharedPtr<FPropertyBagDetailsDragDropOp>& DragOp, EItemDropZone DropZone) const;

	/** The current row's property bag property description. */
	const FPropertyBagPropertyDesc PropertyDesc;

	/** Callback for widget to determine if the drag to a details view child row was handled successfully. Signature: FReply(const FPropertyBagPropertyDesc&, EItemDropZone)*/
	FOnPropertyBagDetailsRowDropOp OnHandleDetailsRowDragDrop;
};
