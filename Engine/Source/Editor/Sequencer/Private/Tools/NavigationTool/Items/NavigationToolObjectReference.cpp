// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Items/NavigationToolObjectReference.h"
#include "Algo/Transform.h"
#include "Tools/NavigationTool/NavigationTool.h"
#include "Tools/NavigationTool/ItemActions/NavigationToolRemoveItem.h"
#include "Tools/NavigationTool/Items/NavigationToolItemId.h"

#define LOCTEXT_NAMESPACE "NavigationToolObjectReference"

namespace UE::Sequencer::NavigationTool
{

FNavigationToolSharedObject::FNavigationToolSharedObject(INavigationTool& InTool
	, const FNavigationToolItemPtr& InParentItem
	, UObject* const InObject)
	: Super(InTool
	, InParentItem
	, InObject)
{
}

void FNavigationToolSharedObject::AddReference(const TSharedRef<FNavigationToolObjectReference>& InObjectReference)
{
	ObjectReferences.Add(InObjectReference);
}

void FNavigationToolSharedObject::RemoveReference(const TSharedRef<FNavigationToolObjectReference>& InObjectReference)
{
	ObjectReferences.Remove(InObjectReference);
	ObjectReferences.RemoveAll([](const TWeakPtr<FNavigationToolObjectReference>& InItemWeak){ return !InItemWeak.IsValid(); });
	
	if (ObjectReferences.IsEmpty())
	{
		FNavigationToolRemoveItemParams Params;
		Params.Item = SharedThis(this);
		Tool.UnregisterItem(GetItemId());
	}
}

TArray<FNavigationToolItemPtr> FNavigationToolSharedObject::GetObjectReferences() const
{
	TArray<FNavigationToolItemPtr> OutObjectReferences;
	
	Algo::TransformIf(ObjectReferences, OutObjectReferences
		, [](const TWeakPtr<FNavigationToolObjectReference>& InItem) { return InItem.IsValid(); }
		, [](const TWeakPtr<FNavigationToolObjectReference>& InItem) { return InItem.Pin(); });
	
	return OutObjectReferences;
}

FNavigationToolObjectReference::FNavigationToolObjectReference(INavigationTool& InTool
	, const FNavigationToolItemPtr& InParentItem
	, UObject* InObject
	, const FNavigationToolItemPtr& InReferencingItem
	, const FString& InReferenceId)
	: Super(InTool, InParentItem, InObject)
	, ReferencingItemWeak(InReferencingItem)
	, ReferenceId(InReferenceId)
{
}

void FNavigationToolObjectReference::OnItemRegistered()
{
	const TSharedRef<FNavigationToolObjectReference> SharedThisRef = SharedThis(this);

	const FNavigationToolItemPtr SharedObject = Tool.FindOrAdd<FNavigationToolSharedObject>(GetProvider(), SharedThisRef, GetObject());

	if (FNavigationToolSharedObject* const SharedObjectItem = SharedObject->CastTo<FNavigationToolSharedObject>())
	{
		SharedObjectItem->AddReference(SharedThisRef);
	}
}

void FNavigationToolObjectReference::OnItemUnregistered()
{
	const TSharedRef<FNavigationToolObjectReference> SharedThisRef = SharedThis(this);

	const FNavigationToolItemPtr SharedObject = Tool.FindOrAdd<FNavigationToolSharedObject>(GetProvider(), SharedThisRef, GetObject());

	if (FNavigationToolSharedObject* const SharedObjectItem = SharedObject->CastTo<FNavigationToolSharedObject>())
	{
		SharedObjectItem->RemoveReference(SharedThisRef);
	}
}

bool FNavigationToolObjectReference::IsItemValid() const
{
	return FNavigationToolObject::IsItemValid()
		;//&& ReferencingItemWeak.IsValid()
		//&& ReferencingItemWeak.Pin()->IsItemValid();
}

FText FNavigationToolObjectReference::GetDisplayName() const
{
	return FText::Format(LOCTEXT("DisplayName", "{0} {1}")
		, FText::FromString(ReferenceId)
		, FNavigationToolObject::GetDisplayName());
}

FNavigationToolItemId FNavigationToolObjectReference::CalculateItemId() const
{
	if (ReferencingItemWeak.IsValid())
	{
		return FNavigationToolItemId(GetObject(), ReferencingItemWeak.Pin(), ReferenceId);	
	}
	return FNavigationToolItemId();
}

}

#undef LOCTEXT_NAMESPACE
