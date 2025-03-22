// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/NavigationToolDefines.h"
#include "Tools/NavigationTool/Menus/NavigationToolItemContextMenu.h"
#include "Tools/NavigationTool/Menus/NavigationToolToolbarMenu.h"

namespace UE::Sequencer::NavigationTool
{
	FName GetToolBarMenuName()
	{
		return FNavigationToolToolbarMenu::GetMenuName();
	}

	FName GetItemContextMenuName()
	{
		return FNavigationToolItemContextMenu::GetMenuName();
	}
}
