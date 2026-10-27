// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Delegates/IDelegateInstance.h"
#include "Modules/ModuleInterface.h"
#include "SlateIMInGameDockTab.h"
#include "Templates/SharedPointer.h"

class FLayoutExtender;
class FTabManager;

/**
 * Hosts SlateIM dock tabs as level editor panels, so each has a single
 * remembered dock slot in the level editor layout and opening it from the menu or from code restores that slot.
 */
class FSlateIMInGameEditorModule : public IModuleInterface, public ISlateIMInGameDockTabHost
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	virtual void RegisterDockTab(FSlateIMInGameDockTab& DockTab) override;
	virtual void UnregisterDockTab(FSlateIMInGameDockTab& DockTab) override;

private:
	void HandleTabManagerChanged();
	void HandleRegisterLayoutExtensions(FLayoutExtender& Extender);
	void RegisterTabSpawner(FSlateIMInGameDockTab& DockTab, FTabManager& TabManager);

	TArray<FSlateIMInGameDockTab*> DockTabs;
	TWeakPtr<FTabManager> LevelEditorTabManager;

	FDelegateHandle TabManagerChangedHandle;
	FDelegateHandle LayoutExtensionHandle;
	bool bIsHost = false;
};
