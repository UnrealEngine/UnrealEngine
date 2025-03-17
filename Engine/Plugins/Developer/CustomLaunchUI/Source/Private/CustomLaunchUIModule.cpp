// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "Framework/Docking/TabManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SCustomLaunchUI.h"
#include "Styling/CustomLaunchUIStyle.h"
#include "Details/LauncherProfileSettingsDetails.h"
#include "ILauncherServicesModule.h"
#include "ITargetDeviceServicesModule.h"
#include "PropertyEditorModule.h"
#include "Model/CustomLaunchUIModel.h"
#include "Classes/LauncherProfileSettings.h"

#define LOCTEXT_NAMESPACE "FCustomLaunchUIModule"

static const FName TabName("CustomLaunchUI");

class FCustomLaunchUIModule : public IModuleInterface
{
public:

	virtual void StartupModule() override
	{
		// register detail customization
		static FName PropertyEditor("PropertyEditor");
		FPropertyEditorModule* PropertyModule = FModuleManager::GetModulePtr<FPropertyEditorModule>(PropertyEditor);

		if (PropertyModule != nullptr)
		{
			static FName LauncherBasicLaunchProfileSettings("LauncherBasicLaunchProfileSettings");
			PropertyModule->RegisterCustomClassLayout(LauncherBasicLaunchProfileSettings, FOnGetDetailCustomizationInstance::CreateStatic(&FLauncherBasicLaunchProfileSettingsDetails::MakeInstance));

			static FName LauncherCustomProfileSettings("LauncherCustomProfileSettings");
			PropertyModule->RegisterCustomClassLayout(LauncherCustomProfileSettings, FOnGetDetailCustomizationInstance::CreateStatic(&FLauncherCustomProfileSettingsDetails::MakeInstance));
		}

		// register custom styles
		FCustomLaunchUIStyle::Initialize();

		// register main tab
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TabName, FOnSpawnTab::CreateRaw(this, &FCustomLaunchUIModule::HandleSpawnTab))
			.SetDisplayName(LOCTEXT("SpawnTabLabel", "Custom Launch Profiles"))
			.SetTooltipText(LOCTEXT("SpawnTabToolTip", "Configure custom launch profiles for advanced packaging, deploying and launching of your projects"))
			.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Launcher.TabIcon"))
			.SetGroup(WorkspaceMenu::GetMenuStructure().GetDeveloperToolsPlatformsCategory())
			.SetMenuType(ETabSpawnerMenuType::Hidden); // hide it for now - it will be invoked by TurnkeySupportModule
	}

	virtual void ShutdownModule() override
	{
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TabName);
		FCustomLaunchUIStyle::Shutdown();
	}

private:

	TSharedRef<SDockTab> HandleSpawnTab(const FSpawnTabArgs& SpawnTabArgs)
	{
		ILauncherServicesModule& LauncherServicesModule = FModuleManager::LoadModuleChecked<ILauncherServicesModule>("LauncherServices");
		ITargetDeviceServicesModule& TargetDeviceServicesModule = FModuleManager::LoadModuleChecked<ITargetDeviceServicesModule>("TargetDeviceServices");

		TSharedRef<CustomLaunchUI::FModel> Model = MakeShared<CustomLaunchUI::FModel>(TargetDeviceServicesModule.GetDeviceProxyManager(), LauncherServicesModule.CreateLauncher(), LauncherServicesModule.GetProfileManager() );
		
		// configure CDOs, for 'reset to default'
		ULauncherBasicLaunchProfileSettings::StaticClass()->GetDefaultObject<ULauncherBasicLaunchProfileSettings>()->SetProfile(Model, Model->CreateBasicLaunchProfile());
		ULauncherCustomProfileSettings::StaticClass()->     GetDefaultObject<ULauncherCustomProfileSettings>()->     SetProfile(Model, Model->CreateCustomProfile( TEXT("DefaultCustomProfile") ));

		return SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		[
			SNew(SCustomLaunchUI, Model)
		];
	}
};


IMPLEMENT_MODULE(FCustomLaunchUIModule, CustomLaunchUI);

#undef LOCTEXT_NAMESPACE
