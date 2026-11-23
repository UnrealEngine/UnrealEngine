// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Framework/Commands/Commands.h"
#include "Framework/Commands/UICommandInfo.h"
#include "Templates/SharedPointer.h"

/** Rebindable chords of the Level Editor marking menus, listed under Keyboard Shortcuts. */
class FMarkingMenusLevelEditorCommands : public TCommands<FMarkingMenusLevelEditorCommands>
{
public:
	FMarkingMenusLevelEditorCommands();

	virtual void RegisterCommands() override;

	/** Held over a level viewport, opens the Cameras marking menu (CamerasMenuName), and with the right mouse button the Animation one (NavigationMenuName). Used only as a trigger chord; it maps no action. */
	TSharedPtr<FUICommandInfo> Navigation;
};
