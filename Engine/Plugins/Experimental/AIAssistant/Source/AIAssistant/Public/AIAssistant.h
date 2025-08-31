// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"
#include "Templates/SharedPointer.h"

class FAIAssistantInputProcessor;
class FSpawnTabArgs;
class FUICommandList;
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
	
private:
	/** Opens the AI Assistant window. */
	bool OpenWindow() const;

	/** This function will be bound to Command (by default it will bring up plugin window.) */
	void PluginButtonClicked();

	/** Returns the AI Assistant web browser widget. */
	TSharedPtr<SAIAssistantWebBrowser> GetAIAssistantWebBrowserWidget() const;

	/** Pops up a context menu related to the AI Assistant web browser widget. */
	void ShowContextMenu(const FString& SelectedString, const FVector2f& ClientLocation) const;

	void RegisterMenus();
	
	TSharedRef<SDockTab> OnSpawnPluginTab(const FSpawnTabArgs& SpawnTabArgs);
	
	TSharedPtr<FUICommandList> PluginCommands;
	TSharedPtr<FAIAssistantInputProcessor> InputProcessor;
	TSharedPtr<SAIAssistantWebBrowser> AIAssistantWebBrowserWidget;
};
