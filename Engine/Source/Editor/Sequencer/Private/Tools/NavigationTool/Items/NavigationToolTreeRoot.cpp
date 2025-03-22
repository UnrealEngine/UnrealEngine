// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigationToolTreeRoot.h"
#include "Textures/SlateIcon.h"
#include "Tools/NavigationTool/NavigationTool.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Views/STableRow.h"

namespace UE::Sequencer::NavigationTool
{

FNavigationToolTreeRoot::FNavigationToolTreeRoot(INavigationTool& InTool)
	: FNavigationToolItem(InTool, nullptr)
{
}

void FNavigationToolTreeRoot::FindChildren(TArray<FNavigationToolItemPtr>& OutChildren, const bool bInRecursive)
{
	Super::FindChildren(OutChildren, bInRecursive);

	const TSharedRef<FNavigationToolTreeRoot> SharedThisRef = SharedThis(this);

	// Get items to add from providers
	FNavigationToolExtender::ForEachToolProvider(GetOwnerTool(), [this, &OutChildren, bInRecursive, &SharedThisRef]
		(const TSharedRef<FNavigationToolProvider>& InToolProvider)
		{
			TArray<FNavigationToolItemPtr> ThisProviderItems;
			InToolProvider->OnExtendItemChildren(Tool, SharedThisRef, ThisProviderItems, bInRecursive);

			OutChildren.Append(ThisProviderItems);

			return true;
		});
}

bool FNavigationToolTreeRoot::CanAddChild(const FNavigationToolItemPtr& InChild) const
{
	return Super::CanAddChild(InChild) && InChild->CanBeTopLevel();
}

bool FNavigationToolTreeRoot::IsAllowedInTool() const
{
	checkNoEntry();
	return false;
}

FText FNavigationToolTreeRoot::GetDisplayName() const
{
	checkNoEntry();
	return FText::GetEmpty();
}

FText FNavigationToolTreeRoot::GetClassName() const
{
	checkNoEntry();
	return FText::GetEmpty();
}

FText FNavigationToolTreeRoot::GetIconTooltipText() const
{
	checkNoEntry();
	return FText::GetEmpty();
}

FSlateIcon FNavigationToolTreeRoot::GetIcon() const
{
	checkNoEntry();
	return FSlateIcon();
}

TSharedRef<SWidget> FNavigationToolTreeRoot::GenerateLabelWidget(const TSharedRef<SNavigationToolTreeRow>& InRow)
{
	checkNoEntry();
	return SNullWidget::NullWidget;
}

TOptional<EItemDropZone> FNavigationToolTreeRoot::CanAcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone)
{
	return Super::CanAcceptDrop(InDragDropEvent, InDropZone);
}

FReply FNavigationToolTreeRoot::AcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone)
{
	// Force Tree Root to always be Onto Item so we always create new Items as Children of Root
	const EItemDropZone ForcedDropZone = EItemDropZone::OntoItem;

	return Super::AcceptDrop(InDragDropEvent, ForcedDropZone);
}

FNavigationToolItemId FNavigationToolTreeRoot::CalculateItemId() const
{
	return FNavigationToolItemId::RootId;
}

}
