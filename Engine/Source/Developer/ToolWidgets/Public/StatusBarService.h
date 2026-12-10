// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	virtual TSharedRef<SWidget> MakeStatusBarWidget(FName UniqueStatusBarName, const TSharedRef<SDockTab>& InParentTab, UE::Editor::Toolbars::ECreateStatusBarOptions CreateStatusBarOptions = UE::Editor::Toolbars::ECreateStatusBarOptions::Default) = 0;
	virtual void RegisterDrawer(FName StatusBarName, FWidgetDrawerConfig&& Drawer, int32 SlotIndex = INDEX_NONE) = 0;

	virtual bool ToggleDebugConsole(TSharedRef<SWindow> ParentWindow, bool bAlwaysToggleDrawer = false) = 0;
	virtual bool OpenOutputLogDrawer() = 0;
	virtual bool ToggleContentBrowserDrawer() = 0;
};

/** Registers the global status bar service. StatusBar registers itself on init; pass nullptr to clear. */
TOOLWIDGETS_API void SetStatusBarService(IStatusBarService* InService);

/** Returns the registered status bar service, or nullptr if StatusBar isn't loaded. */
TOOLWIDGETS_API IStatusBarService* GetStatusBarService();
