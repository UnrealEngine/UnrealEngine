// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/EnumClassFlags.h"
#include "WidgetDrawerConfig.h"

class SWidget;
class SWindow;
class SDockTab;

namespace UE::Editor::Toolbars
{
	/** Options used to specify what parts (if any) of the status bar should be hidden. */
	enum class ECreateStatusBarOptions : uint8
	{
		Default = 0,
		HideContentBrowser = 1,
		HideOutputLog = 1 << 1,
		HideSourceControl = 1 << 2
	};
	ENUM_CLASS_FLAGS(ECreateStatusBarOptions);
}

/**
 * Service interface for the editor status bar, implemented by StatusBar's UStatusBarSubsystem.
 * Lets low-level editor modules (e.g. UnrealEd) drive the status bar without depending on StatusBar.
 */
class IStatusBarService
{
public:
	virtual ~IStatusBarService() = default;

	/** Connects the status bar system to the global tab manager so that top-level docking areas get a status bar. */
	virtual void ConnectToGlobalTabManager() = 0;

	virtual TSharedRef<SWidget> MakeStatusBarWidget(FName UniqueStatusBarName, const TSharedRef<SDockTab>& InParentTab, UE::Editor::Toolbars::ECreateStatusBarOptions CreateStatusBarOptions = UE::Editor::Toolbars::ECreateStatusBarOptions::Default) = 0;
	virtual void RegisterDrawer(FName StatusBarName, FWidgetDrawerConfig&& Drawer, int32 SlotIndex = INDEX_NONE) = 0;

	/** Drops all status bar bookkeeping for an app-level StatusBarName. Call this when the owning host is torn down. */
	virtual void UnregisterStatusBar(FName StatusBarName) = 0;

	virtual bool ToggleDebugConsole(TSharedRef<SWindow> ParentWindow, bool bAlwaysToggleDrawer = false) = 0;
	virtual bool OpenOutputLogDrawer() = 0;
	virtual bool ToggleContentBrowserDrawer() = 0;
};

/** Registers the global status bar service. StatusBar registers itself on init; pass nullptr to clear. */
TOOLWIDGETS_API void SetStatusBarService(IStatusBarService* InService);

/** Returns the registered status bar service, or nullptr if StatusBar isn't loaded. */
TOOLWIDGETS_API IStatusBarService* GetStatusBarService();
