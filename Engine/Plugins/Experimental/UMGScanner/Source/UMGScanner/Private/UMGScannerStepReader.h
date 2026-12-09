// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "UObject/NameTypes.h"

class UObject;
class UWidget;

namespace UE::UMGScanner
{
	/**
	 * Widget's children by the widget parent chain: a panel's children, or a user widget's root and the named slot contents of any widget
	 * with named slots. With bIncludeEntries, the widgets any other IWidgetContainer holds too (list and dynamic entries,
	 * the widgets of an activatable container), which exist outside the widget tree.
	 */
	void GetChildWidgets(const UWidget& Widget, TArray<const UWidget*>& OutChildren, bool bIncludeEntries);

	/** Designer names only. Runtime-generated names are the widget's class name plus a number (WBP_Row_C_3, CanvasPanel_3). */
	bool IsAuthoredName(const UWidget& Widget);

	/**
	 * Whether Widget keeps its whole subtree from being clicked or navigated to: collapsed, hidden or hit-test invisible.
	 * Self hit-test invisible doesn't, as its children still take input (the default for a user widget).
	 */
	bool BlocksHitTesting(const UWidget& Widget);

	/**
	 * Whether a property binding drives one of Widget's values, through the delegate member DelegateName
	 * (CheckedStateDelegate, ValueDelegate, TextDelegate).
	 * Reading a bound value would run the binding's Blueprint code, so it is unknown. False when the class has no such member.
	 */
	bool IsPropertyBound(const UWidget& Widget, FName DelegateName);

	/** The item that an entry widget shows. Null unless the widget is a list entry with an item. */
	const UObject* GetEntryItem(const UWidget& Widget);
}
