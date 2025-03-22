// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/DragDropOps/NavigationToolItemDragDropOp.h"
#include "GameFramework/Actor.h"
#include "ScopedTransaction.h"
#include "Styling/SlateIconFinder.h"
#include "Tools/NavigationTool/DragDropOps/Handlers/NavigationToolActorDropHandler.h"
#include "Tools/NavigationTool/DragDropOps/Handlers/NavigationToolItemDropHandler.h"
#include "Tools/NavigationTool/Items/INavigationToolItem.h"
#include "Tools/NavigationTool/Items/NavigationToolActor.h"
#include "Tools/NavigationTool/NavigationTool.h"
#include "Tools/NavigationTool/NavigationToolView.h"

#define LOCTEXT_NAMESPACE "NavigationToolItemDragDropOp"

namespace UE::Sequencer::NavigationTool
{

FText GetActionName(const ENavigationToolDragDropActionType InActionType)
{
	switch (InActionType)
	{
		case ENavigationToolDragDropActionType::Move:
			return LOCTEXT("MoveAction", "Moving");

		case ENavigationToolDragDropActionType::Copy:
			return LOCTEXT("CopyAction", "Copying");
	}
	return FText::GetEmpty();
}

FText GetItemName(const TArray<FNavigationToolItemPtr>& InItems)
{
	if (InItems.IsEmpty())
	{
		return LOCTEXT("NoItems", "0 Items");
	}

	if (InItems.Num() == 1)
	{
		return InItems[0]->GetDisplayName();
	}

	return FText::Format(LOCTEXT("ManyItems", "{0} and {1} other item(s)"), InItems[0]->GetDisplayName(), InItems.Num() - 1);
}

TSharedRef<FNavigationToolItemDragDropOp> FNavigationToolItemDragDropOp::New(const TArray<FNavigationToolItemPtr>& InItems
	, const TSharedPtr<FNavigationToolView>& InToolView
	, ENavigationToolDragDropActionType InActionType)
{
	TSharedRef<FNavigationToolItemDragDropOp> DragDropOp = MakeShared<FNavigationToolItemDragDropOp>();
	DragDropOp->Init(InItems, InToolView, InActionType);
	return DragDropOp;
}

void FNavigationToolItemDragDropOp::GetDragDropOpActors(TArray<TWeakObjectPtr<AActor>>& OutActors) const
{
	for (const FNavigationToolItemPtr& Item : Items)
	{
		if (!Item.IsValid())
		{
			continue;
		}
		if (FNavigationToolActor* const ActorItem = Item->CastTo<FNavigationToolActor>())
		{
			if (AActor* const UnderlyingActor = ActorItem->GetActor())
			{
				OutActors.Add(UnderlyingActor);
			}
		}
	}
}

FReply FNavigationToolItemDragDropOp::Drop(EItemDropZone InDropZone, const FNavigationToolItemPtr& InTargetItem)
{
	FReply Reply = FReply::Unhandled();

	FScopedTransaction Transaction(LOCTEXT("DropItems", "Navigation Tool Drop Items"));

	for (const TSharedRef<FNavigationToolItemDropHandler>& DropHandler : DropHandlers)
	{
		if (DropHandler->GetItems().IsEmpty())
		{
			continue;
		}

		if (DropHandler->Drop(InDropZone, InTargetItem))
		{
			Reply = FReply::Handled();
		}
	}

	if (!Reply.IsEventHandled())
	{
		Transaction.Cancel();
	}

	return Reply;
}

TOptional<EItemDropZone> FNavigationToolItemDragDropOp::CanDrop(EItemDropZone InDropZone, const FNavigationToolItemPtr& InTargetItem) const
{
	const TSharedPtr<INavigationToolView> ToolView = GetToolView();

	// Only support Drag/Drop from Same Navigation Tool
	if (!ToolView.IsValid() || &InTargetItem->GetOwnerTool() != ToolView->GetOwnerTool().Get())
	{
		return TOptional<EItemDropZone>();
	}

	for (const TSharedRef<FNavigationToolItemDropHandler>& DropHandler : DropHandlers)
	{
		if (DropHandler->GetItems().IsEmpty())
		{
			continue;
		}

		// Return the Item Drop Zone of the first Drop Handler that supports the Drop Zone and Target Item
		const TOptional<EItemDropZone> DropZone = DropHandler->CanDrop(InDropZone, InTargetItem);
		if (DropZone.IsSet())
		{
			return *DropZone;
		}
	}

	return TOptional<EItemDropZone>();
}

void FNavigationToolItemDragDropOp::Init(const TArray<FNavigationToolItemPtr>& InItems
	, const TSharedPtr<FNavigationToolView>& InToolView
	, ENavigationToolDragDropActionType InActionType)
{
	Items            = InItems;
	WeakToolView = InToolView;
	ActionType       = InActionType;
	MouseCursor      = EMouseCursor::GrabHandClosed;

	CurrentIconBrush = Items.Num() == 1
		? Items[0]->GetIconBrush()
		: FSlateIconFinder::FindIconForClass(AActor::StaticClass()).GetIcon();

	CurrentHoverText = FText::Format(LOCTEXT("HoverText", "{0} {1}")
		, GetActionName(InActionType)
		, GetItemName(InItems));

	CurrentIconColorAndOpacity = FSlateColor::UseForeground();

	SetupDefaults();
	Construct();

	// Add Default Drop Handlers 
	AddDropHandler<FNavigationToolActorDropHandler>();

	FNavigationToolExtender::OnItemDragDropOpInitialized().Broadcast(*this);
}

}

#undef LOCTEXT_NAMESPACE
