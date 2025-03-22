// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Items/NavigationToolItemProxy.h"
#include "Input/Reply.h"
#include "Tools/NavigationTool/NavigationTool.h"
#include "Tools/NavigationTool/NavigationToolView.h"

namespace UE::Sequencer::NavigationTool
{

FNavigationToolItemProxy::FNavigationToolItemProxy(INavigationTool& InTool, const FNavigationToolItemPtr& InParentItem)
	: FNavigationToolItem(InTool, InParentItem)
{
	WeakParent = InParentItem;
}

bool FNavigationToolItemProxy::IsItemValid() const
{
	return FNavigationToolItem::IsItemValid()
		&& WeakParent.IsValid()
		&& Tool.FindItem(WeakParent.Pin()->GetItemId()).IsValid();
}

void FNavigationToolItemProxy::FindChildren(TArray<FNavigationToolItemPtr>& OutChildren, bool bRecursive)
{
	const FNavigationToolItemPtr Parent = GetParent();
	if (!Parent.IsValid() || !Parent->IsAllowedInTool())
	{
		return;
	}
	
	Super::FindChildren(OutChildren, bRecursive);
	
	GetProxiedItems(Parent.ToSharedRef(), OutChildren, bRecursive);
}

void FNavigationToolItemProxy::SetParent(FNavigationToolItemPtr InParent)
{
	Super::SetParent(InParent);

	// Recalculate our Item Id because we rely on what our parent is for our id
	RecalculateItemId();
}

ENavigationToolItemViewMode FNavigationToolItemProxy::GetSupportedViewModes(const INavigationToolView& InToolView) const
{
	// Hide Proxies if it has no Children
	if (Children.IsEmpty())
	{
		return ENavigationToolItemViewMode::None;
	}
	return InToolView.GetItemProxyViewMode();
}

bool FNavigationToolItemProxy::CanAutoExpand() const
{
	return false;
}

FNavigationToolItemId FNavigationToolItemProxy::CalculateItemId() const
{
	if (WeakParent.IsValid())
	{
		return FNavigationToolItemId(WeakParent.Pin(), *this);	
	}
	return FNavigationToolItemId();
}

}
