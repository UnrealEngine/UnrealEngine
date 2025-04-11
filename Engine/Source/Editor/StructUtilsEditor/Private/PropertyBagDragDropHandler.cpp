// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PropertyBagDragDropHandler.h"

#include "IPropertyBagEditorGraph.h"
#include "EdGraph/EdGraph.h"
#include "Input/Reply.h"

FPropertyBagDetailsDragDropOp::FPropertyBagDetailsDragDropOp(const FPropertyBagPropertyDesc& InPropertyDesc)
	: PropertyDesc(InPropertyDesc)
{
	FGraphEditorDragDropAction::Construct();
}

void FPropertyBagDetailsDragDropOp::SetDecoration(const EPropertyBagDropState NewDropState)
{
	if (CurrentDropState == NewDropState)
	{
		return;
	}

	if (NewDropState == EPropertyBagDropState::Valid)
	{
		SetSimpleFeedbackMessage(FAppStyle::Get().GetBrush("Graph.ConnectorFeedback.OK"), FLinearColor::White, NSLOCTEXT("StructUtilsEditor", "ValidTargetTooltip", "Drop property here"));
		bDropTargetValid = true;
	}
	else if (NewDropState == EPropertyBagDropState::SourceIsTarget)
	{
		SetSimpleFeedbackMessage(FAppStyle::Get().GetBrush("Graph.ConnectorFeedback.OKWarn"), FLinearColor::White.CopyWithNewOpacity(0.5f), NSLOCTEXT("StructUtilsEditor", "SourceIsTargetTooltip", "Choose a different target"));
		bDropTargetValid = false;
	}
	else // DragDropTarget == EPropertyBagDragDropTargetState::Invalid
	{
		check(NewDropState == EPropertyBagDropState::Invalid);
		SetSimpleFeedbackMessage(FAppStyle::Get().GetBrush("Graph.ConnectorFeedback.Error"), FLinearColor::White, NSLOCTEXT("StructUtilsEditor", "InvalidTargetTooltip", "Invalid target"));
		bDropTargetValid = false;
	}

	CurrentDropState = NewDropState;
	SetDecoratorVisibility(true);
}

void FPropertyBagDetailsDragDropOp::HoverTargetChanged()
{
	IPropertyBagEdGraphDragAndDrop* Graph = Cast<IPropertyBagEdGraphDragAndDrop>(GetHoveredGraph());
	if (!Graph)
	{
		SetDecoration(EPropertyBagDropState::Invalid);
		SetDecoratorVisibility(false);
		return;
	}

	bool bIsValid = false;
	// Must check in order as the getters will escalate up the chain. Check the pin first.
	if (const UEdGraphPin* Pin = GetHoveredPin())
	{
		bIsValid = Graph->CanReceivePropertyBagDetailsDropOnGraphPin(Pin);
	} // Check the node next.
	else if (const UEdGraphNode* Node = GetHoveredNode())
	{
		bIsValid = Graph->CanReceivePropertyBagDetailsDropOnGraphNode(Node);
	}
	else // Finally, check the graph.
	{
		bIsValid = Graph->CanReceivePropertyBagDetailsDropOnGraph(CastChecked<UEdGraph>(Graph));
	}

	SetDecoration(bIsValid ? EPropertyBagDropState::Valid : EPropertyBagDropState::Invalid);
}

EVisibility FPropertyBagDetailsDragDropOp::GetIconVisible() const
{
	return EVisibility::Visible;
}

EVisibility FPropertyBagDetailsDragDropOp::GetErrorIconVisible() const
{
	// Error icon handled by the decorator directly
	return EVisibility::Collapsed;
}

FReply FPropertyBagDetailsDragDropOp::DroppedOnPin(const FVector2f& ScreenPosition, const FVector2f& GraphPosition)
{
	if (UEdGraphPin* Pin = GetHoveredPin())
	{
		const IPropertyBagEdGraphDragAndDrop* PropertyBagGraph = GetPropertyBagEdGraphDragAndDropInterface();
		if (PropertyBagGraph && PropertyBagGraph->CanReceivePropertyBagDetailsDropOnGraphPin(Pin))
		{
			return PropertyBagGraph->OnPropertyBagDetailsDropOnGraphPin(PropertyDesc, Pin, FDeprecateSlateVector2D(GraphPosition));
		}
	}

	return FReply::Handled();
}

FReply FPropertyBagDetailsDragDropOp::DroppedOnNode(const FVector2f& ScreenPosition, const FVector2f& GraphPosition)
{
	if (UEdGraphNode* Node = GetHoveredNode())
	{
		const IPropertyBagEdGraphDragAndDrop* PropertyBagGraph = GetPropertyBagEdGraphDragAndDropInterface();
		if (PropertyBagGraph && PropertyBagGraph->CanReceivePropertyBagDetailsDropOnGraphNode(Node))
		{
			// @todo_pcg: remove return type?
			return PropertyBagGraph->OnPropertyBagDetailsDropOnGraphNode(PropertyDesc, Node, FDeprecateSlateVector2D(GraphPosition));
		}
	}

	return FReply::Handled();
}

FReply FPropertyBagDetailsDragDropOp::DroppedOnPanel(const TSharedRef<SWidget>& Panel, const FVector2f& ScreenPosition, const FVector2f& GraphPosition, UEdGraph& Graph)
{
	check(&Graph == GetHoveredGraph())
	const IPropertyBagEdGraphDragAndDrop* PropertyBagGraph = GetPropertyBagEdGraphDragAndDropInterface();
	if (PropertyBagGraph && PropertyBagGraph->CanReceivePropertyBagDetailsDropOnGraph(&Graph))
	{
		return PropertyBagGraph->OnPropertyBagDetailsDropOnGraph(PropertyDesc, &Graph, FDeprecateSlateVector2D(GraphPosition));
	}

	return FReply::Handled();
}

IPropertyBagEdGraphDragAndDrop* FPropertyBagDetailsDragDropOp::GetPropertyBagEdGraphDragAndDropInterface() const
{
	UEdGraph* Graph = GetHoveredGraph();
	return Graph ? Cast<IPropertyBagEdGraphDragAndDrop>(Graph) : nullptr;
}

FPropertyBagDetailsDragDropHandler::FPropertyBagDetailsDragDropHandler(const FPropertyBagPropertyDesc& InPropertyDesc, FOnPropertyBagDetailsRowDropOp InOnHandleDragDrop)
	: PropertyDesc(InPropertyDesc)
	, OnHandleDetailsRowDragDrop(std::move(InOnHandleDragDrop)) {}

TSharedPtr<FDragDropOperation> FPropertyBagDetailsDragDropHandler::CreateDragDropOperation() const
{
	if (TSharedPtr<FPropertyBagDetailsDragDropOp> DragOp = MakeShared<FPropertyBagDetailsDragDropOp>(PropertyDesc))
	{
		return DragOp;
	}

	return nullptr;
}

TOptional<EItemDropZone> FPropertyBagDetailsDragDropHandler::CanAcceptDrop(const FDragDropEvent& DragDropSource, const EItemDropZone DropZone) const
{
	// Property Bag Details Drag and Drop Handler
	if (const TSharedPtr<FPropertyBagDetailsDragDropOp> DragOp = DragDropSource.GetOperationAs<FPropertyBagDetailsDragDropOp>())
	{
		return CanAcceptPropertyBagDetailsDrop(DragOp, DropZone);
	}

	return TOptional<EItemDropZone>();
}

bool FPropertyBagDetailsDragDropHandler::AcceptDrop(const FDragDropEvent& DragDropSource, const EItemDropZone DropZone) const
{
	// Property Bag Details Drag and Drop Handler
	if (const TSharedPtr<FPropertyBagDetailsDragDropOp> DragOp = DragDropSource.GetOperationAs<FPropertyBagDetailsDragDropOp>())
	{
		return OnPropertyBagDetailsDrop(DragOp, DropZone).IsEventHandled();
	}

	return false;
}

TOptional<EItemDropZone> FPropertyBagDetailsDragDropHandler::CanAcceptPropertyBagDetailsDrop(const TSharedPtr<FPropertyBagDetailsDragDropOp>& DragOp, EItemDropZone DropZone) const
{
	if (!DragOp.IsValid())
	{
		DragOp->SetDecoration(EPropertyBagDropState::Invalid);
		return TOptional<EItemDropZone>();
	}

	if (DropZone == EItemDropZone::OntoItem && PropertyDesc.ID != DragOp->PropertyDesc.ID)
	{
		DragOp->SetDecoration(EPropertyBagDropState::Invalid);
		return TOptional<EItemDropZone>();
	}

	// No effect to drop in these cases. Either source == target, or moving source above/below target puts source in same location.
	if (PropertyDesc == DragOp->PropertyDesc
		|| (DropZone == EItemDropZone::AboveItem && DragOp->PropertyDesc.GetCachedIndex() == PropertyDesc.GetCachedIndex() - 1)
		|| (DropZone == EItemDropZone::BelowItem && DragOp->PropertyDesc.GetCachedIndex() == PropertyDesc.GetCachedIndex() + 1))
	{
		DragOp->SetDecoration(EPropertyBagDropState::SourceIsTarget);
		return TOptional<EItemDropZone>();
	}

	DragOp->SetDecoration(EPropertyBagDropState::Valid);
	return DropZone;
}

FReply FPropertyBagDetailsDragDropHandler::OnPropertyBagDetailsDrop(const TSharedPtr<FPropertyBagDetailsDragDropOp>& DragOp, const EItemDropZone DropZone) const
{
	// Currently no functional options for receiving the item onto the property.
	if (!DragOp.IsValid() || !ensure(DropZone != EItemDropZone::OntoItem) || PropertyDesc == DragOp->PropertyDesc)
	{
		return FReply::Unhandled();
	}

	return OnHandleDetailsRowDragDrop.IsBound() ? OnHandleDetailsRowDragDrop.Execute(DragOp->PropertyDesc, DropZone) : FReply::Unhandled();
}
