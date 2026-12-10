// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ZenEditor.h"

#include "Experimental/ZenServerInterface.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Modules/ModuleManager.h"
#include "SDerivedDataDialogs.h"
#include "SZenDialogs.h"
#include "SZenStatusBar.h"
#include "Styling/AppStyle.h"
#include "Tasks/Pipe.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "ZenServiceInstanceManager.h"
#include <atomic>

#define LOCTEXT_NAMESPACE "ZenEditor"

IMPLEMENT_MODULE(FZenEditor, ZenEditor);

DEFINE_LOG_CATEGORY_STATIC(LogZenEditor, Log, All);

// The action gate serializes work; the pipe exists so module shutdown can drain it.
static UE::Tasks::FPipe& GetZenServerActionPipe()
{
	static UE::Tasks::FPipe Pipe(TEXT("ZenEditorServerActions"));
	return Pipe;
}

// Module reload does not request engine exit, so it needs its own flag; it abandons a stop still waiting for
// the launch lock, while a stop already signalled runs to its budget before the pipe drains.
static std::atomic<bool> bModuleShuttingDown{false};

// Called from the server-action worker. QueueNotification is thread-safe: it enqueues to a lock-free
// list that the game thread drains on tick, so no Slate widget is touched here.
static void NotifyZenStopFailure()
{
	if (!IsEngineExitRequested() && !bModuleShuttingDown.load() && FSlateApplication::IsInitialized())
	{
		auto* Info = new FNotificationInfo(NSLOCTEXT("ZenEditor", "ZenStopFailed", "Could not stop Zen Server. See the log for details."));
		Info->ExpireDuration = 8.0f;
		FSlateNotificationManager::Get().QueueNotification(Info);
	}
}

static const FName DerivedDataResourceUsageTabName = FName(TEXT("DerivedDataResourceUsage"));
static const FName DerivedDataCacheStatisticsTabName = FName(TEXT("DerivedDataCacheStatistics"));
static const FName ZenServerStatusTabName = FName(TEXT("ZenServerStatus"));

void FZenEditor::StartupModule()
{
	bModuleShuttingDown.store(false);

	// Loaded explicitly so that its ShutdownModule, which drains the widget tasks, is guaranteed to run.
	FModuleManager::Get().LoadModuleChecked("StorageServerWidgets");

	const FSlateIcon ResourceUsageIcon(FAppStyle::GetAppStyleSetName(), "DerivedData.ResourceUsage");

	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(DerivedDataResourceUsageTabName, FOnSpawnTab::CreateRaw(this, &FZenEditor::CreateResourceUsageTab))
		.SetDisplayName(LOCTEXT("DerivedDataResourceUsageTabTitle", "Resource Usage"))
		.SetTooltipText(LOCTEXT("DerivedDataResourceUsageTabToolTipText", "Derived Data Resource Usage"))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory())
		.SetIcon(ResourceUsageIcon);

	const FSlateIcon CacheStatisticsIcon(FAppStyle::GetAppStyleSetName(), "DerivedData.Cache.Statistics");

	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(DerivedDataCacheStatisticsTabName, FOnSpawnTab::CreateRaw(this, &FZenEditor::CreateCacheStatisticsTab))
		.SetDisplayName(LOCTEXT("DerivedDataCacheStatisticsTabTitle", "Cache Statistics"))
		.SetTooltipText(LOCTEXT("DerivedDataCacheStatisticsTabToolTipText", "Derived Data Cache Statistics"))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory())
		.SetIcon(CacheStatisticsIcon);

	const FSlateIcon ZenServerIcon(FAppStyle::GetAppStyleSetName(), "Zen.Server");

	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(ZenServerStatusTabName, FOnSpawnTab::CreateRaw(this, &FZenEditor::CreateZenServerStatusTab))
		.SetDisplayName(LOCTEXT("ZenServerStatusTabTitle", "Zen Server Status"))
		.SetTooltipText(LOCTEXT("ZenServerStatusTabToolTipText", "Zen Server Status"))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory())
		.SetIcon(ZenServerIcon);

	// Register the commands' manager before restoring tabs that use it.
	FZenStausBarCommands::Register();

#if WITH_RELOAD
	if (IsReloadActive() && FSlateApplication::IsInitialized())
	{
		ShowCacheStatisticsTab();
		ShowResourceUsageTab();
		ShowZenServerStatusTab();
	}
#endif
}

void FZenEditor::ShutdownModule()
{
	// Drain before unload: FPipe and the DLL must outlive every task.
	bModuleShuttingDown.store(true);
	GetZenServerActionPipe().WaitUntilEmpty();

	if (FSlateApplication::IsInitialized())
	{
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(DerivedDataResourceUsageTabName);

		if (ResourceUsageTab.IsValid())
		{
			ResourceUsageTab.Pin()->RequestCloseTab();
		}

		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(DerivedDataCacheStatisticsTabName);

		if (CacheStatisticsTab.IsValid())
		{
			CacheStatisticsTab.Pin()->RequestCloseTab();
		}

		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(ZenServerStatusTabName);

		if (ZenServerStatusTab.IsValid())
		{
			ZenServerStatusTab.Pin()->RequestCloseTab();
		}
	}

	FZenStausBarCommands::Unregister();
	// Destroy the static manager before DLL teardown, after its users have drained.
	FZenStausBarCommands::ServiceInstanceManager.Reset();
}

bool FZenEditor::IsZenEnabled() const
{
	return UE::Zen::IsDefaultServicePresent();
}

TSharedRef<SWidget> FZenEditor::CreateStatusBarWidget()
{
	return SNew(SZenStatusBarWidget);
}

TSharedPtr<SWidget> FZenEditor::CreateResourceUsageDialog()
{
	return SNew(SDerivedDataResourceUsageDialog);
}

TSharedRef<SDockTab> FZenEditor::CreateResourceUsageTab(const FSpawnTabArgs& Args)
{
	return SAssignNew(ResourceUsageTab, SDockTab)
	.TabRole(ETabRole::NomadTab)
	[
		CreateResourceUsageDialog().ToSharedRef()
	];
}

void FZenEditor::ShowResourceUsageTab()
{
	FGlobalTabmanager::Get()->TryInvokeTab(FTabId(DerivedDataResourceUsageTabName));
}

TSharedPtr<SWidget> FZenEditor::CreateCacheStatisticsDialog()
{
	return SNew(SDerivedDataCacheStatisticsDialog);
}

TSharedRef<SDockTab> FZenEditor::CreateCacheStatisticsTab(const FSpawnTabArgs& Args)
{
	return SAssignNew(CacheStatisticsTab, SDockTab)
		.TabRole(ETabRole::NomadTab)
		[
			CreateCacheStatisticsDialog().ToSharedRef()
		];
}

void FZenEditor::ShowCacheStatisticsTab()
{
	FGlobalTabmanager::Get()->TryInvokeTab(FTabId(DerivedDataCacheStatisticsTabName));
}

TSharedPtr<SWidget> FZenEditor::CreateZenStoreDialog()
{
	// Share action invalidation with the status tab.
	return SNew(SZenStoreStausDialog).ServiceInstanceManager(FZenStausBarCommands::ServiceInstanceManager);
}

void FZenEditor::ShowZenServerStatusTab()
{
	FGlobalTabmanager::Get()->TryInvokeTab(FTabId(ZenServerStatusTabName));
}

TSharedRef<SDockTab> FZenEditor::CreateZenServerStatusTab(const FSpawnTabArgs& Args)
{
	return SAssignNew(ZenServerStatusTab, SDockTab)
		.TabRole(ETabRole::NomadTab)
		[
			CreateZenStoreDialog().ToSharedRef()
		];
}

// Invalidate on dispatch and completion to hide stale state and bypass post-action backoff.
static void InvalidateStatusBarManager()
{
	if (TSharedPtr<UE::Zen::FServiceInstanceManager> Manager = FZenStausBarCommands::ServiceInstanceManager)
	{
		Manager->InvalidateZenServiceInstance();
	}
}

static void RequestStatusBarManagerInvalidation()
{
	// A worker's last shared reference could destroy the manager off-thread; the static outlives the drained pipe.
	if (UE::Zen::FServiceInstanceManager* Manager = FZenStausBarCommands::ServiceInstanceManager.Get())
	{
		Manager->RequestInvalidation();
	}
}

// Reject repeated clicks instead of queuing slow actions that shutdown must drain.
static std::atomic<bool> bServerActionInFlight{false};

static void DispatchServerAction(const TCHAR* DebugName, TUniqueFunction<void()>&& Action)
{
	if (bServerActionInFlight.exchange(true))
	{
		UE_LOGF(LogZenEditor, Display, "A zen server action is still running; ignoring this one until it completes");
		return;
	}
	InvalidateStatusBarManager();
	GetZenServerActionPipe().Launch(DebugName,
		[Action = MoveTemp(Action)]()
		{
			Action();
			RequestStatusBarManagerInvalidation();
			bServerActionInFlight.store(false);
		},
		UE::Tasks::ETaskPriority::BackgroundNormal);
}

void FZenEditor::StartZenServer()
{
	DispatchServerAction(TEXT("ZenEditorStart"),
		[]()
		{
			UE::Zen::FZenLocalServiceRunContext RunContext;
			if (!UE::Zen::TryGetLocalServiceRunContext(RunContext))
			{
				// Missing context fails before verb logging; report the otherwise invisible click failure.
				UE_LOGF(LogZenEditor, Warning, "Cannot start the local zen server: no run context is available");
				return;
			}
			if (IsEngineExitRequested() || bModuleShuttingDown.load())
			{
				return;
			}
			UE::Zen::StartLocalService(RunContext, []() { return bModuleShuttingDown.load(); });
		});
}

void FZenEditor::StopZenServer()
{
	DispatchServerAction(TEXT("ZenEditorStop"),
		[]()
		{
			UE::Zen::FZenLocalServiceRunContext RunContext;
			if (!UE::Zen::TryGetLocalServiceRunContext(RunContext))
			{
				UE_LOGF(LogZenEditor, Warning, "Cannot stop the local zen server: no run context is available");
				NotifyZenStopFailure();
				return;
			}
			if (!UE::Zen::StopLocalServiceExplicitly(*RunContext.GetDataPath(), &bModuleShuttingDown))
			{
				NotifyZenStopFailure();
			}
		});
}

void FZenEditor::RestartZenServer()
{
	// Sequence stop/start to avoid reusing a draining server; Restart must not persist Stop intent.
	DispatchServerAction(TEXT("ZenEditorRestart"),
		[]()
		{
			UE::Zen::FZenLocalServiceRunContext RunContext;
			if (!UE::Zen::TryGetLocalServiceRunContext(RunContext))
			{
				UE_LOGF(LogZenEditor, Warning, "Cannot restart the local zen server: no run context is available");
				return;
			}
			if (!UE::Zen::StopLocalService(*RunContext.GetDataPath()))
			{
				UE_LOGF(LogZenEditor, Warning, "Restart could not stop the running server; the start below reuses it, so this restart may be a no-op");
			}
			// Abandoned stop may still be running in zen; do not race it with a shutdown-time launch.
			if (IsEngineExitRequested() || bModuleShuttingDown.load())
			{
				return;
			}
			UE::Zen::StartLocalService(RunContext, []() { return bModuleShuttingDown.load(); });
		});
}

#undef LOCTEXT_NAMESPACE
