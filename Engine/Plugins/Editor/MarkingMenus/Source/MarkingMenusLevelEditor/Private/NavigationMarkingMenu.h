// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE::MarkingMenus::LevelEditor
{
	/**
	 * Registers the NavigationMenuName menu (shown to users as Animation) with Frame Selected in SE. Other plugins add
	 * the animation entries; the entry is named after FocusViewportToSelection so a plugin can replace it by name.
	 * Call from a UToolMenus startup callback, inside an FToolMenuOwnerScoped for OwnerName.
	 */
	void RegisterNavigationMarkingMenu();
}
