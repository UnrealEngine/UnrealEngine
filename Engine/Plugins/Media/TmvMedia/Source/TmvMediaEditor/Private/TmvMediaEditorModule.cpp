// Copyright Epic Games, Inc. All Rights Reserved.

#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Modules/ModuleInterface.h"
#include "Styling/AppStyle.h"
#include "TmvMediaEditorLog.h"
#include "UObject/NameTypes.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/STmvMediaTranscoder.h"
#include "Widgets/TmvMediaTranscodeListCommands.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

#define LOCTEXT_NAMESPACE "TmvMediaEditorModule"

DEFINE_LOG_CATEGORY(LogTmvMediaEditor);

/**
 * Implements the TmvMediaEditor module.
 */
class FTmvMediaEditorModule	: public IModuleInterface
{
public:
	//~ Begin IModuleInterface
	virtual void StartupModule() override
	{
		RegisterTabSpawners();
		FTmvMediaTranscodeListCommands::Register();
	}

	virtual void ShutdownModule() override
	{
		UnregisterTabSpawners();
		FTmvMediaTranscodeListCommands::Unregister();
	}
	//~ End IModuleInterface

protected:
	void RegisterTabSpawners()
	{
		// Editor modules may load in commandlets/headless contexts where Slate isn't initialized.
		if (!FSlateApplication::IsInitialized())
		{
			return;
		}
		
		// Add TmvMedia group.
		const IWorkspaceMenuStructure& MenuStructure = WorkspaceMenu::GetMenuStructure();
		TSharedRef<FWorkspaceItem> MediaBrowserGroup = MenuStructure.GetLevelEditorCategory()->AddGroup(
			"TmvMedia",
			LOCTEXT("WorkspaceMenu_TmvMediaCategory", "TmvMedia"),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "SequenceRecorder.TabIcon"),
			true);
	
		// Add process images tab.
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TmvMediaTranscoderTabName,
			FOnSpawnTab::CreateStatic(&FTmvMediaEditorModule::SpawnTmvTranscoderTab))
			.SetGroup(MediaBrowserGroup)
			.SetDisplayName(LOCTEXT("TmvMediaTranscoderTabTitle", "Tmv Transcoder"))
			.SetTooltipText(LOCTEXT("TmvMediaTranscoderTooltipText", "Open the Tmv Transcoder tab."))
			.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Viewports"));
	}

	void UnregisterTabSpawners()
	{
		if (FSlateApplication::IsInitialized())
		{
			FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TmvMediaTranscoderTabName);
		}
	}

	static TSharedRef<SDockTab> SpawnTmvTranscoderTab(const FSpawnTabArgs& SpawnTabArgs)
	{
		// Create tab.
		TSharedPtr< STmvMediaTranscoder> TmvTranscoder;
		TSharedRef <SDockTab> Tab = SNew(SDockTab)
			.TabRole(ETabRole::NomadTab)
			[
				SAssignNew(TmvTranscoder, STmvMediaTranscoder)
			];

		return Tab;
	}
	
	/**
	 * Call this to open the TMV Transcoder tab.
	 */
	static void OpenTmvTranscoderTab()
	{
		FTabId TabID(TmvMediaTranscoderTabName);
		FGlobalTabmanager::Get()->TryInvokeTab(TabID);
	}

private:
	/** Names for tabs. */
	static FLazyName TmvMediaTranscoderTabName;
};

FLazyName FTmvMediaEditorModule::TmvMediaTranscoderTabName(TEXT("TmvMediaTranscoder"));

IMPLEMENT_MODULE(FTmvMediaEditorModule, TmvMediaEditor);

#undef LOCTEXT_NAMESPACE
