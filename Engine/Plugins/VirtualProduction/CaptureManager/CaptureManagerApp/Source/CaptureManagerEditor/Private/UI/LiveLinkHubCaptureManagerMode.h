// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkHubApplicationMode.h"

#include "Framework/Docking/TabManager.h"
#include "Templates/SharedPointer.h"

#include "Style/CaptureManagerTabStyle.h"

#include "Async/CaptureTimerManager.h"

#include "IMessageContext.h"
#include "WorkflowOrientedApp/WorkflowTabManager.h"

namespace UE::CaptureManager
{
	class FDiscoveryRequester;
}

class FCommunicationManager;

class SCaptureManagerMainTabView;
class SDockTab;

class FLiveLinkHubCaptureManagerMode : public FLiveLinkHubApplicationMode
{
public:
	FLiveLinkHubCaptureManagerMode(TSharedPtr<class FWorkflowCentricApplication> App);
	virtual ~FLiveLinkHubCaptureManagerMode();

	//~ Begin FLiveLinkHubApplicationMode interface
	virtual FSlateIcon GetModeIcon() const override
	{
		return FSlateIcon(FCaptureManagerTabStyle::Get().GetStyleSetName(), TEXT("CaptureManager.Tabs.CaptureManager"));
	}

	/** Get widgets that should appear in the status bar. */
	virtual TArray<TSharedRef<SWidget>> GetStatusBarWidgets_Impl() override;

	//~ End FLiveLinkHubApplicationMode interface

	//~ Begin FApplicationMode interface
	virtual void RegisterTabFactories(TSharedPtr<FTabManager> InTabManager) override;
	//~ End FApplicationMode interace

private:

	static constexpr float ConnectionInvokePeriod = 3.0f;

	void OnConnectionStateChanged(FMessageAddress InClientAddress, bool bIsConnected);
	void OnTick(TSharedRef<UE::CaptureManager::FDiscoveryRequester> InDiscoveryRequester, 
				TSharedRef<FCommunicationManager> InCommunicationManager);

	
	FText GetConnectionStateText() const;

private:
	TSharedRef<UE::CaptureManager::FCaptureTimerManager> TimerManager;

	FString LocalIpAddress;
	TSharedRef<UE::CaptureManager::FDiscoveryRequester> DiscoveryRequester;

	UE::CaptureManager::FCaptureTimerManager::FTimerHandle ConnectionInvoker;
	TSharedRef<FCommunicationManager> CommunicationManager;
	FDelegateHandle ConnectionChangedHandler;

	TSharedPtr<class FCaptureManagerPanelController> PanelController;

	/** Set of spawnable tabs in the mode */
	FWorkflowAllowedTabSet TabFactories;
	
	std::atomic<bool> bIsConnected = false;
};

