// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "Types/ISlateMetaData.h"

class SWidget;

/**
 * The widget a popup (a menu today) was summoned from, attached to the root of the popup's content.
 * A popup's content is parented to its own window or to a popup layer, so walking up from it never reaches that widget.
 * Code walking up from a widget inside a popup, such as a tool inspecting the widget tree, reads this to go on from there.
 *
 * Contract:
 * - Set only by the code that builds the popup, on a node it owns. FMenuStack sets it on the wrapper it builds for each push
 *   (IMenu::GetContent), so it does not outlive the menu on the caller's own widget.
 * - A logical link only: never follow it for layout, visibility or hit-testing, which need the real Slate parent.
 * - Unrelated to SMenuOwner, the widget that tracks the menus it summoned.
 */
class FPopupOwnerMetaData : public ISlateMetaData
{
public:
	SLATE_METADATA_TYPE(FPopupOwnerMetaData, ISlateMetaData)

	explicit FPopupOwnerMetaData(TWeakPtr<SWidget> InOwner)
		: Owner(MoveTemp(InOwner))
	{
	}

	/** The widget the popup was summoned from, or null once that widget is destroyed. */
	TSharedPtr<SWidget> GetOwner() const
	{
		return Owner.Pin();
	}

	/** Replaces the widget the popup was summoned from. For the code that builds the popup only. */
	void SetOwner(TWeakPtr<SWidget> InOwner)
	{
		Owner = MoveTemp(InOwner);
	}

private:
	/** For a menu: the last widget of the path it was pushed with, or the content of its parent menu. */
	TWeakPtr<SWidget> Owner;
};
