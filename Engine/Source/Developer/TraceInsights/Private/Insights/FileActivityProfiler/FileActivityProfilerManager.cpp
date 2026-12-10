// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FileActivityProfilerManager.h"

#include "Framework/Docking/TabManager.h"
#include "Modules/ModuleManager.h"
#include "SlateOptMacros.h"
#include "Widgets/Docking/SDockTab.h"

// TraceServices
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Model/Channel.h"
#include "TraceServices/Model/LoadTimeProfiler.h"

// TraceInsightsCore
#include "InsightsCore/Table/ViewModels/UntypedTable.h"

// TraceInsights
#include "Insights/FileActivityProfiler/Widgets/SFileActivityTableTreeView.h"
#include "Insights/InsightsManager.h"
#include "Insights/InsightsStyle.h"
#include "Insights/TimingProfiler/TimingProfilerManager.h"

#define LOCTEXT_NAMESPACE "UE::Insights::FileActivityProfiler"

namespace UE::Insights::FileActivityProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

const FName FFileActivityProfilerTabs::FileActivityTableTreeViewTabID(TEXT("FileActivityTableTreeView"));

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedPtr<FFileActivityProfilerManager> FFileActivityProfilerManager::Instance = nullptr;

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedPtr<FFileActivityProfilerManager> FFileActivityProfilerManager::Get()
{
	return FFileActivityProfilerManager::Instance;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedPtr<FFileActivityProfilerManager> FFileActivityProfilerManager::CreateInstance()
{
	ensure(!FFileActivityProfilerManager::Instance.IsValid());
	if (FFileActivityProfilerManager::Instance.IsValid())
	{
		FFileActivityProfilerManager::Instance.Reset();
	}

	FFileActivityProfilerManager::Instance = MakeShared<FFileActivityProfilerManager>(FInsightsManager::Get()->GetCommandList());

	return FFileActivityProfilerManager::Instance;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FFileActivityProfilerManager::FFileActivityProfilerManager(TSharedRef<FUICommandList> InCommandList)
	: bIsInitialized(false)
	, bIsAvailable(false)
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FFileActivityProfilerManager::~FFileActivityProfilerManager()
{
	ensure(!bIsInitialized);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FFileActivityProfilerManager::Initialize(IUnrealInsightsModule& InsightsModule)
{
	ensure(!bIsInitialized);
	if (bIsInitialized)
	{
		return;
	}
	bIsInitialized = true;

	// Register tick functions.
	OnTick = FTickerDelegate::CreateSP(this, &FFileActivityProfilerManager::Tick);
	OnTickHandle = FTSTicker::GetCoreTicker().AddTicker(OnTick, 0.0f);

	FOnRegisterMajorTabExtensions* TimingProfilerLayoutExtension = InsightsModule.FindMajorTabLayoutExtension(FInsightsManagerTabs::TimingProfilerTabId);
	if (TimingProfilerLayoutExtension)
	{
		TimingProfilerLayoutExtension->AddRaw(this, &FFileActivityProfilerManager::RegisterTimingProfilerLayoutExtensions);
	}

	FInsightsManager::Get()->GetSessionChangedEvent().AddSP(this, &FFileActivityProfilerManager::OnSessionChanged);
	OnSessionChanged();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FFileActivityProfilerManager::Shutdown()
{
	if (!bIsInitialized)
	{
		return;
	}
	bIsInitialized = false;

	// The layout extension, the tab spawner and the live tab all hold raw bindings to this, and this object
	// is destroyed below.
	if (IUnrealInsightsModule* InsightsModule = FModuleManager::GetModulePtr<IUnrealInsightsModule>("TraceInsights"))
	{
		InsightsModule->OnRegisterMajorTabExtension(FInsightsManagerTabs::TimingProfilerTabId).RemoveAll(this);
	}

	if (TSharedPtr<FTabManager> TimingTabManagerSharedPtr = TimingTabManager.Pin())
	{
		CloseTab();
		TimingTabManagerSharedPtr->UnregisterTabSpawner(FFileActivityProfilerTabs::FileActivityTableTreeViewTabID);
	}

	FInsightsManager::Get()->GetSessionChangedEvent().RemoveAll(this);

	// Unregister tick function.
	FTSTicker::RemoveTicker(OnTickHandle);

	FFileActivityProfilerManager::Instance.Reset();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FFileActivityProfilerManager::RegisterMajorTabs(IUnrealInsightsModule& InsightsModule)
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FFileActivityProfilerManager::UnregisterMajorTabs()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FFileActivityProfilerManager::RegisterTimingProfilerLayoutExtensions(FInsightsMajorTabExtender& InOutExtender)
{
	TimingTabManager = InOutExtender.GetTabManager();

	FMinorTabConfig& MinorTabConfig = InOutExtender.AddMinorTabConfig();
	MinorTabConfig.TabId = FFileActivityProfilerTabs::FileActivityTableTreeViewTabID;
	MinorTabConfig.TabLabel = LOCTEXT("FileActivityTableTreeViewTabTitle", "File Activity");
	MinorTabConfig.TabTooltip = LOCTEXT("FileActivityTableTreeViewTabTitleTooltip", "Opens the File Activity tab, listing the file reads and writes in the selected time range.");
	MinorTabConfig.TabIcon = FSlateIcon(FInsightsStyle::GetStyleSetName(), "Icons.TableTreeView");
	MinorTabConfig.OnSpawnTab = FOnSpawnTab::CreateRaw(this, &FFileActivityProfilerManager::SpawnTab_FileActivityTableTreeView);
	MinorTabConfig.CanSpawnTab = FCanSpawnTab::CreateRaw(this, &FFileActivityProfilerManager::CanSpawnTab_FileActivityTableTreeView);
	MinorTabConfig.WorkspaceGroup = InOutExtender.GetWorkspaceGroup();

	// OpenedTab: a tab extended in as closed has nowhere to dock when invoked, so Slate floats it.
	InOutExtender.GetLayoutExtender().ExtendLayout(FTimingProfilerTabs::StatsCountersID
		, ELayoutExtensionPosition::After
		, FTabManager::FTab(FFileActivityProfilerTabs::FileActivityTableTreeViewTabID, ETabState::OpenedTab));
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FFileActivityProfilerManager::Tick(float DeltaTime)
{
	// Check if the session has file activity (to spawn the File Activity tab), but not too often.
	if (!bIsAvailable && AvailabilityCheck.Tick())
	{
		TSharedPtr<const TraceServices::IAnalysisSession> Session = FInsightsManager::Get()->GetSession();
		if (Session.IsValid())
		{
			TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session.Get());

			// The provider records a row or two even when the channel is off, so the channel is the
			// authority on whether the trace has file activity worth showing.
			const bool bFileChannelDisabled = IsFileChannelDisabled(*Session.Get());

			const TraceServices::IFileActivityProvider* FileActivityProvider = TraceServices::ReadFileActivityProvider(*Session.Get());
			if (FileActivityProvider && !bFileChannelDisabled)
			{
				TSharedPtr<FTabManager> TabManagerShared = TimingTabManager.Pin();
				if (FileActivityProvider->GetFileActivityTable().GetRowCount() > 0 && TabManagerShared.IsValid())
				{
					bIsAvailable = true;
					TabManagerShared->TryInvokeTab(FFileActivityProfilerTabs::FileActivityTableTreeViewTabID, true);
				}
			}

			if (bFileChannelDisabled || Session->IsAnalysisComplete())
			{
				// Auto close the tab if file activity doesn't exist.
				if (!bIsAvailable)
				{
					CloseTab();
				}

				// Never check again during this session.
				AvailabilityCheck.Disable();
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

void FFileActivityProfilerManager::OnSessionChanged()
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

	if (FileActivityTableTreeView.IsValid())
	{
		FileActivityTableTreeView->Reset();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
TSharedRef<SDockTab> FFileActivityProfilerManager::SpawnTab_FileActivityTableTreeView(const FSpawnTabArgs& Args)
{
	TSharedRef<FUntypedTable> Table = MakeShared<FUntypedTable>();
	Table->SetDisplayName(LOCTEXT("FileActivity_TableName", "File Activity"));

	const TSharedRef<SDockTab> DockTab = SNew(SDockTab)
		.ShouldAutosize(false)
		.TabRole(ETabRole::PanelTab)
		[
			SAssignNew(FileActivityTableTreeView, SFileActivityTableTreeView, Table)
		];

	DockTab->SetOnTabClosed(SDockTab::FOnTabClosedCallback::CreateRaw(this, &FFileActivityProfilerManager::OnFileActivityTableTreeViewTabClosed));

	return DockTab;
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FFileActivityProfilerManager::CanSpawnTab_FileActivityTableTreeView(const FSpawnTabArgs& Args)
{
	return bIsAvailable;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FFileActivityProfilerManager::OnFileActivityTableTreeViewTabClosed(TSharedRef<SDockTab> TabBeingClosed)
{
	if (FileActivityTableTreeView.IsValid())
	{
		FileActivityTableTreeView->OnClose();
	}

	FileActivityTableTreeView.Reset();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FFileActivityProfilerManager::IsFileChannelDisabled(const TraceServices::IAnalysisSession& Session)
{
	// Channels are announced as important events, so this resolves early instead of waiting for the whole
	// trace to be analyzed. The trace runtime strips the "Channel" suffix from FileChannel.
	const TraceServices::IChannelProvider* ChannelProvider = TraceServices::ReadChannelProvider(Session);
	if (ChannelProvider)
	{
		for (const TraceServices::FChannelEntry& Channel : ChannelProvider->GetChannels())
		{
			if (Channel.Name == TEXT("File"))
			{
				return !Channel.bIsEnabled;
			}
		}
	}

	// Not announced yet, so nothing can be concluded.
	return false;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FFileActivityProfilerManager::CloseTab()
{
	TSharedPtr<FTabManager> TimingTabManagerSharedPtr = TimingTabManager.Pin();
	if (TimingTabManagerSharedPtr.IsValid())
	{
		TSharedPtr<SDockTab> Tab = TimingTabManagerSharedPtr->FindExistingLiveTab(FFileActivityProfilerTabs::FileActivityTableTreeViewTabID);
		if (Tab.IsValid())
		{
			Tab->RequestCloseTab();
			return true;
		}
	}

	return false;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FFileActivityProfilerManager::OnWindowClosedEvent()
{
	if (FileActivityTableTreeView.IsValid())
	{
		FileActivityTableTreeView->OnClose();
	}

	TSharedPtr<FTabManager> TimingTabManagerSharedPtr = TimingTabManager.Pin();
	if (TimingTabManagerSharedPtr.IsValid())
	{
		TSharedPtr<SDockTab> Tab = TimingTabManagerSharedPtr->FindExistingLiveTab(FFileActivityProfilerTabs::FileActivityTableTreeViewTabID);
		if (Tab.IsValid())
		{
			Tab->RequestCloseTab();
			Tab->RemoveTabFromParent();
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::FileActivityProfiler

#undef LOCTEXT_NAMESPACE
