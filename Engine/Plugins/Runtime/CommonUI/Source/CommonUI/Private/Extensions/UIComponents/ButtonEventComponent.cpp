// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Extensions/UIComponents/ButtonEventComponent.h"

#include "Blueprint/IUserListEntry.h"
#include "Blueprint/UserWidget.h"
#include "CommonButtonBase.h"
#include "CommonUIPrivate.h"
#include "Components/Widget.h"
#include "Extensions/ListEntryEventExtension.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ButtonEventComponent)

UCommonButtonBase* UButtonEventComponent::GetParentButton() const
{
	return ParentButton.Get();
}

void UButtonEventComponent::OnConstruct()
{
	// Guards re-entry: pathological UMG rebuild paths can fire Construct twice without an
	// intervening Destruct, which would stack duplicate bindings on every forwarded event.
	if (ParentButton.IsValid())
	{
		return;
	}

	TWeakObjectPtr<UWidget> OwningWidget = GetOwner();
	if (!ensure(OwningWidget.IsValid()))
	{
		return;
	}

	// Walk via UUserWidget ancestors so a misplaced component cannot trigger a full outer-chain
	// traversal in the no-match case. Collects both the enclosing UCommonButtonBase (for button-
	// event forwarding) and the enclosing IUserListEntry widget (for list-entry-event forwarding)
	// in a single pass. They may be the same widget (entry-button case, e.g. UFortItemListEntryButton)
	// or different (button nested inside an entry container WBP). The cap bounds the worst case to
	// WBP nesting depth.
	constexpr int32 MaxWBPNestingDepth = 8;
	UCommonButtonBase* FoundButton = nullptr;
	UUserWidget* FoundEntryWidget = nullptr;
	UObject* WalkCursor = OwningWidget.Get();
	for (int32 Step = 0; Step < MaxWBPNestingDepth && WalkCursor; ++Step)
	{
		UUserWidget* NextUserWidget = WalkCursor->GetTypedOuter<UUserWidget>();
		if (!NextUserWidget)
		{
			break;
		}
		if (!FoundButton)
		{
			if (UCommonButtonBase* AsButton = Cast<UCommonButtonBase>(NextUserWidget))
			{
				FoundButton = AsButton;
			}
		}
		if (!FoundEntryWidget && NextUserWidget->Implements<UUserListEntry>())
		{
			FoundEntryWidget = NextUserWidget;
		}
		if (FoundButton && FoundEntryWidget)
		{
			break;
		}
		WalkCursor = NextUserWidget;
	}

	if (!FoundButton)
	{
		UE_LOGF(LogCommonUI, Warning,
			"UButtonEventComponent on widget '%ls' could not resolve an enclosing UCommonButtonBase. "
			"This component must live inside a UCommonButtonBase's widget tree to forward events.",
			*OwningWidget->GetName());
		return;
	}

	ParentButton = FoundButton;

	FoundButton->OnClicked().AddUObject(this, &UButtonEventComponent::HandleParentClicked);
	FoundButton->OnDoubleClicked().AddUObject(this, &UButtonEventComponent::HandleParentDoubleClicked);
	FoundButton->OnPressed().AddUObject(this, &UButtonEventComponent::HandleParentPressed);
	FoundButton->OnReleased().AddUObject(this, &UButtonEventComponent::HandleParentReleased);
	FoundButton->OnHovered().AddUObject(this, &UButtonEventComponent::HandleParentHovered);
	FoundButton->OnUnhovered().AddUObject(this, &UButtonEventComponent::HandleParentUnhovered);
	FoundButton->OnFocusReceived().AddUObject(this, &UButtonEventComponent::HandleParentFocusReceived);
	FoundButton->OnFocusLost().AddUObject(this, &UButtonEventComponent::HandleParentFocusLost);
	FoundButton->OnLockClicked().AddUObject(this, &UButtonEventComponent::HandleParentLockClicked);
	FoundButton->OnLockDoubleClicked().AddUObject(this, &UButtonEventComponent::HandleParentLockDoubleClicked);
	FoundButton->OnEnabled().AddUObject(this, &UButtonEventComponent::HandleParentEnabled);
	FoundButton->OnDisabled().AddUObject(this, &UButtonEventComponent::HandleParentDisabled);
	FoundButton->OnIsSelectedChanged().AddUObject(this, &UButtonEventComponent::HandleParentSelectedChanged);

	// IUserListEntry has no native multicast delegate surface (UINTERFACEs cannot host instance data),
	// so a sparse UListEntryEventExtension is attached on demand to give us something to subscribe to.
	// The host is FoundEntryWidget (resolved by the walk above), which may be the button itself
	// (entry-button case) or a strict ancestor container WBP. Only entry-capable hierarchies
	// participate; standalone buttons pay no cost.
	if (FoundEntryWidget)
	{
		ParentEntryWidget = FoundEntryWidget;
		UListEntryEventExtension& EntryExt = FoundEntryWidget->GetOrAddExtension<UListEntryEventExtension>();
		EntryExt.OnEntryReleased().AddUObject(this, &UButtonEventComponent::HandleParentEntryReleased);
		EntryExt.OnItemSelectionChanged().AddUObject(this, &UButtonEventComponent::HandleParentItemSelectionChanged);
		EntryExt.OnItemExpansionChanged().AddUObject(this, &UButtonEventComponent::HandleParentItemExpansionChanged);
		EntryExt.OnListItemObjectSet().AddUObject(this, &UButtonEventComponent::HandleParentListItemObjectSet);
	}
}

void UButtonEventComponent::OnDestruct()
{
	if (UCommonButtonBase* Button = ParentButton.Get())
	{
		Button->OnClicked().RemoveAll(this);
		Button->OnDoubleClicked().RemoveAll(this);
		Button->OnPressed().RemoveAll(this);
		Button->OnReleased().RemoveAll(this);
		Button->OnHovered().RemoveAll(this);
		Button->OnUnhovered().RemoveAll(this);
		Button->OnFocusReceived().RemoveAll(this);
		Button->OnFocusLost().RemoveAll(this);
		Button->OnLockClicked().RemoveAll(this);
		Button->OnLockDoubleClicked().RemoveAll(this);
		Button->OnEnabled().RemoveAll(this);
		Button->OnDisabled().RemoveAll(this);
		Button->OnIsSelectedChanged().RemoveAll(this);
	}

	// The list-entry extension lives on the entry widget, which may be the button itself or a
	// strict ancestor. Always look it up via ParentEntryWidget rather than ParentButton.
	if (UUserWidget* EntryWidget = ParentEntryWidget.Get())
	{
		if (UListEntryEventExtension* EntryExt = EntryWidget->GetExtension<UListEntryEventExtension>())
		{
			EntryExt->OnEntryReleased().RemoveAll(this);
			EntryExt->OnItemSelectionChanged().RemoveAll(this);
			EntryExt->OnItemExpansionChanged().RemoveAll(this);
			EntryExt->OnListItemObjectSet().RemoveAll(this);
		}
	}

	ParentButton.Reset();
	ParentEntryWidget.Reset();
}

void UButtonEventComponent::HandleParentClicked()
{
	OnParentClicked.Broadcast();
}

void UButtonEventComponent::HandleParentDoubleClicked()
{
	OnParentDoubleClicked.Broadcast();
}

void UButtonEventComponent::HandleParentPressed()
{
	OnParentPressed.Broadcast();
}

void UButtonEventComponent::HandleParentReleased()
{
	OnParentReleased.Broadcast();
}

void UButtonEventComponent::HandleParentHovered()
{
	OnParentHovered.Broadcast();
}

void UButtonEventComponent::HandleParentUnhovered()
{
	OnParentUnhovered.Broadcast();
}

void UButtonEventComponent::HandleParentFocusReceived()
{
	OnParentFocusReceived.Broadcast();
}

void UButtonEventComponent::HandleParentFocusLost()
{
	OnParentFocusLost.Broadcast();
}

void UButtonEventComponent::HandleParentLockClicked()
{
	OnParentLockClicked.Broadcast();
}

void UButtonEventComponent::HandleParentLockDoubleClicked()
{
	OnParentLockDoubleClicked.Broadcast();
}

void UButtonEventComponent::HandleParentEnabled()
{
	OnParentEnabled.Broadcast();
}

void UButtonEventComponent::HandleParentDisabled()
{
	OnParentDisabled.Broadcast();
}

void UButtonEventComponent::HandleParentSelectedChanged(bool bIsSelected)
{
	OnParentSelectedChanged.Broadcast(bIsSelected);
}

void UButtonEventComponent::HandleParentEntryReleased()
{
	OnParentEntryReleased.Broadcast();
}

void UButtonEventComponent::HandleParentItemSelectionChanged(bool bIsSelected)
{
	OnParentItemSelectionChanged.Broadcast(bIsSelected);
}

void UButtonEventComponent::HandleParentItemExpansionChanged(bool bIsExpanded)
{
	OnParentItemExpansionChanged.Broadcast(bIsExpanded);
}

void UButtonEventComponent::HandleParentListItemObjectSet(UObject* ListItemObject)
{
	OnParentListItemObjectSet.Broadcast(ListItemObject);
}

bool UButtonEventComponent::IsFocused() const
{
	const UCommonButtonBase* Button = ParentButton.Get();
	return Button ? Button->HasAnyUserFocus() : false;
}

bool UButtonEventComponent::IsSelected() const
{
	const UCommonButtonBase* Button = ParentButton.Get();
	return Button ? Button->GetSelected() : false;
}

bool UButtonEventComponent::IsEnabled() const
{
	const UCommonButtonBase* Button = ParentButton.Get();
	return Button ? Button->GetIsEnabled() : false;
}

bool UButtonEventComponent::IsInteractionEnabled() const
{
	const UCommonButtonBase* Button = ParentButton.Get();
	return Button ? Button->IsInteractionEnabled() : false;
}

bool UButtonEventComponent::IsHovered() const
{
	const UCommonButtonBase* Button = ParentButton.Get();
	return Button ? Button->IsHovered() : false;
}

bool UButtonEventComponent::IsPressed() const
{
	const UCommonButtonBase* Button = ParentButton.Get();
	return Button ? Button->IsPressed() : false;
}

bool UButtonEventComponent::IsLocked() const
{
	const UCommonButtonBase* Button = ParentButton.Get();
	return Button ? Button->GetLocked() : false;
}
