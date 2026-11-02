// Copyright Epic Games, Inc. All Rights Reserved.


#pragma once

#include "UE59AIAssistantCompat.h" // UE59 compat (MCP-27)

#include "Containers/Array.h"
#include "Containers/Ticker.h"
#include "Framework/Commands/UICommandList.h"
#include "Modules/ModuleInterface.h"
#include "StatusBarSubsystem.h"
#include "Templates/SharedPointer.h"


#include "AIAssistantCurrentConfig.h"
#include "AIAssistantToolMenuPrompts.h"
#include "ToolsetRegistry/DelegateHandle.h"

class FAIAssistantInputProcessor;
class FSpawnTabArgs;

namespace UE::AIAssistant
{
	class FConversationNotifications;
	class FNotificationPresenter;
}

class SAIAssistantWebBrowser;
class SDockTab;
class UAIAssistantSubsystem;


//
// FAIAssistantModule
//


class FAIAssistantModule : public IModuleInterface
{
	friend class UAIAssistantSubsystem;

	
public:

	
	// IModuleInterface interface 
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	

	/**
	 * Get the AI Assistant's web browser widget.
	 * @return The AI Assistant's web browser widget.
	 */
	TSharedPtr<SAIAssistantWebBrowser> GetAIAssistantWebBrowserWidget();

	/**
	 * Spawn / focus the AI Assistant tab if it is not already open.
	 * Idempotent; safe to call when the panel is already visible.
	 */
	void EnsureAssistantPanelOpen();


private:

	
	/**
	 * This bring up the plugin tab.
	 */
	void OnOpenPluginTab();

	/**
	 * This bring up the plugin tab but select a drawer if needed based on the cursor location. Close the drawer if already open at the location.
	 */
	void OnTogglePluginTabBasedOnCursorLocation();

	/**
	 * This function will find the best tab manager to open the plugin tab into and open it in a panel drawer if available
	 */
	void OnOpenPluginTab(const class FWidgetPath& InWidgetPath);

	/**
	 * Opens (or toggles, when bToggle is true) the AI Assistant tab in the panel drawer of the window under
	 * InWidgetPath. Resolves that window's sub-tab-manager, falling back to the global tab manager (e.g. for
	 * the main editor window or a floating window). If InWidgetPath is invalid, opens a standalone tab instead.
	 */
	void InvokeAssistantInPanelDrawer(const class FWidgetPath& InWidgetPath, bool bToggle);

	/**
	 * This function will be bound to a Command. It will use AI Assistant to query the Slate UI at the current mouse position.
	 */
	void OnSlateQuery();

	
	/**
	 * DEPRECATED?
	 * Everything left in this method can be done in JavaScript.
	 * 
	 * Pops up a context menu related to the contents in the AI Assistant web browser.
	 * We usually get here via JavaScript, which provides these parameters.
	 * @param SelectedString String for that is selected in web browser.
	 * @param ClientLocation The location where the menu should appear.
	 */
	void ShowContextMenu(const FString& SelectedString, const FVector2f& ClientLocation) const;

	void RegisterMenus();
	
	void RegisterStatusBarPanelDrawerSummon();
	void UnregisterStatusBarPanelDrawerSummon();
#if UE59_COMPAT // 5.8's status bar takes (tab id, label) pairs, not UE6's FPanelDrawerSummonButton
	void GenerateStatusBarPanelDrawerSummon(
		TArray<UStatusBarSubsystem::FTabIdAndButtonLabel>& OutSummonButtons,
		const TSharedRef<SDockTab>& InParentTab) const;
#else
	void GenerateStatusBarPanelDrawerSummon(
		TArray<UStatusBarSubsystem::FPanelDrawerSummonButton>& OutSummonButtons,
		const TSharedRef<SDockTab>& InParentTab) const;
#endif

	TSharedRef<SDockTab> OnSpawnPluginTab(const FSpawnTabArgs& SpawnTabArgs);

	/**
	 * Start presenting notifications outside the editor's own UI: the taskbar flash and badge
	 * and the optional sound.
	 */
	void StartNotificationPresenter();
	void StopNotificationPresenter();

	TSharedPtr<UE::AIAssistant::FCurrentConfig> CurrentConfig;
	UE::AIAssistant::FToolMenuPrompts ToolMenuPrompts;
	TSharedPtr<FUICommandList> PluginCommands;
	TSharedPtr<FAIAssistantInputProcessor> InputProcessor;
	TSharedPtr<SAIAssistantWebBrowser> AIAssistantWebBrowserWidget;
	// Valid from startup to shutdown while the plugin is enabled. Shared with each web browser
	// widget, and weakly with the status bar button's badge attributes.
	TSharedPtr<UE::AIAssistant::FConversationNotifications> ConversationNotifications;
	TSharedPtr<UE::AIAssistant::FNotificationPresenter> NotificationPresenter;
	FTSTicker::FDelegateHandle NotificationRefreshTickerHandle;

	FDelegateHandle StatusBarPanelDrawerSummonHandle;
	UE::ToolsetRegistry::FDelegateHandleRaii OnPostEngineInitHandle;
};
