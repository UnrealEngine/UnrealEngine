// Copyright Epic Games, Inc. All Rights Reserved.

#include "WorldBookmark/WorldBookmarkModule.h"
#include "WorldBookmark/WorldBookmark.h"
#include "WorldBookmark/WorldBookmarkCommands.h"
#include "WorldBookmark/WorldBookmarkDetailsCustomization.h"
#include "WorldBookmark/WorldBookmarkStyle.h"
#include "WorldBookmark/Browser/SWorldBookmarkBrowser.h"

#include "LevelEditor.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Widgets/Docking/SDockTab.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

IMPLEMENT_MODULE(FWorldBookmarkModule, WorldBookmark);

#define LOCTEXT_NAMESPACE "WorldBookmark"

const FName WorldBookmarkBrowserTabId("WorldBookmarkBrowser");

void FWorldBookmarkModule::StartupModule()
{
	if (GIsEditor && !IsRunningCommandlet())
	{
		FWorldBookmarkCommands::Register();

		FLevelEditorModule& LevelEditorModule = FModuleManager::Get().LoadModuleChecked<FLevelEditorModule>("LevelEditor");
		LevelEditorModule.OnRegisterTabs().AddRaw(this, &FWorldBookmarkModule::RegisterWorldBookmarkBrowserTab);

		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

		ClassesToUnregisterOnShutdown.Add(UWorldBookmark::StaticClass()->GetFName());
		PropertyModule.RegisterCustomClassLayout(UWorldBookmark::StaticClass()->GetFName(), FOnGetDetailCustomizationInstance::CreateStatic(&FWorldBookmarkDetailsCustomization::MakeInstance));
	}
}

void FWorldBookmarkModule::ShutdownModule()
{
	if (GIsEditor && !IsRunningCommandlet())
	{
		if (FLevelEditorModule* LevelEditorModule = FModuleManager::Get().GetModulePtr<FLevelEditorModule>("LevelEditor"))
		{
			LevelEditorModule->OnRegisterTabs().RemoveAll(this);

			if (TSharedPtr<FTabManager> TabManager = LevelEditorModule->GetLevelEditorTabManager())
			{
				TabManager->UnregisterTabSpawner(WorldBookmarkBrowserTabId);
			}
		}		

		if (FPropertyEditorModule* PropertyModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
		{
			for (const FName& ClassName : ClassesToUnregisterOnShutdown)
			{
				PropertyModule->UnregisterCustomClassLayout(ClassName);
			}
		}

		ClassesToUnregisterOnShutdown.Empty();
	}
}

void FWorldBookmarkModule::RegisterWorldBookmarkBrowserTab(TSharedPtr<FTabManager> InTabManager)
{
	const IWorkspaceMenuStructure& MenuStructure = WorkspaceMenu::GetMenuStructure();

	const FSlateIcon WorldPartitionIcon(FWorldBookmarkStyle::Get().GetStyleSetName(), "WorldBookmark.TabIcon");

	InTabManager->RegisterTabSpawner(WorldBookmarkBrowserTabId,
		FOnSpawnTab::CreateRaw(this, &FWorldBookmarkModule::SpawnWorldBookmarkBrowserTab))
		.SetDisplayName(LOCTEXT("WorldBookmarks", "World Bookmarks"))
		.SetTooltipText(LOCTEXT("WorldBookmarksTooltipText", "Open the World Bookmarks browser."))
		.SetGroup(MenuStructure.GetLevelEditorWorldPartitionCategory())
		.SetIcon(WorldPartitionIcon);
}

TSharedRef<SDockTab> FWorldBookmarkModule::SpawnWorldBookmarkBrowserTab(const FSpawnTabArgs& Args)
{
	TSharedRef<SDockTab> NewTab =
		SNew(SDockTab)
		.Label(LOCTEXT("WorldBookmarkBrowserTab", "World Bookmarks"))
		[
			CreateWorldBookmarkBrowser()
		];

	return NewTab;
}

TSharedRef<SWidget> FWorldBookmarkModule::CreateWorldBookmarkBrowser()
{
	return SNew(SWorldBookmarkBrowser);
}

#undef LOCTEXT_NAMESPACE
