// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestRunnerUIModule.h"

#include "Framework/Docking/TabManager.h"
#include "ModularTestRunnerStyle.h"
#include "SModularTestRunnerWindow.h"
#include "Widgets/Docking/SDockTab.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

#define LOCTEXT_NAMESPACE "ModularTestRunnerWindow"

const FName FModularTestRunnerUIModule::TabName("ModularTestRunnerWindow");

namespace
{
#if WITH_MODULAR_TEST_RUNNER
	TSharedRef<SDockTab> SpawnTab(const FSpawnTabArgs& Args)
	{
		return SNew(SDockTab)
			.TabRole(NomadTab)
			[
				SNew(SModularTestRunnerWindow)
			];
	}
#endif // WITH_MODULAR_TEST_RUNNER
}

void FModularTestRunnerUIModule::StartupModule()
{
	FModularTestRunnerStyle::Initialize();
	
	if (!IsRunningCommandlet() && FSlateApplication::IsInitialized())
	{
#if WITH_MODULAR_TEST_RUNNER
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
			TabName,
			FOnSpawnTab::CreateStatic(SpawnTab))
			.SetDisplayName(LOCTEXT("TabTitle", "Modular Tests Runner"))
			.SetTooltipText(LOCTEXT("TabTooltip", "Browse and run ModularTestFramework tests."))
			.SetIcon(FSlateIcon(FModularTestRunnerStyle::Get().GetStyleSetName(), "ModularTestRunner.TabIcon"))
			.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory());
#endif // WITH_MODULAR_TEST_RUNNER
	}
}

void FModularTestRunnerUIModule::ShutdownModule()
{
	if (!IsRunningCommandlet() && FSlateApplication::IsInitialized())
	{
#if WITH_MODULAR_TEST_RUNNER
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TabName);
#endif // WITH_MODULAR_TEST_RUNNER
	}

	FModularTestRunnerStyle::Shutdown();
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FModularTestRunnerUIModule, ModularTestRunnerUI)