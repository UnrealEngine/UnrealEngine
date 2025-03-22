// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Items/NavigationToolComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"
#include "ScopedTransaction.h"
#include "Styling/StyleColors.h"
#include "Tools/NavigationTool/Items/NavigationToolItemProxy.h"
#include "Tools/NavigationTool/NavigationTool.h"
#include "Tools/NavigationTool/Widgets/Columns/SNavigationToolLabelComponent.h"

#define LOCTEXT_NAMESPACE "NavigationToolComponent"

namespace UE::Sequencer::NavigationTool
{

FNavigationToolComponent::FNavigationToolComponent(INavigationTool& InTool
	, const FNavigationToolItemPtr& InParentItem
	, const FMovieSceneBinding& InBinding
	, UObject* const InObject
	, const FNavigationToolItemPtr& InReferencingItem)
	: Super(InTool
	, InParentItem
	, InBinding
	, InObject
	, InReferencingItem)
{
}

void FNavigationToolComponent::FindChildren(TArray<FNavigationToolItemPtr>& OutChildren, const bool bInRecursive)
{
	Super::FindChildren(OutChildren, bInRecursive);

	/*const TSharedRef<FNavigationToolComponent> SharedThisRef = SharedThis(this);

	for (UMovieSceneTrack* const Track : Binding.GetTracks())
	{
		const TArray<UMovieSceneSection*>& AllSections = Track->GetAllSections();
		for (int32 SectionIndex = 0; SectionIndex < AllSections.Num(); ++SectionIndex)
		{
			const FNavigationToolItemPtr NewItem = Tool.FindOrAdd<FNavigationToolTrack>(GetProvider(), SharedThisRef, Track, Sequence, AllSections[SectionIndex], SectionIndex);
			OutChildren.Add(NewItem);
			if (bInRecursive)
			{
				NewItem->FindChildren(OutChildren, bInRecursive);
			}
		}
	}*/
}

void FNavigationToolComponent::GetItemProxies(TArray<TSharedPtr<FNavigationToolItemProxy>>& OutItemProxies)
{
	Super::GetItemProxies(OutItemProxies);

	if (UPrimitiveComponent* const PrimitiveComponent = Cast<UPrimitiveComponent>(GetComponent()))
	{
		if (const TSharedPtr<FNavigationToolItemProxy> MaterialItemProxy = Tool.GetOrCreateItemProxy<FNavigationToolItemProxy>(SharedThis(this)))
		{
			OutItemProxies.Add(MaterialItemProxy);
		}
	}
}

bool FNavigationToolComponent::IsAllowedInTool() const
{
	FNavigationTool& ToolPrivate = static_cast<FNavigationTool&>(Tool);

	// Make sure Owner is Allowed (this also returns false if Owner is invalid)
	const UActorComponent* const UnderlyingComponent = GetComponent();
	if (!IsValid(UnderlyingComponent) || !ToolPrivate.IsObjectAllowedInTool(UnderlyingComponent->GetOwner()))
	{
		return false;
	}

	return ToolPrivate.IsObjectAllowedInTool(UnderlyingComponent);
}

ENavigationToolItemViewMode FNavigationToolComponent::GetSupportedViewModes(const INavigationToolView& InToolView) const
{
	return ENavigationToolItemViewMode::ItemTree | ENavigationToolItemViewMode::HorizontalItemList;
}

TSharedRef<SWidget> FNavigationToolComponent::GenerateLabelWidget(const TSharedRef<SNavigationToolTreeRow>& InRow)
{
	return SNew(SNavigationToolLabelComponent, SharedThis(this), InRow);
}

FLinearColor FNavigationToolComponent::GetItemBrushColor() const
{
	return FStyleColors::White25.GetSpecifiedColor();
}

TArray<FName> FNavigationToolComponent::GetTags() const
{
	UActorComponent* const UnderlyingComponent = GetComponent();
	if (IsValid(UnderlyingComponent))
	{
		return UnderlyingComponent->ComponentTags;
	}
	return Super::GetTags();
}

bool FNavigationToolComponent::GetVisibility() const
{
	const USceneComponent* const UnderlyingComponent = Cast<USceneComponent>(GetComponent());
	if (IsValid(UnderlyingComponent))
	{
		return UnderlyingComponent->IsVisibleInEditor();
	}
	return false;
}

void FNavigationToolComponent::OnVisibilityChanged(const bool bInNewVisibility)
{
	USceneComponent* const UnderlyingComponent = Cast<USceneComponent>(GetComponent());
	if (IsValid(UnderlyingComponent))
	{
		UnderlyingComponent->SetVisibility(bInNewVisibility);
	}
}

bool FNavigationToolComponent::CanRename() const
{
	return Super::CanRename() && IsValid(GetComponent());
}

bool FNavigationToolComponent::Rename(const FString& InName)
{
	UActorComponent* const UnderlyingComponent = GetComponent();
	if (!IsValid(UnderlyingComponent))
	{
		return false;
	}

	bool bRenamed = false;

	if (!InName.Equals(UnderlyingComponent->GetName(), ESearchCase::CaseSensitive))
	{
		const FScopedTransaction Transaction(LOCTEXT("NavigationToolRenameComponent", "Rename Component"));

		UnderlyingComponent->Modify();
		UnderlyingComponent->Rename(*InName);

		Super::Rename(InName);

		bRenamed = true;
	}

	return bRenamed;
}

UActorComponent* FNavigationToolComponent::GetComponent() const
{
	return WeakObject.IsValid() ? Cast<UActorComponent>(WeakObject.Get(IsIgnoringPendingKill())) : nullptr;
}

}

#undef LOCTEXT_NAMESPACE
