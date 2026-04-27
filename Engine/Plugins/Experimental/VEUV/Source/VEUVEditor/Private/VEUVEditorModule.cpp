// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "Widgets/Docking/SDockTab.h"
#include "VEUVDebugPanel.h"

#define LOCTEXT_NAMESPACE "VEUVEditor"

static const FName VEUVDebugTabName("VEUVDebug");

class FVEUVEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
			VEUVDebugTabName,
			FOnSpawnTab::CreateLambda([](const FSpawnTabArgs& Args) -> TSharedRef<SDockTab>
			{
				return SNew(SDockTab)
					.TabRole(NomadTab)
					.Label(LOCTEXT("VEUVDebugTab", "VEUV Debug"))
					[
						SNew(SVEUVDebugPanel)
					];
			}))
			.SetDisplayName(LOCTEXT("VEUVDebugTab", "VEUV Debug"))
			.SetGroup(WorkspaceMenu::GetMenuStructure().GetDeveloperToolsMiscCategory()
		);
	}

	virtual void ShutdownModule() override
	{
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(VEUVDebugTabName);
	}
};

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FVEUVEditorModule, VEUVEditor)
