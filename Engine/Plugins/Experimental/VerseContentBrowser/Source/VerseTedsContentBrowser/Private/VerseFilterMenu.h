// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Templates/Function.h"
#include "Textures/SlateIcon.h"
#include "ToolMenuDelegates.h"

struct FToolMenuSection;

namespace VerseContentBrowser
{
	/** The badges of the search box of a view, which the entries of the filter menu read and change */
	struct FFilterMenuBadges
	{
		/** Returns the text of each badge which is on, such as "type:material" or "not(type:material)" */
		TFunction<TArray<FString>()> Get;

		/** Replaces the badges which are on with the badges of Badges */
		TFunction<void(TConstArrayView<FString> Badges)> Set;
	};

	/**
	 * Add the submenu of the query key Key, such as "<access>", to Section of the filter menu. The label is the key as the search box
	 * takes it, followed by " :", with the symbols in a fainter color. MakeMenu adds the entries of the values
	 */
	void AddFilterSubMenu(FToolMenuSection& Section, const FString& Key, const FText& ToolTip, const FNewToolMenuDelegate& MakeMenu);

	/**
	 * Add the entry of the query Key:Value, such as "type:material", to Section of the filter menu. The entry starts with a box which
	 * shows the state of the badge of the query: empty, a check for a badge which shows its rows, or a cross for a badge which hides
	 * them. A click on the box goes to the next state and keeps the menu open. A click on the rest of the entry, or Enter, goes to the
	 * next state and closes the menu
	 */
	void AddFilterMenuEntry(
		FToolMenuSection& Section,
		const FFilterMenuBadges& Badges,
		const FString& Key,
		const FString& Value,
		const FText& ToolTip,
		const FSlateIcon& Icon);
}
