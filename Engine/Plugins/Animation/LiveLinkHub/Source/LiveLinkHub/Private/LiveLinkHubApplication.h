// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkHubApplicationBase.h"
#include "WorkflowOrientedApp/WorkflowCentricApplication.h"
#include "Math/Color.h"
#include "Misc/Optional.h"

class FLiveLinkHubApplicationMode;

/** Cached information about a given application mode. Used to populate the mode switcher widget. */
struct FLiveLinkHubAppModeInfo
{
	FSlateIcon Icon;
	FText DisplayName;
};

DECLARE_MULTICAST_DELEGATE_OneParam(FOnApplicationModeChanged, /*CurrentMode*/FName);

class FLiveLinkHubApplication : public FLiveLinkHubApplicationBase
{
public:
	FLiveLinkHubApplication();

	/** Get the delegate called when the app mode has changed. */
	FOnApplicationModeChanged& OnApplicationModeChanged() { return AppModeChangedDelegate; }

	/** Get information about a given mode. Returns an empty optional if the mode wasn't found or if it wasn't added to the app using AddLiveLinkHubApplicationMode. */
	TOptional<FLiveLinkHubAppModeInfo> GetModeInfo(FName Mode) const;
	
	/** Get the list of modes that were registered with the app. */
	TArray<FName> GetApplicationModes() const;

	/** Add a LiveLinkHub application mode. */
	virtual void AddLiveLinkHubApplicationMode(FName ModeName, TSharedRef<FLiveLinkHubApplicationMode> Mode);

	/** Push tab factories for the given mode. */
	virtual void PushTabFactories(const FWorkflowAllowedTabSet& FactorySetToPush, TSharedPtr<FLiveLinkHubApplicationMode> ApplicationMode);

	//~ Begin FWorkflowCentricApplication interface
	virtual void SetCurrentMode(FName NewMode) override;
	//~ End FWorkflowCentricApplication interface

protected:
	//~ Begin FWorkflowCentricApplication interface
	virtual FName GetToolkitFName() const override { return "LiveLinkHub"; }
	virtual FText GetBaseToolkitName() const override { return INVTEXT("LiveLinkHub Editor"); }
	virtual FString GetWorldCentricTabPrefix() const override { return TEXT("LiveLinkHub"); }
	FLinearColor GetWorldCentricTabColorScale() const
	{
		return FLinearColor::White;
	}
	//~ End FWorkflowCentricApplication interface

	//~ Begin AssetEditorToolkit interface
	virtual UToolMenu* GenerateCommonActionsToolbar(FToolMenuContext& MenuContext) override;
	virtual UE::Editor::Toolbars::ECreateStatusBarOptions GetStatusBarCreationOptions() const override;
	virtual TSharedPtr<SWidget> CreateMenuBar(const TSharedPtr<FTabManager>& InTabManager, const FName InMenuName, FToolMenuContext& InToolMenuContext) override;
	virtual void MapToolkitCommands() {}
	virtual FText GetToolkitName() const override;
	//~ End AssetEditorToolkit interface

private:
	/** Don't allow LiveLinkHub to call this directly since it wouldn't register the cached mode info. */
	virtual void AddApplicationMode(FName ModeName, TSharedRef<FApplicationMode> Mode) override;

	/** Register and populate the file menu with the config commands. */
	void RegisterFileMenu(UToolMenu* Menu);
	/** Create the main menu bar. */
	void RegisterMainMenu();
	/** When in dev mode, creates the tool menu that contains the widget reflector and automation window. */
	void CreateToolsMenu(FMenuBuilder& MenuBuilder, UToolMenu*) const;
	void FillWindowMenu(FMenuBuilder& MenuBuilder, UToolMenu*);

	/** Used to populate the status toolbar with widgets of the current mode. */
	void AddToolbarExtenders(FToolBarBuilder&);

private:

	/** Delegate called when the active app mode has changed. */
	FOnApplicationModeChanged AppModeChangedDelegate;

	/** Map of mode name to cached mode info. */
	TMap<FName, FLiveLinkHubAppModeInfo> CachedModeInfo;
};