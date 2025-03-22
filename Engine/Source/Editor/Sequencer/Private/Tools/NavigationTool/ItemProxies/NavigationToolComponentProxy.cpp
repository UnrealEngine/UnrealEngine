// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/ItemProxies/NavigationToolComponentProxy.h"
#include "Components/ActorComponent.h"
#include "GameFramework/Actor.h"
#include "Styling/SlateIconFinder.h"
#include "Tools/NavigationTool/Items/NavigationToolActor.h"
#include "Tools/NavigationTool/Items/NavigationToolObject.h"
#include "Tools/NavigationTool/NavigationTool.h"

#define LOCTEXT_NAMESPACE "NavigationToolComponentProxy"

namespace UE::Sequencer::NavigationTool
{

FNavigationToolComponentProxy::FNavigationToolComponentProxy(INavigationTool& InTool, const FNavigationToolItemPtr& InParentItem)
	: Super(InTool, InParentItem)
{
}

FText FNavigationToolComponentProxy::GetDisplayName() const
{
	return LOCTEXT("DisplayName", "Components");
}

FSlateIcon FNavigationToolComponentProxy::GetIcon() const
{
	return FSlateIconFinder::FindIconForClass(USceneComponent::StaticClass());
}

FText FNavigationToolComponentProxy::GetIconTooltipText() const
{
	return LOCTEXT("Tooltip", "Shows the Components in an Actor. Visualization, non-editable and UCS Components are excluded");
}

ENavigationToolItemViewMode FNavigationToolComponentProxy::GetSupportedViewModes(const INavigationToolView& InToolView) const
{
	// Components should only be visualized in Navigation Tool View and not appear in the Item Column List
	// Support any other type of View Mode
	return ~ENavigationToolItemViewMode::ItemTree | ENavigationToolItemViewMode::HorizontalItemList;
}

void FNavigationToolComponentProxy::GetProxiedItems(const TSharedRef<INavigationToolItem>& InParent, TArray<FNavigationToolItemPtr>& OutChildren, bool bInRecursive)
{
	if (const FNavigationToolActor* const ActorItem = InParent->CastTo<FNavigationToolActor>())
	{
		const AActor* const Actor = ActorItem->GetActor();
		if (!IsValid(Actor))
		{
			return;
		}

		const TSharedRef<FNavigationToolComponentProxy> SharedThisRef = SharedThis(this);

		for (UActorComponent* const ActorComponent : Actor->GetComponents())
		{
			const FNavigationToolItemPtr NewItem = Tool.FindOrAdd<FNavigationToolObject>(InParent->GetProvider(), SharedThisRef, ActorComponent, SharedThisRef);
			OutChildren.Add(NewItem);
			if (bInRecursive)
			{
				NewItem->FindChildren(OutChildren, bInRecursive);
			}
		}
	}
}

}

#undef LOCTEXT_NAMESPACE
