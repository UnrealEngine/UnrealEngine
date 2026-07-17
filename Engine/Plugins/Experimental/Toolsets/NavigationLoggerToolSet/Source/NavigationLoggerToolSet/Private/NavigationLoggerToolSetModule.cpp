// Copyright Epic Games, Inc. All Rights Reserved.
#include "NavigationLoggerToolSetModule.h"
#include "Misc/CoreDelegates.h"
#include "ToolsetRegistry/UToolsetRegistry.h"
#include "NavigationLoggerToolSet.h"
#include "SlateNavigationRecorder.h"
#include "Debugging/SlateDebugging.h" // WITH_SLATE_DEBUGGING
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "SNavigationLoggerWindow.h"

DEFINE_LOG_CATEGORY(LogSlateNav);

static const FName NavLoggerTabId(TEXT("NavigationLogger"));

void FNavigationLoggerToolSetModule::RegisterTab()
{
	if (!FSlateApplication::IsInitialized()) { return; }
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
		NavLoggerTabId,
		FOnSpawnTab::CreateRaw(this, &FNavigationLoggerToolSetModule::SpawnNavLoggerTab))
		.SetDisplayName(NSLOCTEXT("NavLogger", "TabTitle", "Navigation Logger"))
		.SetTooltipText(NSLOCTEXT("NavLogger", "TabTooltip", "Live Slate/CommonUI focus & navigation logger"))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetDeveloperToolsDebugCategory());
}

void FNavigationLoggerToolSetModule::UnregisterTab()
{
	if (FSlateApplication::IsInitialized())
	{
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(NavLoggerTabId);
	}
}

TSharedRef<SDockTab> FNavigationLoggerToolSetModule::SpawnNavLoggerTab(const FSpawnTabArgs& /*Args*/)
{
	return SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		[
			SNew(SNavigationLoggerWindow)
		];
}

void FNavigationLoggerToolSetModule::StartupModule()
{
	FCoreDelegates::OnAllModuleLoadingPhasesComplete.AddRaw(
		this, &FNavigationLoggerToolSetModule::OnAllModuleLoadingPhasesComplete);
	FCoreDelegates::OnPreExit.AddRaw(this, &FNavigationLoggerToolSetModule::OnPreExit);
}

void FNavigationLoggerToolSetModule::ShutdownModule()
{
	UnregisterTab();
	// ShutdownModule always runs on module unload (including hot-reload / plugin-disable, where
	// OnPreExit never fires) — unregister here so the toolset class can't outlive this module's code.
	UnregisterToolset();
#if WITH_SLATE_DEBUGGING
	// Ensure any live FSlateDebugging subscription is torn down before we go away. Stop() is
	// idempotent (guards on bRecording), so this is safe even if recording was never started.
	FSlateNavigationRecorder::Get().Stop();
#endif
	FCoreDelegates::OnAllModuleLoadingPhasesComplete.RemoveAll(this);
	FCoreDelegates::OnPreExit.RemoveAll(this);
}

void FNavigationLoggerToolSetModule::OnAllModuleLoadingPhasesComplete()
{
	UToolsetRegistry::RegisterToolsetClass(UNavigationLoggerToolSet::StaticClass());
	bToolsetRegistered = true;
	RegisterTab();
}

void FNavigationLoggerToolSetModule::UnregisterToolset()
{
	if (bToolsetRegistered)
	{
		UToolsetRegistry::UnregisterToolsetClass(UNavigationLoggerToolSet::StaticClass());
		bToolsetRegistered = false;
	}
}

void FNavigationLoggerToolSetModule::OnPreExit()
{
#if WITH_SLATE_DEBUGGING
	// Stop recording (idempotent) before we unregister, so no dangling FSlateDebugging
	// subscription survives into engine teardown.
	FSlateNavigationRecorder::Get().Stop();
#endif
	UnregisterTab();
	UnregisterToolset();
}

IMPLEMENT_MODULE(FNavigationLoggerToolSetModule, NavigationLoggerToolSet)
