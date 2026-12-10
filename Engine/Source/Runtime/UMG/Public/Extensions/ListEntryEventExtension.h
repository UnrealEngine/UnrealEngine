// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Extensions/UserWidgetExtension.h"

#include "ListEntryEventExtension.generated.h"

/**
 * Sparse, lazy holder of C++ multicast delegates for the IUserListEntry / IUserObjectListEntry
 * lifecycle events: entry release, item selection, item expansion, and list item object set.
 * The drag-and-drop dispatchers (drop indicator, drag over, drag/drop handling) intentionally
 * have no extension broadcasts. Lets observers (such as UButtonEventComponent on a child widget
 * inside an entry button's WBP) subscribe to entry lifecycle events that the interface alone
 * cannot expose (a UINTERFACE has no instance data to host multicast delegates).
 *
 * Allocated on demand via UUserWidget::GetOrAddExtension. Fired from the UMG static dispatchers
 * in IUserListEntry.cpp / IUserObjectListEntry.cpp after the existing native / BP dispatch.
 */
UCLASS(MinimalAPI)
class UListEntryEventExtension : public UUserWidgetExtension
{
	GENERATED_BODY()

public:
	FSimpleMulticastDelegate& OnEntryReleased() { return OnEntryReleasedEvent; }
	TMulticastDelegate<void(bool)>& OnItemSelectionChanged() { return OnItemSelectionChangedEvent; }
	TMulticastDelegate<void(bool)>& OnItemExpansionChanged() { return OnItemExpansionChangedEvent; }
	TMulticastDelegate<void(UObject*)>& OnListItemObjectSet() { return OnListItemObjectSetEvent; }

private:
	FSimpleMulticastDelegate OnEntryReleasedEvent;
	TMulticastDelegate<void(bool)> OnItemSelectionChangedEvent;
	TMulticastDelegate<void(bool)> OnItemExpansionChangedEvent;
	TMulticastDelegate<void(UObject*)> OnListItemObjectSetEvent;
};
