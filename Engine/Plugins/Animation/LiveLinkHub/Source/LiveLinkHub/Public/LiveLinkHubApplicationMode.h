// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Features/IModularFeature.h"

#include "WorkflowOrientedApp/ApplicationMode.h"

struct FSlateIcon;
class FToolBarBuilder;
class FWorkflowCentricApplication;
class SWidget;

/** Factory used by external plugins to register custom LiveLinkHub layouts. */
class LIVELINKHUB_API ILiveLinkHubApplicationModeFactory : public IModularFeature
{
public:
	/** Name of the modular feature. */
	static const FName ModularFeatureName;

	/** Instantiate an application mode so LiveLinkHub can register it and display it in its Layout Selector. */
	virtual TSharedRef<class FLiveLinkHubApplicationMode> CreateApplicationMode(TSharedPtr<FWorkflowCentricApplication> InApp) = 0;
};

class LIVELINKHUB_API FLiveLinkHubApplicationMode : public FApplicationMode
{
public:
	/** Name of the File menu extension point. Can be used to insert menus before/after in the main menu bar. */
	static const FName FileMenuExtensionPoint;

	/** Get the icon for this mode. */
	virtual FSlateIcon GetModeIcon() const = 0;

	/** Get the display name for this mode */
	const FText& GetDisplayName() const { return DisplayName; }

	/** Method used to gather the toolbar widgets that should be visible when this mode is active. */
	TArray<TSharedRef<SWidget>> GetToolbarWidgets();

protected:
	FLiveLinkHubApplicationMode(FName InApplicationMode, FText InDisplayName, TSharedPtr<FWorkflowCentricApplication> InApp);

	//~ Begin FApplicationMode interface
	virtual void PostActivateMode() override;
	virtual void PreDeactivateMode() override;
	//~ End FApplicationMode interface

	/** Implement in a child class in order to have status bar extensions show up when the mode is active. */
	virtual TArray<TSharedRef<SWidget>> GetToolbarWidgets_Impl() { return {}; };

	
	/** Get widgets that should appear in the status bar. */
	virtual TArray<TSharedRef<SWidget>> GetStatusBarWidgets_Impl() { return {}; }

protected:
	/** The application that hosts this app mode. */
	TWeakPtr<FWorkflowCentricApplication> WeakApp;

private:
	/** Display name for this mode. */
	FText DisplayName;
};