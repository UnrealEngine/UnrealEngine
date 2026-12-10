// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SlateIMInGameEditorModule.h"

#include "Framework/Docking/LayoutExtender.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/Docking/WorkspaceItem.h"
#include "LevelEditor.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

namespace SlateIMInGameEditor
{
	// Default home for the tabs in the level editor layout. Same anchor the built-in Rewind Debugger uses.
	const FLazyName DefaultLayoutAnchorTab = TEXT("Sequencer");
}

void FSlateIMInGameEditorModule::StartupModule()
{
	if (!GIsEditor || IsRunningCommandlet())
	{
		return;
	}

	// Has to run before the level editor builds its layout (main frame creation) for the layout extension to apply.
	FLevelEditorModule& LevelEditorModule = FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor");
	TabManagerChangedHandle = LevelEditorModule.OnTabManagerChanged().AddRaw(this, &FSlateIMInGameEditorModule::HandleTabManagerChanged);
	LayoutExtensionHandle = LevelEditorModule.OnRegisterLayoutExtensions().AddRaw(this, &FSlateIMInGameEditorModule::HandleRegisterLayoutExtensions);
	HandleTabManagerChanged();

	FSlateIMInGameDockTab::SetHost(this);
	bIsHost = true;
}

void FSlateIMInGameEditorModule::ShutdownModule()
{
	if (!bIsHost)
	{
		return;
	}

	FSlateIMInGameDockTab::SetHost(nullptr);
	bIsHost = false;

	if (FLevelEditorModule* const LevelEditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>("LevelEditor"))
	{
		LevelEditorModule->OnTabManagerChanged().Remove(TabManagerChangedHandle);
		LevelEditorModule->OnRegisterLayoutExtensions().Remove(LayoutExtensionHandle);
	}
}

void FSlateIMInGameEditorModule::RegisterDockTab(FSlateIMInGameDockTab& DockTab)
{
	DockTabs.AddUnique(&DockTab);

	// Without a level editor tab manager yet, the spawner is registered when it is created.
	if (const TSharedPtr<FTabManager> TabManager = LevelEditorTabManager.Pin())
	{
		RegisterTabSpawner(DockTab, *TabManager);
	}
}

void FSlateIMInGameEditorModule::UnregisterDockTab(FSlateIMInGameDockTab& DockTab)
{
	DockTabs.Remove(&DockTab);

	if (const TSharedPtr<FTabManager> TabManager = LevelEditorTabManager.Pin())
	{
		TabManager->UnregisterTabSpawner(DockTab.GetArgs().TabId);
	}

	DockTab.SetSpawnerTabManager(nullptr);
}

void FSlateIMInGameEditorModule::HandleTabManagerChanged()
{
	const FLevelEditorModule& LevelEditorModule = FModuleManager::GetModuleChecked<FLevelEditorModule>("LevelEditor");
	const TSharedPtr<FTabManager> TabManager = LevelEditorModule.GetLevelEditorTabManager();
	if (!TabManager.IsValid() || TabManager == LevelEditorTabManager.Pin())
	{
		return;
	}

	LevelEditorTabManager = TabManager;
	for (FSlateIMInGameDockTab* const DockTab : DockTabs)
	{
		RegisterTabSpawner(*DockTab, *TabManager);
	}
}

void FSlateIMInGameEditorModule::HandleRegisterLayoutExtensions(FLayoutExtender& Extender)
{
	// Adds one closed tab record per dock tab, in the same stack as the anchor. The extension is skipped when a saved layout
	// already defines the tab, so there is only ever a single record.
	for (const FSlateIMInGameDockTab* const DockTab : DockTabs)
	{
		Extender.ExtendLayout(FName(SlateIMInGameEditor::DefaultLayoutAnchorTab), ELayoutExtensionPosition::After, FTabManager::FTab(DockTab->GetArgs().TabId, ETabState::ClosedTab));
	}
}

void FSlateIMInGameEditorModule::RegisterTabSpawner(FSlateIMInGameDockTab& DockTab, FTabManager& TabManager)
{
	const FSlateIMInGameDockTabArgs& Args = DockTab.GetArgs();
	FSlateIMInGameDockTab* const DockTabPtr = &DockTab;
	TabManager.RegisterTabSpawner(Args.TabId, FOnSpawnTab::CreateLambda([DockTabPtr](const FSpawnTabArgs&)
	{
		return DockTabPtr->SpawnTab(ETabRole::PanelTab);
	}))
		.SetDisplayName(Args.DisplayName)
		.SetTooltipText(Args.Tooltip)
		.SetIcon(Args.Icon)
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetDeveloperToolsDebugCategory());

	DockTab.SetSpawnerTabManager(TabManager.AsShared());
}

IMPLEMENT_MODULE(FSlateIMInGameEditorModule, SlateIMInGameEditor)
