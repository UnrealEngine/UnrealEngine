// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Modules/ModuleManager.h"
#include "PluginLocalizationTargetsWindow.h"
#include "Widgets/Docking/SDockTab.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "PluginLocalizationUtils.h"

#define LOCTEXT_NAMESPACE "PluginLocalizationTools"

static const FName PluginLocalizationTargetsTabName(TEXT("PluginLocalizationTargets"));

class FPluginLocalizationToolsModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		if (FSlateApplication::IsInitialized())
		{
			// FGlobalTabmanager should be active at this point since this plugin is loaded in the PostEngineInit phase where everything is already in place.
			FGlobalTabmanager::Get()->RegisterNomadTabSpawner(PluginLocalizationTargetsTabName,
				FOnSpawnTab::CreateRaw(this, &FPluginLocalizationToolsModule::SpawnTargetsTab))
				.SetDisplayName(LOCTEXT("TabTitle", "Plugin Localization Targets"))
				.SetTooltipText(LOCTEXT("TabTooltip", "View and edit the localization targets declared by each plugin."))
				.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory())
				.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LocalizationDashboard.MenuIcon"));
		}
	}

	virtual void ShutdownModule() override
	{
		if (FSlateApplication::IsInitialized())
		{
			FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(PluginLocalizationTargetsTabName);
		}
	}

private:
	TSharedRef<SDockTab> SpawnTargetsTab(const FSpawnTabArgs& Args)
	{
		// Create the window widget to hold a reference to it for the close guard.
		TSharedRef<SPluginLocalizationTargetsWindow> TargetsWindow =
			SNew(SPluginLocalizationTargetsWindow);

		return SNew(SDockTab)
			// Ask the window if it's safe to close (it will prompt the user if there are unsaved changes).
			.OnCanCloseTab_Lambda([TargetsWindow]()
			{
				return TargetsWindow->CanCloseWindow();
			})
			.TabRole(ETabRole::NomadTab)
			[
				TargetsWindow
			];
	}
};

IMPLEMENT_MODULE(FPluginLocalizationToolsModule, PluginLocalizationTools)

#undef LOCTEXT_NAMESPACE
