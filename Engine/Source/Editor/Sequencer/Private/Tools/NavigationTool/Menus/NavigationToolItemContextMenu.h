// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Tools/NavigationTool/NavigationToolDefines.h"

class FName;
class SWidget;
class UToolMenu;

namespace UE::Sequencer::NavigationTool
{

class FNavigationToolView;

class FNavigationToolItemContextMenu : public TSharedFromThis<FNavigationToolItemContextMenu>
{
public:
	static FName GetMenuName();

	TSharedRef<SWidget> CreateMenu(const TSharedRef<FNavigationToolView>& InToolView, const TArray<FNavigationToolItemPtr>& InItemList);

protected:
	static void PopulateMenu(UToolMenu* const InMenu);

	static void CreateGenericSection(UToolMenu& InMenu);
	static void CreateToolSection(UToolMenu& InMenu);
};

}
