// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Items/NavigationToolObject.h"
#include "Sequencer.h"
#include "Tools/NavigationTool/Items/NavigationToolItemId.h"
#include "Tools/NavigationTool/NavigationTool.h"
#include "Tools/NavigationTool/NavigationToolScopedSelection.h"
#include "Styling/SlateIconFinder.h"

#define LOCTEXT_NAMESPACE "NavigationToolObject"

namespace UE::Sequencer::NavigationTool
{

FNavigationToolObject::FNavigationToolObject(INavigationTool& InTool
	, const FNavigationToolItemPtr& InParentItem
	, UObject* const InObject
	, const FNavigationToolItemWeakPtr& InWeakReferencingItem
	, const FString& InReferencingId)
	: FNavigationToolItem(InTool, InParentItem)
	, WeakObject(InObject)
	, WeakReferencingItem(InWeakReferencingItem)
	, ReferencingId(InReferencingId)
{
}

bool FNavigationToolObject::IsItemValid() const
{
	return FNavigationToolItem::IsItemValid() && WeakObject.IsValid();
}

void FNavigationToolObject::Select(FNavigationToolScopedSelection& InSelection) const
{
	//InSelection.Select(GetObject());
}

bool FNavigationToolObject::IsSelected(const FNavigationToolScopedSelection& InSelection) const
{
	return InSelection.IsSelected(GetObject());
}

void FNavigationToolObject::OnSelect()
{
	Super::OnSelect();
}

void FNavigationToolObject::OnDoubleClick()
{
	Super::OnDoubleClick();

	if (!WeakObject.IsValid())
	{
		return;
	}

	const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return;
	}

	const FGuid ObjectId = Sequencer->FindObjectId(*WeakObject.Get(), Sequencer->GetFocusedTemplateID());
	Sequencer->SelectObject(ObjectId);
}

FText FNavigationToolObject::GetDisplayName() const
{
	const UObject* const UnderlyingObject = GetObject();
	if (IsValid(UnderlyingObject))
	{
		return FText::FromString(UnderlyingObject->GetName());
	}
	return FText::GetEmpty();
}

FText FNavigationToolObject::GetClassName() const
{
	const UObject* const UnderlyingObject = GetObject();
	if (IsValid(UnderlyingObject))
	{
		return UnderlyingObject->GetClass()->GetDisplayNameText();
	}
	return FText::GetEmpty();
}

FSlateIcon FNavigationToolObject::GetIcon() const
{
	const UObject* const UnderlyingObject = GetObject();
	if (IsValid(UnderlyingObject))
	{
		return FSlateIconFinder::FindIconForClass(UnderlyingObject->GetClass());
	}
	return FSlateIcon();
}

FText FNavigationToolObject::GetIconTooltipText() const
{
	const UObject* const UnderlyingObject = GetObject();
	if (IsValid(UnderlyingObject))
	{
		return UnderlyingObject->GetClass()->GetDisplayNameText();
	}
	return FText::GetEmpty();
}

bool FNavigationToolObject::IsAllowedInTool() const
{
	return IsValid(GetObject());
}

void FNavigationToolObject::OnObjectsReplaced(const TMap<UObject*, UObject*>& InReplacementMap, bool bRecursive)
{
	// Get the Object even if it's Pending Kill (most likely it is)
	const UObject* ObjectPendingKill = WeakObject.Get(true);
	if (ObjectPendingKill && InReplacementMap.Contains(ObjectPendingKill))
	{
		SetObject(InReplacementMap[ObjectPendingKill]);
	}

	// This handles calling OnObjectsReplaced for every child item
	Super::OnObjectsReplaced(InReplacementMap, bRecursive);
}

UObject* FNavigationToolObject::GetObject() const
{
	return WeakObject.Get(IsIgnoringPendingKill());
}

void FNavigationToolObject::SetObject(UObject* InObject)
{
	SetObject_Impl(InObject);
	RecalculateItemId();
}

FNavigationToolItemId FNavigationToolObject::CalculateItemId() const
{
	if (WeakReferencingItem.IsValid())
	{
		return FNavigationToolItemId(GetObject(), WeakReferencingItem.Pin(), ReferencingId);
	}
	return FNavigationToolItemId(GetObject());
}

void FNavigationToolObject::SetObject_Impl(UObject* InObject)
{
	WeakObject = InObject;
}

}

#undef LOCTEXT_NAMESPACE
