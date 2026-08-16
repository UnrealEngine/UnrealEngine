// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "Widgets/Docking/SDockTab.h"
#include "Styling/AppStyle.h"
#include "JOULEDebugPanel.h"

#define LOCTEXT_NAMESPACE "JOULEEditor"

static const FName JOULEDebugTabName("JOULEDebug");

class FJOULEEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
			JOULEDebugTabName,
			FOnSpawnTab::CreateLambda([](const FSpawnTabArgs& Args) -> TSharedRef<SDockTab>
			{
				return SNew(SDockTab)
					.TabRole(NomadTab)
					.Label(LOCTEXT("JOULEDebugTab", "JOULE Debug"))
					[
						SNew(SJOULEDebugPanel)
					];
			}))
			.SetDisplayName(LOCTEXT("JOULEDebugTab", "JOULE Debug"))
			.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Viewports"))
			.SetGroup(WorkspaceMenu::GetMenuStructure().GetDeveloperToolsMiscCategory()
		);
	}

	virtual void ShutdownModule() override
	{
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(JOULEDebugTabName);
	}
};

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FJOULEEditorModule, JOULEEditor)
