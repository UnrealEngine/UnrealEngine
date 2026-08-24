// Copyright Epic Games, Inc. All Rights Reserved.
#include "CommonUIToolsetModule.h"
#include "CommonUIEventLogger.h"
#include "CommonUIQuery.h"
#include "CommonUIToolset.h"
#include "CommonUITreeVisualizer.h"
#include "CoreGlobals.h" // IsEngineStartupModuleLoadingComplete
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CoreDelegates.h"
#include "SCommonUIEventLogWindow.h"
#include "ToolsetRegistry/UToolsetRegistry.h"
#include "Widgets/Docking/SDockTab.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

DEFINE_LOG_CATEGORY(LogCommonUIToolset);

static const FName CommonUIEventLogTabId(TEXT("CommonUIEventLog"));

namespace CommonUIToolsetPrivate
{
	void HandleToggleTreeVisualizationCommand(const TArray<FString>& Args, UWorld* World)
	{
		const bool bIncludeInactive = Args.Num() > 0 && Args[0].ToBool();
		const bool bShowLabels = Args.Num() > 1 ? Args[1].ToBool() : true;

		// A console belongs to one PIE client, so the command toggles the window it was typed in and
		// leaves the other clients as they are. The editor console names no client, and then the whole
		// session toggles at once.
		UWorld* TargetWorld = (World && World->IsPlayInEditor()) ? World : nullptr;

		FCommonUITreeVisualizer& Visualizer = FCommonUITreeVisualizer::Get();
		if (Visualizer.IsEnabled(TargetWorld))
		{
			Visualizer.Disable(TargetWorld);
			UE_LOGF(LogCommonUIToolset, Display, "CommonUI tree visualization disabled.");
			return;
		}

		FCommonUIVisualizerConfig Config;
		Config.bIncludeInactive = bIncludeInactive;
		Config.bShowLabels = bShowLabels;

		FString Error;
		if (Visualizer.Enable(TargetWorld, Config, Error))
		{
			UE_LOGF(LogCommonUIToolset, Display, "CommonUI tree visualization enabled (inactive=%ls, labels=%ls).",
				bIncludeInactive ? TEXT("on") : TEXT("off"), bShowLabels ? TEXT("on") : TEXT("off"));
		}
		else
		{
			UE_LOGF(LogCommonUIToolset, Warning, "%ls", *Error);
		}
	}

	static FAutoConsoleCommandWithWorldAndArgs ToggleTreeVisualizationCommand(
		TEXT("CommonUIToolset.ToggleTreeVisualization"),
		TEXT("Toggle the in-viewport CommonUI activation/focus overlay on the PIE instance it is run from. ")
		TEXT("Optional args: <bIncludeInactive> <bShowLabels>."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&HandleToggleTreeVisualizationCommand));
}

void FCommonUIToolsetModule::RegisterTab()
{
	// Slate is absent in commandlets, where a nomad tab has nothing to dock into.
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}

	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
		CommonUIEventLogTabId,
		FOnSpawnTab::CreateRaw(this, &FCommonUIToolsetModule::SpawnEventLogTab))
		.SetDisplayName(NSLOCTEXT("CommonUIToolset", "EventLogTabTitle", "CommonUI Event Log"))
		.SetTooltipText(NSLOCTEXT("CommonUIToolset", "EventLogTabTooltip", "Live CommonUI activation & input-routing event log"))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetDeveloperToolsDebugCategory());
}

void FCommonUIToolsetModule::UnregisterTab()
{
	if (FSlateApplication::IsInitialized())
	{
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(CommonUIEventLogTabId);
	}
}

TSharedRef<SDockTab> FCommonUIToolsetModule::SpawnEventLogTab(const FSpawnTabArgs& /*Args*/)
{
	return SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		[
			SNew(SCommonUIEventLogWindow)
		];
}

void FCommonUIToolsetModule::StartupModule()
{
	// OnAllModuleLoadingPhasesComplete broadcasts exactly once. A module that loads after that point -
	// hot-reload, or the plugin being enabled from the editor - would subscribe to a delegate that will
	// never fire again and silently end up with no toolset and no tab, so it registers directly instead.
	if (IsEngineStartupModuleLoadingComplete())
	{
		RegisterToolset();
		RegisterTab();
	}
	else
	{
		FCoreDelegates::OnAllModuleLoadingPhasesComplete.AddRaw(
			this, &FCommonUIToolsetModule::OnAllModuleLoadingPhasesComplete);
	}
	FCoreDelegates::OnPreExit.AddRaw(this, &FCommonUIToolsetModule::OnPreExit);
}

void FCommonUIToolsetModule::ShutdownModule()
{
	UnregisterTab();
	// ShutdownModule always runs on module unload (including hot-reload / plugin-disable, where
	// OnPreExit never fires) - unregister here so the toolset class can't outlive this module's code.
	UnregisterToolset();
	// Both are idempotent, so this is safe even if neither was ever started; the point is that no
	// delegate subscription or viewport widget owned by this module survives its code being unloaded.
	FCommonUIEventLogger::Get().Stop();
	FCommonUITreeVisualizer::Get().Disable();
	FCoreDelegates::OnAllModuleLoadingPhasesComplete.RemoveAll(this);
	FCoreDelegates::OnPreExit.RemoveAll(this);
}

void FCommonUIToolsetModule::OnAllModuleLoadingPhasesComplete()
{
	RegisterToolset();
	RegisterTab();
}

void FCommonUIToolsetModule::RegisterToolset()
{
	if (!bToolsetRegistered)
	{
		UToolsetRegistry::RegisterToolsetClass(UCommonUIToolset::StaticClass());
		bToolsetRegistered = true;
	}
}

void FCommonUIToolsetModule::UnregisterToolset()
{
	if (bToolsetRegistered)
	{
		UToolsetRegistry::UnregisterToolsetClass(UCommonUIToolset::StaticClass());
		bToolsetRegistered = false;
	}
}

void FCommonUIToolsetModule::OnPreExit()
{
	FCommonUIEventLogger::Get().Stop();
	FCommonUITreeVisualizer::Get().Disable();
	UnregisterTab();
	UnregisterToolset();
}

IMPLEMENT_MODULE(FCommonUIToolsetModule, CommonUIToolset)
