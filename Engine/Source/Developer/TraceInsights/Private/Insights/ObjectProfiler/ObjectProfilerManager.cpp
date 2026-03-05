// Copyright Epic Games, Inc. All Rights Reserved.

#include "ObjectProfilerManager.h"

#include "Features/IModularFeatures.h"
#include "Framework/Docking/TabManager.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Docking/SDockTab.h"

// TraceServices
#include "Common/ProviderLock.h"
#include "TraceServices/Model/ObjectProvider.h"

// TraceInsights
#include "Insights/InsightsStyle.h"
#include "Insights/ObjectProfiler/ViewModels/ObjectTable.h"
#include "Insights/ObjectProfiler/Widgets/SObjectTableTreeView.h"

#define LOCTEXT_NAMESPACE "UE::Insights::ObjectProfiler"

namespace UE::Insights::ObjectProfiler
{

DEFINE_LOG_CATEGORY(LogObjectProfiler);

////////////////////////////////////////////////////////////////////////////////////////////////////

const FName FObjectProfilerTabs::ObjectsTableTreeViewTabId(TEXT("ObjectsTableTreeView"));

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedPtr<FObjectProfilerManager> FObjectProfilerManager::Instance = nullptr;

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedPtr<FObjectProfilerManager> FObjectProfilerManager::Get()
{
	return FObjectProfilerManager::Instance;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedPtr<FObjectProfilerManager> FObjectProfilerManager::CreateInstance()
{
	ensure(!FObjectProfilerManager::Instance.IsValid());
	if (FObjectProfilerManager::Instance.IsValid())
	{
		FObjectProfilerManager::Instance.Reset();
	}

	FObjectProfilerManager::Instance = MakeShared<FObjectProfilerManager>(FInsightsManager::Get()->GetCommandList());

	return FObjectProfilerManager::Instance;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectProfilerManager::FObjectProfilerManager(TSharedRef<FUICommandList> InCommandList)
	: bIsInitialized(false)
	, bIsAvailable(false)
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectProfilerManager::Initialize(IUnrealInsightsModule& InsightsModule)
{
	ensure(!bIsInitialized);
	if (bIsInitialized)
	{
		return;
	}
	bIsInitialized = true;

	// Register tick functions.
	OnTick = FTickerDelegate::CreateSP(this, &FObjectProfilerManager::Tick);
	OnTickHandle = FTSTicker::GetCoreTicker().AddTicker(OnTick, 0.0f);

	FOnRegisterMajorTabExtensions* TimingProfilerLayoutExtension = InsightsModule.FindMajorTabLayoutExtension(FInsightsManagerTabs::TimingProfilerTabId);
	if (TimingProfilerLayoutExtension)
	{
		TimingProfilerLayoutExtension->AddRaw(this, &FObjectProfilerManager::RegisterTimingProfilerLayoutExtensions);
	}

	FInsightsManager::Get()->GetSessionChangedEvent().AddSP(this, &FObjectProfilerManager::OnSessionChanged);
	OnSessionChanged();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectProfilerManager::Shutdown()
{
	if (!bIsInitialized)
	{
		return;
	}
	bIsInitialized = false;

	FInsightsManager::Get()->GetSessionChangedEvent().RemoveAll(this);

	// Unregister tick function.
	FTSTicker::RemoveTicker(OnTickHandle);

	FObjectProfilerManager::Instance.Reset();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectProfilerManager::~FObjectProfilerManager()
{
	ensure(!bIsInitialized);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectProfilerManager::RegisterMajorTabs(IUnrealInsightsModule& InsightsModule)
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectProfilerManager::UnregisterMajorTabs()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FObjectProfilerManager::Tick(float DeltaTime)
{
	// Check if the session has UObject snapshots, but not too often.
	if (!bIsAvailable && AvailabilityCheck.Tick())
	{
		bool bShouldBeAvailable = false;

		TSharedPtr<const TraceServices::IAnalysisSession> Session = FInsightsManager::Get()->GetSession();
		if (Session.IsValid())
		{
			const TraceServices::IObjectProvider* ObjectProvider = TraceServices::ReadObjectProvider(*Session.Get());
			if (ObjectProvider)
			{
				TraceServices::FProviderReadScopeLock ProviderReadScope(*ObjectProvider);

				TSharedPtr<FTabManager> TabManagerShared = TimingTabManager.Pin();
				if (ObjectProvider->GetNumSnapshots() > 0 && TabManagerShared.IsValid())
				{
					bIsAvailable = true;
					TabManagerShared->TryInvokeTab(FObjectProfilerTabs::ObjectsTableTreeViewTabId, true);
				}

				if (Session->IsAnalysisComplete())
				{
					// Never check again during this session.
					AvailabilityCheck.Disable();
				}
			}
		}
		else
		{
			// Do not check again until the next session changed event (see OnSessionChanged).
			AvailabilityCheck.Disable();
		}
	}

	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectProfilerManager::OnSessionChanged()
{
	bIsAvailable = false;
	if (FInsightsManager::Get()->GetSession().IsValid())
	{
		AvailabilityCheck.Enable(0.5);
	}
	else
	{
		AvailabilityCheck.Disable();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectProfilerManager::RegisterTimingProfilerLayoutExtensions(FInsightsMajorTabExtender& InOutExtender)
{
	TimingTabManager = InOutExtender.GetTabManager();

	FMinorTabConfig& MinorTabConfig = InOutExtender.AddMinorTabConfig();
	MinorTabConfig.TabId = FObjectProfilerTabs::ObjectsTableTreeViewTabId;
	MinorTabConfig.TabLabel = LOCTEXT("ObjectsTableTreeViewTabTitle", "Objects");
	MinorTabConfig.TabTooltip = LOCTEXT("ObjectsTableTreeViewTabTitleTooltip", "Opens the Objects Table Tree View tab.");
	MinorTabConfig.TabIcon = FSlateIcon(FInsightsStyle::GetStyleSetName(), "Icons.ObjectsView");
	MinorTabConfig.OnSpawnTab = FOnSpawnTab::CreateRaw(this, &FObjectProfilerManager::SpawnTab_ObjectsTableTreeView);
	MinorTabConfig.CanSpawnTab = FCanSpawnTab::CreateRaw(this, &FObjectProfilerManager::CanSpawnTab_ObjectsTableTreeView);
	MinorTabConfig.WorkspaceGroup = InOutExtender.GetWorkspaceGroup();

	InOutExtender.GetLayoutExtender().ExtendLayout(FTimingProfilerTabs::StatsCountersID
		, ELayoutExtensionPosition::After
		, FTabManager::FTab(FObjectProfilerTabs::ObjectsTableTreeViewTabId, ETabState::ClosedTab));
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedRef<SDockTab> FObjectProfilerManager::SpawnTab_ObjectsTableTreeView(const FSpawnTabArgs& Args)
{
	const TSharedRef<SDockTab> DockTab = SNew(SDockTab)
		.ShouldAutosize(false)
		.TabRole(ETabRole::PanelTab)
		[
			SAssignNew(ObjectsTableTreeView, SObjectTableTreeView)
		];

	DockTab->SetOnTabClosed(SDockTab::FOnTabClosedCallback::CreateRaw(this, &FObjectProfilerManager::OnObjectsTableTreeViewTabClosed));

	return DockTab;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FObjectProfilerManager::CanSpawnTab_ObjectsTableTreeView(const FSpawnTabArgs& Args)
{
	return bIsAvailable;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectProfilerManager::OnObjectsTableTreeViewTabClosed(TSharedRef<SDockTab> TabBeingClosed)
{
	if (ObjectsTableTreeView.IsValid())
	{
		ObjectsTableTreeView->OnClose();
	}

	ObjectsTableTreeView.Reset();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectProfilerManager::OnWindowClosedEvent()
{
	if (ObjectsTableTreeView.IsValid())
	{
		ObjectsTableTreeView->OnClose();
	}

	TSharedPtr<FTabManager> TimingTabManagerSharedPtr = TimingTabManager.Pin();

	if (TimingTabManagerSharedPtr.IsValid())
	{
		TSharedPtr<SDockTab> Tab = TimingTabManagerSharedPtr->FindExistingLiveTab(FObjectProfilerTabs::ObjectsTableTreeViewTabId);
		if (Tab.IsValid())
		{
			Tab->RequestCloseTab();
			Tab->RemoveTabFromParent();
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::ObjectProfiler

#undef LOCTEXT_NAMESPACE
