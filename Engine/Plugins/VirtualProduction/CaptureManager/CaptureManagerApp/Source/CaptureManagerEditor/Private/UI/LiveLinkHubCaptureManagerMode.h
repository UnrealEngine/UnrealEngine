// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CaptureManagerUnrealEndpointManager.h"

#include "LiveLinkHubApplicationMode.h"

#include "Framework/Docking/TabManager.h"
#include "Templates/SharedPointer.h"

#include "Style/CaptureManagerTabStyle.h"

#include "Async/CaptureTimerManager.h"

#include "IMessageContext.h"
#include "WorkflowOrientedApp/WorkflowTabManager.h"


class FCommunicationManager;

class SCaptureManagerMainTabView;
class SDockTab;

class FLiveLinkHubCaptureManagerMode : public FLiveLinkHubApplicationMode
{
public:
	FLiveLinkHubCaptureManagerMode(TSharedPtr<FLiveLinkHubApplicationBase> App);
	virtual ~FLiveLinkHubCaptureManagerMode();

	//~ Begin FLiveLinkHubApplicationMode interface
	virtual FSlateIcon GetModeIcon() const override
	{
		return FSlateIcon(FCaptureManagerTabStyle::Get().GetStyleSetName(), TEXT("CaptureManager.Tabs.CaptureManager"));
	}

	virtual TArray<TSharedRef<SWidget>> GetStatusBarWidgets_Impl() override;
	//~ End FLiveLinkHubApplicationMode interface
private:
	FText GetDiscoveredClientsText() const;

private:
	TSharedRef<UE::CaptureManager::FUnrealEndpointManager> UnrealEndpointManager;
	TSharedPtr<class FCaptureManagerPanelController> PanelController;
};

