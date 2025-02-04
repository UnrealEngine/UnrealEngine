// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkHubCaptureManagerMode.h"


#include "CaptureCommunicationManagerModule.h"
#include "CaptureManagerPanelController.h"
#include "CaptureUtilsModule.h"
#include "LiveLinkHubDiscoveryModule.h"
#include "Network/NetworkMisc.h"
#include "SIngestJobProcessor.h"
#include "TakesView.h"
#include "WorkflowOrientedApp/WorkflowCentricApplication.h"
#include "WorkflowOrientedApp/WorkflowTabFactory.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "LiveLinkHubCaptureManagerMode"

namespace UE::CaptureManager
{
	const FName TakeBrowserTabId("TakeBrowserTabId");
	const FName JobsListTabId("JobsListTabId");
	const FName JobDetailsTabId("JobDetailsTabId");
	const FName StatusBarId("StatusBarId");

	static TSharedRef<UE::CaptureManager::FDiscoveryRequester> GetDiscoveryRequester()
	{
		FLiveLinkHubDiscovery& LiveLinkHubDiscovery =
			FModuleManager::LoadModuleChecked<FLiveLinkHubDiscovery>("LiveLinkHubDiscovery");

		return LiveLinkHubDiscovery.GetDiscoveryRequster();
	}

	static TSharedRef<FCommunicationManager> GetCommunicationManager()
	{
		FCaptureCommunicationManagerModule& Module =
			FModuleManager::Get().LoadModuleChecked<FCaptureCommunicationManagerModule>("CaptureCommunicationManager");

		return Module.GetManager();
	}

	static TSharedRef<FCaptureTimerManager> GetTimerManager()
	{
		FCaptureUtilsModule& Module =
			FModuleManager::Get().LoadModuleChecked<FCaptureUtilsModule>("CaptureUtils");

		return Module.GetTimerManager();
	}
}

const FText FLiveLinkHubCaptureManagerMode::TakeBrowserTabName = LOCTEXT("TakeBrowserTabLabel", "Take Browser");
const FText FLiveLinkHubCaptureManagerMode::JobsListTabName = LOCTEXT("JobsListTabLabel", "Jobs");
const FText FLiveLinkHubCaptureManagerMode::JobDetailsTabName = LOCTEXT("JobDetailsTabLabel", "Job Details");

struct FTakeBrowserTabSummoner : public FWorkflowTabFactory
{
public:
	FTakeBrowserTabSummoner(TSharedPtr<FAssetEditorToolkit> InHostingApp, TSharedPtr<FCaptureManagerPanelController> InPanelController)
		: FWorkflowTabFactory(UE::CaptureManager::TakeBrowserTabId, MoveTemp(InHostingApp))
		, PanelController(MoveTemp(InPanelController))
	{
		TabLabel = LOCTEXT("TakeBrowserTabLabel", "Take Browser");
		TabIcon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details");

		bIsSingleton = true;
	}

	virtual TSharedRef<SWidget> CreateTabBody(const FWorkflowTabSpawnInfo& Info) const override
	{
		return PanelController->GetTakesView().ToSharedRef();
	}

private:
	TSharedPtr<FCaptureManagerPanelController> PanelController;
};

struct FJobsListTabSummoner : public FWorkflowTabFactory
{
public:
	FJobsListTabSummoner(TSharedPtr<FAssetEditorToolkit> InHostingApp, TSharedPtr<FCaptureManagerPanelController> InPanelController)
		: FWorkflowTabFactory(UE::CaptureManager::JobsListTabId, MoveTemp(InHostingApp))
		, PanelController(MoveTemp(InPanelController))
	{
		TabLabel = LOCTEXT("JobsListTabLabel", "Jobs List");
		TabIcon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details");

		bIsSingleton = true;
	}

	virtual ~FJobsListTabSummoner() 
	{
	}

	virtual TSharedRef<SWidget> CreateTabBody(const FWorkflowTabSpawnInfo& Info) const override
	{
		return PanelController->GetIngestJobProcessorWidget();
	}

private:
	TSharedPtr<FCaptureManagerPanelController> PanelController;
};

struct FJobsDetailsTabSummoner : public FWorkflowTabFactory
{
public:
	FJobsDetailsTabSummoner(TSharedPtr<FAssetEditorToolkit> InHostingApp, TSharedPtr<FCaptureManagerPanelController> InPanelController)
		: FWorkflowTabFactory(UE::CaptureManager::JobDetailsTabId, MoveTemp(InHostingApp))
		, PanelController(MoveTemp(InPanelController))
	{
		TabLabel = LOCTEXT("JobDetailsTabLabel", "Job Details");
		TabIcon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details");

		bIsSingleton = true;
	}

	virtual ~FJobsDetailsTabSummoner() {}

	virtual TSharedRef<SWidget> CreateTabBody(const FWorkflowTabSpawnInfo& Info) const override
	{
		return PanelController->GetIngestJobDetailsWidget();
	}

private:
	TSharedPtr<FCaptureManagerPanelController> PanelController;
};

FLiveLinkHubCaptureManagerMode::FLiveLinkHubCaptureManagerMode(TSharedPtr<class FWorkflowCentricApplication> App)
	: FLiveLinkHubApplicationMode("CaptureManager", LOCTEXT("CaptureManagerModeLabel", "Capture Manager"), App)
	, TimerManager(UE::CaptureManager::GetTimerManager())
	, DiscoveryRequester(UE::CaptureManager::GetDiscoveryRequester())
	, CommunicationManager(UE::CaptureManager::GetCommunicationManager())
{
	using namespace UE::CaptureManager;

	TabLayout = FTabManager::NewLayout("LiveLinkCaptureManagerMode_v1.0");
	
	TOptional<FString> LocalIpAddressOpt = GetLocalIpAddress();

	check(LocalIpAddressOpt.IsSet());

	if (LocalIpAddressOpt.IsSet())
	{
		LocalIpAddress = LocalIpAddressOpt.GetValue();
	}

	using FConnectionStateDelegate = FCommunicationManager::FConnectionStateChanged::FDelegate;
	ConnectionChangedHandler =
		CommunicationManager->AddConnectionStateListener(FConnectionStateDelegate::CreateRaw(this, &FLiveLinkHubCaptureManagerMode::OnConnectionStateChanged));

	ConnectionInvoker = TimerManager->AddTimer(
		FTimerDelegate::CreateRaw(this, &FLiveLinkHubCaptureManagerMode::OnTick, DiscoveryRequester, CommunicationManager), 
		ConnectionInvokePeriod, 
		true);

	TabLayout->AddArea
		(
			FTabManager::NewPrimaryArea()
			->SetOrientation(Orient_Vertical)
			->Split
			(
				FTabManager::NewSplitter()
				->SetSizeCoefficient(1.f)
				->SetOrientation(Orient_Horizontal)
				->Split
				(
					FTabManager::NewStack()
					->SetSizeCoefficient(0.5f)
					->AddTab(TakeBrowserTabId, ETabState::OpenedTab)
				)
				->Split
				(
					FTabManager::NewSplitter()
					->SetSizeCoefficient(0.25f)
					->SetOrientation(Orient_Vertical)
					->Split
					(
						FTabManager::NewStack()
						->SetSizeCoefficient(0.5f)
						->AddTab(JobsListTabId, ETabState::OpenedTab)
					)
					->Split
					(
						FTabManager::NewStack()
						->SetSizeCoefficient(0.5f)
						->AddTab(JobDetailsTabId, ETabState::OpenedTab)
					)
				)
			)
		);
	
	
	PanelController = FCaptureManagerPanelController::MakeInstance();

	TabFactories.RegisterFactory(MakeShared<FTakeBrowserTabSummoner>(App, PanelController));
	TabFactories.RegisterFactory(MakeShared<FJobsListTabSummoner>(App, PanelController));
	TabFactories.RegisterFactory(MakeShared<FJobsDetailsTabSummoner>(App, PanelController));
}

FLiveLinkHubCaptureManagerMode::~FLiveLinkHubCaptureManagerMode()
{
	CommunicationManager->RemoveConnectionStateListener(ConnectionChangedHandler);
	TimerManager->RemoveTimer(ConnectionInvoker);
}

TArray<TSharedRef<SWidget>> FLiveLinkHubCaptureManagerMode::GetStatusBarWidgets_Impl()
{

	return {
		SNew(SBox)
		.Padding(0, 4.0, 0, 0)
		[
			SNew(STextBlock)
			.Text(this, &FLiveLinkHubCaptureManagerMode::GetConnectionStateText)
		]
	};
}


void FLiveLinkHubCaptureManagerMode::RegisterTabFactories(TSharedPtr<FTabManager> InTabManager)
{
	if (TSharedPtr<FWorkflowCentricApplication> App = WeakApp.Pin())
	{
		// Pushing the tab factories will register the tab spwaners for the current mode.
		App->PushTabFactories(TabFactories);
	}

	FApplicationMode::RegisterTabFactories(InTabManager);
}

void FLiveLinkHubCaptureManagerMode::OnTick(TSharedRef<UE::CaptureManager::FDiscoveryRequester> InDiscoveryRequester,
											 TSharedRef<FCommunicationManager> InCommunicationManager)
{
	using namespace UE::CaptureManager;

	TArray<FDiscoveredClient> DiscoveredClients = InDiscoveryRequester->GetDiscoveredClients();

	if (InCommunicationManager->IsConnected() || DiscoveredClients.IsEmpty())
	{
		return;
	}

	FDiscoveredClient* LocalActiveClient = DiscoveredClients.FindByPredicate(
		[this](const FDiscoveredClient& InClient)
		{
			return InClient.GetIPAddress() == LocalIpAddress && InClient.IsActive();
		}
	);

	if (LocalActiveClient)
	{
		InCommunicationManager->Connect(LocalActiveClient->GetMessageAddress(), LocalActiveClient->GetIPAddress(), LocalActiveClient->GetExportPort());
	}
}

void FLiveLinkHubCaptureManagerMode::OnConnectionStateChanged(FMessageAddress InClientAddress, bool bInIsConnected)
{
	if (bInIsConnected)
	{
		TimerManager->RemoveTimer(ConnectionInvoker);
	}
	else
	{
		ConnectionInvoker = TimerManager->AddTimer(
			FTimerDelegate::CreateRaw(this, &FLiveLinkHubCaptureManagerMode::OnTick, DiscoveryRequester, CommunicationManager),
			ConnectionInvokePeriod, 
			true);
	}

	bIsConnected = bInIsConnected;
}


FText FLiveLinkHubCaptureManagerMode::GetConnectionStateText() const
{
	return bIsConnected ? LOCTEXT("SStatusBarView_Connected", "Connected") : LOCTEXT("SStatusBarView_Disconnected", "Disconnected");
}

#undef LOCTEXT_NAMESPACE