// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

#include "Framework/Docking/TabManager.h"
#include "ProductionSettings.h"
#include "ProductionSettingsCustomization.h"
#include "PropertyEditorModule.h"
#include "UI/SProductionWizard.h"
#include "Widgets/Docking/SDockTab.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

#define LOCTEXT_NAMESPACE "ShotsEditorModule"

static const FName ProductionWizardTabName("ProductionWizard");

class FShotsEditorModule : public IModuleInterface
{
public:

	//~ Begin IModuleInterface interface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	//~ End IModuleInterface interface

private:
	TSharedRef<SDockTab> SpawnProductionWizard(const FSpawnTabArgs& SpawnTabArgs);
};

void FShotsEditorModule::StartupModule()
{
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	PropertyEditorModule.RegisterCustomClassLayout(
		UProductionSettings::StaticClass()->GetFName(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FProductionSettingsCustomization::MakeInstance)
	);

	// Add a new entry to the Tools->Cinematics menu to spawn the Production Wizard
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(ProductionWizardTabName, FOnSpawnTab::CreateRaw(this, &FShotsEditorModule::SpawnProductionWizard))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetLevelEditorCinematicsCategory())
		.SetTooltipText(LOCTEXT("ProductionWizardTabTooltip", "Open the Production Wizard"))
		.SetDisplayName(LOCTEXT("ProductionWizardTabTitle", "Production Wizard"))
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "ProjectSettings.TabIcon"));
}

void FShotsEditorModule::ShutdownModule()
{
	FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PropertyModule.UnregisterCustomClassLayout(UProductionSettings::StaticClass()->GetFName());

	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(ProductionWizardTabName);
}

TSharedRef<SDockTab> FShotsEditorModule::SpawnProductionWizard(const FSpawnTabArgs& SpawnTabArgs)
{
	return SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		[
			SNew(SProductionWizard)
		];
}

IMPLEMENT_MODULE(FShotsEditorModule, ShotsEditor);

#undef LOCTEXT_NAMESPACE
